/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Three-or-more-finger gesture recognizer for the original TB710FU Pogo
 * touchpad (evt 0x13 relative mouse reports).
 *
 * The Pogo touchpad is exposed to macOS as a generic relative HID mouse, so
 * WindowServer never sees it as a multitouch trackpad and its native
 * three-finger gestures cannot engage.  This state machine recognizes the
 * gestures in the kernel and the probe maps them onto the same keyboard
 * shortcuts the OPD2515 touchpad path already emits:
 *
 *   swipe up     -> Mission Control (Ctrl+Up)
 *   swipe down   -> App Expose      (Ctrl+Down)
 *   swipe left   -> Space Right     (Ctrl+Right)
 *   swipe right  -> Space Left      (Ctrl+Left)
 *   3-finger tap -> Look Up         (Ctrl+Cmd+D)
 *
 * Once at least three contacts are seen, the whole touch session is claimed:
 * pointer motion, scroll and tap/right-click pulses are suppressed until every
 * finger lifts.  That keeps a three-finger swipe from moving the cursor or
 * scrolling, and a three-finger tap from producing a one-finger click.
 *
 * Coordinates are raw Pogo touchpad units; thresholds are tunable here and are
 * deliberately in the same units as the probe's existing tap/scroll handling.
 * Pure C11, no kernel or libc dependencies, shared with the host tests.
 */
#ifndef TB710FU_POGO_GESTURE_H
#define TB710FU_POGO_GESTURE_H

#include <stdint.h>
#include <string.h>

#define TB710FU_POGO_GESTURE_MAX_FINGERS  4u
#define TB710FU_POGO_GESTURE_MIN_FINGERS  3u
#define TB710FU_POGO_GESTURE_SWIPE_PX     300
#define TB710FU_POGO_GESTURE_TAP_MOVE_PX  85
#define TB710FU_POGO_GESTURE_TAP_MIN_MS   12u
#define TB710FU_POGO_GESTURE_TAP_MAX_MS   320u

enum tb710fu_pogo_gesture_action {
    TB710FU_POGO_GESTURE_NONE = 0,
    TB710FU_POGO_GESTURE_MISSION_CONTROL,
    TB710FU_POGO_GESTURE_APP_EXPOSE,
    TB710FU_POGO_GESTURE_SPACE_LEFT,
    TB710FU_POGO_GESTURE_SPACE_RIGHT,
    TB710FU_POGO_GESTURE_LOOKUP
};

struct tb710fu_pogo_gesture_result {
    uint8_t suppress;
    uint8_t action;
};

struct tb710fu_pogo_gesture {
    uint8_t active;
    uint8_t fired;
    uint8_t buttonSeen;
    uint8_t peakFingers;
    uint32_t usedMask;
    int8_t ids[TB710FU_POGO_GESTURE_MAX_FINGERS];
    int32_t startX[TB710FU_POGO_GESTURE_MAX_FINGERS];
    int32_t startY[TB710FU_POGO_GESTURE_MAX_FINGERS];
    int32_t lastX[TB710FU_POGO_GESTURE_MAX_FINGERS];
    int32_t lastY[TB710FU_POGO_GESTURE_MAX_FINGERS];
    int32_t maxTravel;
    uint64_t startNs;
};

static inline int32_t tb710fu_pogo_gesture_abs(int32_t v)
{
    return v < 0 ? -v : v;
}

static inline void tb710fu_pogo_gesture_reset(struct tb710fu_pogo_gesture *g)
{
    if (g) memset(g, 0, sizeof(*g));
}

static inline void tb710fu_pogo_gesture_clear_tracking(struct tb710fu_pogo_gesture *g)
{
    g->usedMask = 0u;
    g->maxTravel = 0;
}

