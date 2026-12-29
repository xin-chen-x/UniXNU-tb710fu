/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "PogoScrollEngine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_checks;
static int g_failures;

#define CHECK(condition)                                                               \
    do {                                                                               \
        g_checks++;                                                                    \
        if (!(condition)) {                                                            \
            g_failures++;                                                              \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                \
        }                                                                              \
    } while (0)

#define CHECK_EQ(value, expected)                                                      \
    do {                                                                               \
        const long long got_ = (long long)(value);                                     \
        const long long want_ = (long long)(expected);                                 \
        g_checks++;                                                                    \
        if (got_ != want_) {                                                           \
            g_failures++;                                                              \
            printf("FAIL %s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__,       \
                   #value, got_, want_);                                               \
        }                                                                              \
    } while (0)

#define SF_SCROLL TB710FU_POGO_SAMPLE_FLAG_SCROLL
#define SF_SUPPRESSED TB710FU_POGO_SAMPLE_FLAG_SUPPRESSED
#define SF_BUTTON TB710FU_POGO_SAMPLE_FLAG_BUTTON

struct harness {
    struct pogo_scroll_engine engine;
    uint64_t now_ns;
    uint32_t seq;
    uint32_t generation;
};

static uint16_t test_cfg(struct pogo_scroll_config *cfg)
{
    pogo_scroll_config_defaults(cfg);
    cfg->base_gain = 1.0;
    cfg->accel_gain = 0.0;
    cfg->invert_direction = 0;
    return 0;
}

static void h_init(struct harness *h, const struct pogo_scroll_config *cfg)
{
    memset(h, 0, sizeof(*h));
    h->now_ns = 1000000000ull;
    h->generation = 1u;
    pogo_scroll_engine_init(&h->engine, cfg);
}

static size_t h_feed(struct harness *h, uint64_t dt_ns, uint16_t fingers,
                     uint16_t flags, int32_t x, int32_t y,
                     struct pogo_scroll_event *events, size_t max_events)
{
    struct tb710fu_pogo_sample sample;
    memset(&sample, 0, sizeof(sample));
    h->now_ns += dt_ns;
    sample.time_ns = h->now_ns;
    sample.seq = ++h->seq;
    sample.generation = h->generation;
    sample.x = x;
    sample.y = y;
    sample.fingers = fingers;
    sample.flags = flags;
    return pogo_scroll_engine_feed(&h->engine, h->now_ns, &sample,
                                   events, max_events);
}

static size_t h_tick(struct harness *h, uint64_t dt_ns,
                     struct pogo_scroll_event *events, size_t max_events)
{
    h->now_ns += dt_ns;
    return pogo_scroll_engine_tick(&h->engine, h->now_ns, events, max_events);
}

/* Build a rightward two-finger movement that is already generating direct
 * events.  The caller normally lifts it afterwards. */
static void h_make_right_drag(struct harness *h, int32_t x0, int frames)
{
    struct pogo_scroll_event ignored[16];
    size_t i;
    (void)h_feed(h, 0u, 2u, SF_SCROLL, x0, 0, ignored, 16u);
    for (i = 1u; i <= (size_t)frames; ++i) {
        (void)h_feed(h, 8000000u, 2u, SF_SCROLL, x0 + 20 * (int32_t)i, 0,
                     ignored, 16u);
    }
}

static void test_defaults_and_direct(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;

    pogo_scroll_config_defaults(&cfg);
    CHECK(fabs(cfg.base_gain - (3.13 / 9.0)) < 1e-12);
    CHECK(fabs(cfg.accel_gain) < 1e-12);
    CHECK(fabs(cfg.deadzone_raw - 6.0) < 1e-12);
    CHECK(fabs(cfg.reanchor_raw - 450.0) < 1e-12);
    CHECK(fabs(cfg.momentum_start - 113.0) < 1e-12);
    CHECK(fabs(cfg.momentum_stop - 50.0) < 1e-12);
    CHECK(fabs(cfg.momentum_decay - 0.4995) < 1e-12);
    CHECK(fabs(cfg.lift_grace - 0.15) < 1e-12);
    CHECK(fabs(cfg.max_step - 0.05) < 1e-12);

    (void)test_cfg(&cfg);
    cfg.momentum_start = 1000000000.0; /* direct-only test */
    h_init(&h, &cfg);

    n = h_feed(&h, 0u, 2u, SF_SCROLL, 100, 200, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 104, 200, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 108, 200, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 8);
    CHECK_EQ(ev[0].dy, 0);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 118, 200, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_CHANGE);
    CHECK_EQ(ev[0].dx, 10);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 118, 200, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(ev[0].dx, 0);
    CHECK_EQ(ev[0].dy, 0);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(h.engine.momentum_active, 0);
    n = h_tick(&h, 8000000u, ev, 16u);
    CHECK_EQ(n, 0u);

    /* Initialisation is immediate and reset forgets everything but config. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 3);
    CHECK_EQ(h.engine.direct_open, 1);
    pogo_scroll_engine_reset(&h.engine);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(h.engine.tracking, 0);
    CHECK(fabs(h.engine.cfg.base_gain - 1.0) < 1e-12);
}

static void test_deadzone_and_reanchor(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;

    (void)test_cfg(&cfg);
    cfg.momentum_start = 1000000000.0;
    h_init(&h, &cfg);

    n = h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 4, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    /* A single huge centroid jump is a contact reorder, not a scroll. */
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 500, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 508, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 8);
    CHECK_EQ(h.engine.direct_open, 1);

    /* A reorder in the middle of an open gesture re-anchors without ending
     * the gesture.  The next real motion is a CHANGE, not a second BEGIN. */
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 1000, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 1004, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 1012, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_CHANGE);
    CHECK_EQ(ev[0].dx, 12); /* the 4 units before the deadzone are included */

    n = h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
}

