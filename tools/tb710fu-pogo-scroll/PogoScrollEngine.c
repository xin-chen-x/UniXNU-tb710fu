/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "PogoScrollEngine.h"

#include <math.h>
#include <string.h>

static uint64_t pogo_seconds_to_ns(double seconds)
{
    double ns;
    if (!(seconds > 0.0)) return 0u;
    ns = seconds * 1000000000.0;
    if (ns >= 18446744073709551615.0) return UINT64_MAX;
    return (uint64_t)ns;
}

static double pogo_clamp(double value, double low, double high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void pogo_add_event(struct pogo_scroll_event *events, size_t max_events,
                           size_t *count, enum pogo_scroll_event_kind kind,
                           int32_t dx, int32_t dy)
{
    if (!events || *count >= max_events) return;
    events[*count].kind = kind;
    events[*count].dx = dx;
    events[*count].dy = dy;
    ++*count;
}

static void pogo_stop_momentum(struct pogo_scroll_engine *engine,
                               struct pogo_scroll_event *events,
                               size_t max_events, size_t *count)
{
    if (!engine->momentum_active) return;
    if (engine->momentum_open) {
        pogo_add_event(events, max_events, count,
                       POGO_SCROLL_EVENT_MOMENTUM_END, 0, 0);
    }
    engine->momentum_active = 0;
    engine->momentum_open = 0;
    engine->mom_vx = 0.0;
    engine->mom_vy = 0.0;
    engine->mom_acc_x = 0.0;
    engine->mom_acc_y = 0.0;
    engine->mom_start_ns = 0u;
    engine->mom_last_update_ns = 0u;
    engine->mom_next_emit_ns = 0u;
}

static void pogo_end_direct(struct pogo_scroll_engine *engine,
                            struct pogo_scroll_event *events,
                            size_t max_events, size_t *count)
{
    if (!engine->direct_open) return;
    pogo_add_event(events, max_events, count,
                   POGO_SCROLL_EVENT_DIRECT_END, 0, 0);
    engine->direct_open = 0;
}

static void pogo_clear_gesture(struct pogo_scroll_engine *engine)
{
    engine->tracking = 0;
    engine->gesture_started = 0;
    engine->lift_pending = 0;
    engine->velocity_valid = 0;
    engine->pending_raw_x = 0.0;
    engine->pending_raw_y = 0.0;
    engine->pending_pt_x = 0.0;
    engine->pending_pt_y = 0.0;
    engine->acc_x = 0.0;
    engine->acc_y = 0.0;
    engine->ema_vx = 0.0;
    engine->ema_vy = 0.0;
}

static void pogo_update_velocity(struct pogo_scroll_engine *engine,
                                 double frame_pt_x, double frame_pt_y,
                                 uint64_t dt_ns)
{
    double dt;
    double vx;
    double vy;

    if (dt_ns == 0u) return;
    dt = (double)dt_ns / 1000000000.0;
    vx = frame_pt_x / dt;
    vy = frame_pt_y / dt;
    if (!engine->velocity_valid ||
        (double)dt_ns > engine->cfg.gap_reset * 1000000000.0) {
        engine->ema_vx = vx;
        engine->ema_vy = vy;
        engine->velocity_valid = 1;
    } else {
        engine->ema_vx += (vx - engine->ema_vx) * 0.25;
        engine->ema_vy += (vy - engine->ema_vy) * 0.25;
    }
}

static void pogo_start_momentum(struct pogo_scroll_engine *engine,
                                uint64_t now_ns, double vx, double vy)
{
    engine->momentum_active = 1;
    engine->momentum_open = 0;
    engine->mom_vx = vx;
    engine->mom_vy = vy;
    engine->mom_acc_x = 0.0;
    engine->mom_acc_y = 0.0;
    engine->mom_start_ns = now_ns;
    engine->mom_last_update_ns = now_ns;
    engine->mom_next_emit_ns = now_ns;
}

/* Close the direct gesture at full lift.  A flick that is recent and fast
 * enough leaves a momentum state which the tick loop starts emitting from its
 * next call. */
static void pogo_finish_lift(struct pogo_scroll_engine *engine, uint64_t now_ns,
                             struct pogo_scroll_event *events,
                             size_t max_events, size_t *count)
{
    uint64_t elapsed = UINT64_MAX;
    double vx = 0.0;
    double vy = 0.0;
    int start_coast = 0;

    if (!engine->direct_open) {
        pogo_clear_gesture(engine);
        return;
    }

    if (now_ns >= engine->last_scroll_track_ns) {
        elapsed = now_ns - engine->last_scroll_track_ns;
    }
    if (elapsed <= pogo_seconds_to_ns(engine->cfg.lift_grace)) {
        double decay;
        double seconds = (double)elapsed / 1000000000.0;
        vx = engine->ema_vx;
        vy = engine->ema_vy;
        decay = exp(-seconds / engine->cfg.momentum_decay);
        vx *= decay;
        vy *= decay;
        if (hypot(vx, vy) >= engine->cfg.momentum_start) start_coast = 1;
    }

    pogo_add_event(events, max_events, count,
                   POGO_SCROLL_EVENT_DIRECT_END, 0, 0);
    engine->direct_open = 0;
    pogo_clear_gesture(engine);
    if (start_coast) pogo_start_momentum(engine, now_ns, vx, vy);
}

static void pogo_expire_lift(struct pogo_scroll_engine *engine, uint64_t now_ns,
                             struct pogo_scroll_event *events,
                             size_t max_events, size_t *count)
{
    uint64_t elapsed;
    if (!engine->lift_pending) return;
    elapsed = now_ns >= engine->last_scroll_track_ns
                  ? now_ns - engine->last_scroll_track_ns : UINT64_MAX;
    if (elapsed <= pogo_seconds_to_ns(engine->cfg.lift_grace)) return;
    pogo_end_direct(engine, events, max_events, count);
    pogo_clear_gesture(engine);
}

void pogo_scroll_config_defaults(struct pogo_scroll_config *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    /* 99 << 16 HID resolution made one integer count about 3.13 points; the
     * kernel emitted one count per 9 raw centroid units.  This is that same
     * low-speed sensitivity, now applied continuously in points. */
    cfg->base_gain = 3.13 / 9.0;
    cfg->accel_gain = 0.0;
    cfg->accel_reference = 4000.0;
    cfg->deadzone_raw = 6.0;
    cfg->reanchor_raw = 450.0;
    cfg->momentum_start = 113.0;
    cfg->momentum_stop = 50.0;
    /* 0.4995 s time constant -> exp(-0.001/0.4995) = 0.998/ms retention, matching
     * the measured touchscreen swipe inertia so the Pogo coast decays at the
     * same rate as a finger swipe (the old 0.4 s was ~2.6x faster). */
    cfg->momentum_decay = 0.4995;
    cfg->momentum_max = 1.8;
    cfg->momentum_emit = 0.008;
    cfg->lift_grace = 0.15;
    cfg->gap_reset = 0.12;
    cfg->max_step = 0.05;
    cfg->invert_direction = 0;
}

void pogo_scroll_engine_init(struct pogo_scroll_engine *engine,
                             const struct pogo_scroll_config *cfg)
{
    struct pogo_scroll_config defaults;
    struct pogo_scroll_config chosen;

    if (!engine) return;
    pogo_scroll_config_defaults(&defaults);
    chosen = cfg ? *cfg : defaults;
    chosen.base_gain = pogo_clamp(chosen.base_gain, 0.0, 100.0);
    chosen.accel_gain = pogo_clamp(chosen.accel_gain, 0.0, 100.0);
    chosen.accel_reference = pogo_clamp(chosen.accel_reference, 1.0, 1.0e9);
    chosen.deadzone_raw = pogo_clamp(chosen.deadzone_raw, 1.0, 10000.0);
    chosen.reanchor_raw = pogo_clamp(chosen.reanchor_raw, chosen.deadzone_raw, 100000.0);
    chosen.momentum_start = pogo_clamp(chosen.momentum_start, 0.0, 1.0e6);
    chosen.momentum_stop = pogo_clamp(chosen.momentum_stop, 0.0, 1.0e6);
    chosen.momentum_decay = pogo_clamp(chosen.momentum_decay, 0.01, 60.0);
    chosen.momentum_max = pogo_clamp(chosen.momentum_max, 0.05, 60.0);
    chosen.momentum_emit = pogo_clamp(chosen.momentum_emit, 0.001, 0.1);
    chosen.lift_grace = pogo_clamp(chosen.lift_grace, 0.0, 2.0);
    chosen.gap_reset = pogo_clamp(chosen.gap_reset, 0.005, 5.0);
    chosen.max_step = pogo_clamp(chosen.max_step, 0.001, chosen.gap_reset);
    chosen.invert_direction = chosen.invert_direction ? 1 : 0;

    memset(engine, 0, sizeof(*engine));
    engine->cfg = chosen;
}

void pogo_scroll_engine_reset(struct pogo_scroll_engine *engine)
{
    struct pogo_scroll_config cfg;
    if (!engine) return;
    cfg = engine->cfg;
    memset(engine, 0, sizeof(*engine));
    engine->cfg = cfg;
}

size_t pogo_scroll_engine_cancel(struct pogo_scroll_engine *engine,
                                 uint64_t now_ns,
                                 struct pogo_scroll_event *events,
                                 size_t max_events)
{
    size_t count = 0u;
    (void)now_ns;
    if (!engine) return 0u;
    pogo_stop_momentum(engine, events, max_events, &count);
    pogo_end_direct(engine, events, max_events, &count);
    pogo_clear_gesture(engine);
    return count;
}

size_t pogo_scroll_engine_tick(struct pogo_scroll_engine *engine,
                               uint64_t now_ns,
                               struct pogo_scroll_event *events,
                               size_t max_events)
{
    size_t count = 0u;

    if (!engine) return 0u;

    pogo_expire_lift(engine, now_ns, events, max_events, &count);

    if (engine->momentum_active) {
        uint64_t elapsed_total;
        uint64_t dt_ns;
        double dt;
        double decay;

        elapsed_total = now_ns >= engine->mom_start_ns
                            ? now_ns - engine->mom_start_ns : UINT64_MAX;
        if (elapsed_total > pogo_seconds_to_ns(engine->cfg.momentum_max)) {
            pogo_stop_momentum(engine, events, max_events, &count);
            return count;
        }

        dt_ns = now_ns > engine->mom_last_update_ns
                    ? now_ns - engine->mom_last_update_ns : 0u;
        if (dt_ns > pogo_seconds_to_ns(engine->cfg.max_step)) {
            dt_ns = pogo_seconds_to_ns(engine->cfg.max_step);
        }
        dt = (double)dt_ns / 1000000000.0;
        engine->mom_acc_x += engine->mom_vx * dt;
        engine->mom_acc_y += engine->mom_vy * dt;
        decay = exp(-dt / engine->cfg.momentum_decay);
        engine->mom_vx *= decay;
        engine->mom_vy *= decay;
        engine->mom_last_update_ns = now_ns;

        if (now_ns >= engine->mom_next_emit_ns) {
            int32_t ix = (int32_t)engine->mom_acc_x;
            int32_t iy = (int32_t)engine->mom_acc_y;
            uint64_t emit_ns = pogo_seconds_to_ns(engine->cfg.momentum_emit);
            if (emit_ns == 0u) emit_ns = 1u;
            engine->mom_acc_x -= (double)ix;
            engine->mom_acc_y -= (double)iy;
            if (ix != 0 || iy != 0) {
                if (!engine->momentum_open) {
                    pogo_add_event(events, max_events, &count,
                                   POGO_SCROLL_EVENT_MOMENTUM_BEGIN, ix, iy);
                    engine->momentum_open = 1;
                } else {
                    pogo_add_event(events, max_events, &count,
                                   POGO_SCROLL_EVENT_MOMENTUM_CONTINUE, ix, iy);
                }
            }
            engine->mom_next_emit_ns += emit_ns;
            if (engine->mom_next_emit_ns <= now_ns) {
                engine->mom_next_emit_ns = now_ns + emit_ns;
            }
        }

        if (hypot(engine->mom_vx, engine->mom_vy) < engine->cfg.momentum_stop) {
            pogo_stop_momentum(engine, events, max_events, &count);
        }
    }

    return count;
}

size_t pogo_scroll_engine_feed(struct pogo_scroll_engine *engine,
                               uint64_t now_ns,
                               const struct tb710fu_pogo_sample *sample,
                               struct pogo_scroll_event *events,
                               size_t max_events)
{
    size_t count = 0u;
    int scroll;
    int64_t dx_raw;
    int64_t dy_raw;
    uint64_t dt_ns;
    double raw_speed;
    double gain;
    double direction;
    double frame_pt_x;
    double frame_pt_y;
    int32_t ix;
    int32_t iy;

    if (!engine || !sample) return 0u;

    if (!engine->have_generation || sample->generation != engine->generation) {
        count += pogo_scroll_engine_cancel(engine, now_ns, events + count,
                                           max_events - count);
        engine->have_generation = 1;
        engine->generation = sample->generation;
        engine->have_seq = 0;
    }
    if (engine->have_seq && sample->seq != engine->last_seq + 1u) {
        count += pogo_scroll_engine_cancel(engine, now_ns, events + count,
                                           max_events - count);
    }
    engine->last_seq = sample->seq;
    engine->have_seq = 1;

    /* A late tick must not leave an old direct gesture open forever. */
    pogo_expire_lift(engine, now_ns, events, max_events, &count);

    /* Any real touch or button catches an ongoing coast.  A zero-finger frame
     * is just the release that may have started it, so it does not. */
    if (engine->momentum_active &&
        (sample->fingers > 0u || (sample->flags & TB710FU_POGO_SAMPLE_FLAG_BUTTON) != 0u)) {
        pogo_stop_momentum(engine, events, max_events, &count);
    }

    if ((sample->flags & TB710FU_POGO_SAMPLE_FLAG_SUPPRESSED) != 0u) {
        pogo_end_direct(engine, events, max_events, &count);
        pogo_clear_gesture(engine);
        return count;
    }

    scroll = (sample->flags & TB710FU_POGO_SAMPLE_FLAG_SCROLL) != 0u &&
             sample->fingers >= 2u;
    if (!scroll) {
        if (engine->tracking) {
            engine->tracking = 0;
            engine->pending_raw_x = 0.0;
            engine->pending_raw_y = 0.0;
            engine->pending_pt_x = 0.0;
            engine->pending_pt_y = 0.0;
            engine->acc_x = 0.0;
            engine->acc_y = 0.0;
            if (engine->direct_open) {
                if (sample->fingers == 0u) {
                    pogo_finish_lift(engine, now_ns, events, max_events, &count);
                } else {
                    engine->lift_pending = 1;
                }
            } else {
                pogo_clear_gesture(engine);
            }
        } else if (engine->direct_open) {
            if (sample->fingers == 0u) {
                pogo_finish_lift(engine, now_ns, events, max_events, &count);
            } else if (!engine->lift_pending) {
                engine->lift_pending = 1;
            }
        } else {
            engine->lift_pending = 0;
        }
        return count;
    }

    if (engine->lift_pending) {
        /* Two fingers came back inside the staggered-lift window: this is
         * still the same gesture.  Re-anchor and continue without a new
         * BEGIN, and do not carry a velocity across the pause. */
        engine->lift_pending = 0;
        engine->tracking = 1;
        engine->gesture_started = engine->direct_open ? 1 : 0;
        engine->prev_x = sample->x;
        engine->prev_y = sample->y;
        engine->last_scroll_track_ns = now_ns;
        engine->pending_raw_x = 0.0;
        engine->pending_raw_y = 0.0;
        engine->pending_pt_x = 0.0;
        engine->pending_pt_y = 0.0;
        engine->acc_x = 0.0;
        engine->acc_y = 0.0;
        engine->ema_vx = 0.0;
        engine->ema_vy = 0.0;
        engine->velocity_valid = 0;
        return count;
    }

    if (!engine->tracking) {
        engine->tracking = 1;
        engine->gesture_started = 0;
        engine->prev_x = sample->x;
        engine->prev_y = sample->y;
        engine->last_scroll_track_ns = now_ns;
        engine->pending_raw_x = 0.0;
        engine->pending_raw_y = 0.0;
        engine->pending_pt_x = 0.0;
        engine->pending_pt_y = 0.0;
        engine->acc_x = 0.0;
        engine->acc_y = 0.0;
        engine->ema_vx = 0.0;
        engine->ema_vy = 0.0;
        engine->velocity_valid = 0;
        return count;
    }

    dx_raw = (int64_t)sample->x - engine->prev_x;
    dy_raw = (int64_t)sample->y - engine->prev_y;
    dt_ns = now_ns > engine->last_scroll_track_ns
                ? now_ns - engine->last_scroll_track_ns : 0u;
    engine->prev_x = sample->x;
    engine->prev_y = sample->y;

    if (dt_ns == 0u || now_ns < engine->last_scroll_track_ns ||
        (double)dt_ns > engine->cfg.gap_reset * 1000000000.0) {
        /* A stalled or backward clock is not finger velocity.  Keep an open
         * direct gesture open, but treat this frame as a new anchor. */
        engine->last_scroll_track_ns = now_ns;
        engine->gesture_started = 0;
        engine->pending_raw_x = 0.0;
        engine->pending_raw_y = 0.0;
        engine->pending_pt_x = 0.0;
        engine->pending_pt_y = 0.0;
        engine->acc_x = 0.0;
        engine->acc_y = 0.0;
        engine->ema_vx = 0.0;
        engine->ema_vy = 0.0;
        engine->velocity_valid = 0;
        return count;
    }
    engine->last_scroll_track_ns = now_ns;

    if (fabs((double)dx_raw) > engine->cfg.reanchor_raw ||
        fabs((double)dy_raw) > engine->cfg.reanchor_raw) {
        engine->gesture_started = 0;
        engine->pending_raw_x = 0.0;
        engine->pending_raw_y = 0.0;
        engine->pending_pt_x = 0.0;
        engine->pending_pt_y = 0.0;
        engine->acc_x = 0.0;
        engine->acc_y = 0.0;
        engine->ema_vx = 0.0;
        engine->ema_vy = 0.0;
        engine->velocity_valid = 1;
        return count;
    }

    engine->pending_raw_x += (double)dx_raw;
    engine->pending_raw_y += (double)dy_raw;

    raw_speed = hypot((double)dx_raw, (double)dy_raw) * 1000000000.0 /
                (double)dt_ns;
    gain = engine->cfg.base_gain +
           engine->cfg.accel_gain *
               pogo_clamp(raw_speed / engine->cfg.accel_reference, 0.0, 1.0);
    direction = engine->cfg.invert_direction ? -1.0 : 1.0;
    frame_pt_x = (double)dx_raw * gain * direction;
    frame_pt_y = (double)dy_raw * gain * direction;
    engine->pending_pt_x += frame_pt_x;
    engine->pending_pt_y += frame_pt_y;
    pogo_update_velocity(engine, frame_pt_x, frame_pt_y, dt_ns);

    if (!engine->gesture_started) {
        if (fabs(engine->pending_raw_x) < engine->cfg.deadzone_raw &&
            fabs(engine->pending_raw_y) < engine->cfg.deadzone_raw) {
            return count;
        }
        engine->gesture_started = 1;
        engine->acc_x += engine->pending_pt_x;
        engine->acc_y += engine->pending_pt_y;
        engine->pending_pt_x = 0.0;
        engine->pending_pt_y = 0.0;
        engine->pending_raw_x = 0.0;
        engine->pending_raw_y = 0.0;
    } else {
        engine->acc_x += frame_pt_x;
        engine->acc_y += frame_pt_y;
    }

    ix = (int32_t)engine->acc_x;
    iy = (int32_t)engine->acc_y;
    engine->acc_x -= (double)ix;
    engine->acc_y -= (double)iy;
    if (ix != 0 || iy != 0) {
        if (!engine->direct_open) {
            pogo_add_event(events, max_events, &count,
                           POGO_SCROLL_EVENT_DIRECT_BEGIN, ix, iy);
            engine->direct_open = 1;
        } else {
            pogo_add_event(events, max_events, &count,
                           POGO_SCROLL_EVENT_DIRECT_CHANGE, ix, iy);
        }
    }

    return count;
}
