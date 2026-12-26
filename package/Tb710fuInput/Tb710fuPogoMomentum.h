/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Post-lift momentum for the Pogo touchpad's two-finger scroll.
 *
 * macOS exposes the Pogo touchpad as a generic relative HID mouse.  Its
 * high-resolution Wheel/Z fields make each count arrive as pixel-precise
 * scroll, but WindowServer only adds momentum to devices it drives as
 * trackpads.  A mouse wheel stops dead when the fingers lift.  This tracker
 * synthesises the missing coast in the probe: while two fingers are moving it
 * follows the emitted scroll rate, and when both fingers lift it keeps sending
 * decaying counts in the same direction for a short time.
 *
 * Units: velocities and the fractional accumulator are Q16 counts per second
 * and Q16 counts.  One count is the same unit the HID report carries, so the
 * momentum tail is indistinguishable from a slow finger still on the pad.  No
 * floating point, no allocation, no kernel dependencies: the host tests drive
 * the same functions as the probe. */
#ifndef TB710FU_POGO_MOMENTUM_H
#define TB710FU_POGO_MOMENTUM_H

#include <stdint.h>
#include <string.h>

/* A flick has to be at least this fast when the fingers lift, otherwise it was
 * an ordinary drag that should stop where it was released.  One count is about
 * 3.13 points of page movement at the 99 << 16 descriptor resolution, so
 * 36 counts/s is roughly 113 points/s. */
#define TB710FU_POGO_MOMENTUM_START_Q16     (36 << 16)

/* Below this the tail would only emit a lone count every few hundred
 * milliseconds; stop there instead of creeping. */
#define TB710FU_POGO_MOMENTUM_STOP_Q16      (16 << 16)

/* Clamp for a corrupt or pathological report rate.  The tail never needs to
 * move faster than 3000 counts/s (about 30000 points/s). */
#define TB710FU_POGO_MOMENTUM_MAX_Q16       (3000 << 16)

/* Velocity decay per millisecond: exp(-1/400) in Q16, i.e. the velocity falls
 * to 1/e after 400 ms.  Applied once per elapsed millisecond. */
#define TB710FU_POGO_MOMENTUM_DECAY_Q16     65372

/* Counts are handed to HID at 125 Hz, the rate the firmware's own touch
 * reports arrive at.  Sending on every 2 ms probe tick would only add reports
 * that carry a zero count. */
#define TB710FU_POGO_MOMENTUM_EMIT_NS       8000000ull

/* Longest possible coast; the velocity is already below 2 % after this. */
#define TB710FU_POGO_MOMENTUM_MAX_NS        1800000000ull

/* A gap larger than this between scroll frames means the fingers were resting
 * or the report stream stalled, not that the last frame was a flick. */
#define TB710FU_POGO_MOMENTUM_TRACK_GAP_NS  120000000ull

/* Do not turn one late probe tick into a giant scroll jump. */
#define TB710FU_POGO_MOMENTUM_STEP_MAX_NS   50000000ull

/* Two fingers rarely leave the pad in the same firmware frame.  Keeping the
 * last two-finger velocity across a short one-finger transition lets a normal
 * staggered lift still coast; holding the remaining finger longer than this
 * means the user stopped deliberately and no momentum starts. */
#define TB710FU_POGO_MOMENTUM_LIFT_GRACE_NS 150000000ull

struct tb710fu_pogo_momentum {
    int32_t velX;           /* Q16 counts/s, positive = content scrolls right */
    int32_t velY;           /* Q16 counts/s, same sign as the scroll counts */
    int32_t accX;           /* Q16 counts not yet emitted */
    int32_t accY;
    uint64_t lastTrackNs;   /* previous frame seen while fingers were moving */
    uint64_t lastStepNs;    /* previous momentum integration tick */
    uint64_t startNs;       /* when the coast began */
    uint64_t nextEmitNs;    /* next allowed HID report */
    uint8_t tracking;       /* 1 = the two-finger scroll stream is live */
    uint8_t active;         /* 1 = a momentum tail is being emitted */
    uint8_t moved;          /* 1 = at least one count was emitted this gesture */
};

static inline int32_t tb710fu_pogo_momentum_abs(int32_t value)
{
    return value < 0 ? -value : value;
}