static void test_axes_and_inversion(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;

    (void)test_cfg(&cfg);
    cfg.base_gain = 0.5;
    cfg.momentum_start = 1000000000.0;
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 8, 8, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 4);
    CHECK_EQ(ev[0].dy, 4);

    h_init(&h, &cfg);
    cfg.invert_direction = 1;
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 8, 8, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].dx, -4);
    CHECK_EQ(ev[0].dy, -4);

    h_init(&h, &cfg);
    cfg.invert_direction = 0;
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 8, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].dx, 4);
    CHECK_EQ(ev[0].dy, 0);

    /* The acceleration term must only change sensitivity, never the phase. */
    (void)test_cfg(&cfg);
    cfg.base_gain = 1.0;
    cfg.accel_gain = 1.0;
    cfg.accel_reference = 1000.0;
    cfg.momentum_start = 1000000000.0;
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 8, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 16); /* speed 1000 raw/s -> gain 2.0 */
}

static void test_two_finger_tap(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;
    int i;

    (void)test_cfg(&cfg);
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 2, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 4, 0, ev, 16u), 0u);
    n = h_feed(&h, 50000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    for (i = 0; i < 100 && h.engine.momentum_active; ++i) {
        CHECK_EQ(h_tick(&h, 4000000u, ev, 16u), 0u);
    }
    CHECK_EQ(h.engine.momentum_active, 0);
    CHECK_EQ(h.engine.direct_open, 0);

    /* The same pad movement followed by a real lift must not coast either. */
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 4, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 4, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    CHECK_EQ(h.engine.momentum_active, 0);
}

static void test_flick_momentum(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;
    uint64_t lift_ns;
    long long total_dx = 0;
    int first_kind = 0;
    int last_kind = 0;
    int ended = 0;
    int ticks = 0;
    int zero_frame_checked = 0;
    size_t i;

    (void)test_cfg(&cfg);
    h_init(&h, &cfg);
    h_make_right_drag(&h, 100, 10);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.momentum_active, 1);
    lift_ns = h.now_ns;

    while (h.engine.momentum_active && ticks < 1000) {
        if (ticks == 5) {
            /* A zero-finger frame is just another release frame, not a new
             * touch, and must not stop an already running coast. */
            CHECK_EQ(h_feed(&h, 0u, 0u, 0u, 0, 0, ev, 16u), 0u);
            CHECK_EQ(h.engine.momentum_active, 1);
            zero_frame_checked = 1;
        }
        n = h_tick(&h, 4000000u, ev, 16u);
        for (i = 0u; i < n; ++i) {
            CHECK(ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_BEGIN ||
                  ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_CONTINUE ||
                  ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_END);
            if (ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_BEGIN) {
                CHECK_EQ(first_kind, 0);
                first_kind = ev[i].kind;
            }
            if (ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_CONTINUE) {
                CHECK(first_kind == POGO_SCROLL_EVENT_MOMENTUM_BEGIN);
            }
            if (ev[i].kind == POGO_SCROLL_EVENT_MOMENTUM_END) {
                CHECK_EQ(ev[i].dx, 0);
                CHECK_EQ(ev[i].dy, 0);
                ended = 1;
                last_kind = ev[i].kind;
            } else {
                total_dx += ev[i].dx;
                CHECK(ev[i].dx > 0);
                CHECK(ev[i].dy == 0);
                last_kind = ev[i].kind;
            }
        }
        ++ticks;
    }

    CHECK_EQ(zero_frame_checked, 1);
    CHECK_EQ(ended, 1);
    CHECK_EQ(first_kind, POGO_SCROLL_EVENT_MOMENTUM_BEGIN);
    CHECK_EQ(last_kind, POGO_SCROLL_EVENT_MOMENTUM_END);
    CHECK_EQ(h.engine.momentum_active, 0);
    CHECK_EQ(h.engine.momentum_open, 0);
    /* With the 0.998/ms decay (tau=0.4995 s) this flick coast travels ~1200
     * points and, being fast, runs into the momentum_max=1.8 s cap (~1804 ms).
     * Bounds track that; raise momentum_max if the feel needs a longer coast. */
    CHECK(total_dx > 1100);
    CHECK(total_dx < 1300);
    CHECK(h.now_ns - lift_ns > 1200000000ull);
    CHECK(h.now_ns - lift_ns < 1900000000ull);
    CHECK_EQ(h_tick(&h, 4000000u, ev, 16u), 0u);
}

