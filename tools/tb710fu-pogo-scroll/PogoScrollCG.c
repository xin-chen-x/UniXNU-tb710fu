/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "PogoScrollCG.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>

static void pogo_cg_post_raw(struct pogo_scroll_cg *cg, int64_t scroll_phase,
                             int64_t momentum_phase, int32_t dx, int32_t dy)
{
    CGEventRef event;
    int32_t sign_x = (dx > 0) - (dx < 0);
    int32_t sign_y = (dy > 0) - (dy < 0);

    event = CGEventCreateScrollWheelEvent2((CGEventSourceRef)cg->source,
                                           kCGScrollEventUnitPixel, 2u, 0, 0, 0);
    if (!event) return;
    CGEventSetFlags(event, 0);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventIsContinuous, 1);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventScrollPhase, scroll_phase);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventMomentumPhase, momentum_phase);

    /* Line delta is legacy; writing it recomputes the point/fixed fields, so
     * it goes first.  The pixel fields are what modern AppKit and Chromium
     * consume.  FixedPtDelta=delta/10 is the same fallback Mos writes. */
    CGEventSetIntegerValueField(event, kCGScrollWheelEventDeltaAxis1, sign_y);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventDeltaAxis2, sign_x);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventPointDeltaAxis1, dy);
    CGEventSetIntegerValueField(event, kCGScrollWheelEventPointDeltaAxis2, dx);
    CGEventSetDoubleValueField(event, kCGScrollWheelEventFixedPtDeltaAxis1,
                              (double)dy / 10.0);
    CGEventSetDoubleValueField(event, kCGScrollWheelEventFixedPtDeltaAxis2,
                              (double)dx / 10.0);
    CGEventPost(kCGSessionEventTap, event);
    CFRelease(event);
}

int pogo_scroll_cg_open(struct pogo_scroll_cg *cg)
{
    CGEventSourceRef source;
    if (!cg) return -1;
    cg->source = NULL;
    source = CGEventSourceCreate(kCGEventSourceStatePrivate);
    if (!source) return -1;
    cg->source = (void *)source;
    return 0;
}

void pogo_scroll_cg_close(struct pogo_scroll_cg *cg)
{
    if (!cg || !cg->source) return;
    CFRelease((CFTypeRef)cg->source);
    cg->source = NULL;
}

void pogo_scroll_cg_post(struct pogo_scroll_cg *cg,
                         const struct pogo_scroll_event *event)
{
    if (!cg || !cg->source || !event) return;
    switch (event->kind) {
    case POGO_SCROLL_EVENT_DIRECT_BEGIN:
        pogo_cg_post_raw(cg, 1, 0, event->dx, event->dy);
        break;
    case POGO_SCROLL_EVENT_DIRECT_CHANGE:
        pogo_cg_post_raw(cg, 2, 0, event->dx, event->dy);
        break;
    case POGO_SCROLL_EVENT_DIRECT_END:
        pogo_cg_post_raw(cg, 4, 0, 0, 0);
        break;
    case POGO_SCROLL_EVENT_MOMENTUM_BEGIN:
        pogo_cg_post_raw(cg, 0, 1, event->dx, event->dy);
        break;
    case POGO_SCROLL_EVENT_MOMENTUM_CONTINUE:
        pogo_cg_post_raw(cg, 0, 2, event->dx, event->dy);
        break;
    case POGO_SCROLL_EVENT_MOMENTUM_END:
        pogo_cg_post_raw(cg, 0, 3, 0, 0);
        break;
    default:
        break;
    }
}

int pogo_scroll_cg_natural_scrolling(void)
{
    static const CFStringRef keys[] = {
        CFSTR("com.apple.swipescrolldirection"),
        CFSTR("com.apple.trackpad.scrolling"),
    };
    size_t i;
    /* Pull an updated global domain from cfprefsd; the daemon is not an
     * NSApplication and does not spin a run loop to receive preference
     * notifications. */
    (void)CFPreferencesSynchronize(kCFPreferencesAnyApplication,
                                   kCFPreferencesCurrentUser,
                                   kCFPreferencesAnyHost);
    (void)CFPreferencesSynchronize(CFSTR("NSGlobalDomain"),
                                   kCFPreferencesCurrentUser,
                                   kCFPreferencesAnyHost);
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        CFPropertyListRef value = CFPreferencesCopyValue(
            keys[i], kCFPreferencesAnyApplication,
            kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
        int result = -1;
        if (!value) continue;
        if (CFGetTypeID(value) == CFBooleanGetTypeID()) {
            result = CFBooleanGetValue((CFBooleanRef)value) ? 1 : 0;
        } else if (CFGetTypeID(value) == CFNumberGetTypeID()) {
            int number = 0;
            if (CFNumberGetValue((CFNumberRef)value, kCFNumberIntType, &number)) {
                result = number ? 1 : 0;
            }
        }
        CFRelease(value);
        if (result >= 0) return result;
    }
    return -1;
}

int pogo_scroll_cg_post_event_access(void)
{
    return CGPreflightPostEventAccess() ? 1 : 0;
}

void pogo_scroll_cg_request_post_event_access(void)
{
    (void)CGRequestPostEventAccess();
}