static inline int32_t tb710fu_pogo_momentum_clamp(int32_t value, int32_t limit)
{
    if (value > limit) return limit;
    if (value < -limit) return -limit;
    return value;
}

static inline void tb710fu_pogo_momentum_decay(struct tb710fu_pogo_momentum *m, uint64_t dtNs)
{
    uint64_t dtMs = dtNs / 1000000ull;
    uint64_t i;

    for (i = 0u; i < dtMs; ++i) {
        m->velX = (int32_t)(((int64_t)m->velX * TB710FU_POGO_MOMENTUM_DECAY_Q16) / 65536);
        m->velY = (int32_t)(((int64_t)m->velY * TB710FU_POGO_MOMENTUM_DECAY_Q16) / 65536);
    }
}

static inline void tb710fu_pogo_momentum_reset(struct tb710fu_pogo_momentum *m)
{
    if (m) memset(m, 0, sizeof(*m));
}

/* Stop any coast and forget the tracked gesture.  Called when a new touch
 * lands, a physical button is pressed, or the keyboard detaches. */
static inline void tb710fu_pogo_momentum_cancel(struct tb710fu_pogo_momentum *m)
{
    if (!m) return;
    m->active = 0u;
    m->tracking = 0u;
    m->velX = 0;
    m->velY = 0;
    m->accX = 0;
    m->accY = 0;
    m->moved = 0u;
}

/* Feed one two-finger scroll frame.  `countsX`/`countsY` are the integer counts
 * the scroll tracker emitted for that frame; zero-count frames still matter
 * because they decay the estimate while the fingers rest. */
static inline void tb710fu_pogo_momentum_track(struct tb710fu_pogo_momentum *m,
                                               uint64_t nowNs,
                                               int16_t countsX, int16_t countsY)
{
    uint64_t dtNs;
    int64_t instX, instY;
    int32_t ix, iy;

    if (!m || m->active) return;
    if (!m->tracking) {
        m->tracking = 1u;
        m->moved = 0u;
        m->lastTrackNs = nowNs;
        m->velX = 0;
        m->velY = 0;
        return;
    }
    dtNs = nowNs - m->lastTrackNs;
    if (dtNs == 0u) return;
    m->lastTrackNs = nowNs;
    if (countsX != 0 || countsY != 0) m->moved = 1u;

    /* counts per second -> Q16 counts per second.  counts is at most 32767 and
     * dtNs is at least 1 ns, so the 64-bit product cannot overflow. */
    instX = (int64_t)countsX * 1000000000LL * 65536LL / (int64_t)dtNs;
    instY = (int64_t)countsY * 1000000000LL * 65536LL / (int64_t)dtNs;
    ix = instX > (int64_t)TB710FU_POGO_MOMENTUM_MAX_Q16 ? TB710FU_POGO_MOMENTUM_MAX_Q16
       : (instX < -(int64_t)TB710FU_POGO_MOMENTUM_MAX_Q16 ? -TB710FU_POGO_MOMENTUM_MAX_Q16
                                                         : (int32_t)instX);
    iy = instY > (int64_t)TB710FU_POGO_MOMENTUM_MAX_Q16 ? TB710FU_POGO_MOMENTUM_MAX_Q16
       : (instY < -(int64_t)TB710FU_POGO_MOMENTUM_MAX_Q16 ? -TB710FU_POGO_MOMENTUM_MAX_Q16
                                                         : (int32_t)instY);

    if (dtNs > TB710FU_POGO_MOMENTUM_TRACK_GAP_NS) {
        /* The stream stalled: this frame is a new baseline, not a flick that
         * lasted the whole gap. */
        m->velX = ix;
        m->velY = iy;
    } else {
        /* Exponentially weighted estimate: 1/4 of the new sample per frame. */
        m->velX += (ix - m->velX) / 4;
        m->velY += (iy - m->velY) / 4;
    }
}

/* Both fingers have lifted.  If the tracked velocity clears the flick
 * threshold, start a coast in the same direction.  A slow drag or a pause
 * before lifting leaves the tracker inactive. */
