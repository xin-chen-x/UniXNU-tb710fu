/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Raw two-finger telemetry and the userland scroll-output lease for the
 * 3-pin Pogo touchpad.
 *
 * The kernel probe remains the owner of the Pogo UART and still handles
 * keys, clicks, pointer motion and three-finger gestures.  When a userland
 * daemon holds a live lease, the probe stops putting scroll counts in the
 * HID mouse report and the daemon synthesises pixel scroll events from the
 * raw centroid samples below.  When the lease is absent or expires, the
 * existing high-resolution HID wheel path resumes unchanged.
 *
 * This header is shared verbatim by the kernel probe and the macOS daemon.
 * Keep it plain C, fixed-width and free of kernel or IOKit dependencies.
 */
#ifndef TB710FU_POGO_WIRE_H
#define TB710FU_POGO_WIRE_H

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TB710FU_POGO_WIRE_MAGIC          0x54423731u /* "TB71" */
#define TB710FU_POGO_WIRE_VERSION        1u
#define TB710FU_POGO_WIRE_CAPACITY       64u
#define TB710FU_POGO_WIRE_HEADER_BYTES   48u
#define TB710FU_POGO_SAMPLE_BYTES        32u
#define TB710FU_POGO_WIRE_BYTES          (TB710FU_POGO_WIRE_HEADER_BYTES + \
                                          TB710FU_POGO_WIRE_CAPACITY * TB710FU_POGO_SAMPLE_BYTES)

/* wir->flags */
#define TB710FU_POGO_WIRE_FLAG_CLAIM_ACTIVE (1u << 0)

/* sample->flags */
#define TB710FU_POGO_SAMPLE_FLAG_SCROLL     (1u << 0) /* centroid is valid two-finger scroll input */
#define TB710FU_POGO_SAMPLE_FLAG_SUPPRESSED (1u << 1) /* gesture engine is eating this gesture */
#define TB710FU_POGO_SAMPLE_FLAG_BUTTON     (1u << 2) /* mouse button is down */
#define TB710FU_POGO_SAMPLE_FLAG_DISABLED   (1u << 3) /* touchpad disabled */

/* A fixed-size sample.  time_ns is mach_absolute_time converted to nanoseconds;
 * the daemon uses the same clock for momentum and rate calculations. */
struct tb710fu_pogo_sample {
    uint64_t time_ns;
    uint32_t seq;          /* 1-based absolute sample number */
    uint32_t generation;   /* changes on attach/detach/reset */
    int32_t  x;            /* two-finger centroid, raw Pogo units, when SCROLL */
    int32_t  y;
    uint16_t fingers;      /* active contacts 0..4 */
    uint16_t flags;
    uint32_t reserved;
};

/* The whole block is returned by kern.tb710fu_pogo_scroll.  The kernel hands
 * the reader a snapshot copied under its publish lock, so a sample in the
 * ring can never be half updated.  `head` is the next write slot and
 * `published` is the total number of samples ever appended; the index for a
 * sample with number `seq` is (seq - 1) % capacity.  If published advances by
 * more than capacity between two reads the reader has missed data. */
struct tb710fu_pogo_wire {
    uint32_t magic;
    uint16_t version;
    uint16_t sample_size;
    uint32_t capacity;
    uint32_t head;
    uint32_t published;
    uint32_t generation;
    uint32_t flags;        /* snapshot: current claim state */
    uint32_t reserved[5];  /* make the header exactly TB710FU_POGO_WIRE_HEADER_BYTES */
    struct tb710fu_pogo_sample samples[TB710FU_POGO_WIRE_CAPACITY];
};

/* The lease keeps the kernel wheel path out of the way while the daemon is
 * alive.  The daemon writes a non-zero value at least every 250 ms; an
 * expired or released lease makes the probe fall back automatically. */
#define TB710FU_POGO_SCROLL_LEASE_NS 1000000000ull

struct tb710fu_pogo_lease {
    volatile uint64_t deadline_ns;
};

static inline int tb710fu_pogo_lease_active(struct tb710fu_pogo_lease *lease,
                                            uint64_t now_ns)
{
    uint64_t deadline;
    if (!lease || now_ns == 0u) return 0;
    deadline = __atomic_load_n(&lease->deadline_ns, __ATOMIC_ACQUIRE);
    return deadline != 0u && now_ns < deadline;
}