static inline struct tb710fu_pogo_gesture_result tb710fu_pogo_gesture_feed(
    struct tb710fu_pogo_gesture *g,
    uint64_t nowNs,
    unsigned activeCount,
    const int8_t *ids,
    const int32_t *xs,
    const int32_t *ys,
    unsigned buttons)
{
    struct tb710fu_pogo_gesture_result out;
    unsigned present[TB710FU_POGO_GESTURE_MAX_FINGERS];
    unsigned presentCount = 0u;
    uint8_t presentMask = 0u;
    unsigned f;

    out.suppress = 0u;
    out.action = (uint8_t)TB710FU_POGO_GESTURE_NONE;
    if (!g) return out;
    if (!ids || !xs || !ys) activeCount = 0u;
    if (activeCount > TB710FU_POGO_GESTURE_MAX_FINGERS) activeCount = TB710FU_POGO_GESTURE_MAX_FINGERS;

    /* Physical button activity invalidates any tap/swipe in progress. */
    if (g->active && buttons != 0u) g->buttonSeen = 1u;

    if (!g->active) {
        if (activeCount < TB710FU_POGO_GESTURE_MIN_FINGERS) return out;
        g->active = 1u;
        g->fired = 0u;
        g->buttonSeen = buttons != 0u ? 1u : 0u;
        g->peakFingers = (uint8_t)activeCount;
        g->startNs = nowNs;
        tb710fu_pogo_gesture_clear_tracking(g);
    }

    out.suppress = 1u;

    if (activeCount == 0u) {
        /* Every finger has lifted: end the claimed session. */
        uint64_t elapsed = nowNs >= g->startNs ? nowNs - g->startNs : 0u;
        uint64_t ms = elapsed / 1000000ull;
        if (!g->fired && !g->buttonSeen &&
            g->peakFingers == TB710FU_POGO_GESTURE_MIN_FINGERS &&
            ms >= (uint64_t)TB710FU_POGO_GESTURE_TAP_MIN_MS &&
            ms <= (uint64_t)TB710FU_POGO_GESTURE_TAP_MAX_MS &&
            g->maxTravel <= TB710FU_POGO_GESTURE_TAP_MOVE_PX) {
            out.action = (uint8_t)TB710FU_POGO_GESTURE_LOOKUP;
        }
        g->active = 0u;
        g->fired = 0u;
        g->buttonSeen = 0u;
        g->peakFingers = 0u;
        tb710fu_pogo_gesture_clear_tracking(g);
        return out;
    }

    if ((uint8_t)activeCount > g->peakFingers) g->peakFingers = (uint8_t)activeCount;

    /* Bind active contacts to tracked slots by contact ID.  A finger that
     * joins after the session began gets its baseline at its landing point. */
    {
        uint32_t keepMask = 0u;
        unsigned i;
        for (i = 0u; i < TB710FU_POGO_GESTURE_MAX_FINGERS; ++i) {
            if ((g->usedMask & (1u << i)) == 0u) continue;
            for (f = 0u; f < activeCount; ++f) {
                if (g->ids[i] == ids[f]) {
                    keepMask |= 1u << i;
                    break;
                }
            }
        }
        g->usedMask = keepMask;
    }
    for (f = 0u; f < activeCount; ++f) {
        unsigned slot = TB710FU_POGO_GESTURE_MAX_FINGERS;
        unsigned i;
        for (i = 0u; i < TB710FU_POGO_GESTURE_MAX_FINGERS; ++i) {
            if ((g->usedMask & (1u << i)) != 0u && g->ids[i] == ids[f]) {
                slot = i;
                break;
            }
        }
        if (slot == TB710FU_POGO_GESTURE_MAX_FINGERS) {
            for (i = 0u; i < TB710FU_POGO_GESTURE_MAX_FINGERS; ++i) {
                if ((g->usedMask & (1u << i)) == 0u) {
                    slot = i;
                    break;
                }
            }
            if (slot == TB710FU_POGO_GESTURE_MAX_FINGERS) continue;
            g->usedMask |= 1u << slot;
            g->ids[slot] = ids[f];
            g->startX[slot] = xs[f];
            g->startY[slot] = ys[f];
        }
        g->lastX[slot] = xs[f];
        g->lastY[slot] = ys[f];
        presentMask |= (uint8_t)(1u << slot);
        present[presentCount++] = slot;
    }

    /* Fingers missing from this frame are dropped so a lifted finger never
     * keeps stale displacement in the centroid. */
    g->usedMask &= presentMask;

    if (presentCount > 0u) {
        int64_t sumDx = 0;
        int64_t sumDy = 0;
        int32_t maxTravel = g->maxTravel;
        unsigned p;
        for (p = 0u; p < presentCount; ++p) {
            const unsigned slot = present[p];
            const int32_t dx = g->lastX[slot] - g->startX[slot];
            const int32_t dy = g->lastY[slot] - g->startY[slot];
            const int32_t adx = tb710fu_pogo_gesture_abs(dx);
            const int32_t ady = tb710fu_pogo_gesture_abs(dy);
            const int32_t tr = adx > ady ? adx : ady;
            if (tr > maxTravel) maxTravel = tr;
            sumDx += dx;
            sumDy += dy;
        }
        g->maxTravel = maxTravel;

        if (!g->fired && !g->buttonSeen && presentCount >= TB710FU_POGO_GESTURE_MIN_FINGERS) {
            const int32_t cdx = (int32_t)(sumDx / (int64_t)presentCount);
            const int32_t cdy = (int32_t)(sumDy / (int64_t)presentCount);
            const int32_t adx = tb710fu_pogo_gesture_abs(cdx);
            const int32_t ady = tb710fu_pogo_gesture_abs(cdy);
            if (adx >= TB710FU_POGO_GESTURE_SWIPE_PX || ady >= TB710FU_POGO_GESTURE_SWIPE_PX) {
                if (adx >= ady) {
                    g->fired = 1u;
                    out.action = (uint8_t)(cdx < 0 ? TB710FU_POGO_GESTURE_SPACE_RIGHT
                                                   : TB710FU_POGO_GESTURE_SPACE_LEFT);
                } else {
                    g->fired = 1u;
                    out.action = (uint8_t)(cdy < 0 ? TB710FU_POGO_GESTURE_MISSION_CONTROL
                                                   : TB710FU_POGO_GESTURE_APP_EXPOSE);
                }
            }
        }
    }

    return out;
}

#endif /* TB710FU_POGO_GESTURE_H */