static void test_staggered_lift(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;

    (void)test_cfg(&cfg);

    /* Two fingers rarely leave in one frame.  A 58 ms one-finger gap still
     * coasts, keeping the same gesture open until the final lift. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 3);
    n = h_feed(&h, 8000000u, 1u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    CHECK_EQ(h.engine.lift_pending, 1);
    CHECK_EQ(h.engine.direct_open, 1);
    CHECK_EQ(h_tick(&h, 4000000u, ev, 16u), 0u);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 50000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.momentum_active, 1);
    CHECK_EQ(h.engine.direct_open, 0);
    n = h_tick(&h, 4000000u, ev, 16u);
    CHECK(n >= 1u);
    CHECK(ev[0].kind == POGO_SCROLL_EVENT_MOMENTUM_BEGIN ||
          ev[0].kind == POGO_SCROLL_EVENT_MOMENTUM_CONTINUE);

    /* Holding the remaining finger longer than the grace window means the
     * user deliberately stopped.  The tick closes the gesture and no coast
     * can start when that finger finally lifts. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 3);
    CHECK_EQ(h_feed(&h, 8000000u, 1u, 0u, 0, 0, ev, 16u), 0u);
    n = h_tick(&h, 160000000u, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(h.engine.momentum_active, 0);
    n = h_feed(&h, 4000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    CHECK_EQ(h.engine.momentum_active, 0);

    /* A second finger returning inside the grace window resumes the same
     * direct gesture after re-anchoring; it must not send a new BEGIN. */
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 20, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(h_feed(&h, 8000000u, 1u, 0u, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_tick(&h, 4000000u, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 30, 0, ev, 16u), 0u);
    CHECK_EQ(h.engine.lift_pending, 0);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 38, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_CHANGE);
    CHECK_EQ(ev[0].dx, 8);
}