static inline void tb710fu_pogo_lease_renew(struct tb710fu_pogo_lease *lease,
                                            uint64_t now_ns)
{
    if (!lease) return;
    __atomic_store_n(&lease->deadline_ns,
                     now_ns + TB710FU_POGO_SCROLL_LEASE_NS, __ATOMIC_RELEASE);
}

static inline void tb710fu_pogo_lease_release(struct tb710fu_pogo_lease *lease)
{
    if (!lease) return;
    __atomic_store_n(&lease->deadline_ns, 0u, __ATOMIC_RELEASE);
}

static inline void tb710fu_pogo_wire_reset(struct tb710fu_pogo_wire *wire)
{
    if (!wire) return;
    memset(wire, 0, sizeof(*wire));
    wire->magic = TB710FU_POGO_WIRE_MAGIC;
    wire->version = TB710FU_POGO_WIRE_VERSION;
    wire->sample_size = (uint16_t)sizeof(struct tb710fu_pogo_sample);
    wire->capacity = TB710FU_POGO_WIRE_CAPACITY;
    wire->generation = 1u;
}

/* Keep the header valid if the very first sysctl reader arrives before the
 * first touch frame.  Caller holds the publish lock. */
static inline int tb710fu_pogo_wire_ensure(struct tb710fu_pogo_wire *wire)
{
    if (!wire) return 0;
    if (wire->magic != TB710FU_POGO_WIRE_MAGIC ||
        wire->version != TB710FU_POGO_WIRE_VERSION ||
        wire->capacity != TB710FU_POGO_WIRE_CAPACITY ||
        wire->sample_size != sizeof(struct tb710fu_pogo_sample)) {
        tb710fu_pogo_wire_reset(wire);
    }
    if (wire->generation == 0u) wire->generation = 1u;
    return 1;
}

/* Append one sample.  Caller holds the publish lock.  Returns the stored
 * sample (with seq/ generation filled in) or NULL on a malformed block. */
static inline struct tb710fu_pogo_sample *
tb710fu_pogo_wire_append(struct tb710fu_pogo_wire *wire,
                         const struct tb710fu_pogo_sample *sample)
{
    uint32_t seq;
    struct tb710fu_pogo_sample *dst;

    if (!wire || !sample) return 0;
    if (!tb710fu_pogo_wire_ensure(wire)) return 0;
    seq = wire->published + 1u;
    if (seq == 0u) {
        /* 2^32 samples at ~125 Hz is more than a year of uptime; on wrap,
         * restart numbering rather than leaving seq zero. */
        wire->published = 0u;
        seq = 1u;
    }
    dst = &wire->samples[(seq - 1u) % TB710FU_POGO_WIRE_CAPACITY];
    *dst = *sample;
    dst->seq = seq;
    dst->generation = wire->generation;
    dst->reserved = 0u;
    wire->head = seq % TB710FU_POGO_WIRE_CAPACITY;
    wire->published = seq;
    return dst;
}

static inline void tb710fu_pogo_wire_bump_generation(struct tb710fu_pogo_wire *wire)
{
    if (!wire) return;
    (void)tb710fu_pogo_wire_ensure(wire);
    ++wire->generation;
    if (wire->generation == 0u) wire->generation = 1u;
}

#ifdef __cplusplus
}
#endif

#if defined(__cplusplus)
static_assert(sizeof(struct tb710fu_pogo_sample) == TB710FU_POGO_SAMPLE_BYTES,
              "tb710fu_pogo_sample ABI changed");
static_assert(sizeof(struct tb710fu_pogo_wire) == TB710FU_POGO_WIRE_BYTES,
              "tb710fu_pogo_wire ABI changed");
#else
_Static_assert(sizeof(struct tb710fu_pogo_sample) == TB710FU_POGO_SAMPLE_BYTES,
               "tb710fu_pogo_sample ABI changed");
_Static_assert(sizeof(struct tb710fu_pogo_wire) == TB710FU_POGO_WIRE_BYTES,
               "tb710fu_pogo_wire ABI changed");
#endif

#endif /* TB710FU_POGO_WIRE_H */
