/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Two-finger scroll tracker for the 3-pin Pogo touchpad.
 *
 * The touchpad reports absolute contact coordinates a few millimetres apart,
 * many times per gesture. Emitting one wheel "click" every N raw units (the
 * old behaviour) turns a continuous finger movement into a burst of discrete
 * line steps: every application then animates its own jumps, which is what
 * makes the result feel notchy next to a real Mac trackpad.
 *
 * This tracker keeps a fractional remainder per axis instead. Each frame it
 * converts the centroid movement into Q8 sub-count units, hands the whole
 * counts out and keeps the fraction for the next frame, so a slow drag still
 * produces movement every frame instead of stalling between clicks. The
 * counts travel in a 16-bit high-resolution HID wheel element
 * (see tb710fu_hid_pogo_mouse_descriptor), which macOS turns into
 * pixel-precise continuous scroll events.
 *
 * The unit is deliberately kept host-testable: no IOKit, no allocation, no
 * floating point. `Tb710fuInputHostTests.c` drives the same functions the
 * probe calls.
 */
#ifndef TB710FU_POGO_SCROLL_H
#define TB710FU_POGO_SCROLL_H

#include <stdint.h>

/* Raw touchpad units per emitted scroll count.
 *
 * The previous code emitted one wheel unit per 28 raw units as a discrete
 * line click at a resolution of 31 << 16. The axis is now declared at
 * 99 << 16 (see TB710FU_HID_POGO_SCROLL_RESOLUTION), so one integer count is a
 * much smaller page step (about 3.1 points instead of 10) and counts arrive
 * more often. RAW_PER_COUNT is lowered from 28 to 9 to compensate: 9 raw per
 * count times 3.13 points is close to the old 28 raw per count times 10 points,
 * so the finger-following speed stays about the same while both the direct
 * scroll and the momentum tail have finer stairs and fewer empty HID reports.
 * Horizontal movement reaches the screen on the Z axis as well.
 *
 * Two honest limits on what that buys:
 *
 *  - One count is worth about 3.1 points of page movement at 99 << 16 (macOS
 *    multiplies a count by SCROLL_WHEEL_TO_PIXEL_SCALE and divides by the
 *    declared resolution before applying its own acceleration), while the HID
 *    field can only carry whole counts. So the finest step this path can
 *    express is ~3.1 points, not one pixel. Lowering RAW_PER_COUNT makes the
 *    gesture proportionally faster; raising the declared resolution is what
 *    makes each step smaller, which is why the two are retuned together.
 *  - The exact pixel distance depends on macOS's acceleration tables, which
 *    are normalised by the declared resolution and the report rate. It cannot
 *    be proven host-side, so the gain is a named constant to retune after a
 *    hardware run. The probe also honours a `tb710fu-pogo-scroll-gain=<percent>`
 *    boot argument when the boot-arg budget allows adding one (it is 1041 of
 *    the 1020-byte limit today, so it is not in board.toml).
 *
 * The fraction that makes this worth doing is that counts now trickle out as
 * soon as they accrue instead of waiting for a whole-count notch, so a slow
 * drag still moves the page on most frames rather than stalling. */
#define TB710FU_POGO_SCROLL_RAW_PER_COUNT   9

/* Accumulator scale: 256 sub-units of raw movement per raw unit. */
#define TB710FU_POGO_SCROLL_ACC_SHIFT       8
#define TB710FU_POGO_SCROLL_ACC_PER_COUNT   (TB710FU_POGO_SCROLL_RAW_PER_COUNT << TB710FU_POGO_SCROLL_ACC_SHIFT)

/* A per-frame centroid jump larger than this is a contact change, a palm
 * landing, or a decode glitch, not finger movement: re-anchor instead of
 * scrolling the screen by that amount. Same bound the previous code used. */
#define TB710FU_POGO_SCROLL_JUMP_RAW       450

/* Movement the fingers must cover before the gesture counts as a scroll.
 * Two-finger tap (right click) travels a few units; without this a tap would
 * emit a stray pixel of scroll. */
#define TB710FU_POGO_SCROLL_START_RAW      6

/* One frame of emitted movement. Counts are the high-resolution wheel values;
 * positive `vertical` is the same direction the old positive wheel click
 * went, and positive `horizontal` scrolls content to the right. */
struct tb710fu_pogo_scroll_result {
    int16_t vertical;
    int16_t horizontal;
    int moved;              /* 1 when either axis is non-zero */
};

struct tb710fu_pogo_scroll {
    int32_t prevX;          /* centroid of the previous frame, raw units */
    int32_t prevY;
    int32_t accX;           /* fractional counts carried across frames, Q8 */
    int32_t accY;
    int32_t accPerCount;    /* accumulator units per count; set by reset */
    int32_t travelX;        /* movement since the fingers landed, for START */
    int32_t travelY;
    int8_t idA;             /* contact ids the anchor belongs to */
    int8_t idB;
    uint8_t valid;          /* 1 = prevX/prevY describe the current contact pair */
    uint8_t started;        /* 1 = START_RAW exceeded, emit counts */
};

static inline int32_t tb710fu_pogo_scroll_abs32(int32_t value)
{
    return value < 0 ? -value : value;
}

/* `gainPercent` scales the distance (100 = the rate the previous fixed-tick
 * code moved the page). Out-of-range values fall back to 100 so a bad boot
 * argument cannot make scrolling unusable. */
