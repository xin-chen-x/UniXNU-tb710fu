/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pure-C two-finger scroll state machine for the userland Pogo daemon.
 *
 * The kernel publishes raw centroid samples (Tb710fuPogoWire.h).  This engine
 * turns them into abstract direct-scroll and momentum events with a clear
 * begin/continue/end order.  It never touches CoreGraphics: the daemon's
 * emitter maps these events to CGEvent fields and the host tests drive the
 * exact same state machine with synthetic time.
 *
 * Coordinates: dx/dy are the point deltas to send to the system (positive dy
 * moves the content down, positive dx moves it right).  The configured
 * invert_direction is applied here so the emitter stays a dumb, testable
 * field writer.
 */
#ifndef TB710FU_POGO_SCROLL_ENGINE_H
#define TB710FU_POGO_SCROLL_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "Tb710fuPogoWire.h"

#ifdef __cplusplus
extern "C" {
#endif

#define POGO_SCROLL_MAX_EVENTS 4u

enum pogo_scroll_event_kind {
    POGO_SCROLL_EVENT_DIRECT_BEGIN = 1,
    POGO_SCROLL_EVENT_DIRECT_CHANGE,
    POGO_SCROLL_EVENT_DIRECT_END,
    POGO_SCROLL_EVENT_MOMENTUM_BEGIN,
    POGO_SCROLL_EVENT_MOMENTUM_CONTINUE,
    POGO_SCROLL_EVENT_MOMENTUM_END,
};

struct pogo_scroll_event {
    enum pogo_scroll_event_kind kind;
    int32_t dx;             /* point delta; ignored for END events */
    int32_t dy;
};

struct pogo_scroll_config {
    double base_gain;       /* points per raw Pogo unit at low speed */
    double accel_gain;      /* extra points per raw unit at high speed */
    double accel_reference; /* raw units/s where the extra gain is full */
    double deadzone_raw;    /* raw travel before a gesture emits anything */
    double reanchor_raw;    /* per-frame raw jump that is a contact glitch */
    double momentum_start;  /* points/s required at lift to coast */
    double momentum_stop;   /* points/s at which the coast ends */
    double momentum_decay;  /* exponential time constant, seconds */
    double momentum_max;    /* maximum coast duration, seconds */
    double momentum_emit;   /* coast output cadence, seconds */
    double lift_grace;      /* staggered-lift window, seconds */
    double gap_reset;       /* frame gap that rebaselines, seconds */
    double max_step;        /* cap one momentum integration step, seconds */
    int invert_direction;   /* 1 = flip both axes (non-natural scrolling) */
};

struct pogo_scroll_engine {
    struct pogo_scroll_config cfg;

    int have_generation;
    uint32_t generation;
    int have_seq;
    uint32_t last_seq;

    int tracking;           /* baseline is valid for the current two-finger run */
    int gesture_started;    /* deadzone crossed in this gesture */
    int direct_open;        /* DIRECT_BEGIN was sent */
    int lift_pending;       /* two-finger contact was lost, direct still open */
    int velocity_valid;
    int64_t prev_x;
    int64_t prev_y;
    uint64_t last_scroll_track_ns;

    double pending_raw_x;   /* raw travel accumulated before the deadzone */
    double pending_raw_y;
    double pending_pt_x;    /* matching point travel */
    double pending_pt_y;
    double acc_x;           /* fractional points not emitted yet */
    double acc_y;
    double ema_vx;          /* smoothed output velocity, points/s */
    double ema_vy;

    int momentum_active;
    int momentum_open;      /* MOMENTUM_BEGIN was sent */
    double mom_vx;
    double mom_vy;
    double mom_acc_x;
    double mom_acc_y;
    uint64_t mom_start_ns;
    uint64_t mom_last_update_ns;
    uint64_t mom_next_emit_ns;
};

void pogo_scroll_config_defaults(struct pogo_scroll_config *cfg);
void pogo_scroll_engine_init(struct pogo_scroll_engine *engine,
                             const struct pogo_scroll_config *cfg);
void pogo_scroll_engine_reset(struct pogo_scroll_engine *engine);

/* Feed one kernel sample.  Returns the number of abstract events written. */
size_t pogo_scroll_engine_feed(struct pogo_scroll_engine *engine,
                               uint64_t now_ns,
                               const struct tb710fu_pogo_sample *sample,
                               struct pogo_scroll_event *events,
                               size_t max_events);

/* Advance timers (lift grace and momentum).  Call at least every 4 ms. */
size_t pogo_scroll_engine_tick(struct pogo_scroll_engine *engine,
                               uint64_t now_ns,
                               struct pogo_scroll_event *events,
                               size_t max_events);

/* Abruptly stop everything (claim lost, attach changed, sleep): end any open
 * phases so receivers do not keep a stuck gesture, and forget all tracking. */
size_t pogo_scroll_engine_cancel(struct pogo_scroll_engine *engine,
                                 uint64_t now_ns,
                                 struct pogo_scroll_event *events,
                                 size_t max_events);

#ifdef __cplusplus
}
#endif

#endif /* TB710FU_POGO_SCROLL_ENGINE_H */