static void test_interruptions(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    size_t n;
    int i;

    (void)test_cfg(&cfg);

    /* New touch: cancel the coast on any contact. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 8);
    CHECK_EQ(h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u), 1u);
    CHECK_EQ(h.engine.momentum_active, 1);
    for (i = 0; i < 6; ++i) (void)h_tick(&h, 4000000u, ev, 16u);
    CHECK_EQ(h.engine.momentum_open, 1);
    n = h_feed(&h, 4000000u, 1u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_MOMENTUM_END);
    CHECK_EQ(h.engine.momentum_active, 0);
    CHECK_EQ(h_tick(&h, 4000000u, ev, 16u), 0u);

    /* A button press also catches the coast. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 8);
    CHECK_EQ(h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u), 1u);
    for (i = 0; i < 6; ++i) (void)h_tick(&h, 4000000u, ev, 16u);
    CHECK_EQ(h.engine.momentum_open, 1);
    n = h_feed(&h, 4000000u, 0u, SF_BUTTON, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_MOMENTUM_END);
    CHECK_EQ(h.engine.momentum_active, 0);

    /* Three-finger recognition immediately ends the direct gesture and
     * keeps everything quiet until a clean two-finger gesture begins. */
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 20, 0, ev, 16u), 1u);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 8000000u, 3u, SF_SUPPRESSED, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(h.engine.tracking, 0);
    CHECK_EQ(h_feed(&h, 8000000u, 3u, SF_SUPPRESSED, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 100, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 108, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 8);

    /* A new kernel generation cancels the old phases and the first sample of
     * the new generation is only a baseline. */
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 20, 0, ev, 16u), 1u);
    h.generation = 2u;
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 30, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.generation, 2u);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(h.engine.tracking, 1);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 38, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    CHECK_EQ(ev[0].dx, 8);

    /* A missing sample (ring overrun) is a discontinuity: close the coast
     * before trusting the new sample as a baseline. */
    h_init(&h, &cfg);
    h_make_right_drag(&h, 0, 8);
    CHECK_EQ(h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u), 1u);
    for (i = 0; i < 6; ++i) (void)h_tick(&h, 4000000u, ev, 16u);
    CHECK_EQ(h.engine.momentum_open, 1);
    h.seq += 5u;
    n = h_feed(&h, 4000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_MOMENTUM_END);
    CHECK_EQ(h.engine.momentum_active, 0);

    /* Cancel API: end open direct state once, then it is a no-op. */
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    CHECK_EQ(h_feed(&h, 8000000u, 2u, SF_SCROLL, 20, 0, ev, 16u), 1u);
    n = pogo_scroll_engine_cancel(&h.engine, h.now_ns, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_END);
    CHECK_EQ(h.engine.direct_open, 0);
    CHECK_EQ(pogo_scroll_engine_cancel(&h.engine, h.now_ns, ev, 16u), 0u);

    /* A 200 ms stream gap is a new anchor, not a giant direct jump.  An open
     * gesture stays open; the next real motion is a CHANGE. */
    h_init(&h, &cfg);
    cfg.momentum_start = 1000000000.0;
    h_init(&h, &cfg);
    CHECK_EQ(h_feed(&h, 0u, 2u, SF_SCROLL, 0, 0, ev, 16u), 0u);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 8, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_BEGIN);
    n = h_feed(&h, 200000000u, 2u, SF_SCROLL, 20, 0, ev, 16u);
    CHECK_EQ(n, 0u);
    CHECK_EQ(h.engine.direct_open, 1);
    n = h_feed(&h, 8000000u, 2u, SF_SCROLL, 28, 0, ev, 16u);
    CHECK_EQ(n, 1u);
    CHECK_EQ(ev[0].kind, POGO_SCROLL_EVENT_DIRECT_CHANGE);
    CHECK_EQ(ev[0].dx, 8);
}

/* The whole point of this branch: the Pogo coast must retain 0.998 of its
 * speed per millisecond (tau = 0.4995 s), matching the measured touchscreen
 * swipe inertia (k = 0.998/ms).  Verify the engine's per-tick decay against
 * that prediction so a future config change cannot silently drift away from
 * the touch baseline. */
static void test_decay_rate_matches_touch(void)
{
    struct pogo_scroll_config cfg;
    struct harness h;
    struct pogo_scroll_event ev[16];
    double v0;
    double v1;
    double ratio;
    double predicted;
    int i;

    (void)test_cfg(&cfg);
    h_init(&h, &cfg);
    h_make_right_drag(&h, 100, 10);
    /* Lift: the flick starts a coast at the smoothed drag velocity. */
    (void)h_feed(&h, 8000000u, 0u, 0u, 0, 0, ev, 16u);
    CHECK_EQ(h.engine.momentum_active, 1);

    /* One 1 ms tick establishes the coast velocity; sample it. */
    (void)h_tick(&h, 1000000ull, ev, 16u);
    v0 = fabs(h.engine.mom_vx);
    CHECK(v0 > 0.0);

    /* Ten more 1 ms ticks = 10 ms of coast.  The speed must fall by
     * exp(-0.010 / 0.4995) = 0.9800, i.e. 0.998 retained per millisecond. */
    for (i = 0; i < 10; ++i) {
        (void)h_tick(&h, 1000000ull, ev, 16u);
    }
    v1 = fabs(h.engine.mom_vx);
    ratio = v1 / v0;
    predicted = exp(-0.010 / cfg.momentum_decay);
    CHECK(fabs(ratio - predicted) < 1e-6);
    /* The per-millisecond retention is 0.998 -- the measured touch baseline. */
    CHECK(fabs(exp(-0.001 / cfg.momentum_decay) - 0.998) < 1e-3);
}

int main(void)
{
    test_defaults_and_direct();
    test_deadzone_and_reanchor();
    test_axes_and_inversion();
    test_two_finger_tap();
    test_flick_momentum();
    test_decay_rate_matches_touch();
    test_staggered_lift();
    test_interruptions();

    if (g_failures) {
        printf("FAILED %d of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("PASS %d checks\n", g_checks);
    return 0;
}