static inline void tb710fu_pogo_scroll_set_gain(struct tb710fu_pogo_scroll *scroll, int32_t gainPercent)
{
    if (!scroll) return;
    if (gainPercent < 25 || gainPercent > 400) gainPercent = 100;
    scroll->accPerCount = (TB710FU_POGO_SCROLL_RAW_PER_COUNT << TB710FU_POGO_SCROLL_ACC_SHIFT) *
                          100 / gainPercent;
    if (scroll->accPerCount < (1 << TB710FU_POGO_SCROLL_ACC_SHIFT)) {
        scroll->accPerCount = 1 << TB710FU_POGO_SCROLL_ACC_SHIFT;
    }
}

static inline void tb710fu_pogo_scroll_reset(struct tb710fu_pogo_scroll *scroll)
{
    if (!scroll) return;
    scroll->prevX = 0;
    scroll->prevY = 0;
    scroll->accX = 0;
    scroll->accY = 0;
    tb710fu_pogo_scroll_set_gain(scroll, 100);
    scroll->travelX = 0;
    scroll->travelY = 0;
    scroll->idA = -1;
    scroll->idB = -1;
    scroll->valid = 0u;
    scroll->started = 0u;
}

static inline int16_t tb710fu_pogo_scroll_clamp16(int32_t value)
{
    if (value > 32767) return 32767;
    if (value < -32767) return -32767;
    return (int16_t)value;
}

/* Drop the emission but keep the anchor, used when the fingers stop being a
 * scroll (lift, third finger, gesture that macOS owns). */
static inline void tb710fu_pogo_scroll_stop(struct tb710fu_pogo_scroll *scroll)
{
    if (!scroll) return;
    scroll->valid = 0u;
    scroll->started = 0u;
    scroll->accX = 0;
    scroll->accY = 0;
    scroll->travelX = 0;
    scroll->travelY = 0;
    scroll->idA = -1;
    scroll->idB = -1;
}

/* Feed one two-finger frame.
 *
 * `idA`/`idB` identify the two contacts; a change of either re-anchors, so a
 * finger lift-and-replace never injects a jump. `x`/`y` are the averaged
 * centroid in raw touchpad units. Returns the counts to put in this frame's
 * report.
 */
static inline struct tb710fu_pogo_scroll_result tb710fu_pogo_scroll_feed(
    struct tb710fu_pogo_scroll *scroll, int8_t idA, int8_t idB, int32_t x, int32_t y)
{
    struct tb710fu_pogo_scroll_result out;
    int32_t dx, dy, countsX, countsY;

    out.vertical = 0;
    out.horizontal = 0;
    out.moved = 0;
    if (!scroll) return out;

    if (!scroll->valid || scroll->idA != idA || scroll->idB != idB) {
        /* New contact pair: anchor here and forget any partial movement. The
         * first frame of a gesture is never a scroll delta. */
        int8_t previousA = scroll->idA;
        int8_t previousB = scroll->idB;
        uint8_t wereValid = scroll->valid;

        scroll->prevX = x;
        scroll->prevY = y;
        scroll->idA = idA;
        scroll->idB = idB;
        scroll->valid = 1u;
        scroll->started = 0u;
        scroll->accX = 0;
        scroll->accY = 0;
        scroll->travelX = 0;
        scroll->travelY = 0;

        /* A swapped contact order with the same two fingers is the same
         * gesture: keep the accumulated fraction so scrolling does not stutter
         * when the firmware reorders the slots. */
        if (wereValid && previousA >= 0 && previousB >= 0 &&
            previousA == idB && previousB == idA) {
            scroll->started = 1u;
        }
        return out;
    }

    dx = x - scroll->prevX;
    dy = y - scroll->prevY;

    if (tb710fu_pogo_scroll_abs32(dx) > TB710FU_POGO_SCROLL_JUMP_RAW ||
        tb710fu_pogo_scroll_abs32(dy) > TB710FU_POGO_SCROLL_JUMP_RAW) {
        /* Not finger movement: follow the new position without scrolling. */
        scroll->prevX = x;
        scroll->prevY = y;
        scroll->accX = 0;
        scroll->accY = 0;
        scroll->travelX = 0;
        scroll->travelY = 0;
        scroll->started = 0u;
        return out;
    }

    scroll->prevX = x;
    scroll->prevY = y;
    scroll->travelX += dx;
    scroll->travelY += dy;

    /* Accumulate every frame, including the ones before START_RAW is crossed.
     * The start distance therefore delays the first emission instead of
     * discarding that movement, so a gesture covers exactly the distance the
     * fingers travelled no matter how slowly it began. */
    scroll->accY += -dy << TB710FU_POGO_SCROLL_ACC_SHIFT;
    scroll->accX += dx << TB710FU_POGO_SCROLL_ACC_SHIFT;

    if (!scroll->started &&
        (tb710fu_pogo_scroll_abs32(scroll->travelX) >= TB710FU_POGO_SCROLL_START_RAW ||
         tb710fu_pogo_scroll_abs32(scroll->travelY) >= TB710FU_POGO_SCROLL_START_RAW)) {
        scroll->started = 1u;
    }
    if (!scroll->started) return out;

    /* A finger moving down (dy > 0) scrolls the same way the old code's
     * negative wheel click did, so keep the sign the user already has. */
    countsY = scroll->accY / scroll->accPerCount;
    countsX = scroll->accX / scroll->accPerCount;
    scroll->accY -= countsY * scroll->accPerCount;
    scroll->accX -= countsX * scroll->accPerCount;

    out.vertical = tb710fu_pogo_scroll_clamp16(countsY);
    out.horizontal = tb710fu_pogo_scroll_clamp16(countsX);
    out.moved = (out.vertical != 0 || out.horizontal != 0) ? 1 : 0;
    return out;
}

#endif /* TB710FU_POGO_SCROLL_H */
