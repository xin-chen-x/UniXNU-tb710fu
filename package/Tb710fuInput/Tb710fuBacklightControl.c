// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/sysctl.h>

#include "Tb710fuBacklightControl.h"
#include "Tb710fuInput.h"
#include "Tb710fuPogoWire.h"

extern int tb710fu_pogo_scroll_snapshot(struct tb710fu_pogo_wire *out);
extern int tb710fu_pogo_scroll_user_active(void);
extern void tb710fu_pogo_scroll_user_claim(int renew);

static int panel_brightness_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;

    int percent;
    if (req->oldptr) {
        const int error = tb710fu_backlight_panel_get(&percent);
        if (error) return error;
        const int copy_error = SYSCTL_OUT(req, &percent, sizeof(percent));
        if (copy_error) return copy_error;
    } else if (!req->newptr) {
        return SYSCTL_OUT(req, NULL, sizeof(percent));
    }

    if (!req->newptr) return 0;
    if (req->newlen != sizeof(percent)) return EINVAL;
    const int error = SYSCTL_IN(req, &percent, sizeof(percent));
    return error ? error : tb710fu_backlight_panel_set(percent);
}

/* The handler applies normal IOService console/root policy to writes. */
SYSCTL_PROC(_kern, OID_AUTO, tb710fu_brightness,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, panel_brightness_sysctl, "I", "TB710FU panel brightness in percent");

static int auto_brightness_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_backlight_auto_get_enabled();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    tb710fu_backlight_auto_enable(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_auto_brightness,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, auto_brightness_sysctl, "I", "TB710FU ambient-light auto-brightness enable (0/1)");

static int cover_closed_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_cover_is_closed();
    return SYSCTL_OUT(req, &val, sizeof(val));
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_cover_closed,
    CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, cover_closed_sysctl, "I", "TB710FU flip-cover Hall sensor GPIO66 (1=closed 0=open -1=unmapped)");

static int torch_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_torch_get_ma();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    return tb710fu_torch_set_ma(val);
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_torch,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, torch_sysctl, "I", "TB710FU PM8550 rear torch LED current in mA (0=off, 1..200)");

static int double_tap_wake_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_double_tap_wake_get();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    tb710fu_double_tap_wake_set(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_double_tap_wake,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, double_tap_wake_sysctl, "I", "TB710FU double-tap-to-wake enable (0/1)");

static int no_sleep_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_no_sleep_get();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    tb710fu_no_sleep_set(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_no_sleep,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, no_sleep_sysctl, "I", "TB710FU keep-awake mode (1=screen-off only, skip deep standby)");

static int pen_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_pen_get();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    tb710fu_pen_set(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_pen,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, pen_sysctl, "I", "TB710FU active stylus (Tab Pen Plus) enable (0/1)");

static int pogo_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_pogo_get();
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err || !req->newptr) return err;
    tb710fu_pogo_set(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_pogo,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, pogo_sysctl, "I", "TB710FU 3-pin Pogo keyboard/touchpad enable (0/1)");

static int pogo_attached_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    int val = tb710fu_pogo_attached_get();
    return SYSCTL_OUT(req, &val, sizeof(val));
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_pogo_attached,
    CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, pogo_attached_sysctl, "I", "TB710FU Pogo keyboard plug sensor GPIO81 (1=attached 0=detached -1=unmapped)");

/* Raw two-finger centroid telemetry, consumed by the userland scroll daemon.
 * The probe hands back a coherent snapshot: the publish lock is taken while
 * copying the block into this stack buffer, not while SYSCTL_OUT may sleep. */
static int pogo_scroll_sysctl SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    struct tb710fu_pogo_wire snapshot;
    int error;

    if (req->newptr) return EPERM;
    error = tb710fu_pogo_scroll_snapshot(&snapshot);
    if (error) return error;
    if (!req->oldptr) return SYSCTL_OUT(req, NULL, sizeof(snapshot));
    return SYSCTL_OUT(req, &snapshot, sizeof(snapshot));
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_pogo_scroll,
    CTLTYPE_STRUCT | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, pogo_scroll_sysctl, "S,tb710fu_pogo_wire",
    "TB710FU Pogo raw two-finger scroll telemetry (read-only snapshot)");

/* The daemon writes 1 at least every 250 ms to hold the scroll-output lease.
 * A non-zero write renews for roughly one second; zero releases immediately.
 * Reading returns whether the lease is currently live. */
static int pogo_scroll_claim_sysctl SYSCTL_HANDLER_ARGS
{
    int val = tb710fu_pogo_scroll_user_active() ? 1 : 0;
    int error = sysctl_handle_int(oidp, &val, 0, req);

    if (error || !req->newptr) return error;
    tb710fu_pogo_scroll_user_claim(val != 0);
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, tb710fu_pogo_scroll_claim,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, pogo_scroll_claim_sysctl, "I",
    "TB710FU Pogo userland scroll lease (write non-zero to renew, 0 to release)");