static inline void tb710fu_pogo_momentum_release(struct tb710fu_pogo_momentum *m, uint64_t nowNs)
{
    uint64_t elapsed = 0u;
    int32_t vx, vy;

    if (!m || m->active) return;
    if (!m->tracking || !m->moved) {
        m->tracking = 0u;
        m->moved = 0u;
        m->velX = 0;
        m->velY = 0;
        return;
    }
    if (nowNs >= m->lastTrackNs) elapsed = nowNs - m->lastTrackNs;
    if (elapsed > TB710FU_POGO_MOMENTUM_LIFT_GRACE_NS) {
        m->tracking = 0u;
        m->moved = 0u;
        m->velX = 0;
        m->velY = 0;
        return;
    }
    /* The fingers may have left one at a time; account for the time between
     * the last tracked two-finger frame and the final lift. */
    tb710fu_pogo_momentum_decay(m, elapsed);
    vx = m->velX;
    vy = m->velY;
    m->tracking = 0u;
    m->moved = 0u;
    if (tb710fu_pogo_momentum_abs(vx) < TB710FU_POGO_MOMENTUM_START_Q16) vx = 0;
    if (tb710fu_pogo_momentum_abs(vy) < TB710FU_POGO_MOMENTUM_START_Q16) vy = 0;
    m->velX = vx;
    m->velY = vy;
    if (vx == 0 && vy == 0) return;

    m->accX = 0;
    m->accY = 0;
    m->startNs = nowNs;
    m->lastStepNs = nowNs;
    m->nextEmitNs = nowNs;
    m->active = 1u;
}

/* Advance the coast.  Call on every probe tick while active.  Returns 1 and
 * fills `outX`/`outY` (integer HID counts, either may be zero) when a report is
 * due, 0 otherwise.  `outX` scrolls horizontally, `outY` vertically, with the
 * same signs the two-finger tracker produced. */
static inline int tb710fu_pogo_momentum_step(struct tb710fu_pogo_momentum *m,
                                             uint64_t nowNs,
                                             int16_t *outX, int16_t *outY)
{
    uint64_t dtNs;
    int32_t cx, cy;

    if (outX) *outX = 0;
    if (outY) *outY = 0;
    if (!m || !m->active) return 0;

    dtNs = nowNs - m->lastStepNs;
    if (dtNs == 0u) return 0;
    m->lastStepNs = nowNs;
    if (dtNs > TB710FU_POGO_MOMENTUM_STEP_MAX_NS) dtNs = TB710FU_POGO_MOMENTUM_STEP_MAX_NS;

    if (nowNs - m->startNs > TB710FU_POGO_MOMENTUM_MAX_NS) {
        m->active = 0u;
        m->accX = 0;
        m->accY = 0;
        return 0;
    }

    /* Distance travelled during this tick at the current velocity. */
    m->accX = (int32_t)((int64_t)m->accX + (int64_t)m->velX * (int64_t)dtNs / 1000000000LL);
    m->accY = (int32_t)((int64_t)m->accY + (int64_t)m->velY * (int64_t)dtNs / 1000000000LL);

    /* Decay for the next tick. */
    tb710fu_pogo_momentum_decay(m, dtNs);
    if (tb710fu_pogo_momentum_abs(m->velX) < TB710FU_POGO_MOMENTUM_STOP_Q16) m->velX = 0;
    if (tb710fu_pogo_momentum_abs(m->velY) < TB710FU_POGO_MOMENTUM_STOP_Q16) m->velY = 0;
    if (m->velX == 0 && m->velY == 0) {
        m->active = 0u;
        m->accX = 0;
        m->accY = 0;
        return 0;
    }

    if (nowNs < m->nextEmitNs) return 0;
    if (nowNs - m->nextEmitNs > TB710FU_POGO_MOMENTUM_EMIT_NS) {
        m->nextEmitNs = nowNs + TB710FU_POGO_MOMENTUM_EMIT_NS;
    } else {
        m->nextEmitNs += TB710FU_POGO_MOMENTUM_EMIT_NS;
    }

    cx = m->accX / 65536;
    cy = m->accY / 65536;
    m->accX -= cx * 65536;
    m->accY -= cy * 65536;
    cx = tb710fu_pogo_momentum_clamp(cx, 32767);
    cy = tb710fu_pogo_momentum_clamp(cy, 32767);
    if (cx == 0 && cy == 0) return 0;
    if (outX) *outX = (int16_t)cx;
    if (outY) *outY = (int16_t)cy;
    return 1;
}

#endif /* TB710FU_POGO_MOMENTUM_H */
