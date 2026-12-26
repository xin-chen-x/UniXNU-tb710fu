/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pogo contacts to Magic Trackpad 2 style HID reports.
 *
 * This is a clean implementation of the public Magic Trackpad 2 report
 * protocol: a Generic Desktop / Touch Pad HID descriptor, vendor feature
 * reports, and USB-style input report 0x02 carrying a twelve byte header and
 * nine byte finger records.  Pogo hardware reports four raw contacts with
 * logical coordinates X 0..3211 and Y 0..1879.  The generator maps them onto
 * the trackpad logical surface (X 0..8134, Y 0..5206), tracks down/up state
 * and the frame age of each raw contact id, and emits the start/dwell/track/
 * stop records the native HID stack expects.
 *
 * Report 0x02 layout:
 *   [0]      0x02
 *   [1]      Button (0/1)
 *   [2..6]   unused
 *   [7]      TouchActive: 0x03 while a contact is down, else 0x02
 *   [8]      0x31 (multitouch payload marker)
 *   [9..11]  19-bit millisecond timestamp, ((ms << 3) | 4), little endian
 *   [12..]   finger records
 *
 * Finger record (9 bytes, little endian bit fields):
 *   bits  0..12   signed 13-bit X = scaled_x - 4067
 *   bits 13..25   signed 13-bit Y = -(scaled_y - 2603)
 *   byte 3 bits 2..7 (the six bits above x/y) carry the touch state/type
 *   pattern, ORed with the top two y bits:
 *                   0x20 first frame of a new contact (size 0)
 *                   0x70 second frame (size 8)
 *                   0x94,0x90,0x8C,0x88 steady tracking, one value per
 *                     logical finger slot; size grows 16 then 32
 *                   0xF4 contact lifted (size 0)
 *   byte 4..7     touch major, touch minor, size, pressure
 *   byte 8        identifier (1..15) in the low nibble, angle 4 in bits 5..7
 */
#ifndef TB710FU_POGO_TRACKPAD_H
#define TB710FU_POGO_TRACKPAD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TB710FU_POGO_TP_X_MAX             3211u
#define TB710FU_POGO_TP_Y_MAX             1879u
#define TB710FU_POGO_TP_RAW_IDS           16u
#define TB710FU_POGO_TP_FINGERS_MAX       4u

#define TB710FU_POGO_TP_PHYSICAL_X        870u   /* 87.0 mm in 0.01 mm units */
#define TB710FU_POGO_TP_PHYSICAL_Y        490u   /* 49.0 mm in 0.01 mm units */

#define TB710FU_MT2_MAX_X                 8134
#define TB710FU_MT2_MAX_Y                 5206
#define TB710FU_MT2_HEADER_BYTES          12u
#define TB710FU_MT2_FINGER_BYTES          9u
#define TB710FU_MT2_MAX_FINGERS           10u
#define TB710FU_MT2_FIRST_PAYLOAD_BITS    56u  /* the descriptor's 7-byte report 0x02 */
#define TB710FU_MT2_REPORT_MAX            (TB710FU_MT2_HEADER_BYTES + \
                                           TB710FU_MT2_FINGER_BYTES * TB710FU_MT2_MAX_FINGERS)
#define TB710FU_POGO_TP_MAX_REPORTS       4u

#define TB710FU_MT2_STATE_START           0x20u
#define TB710FU_MT2_STATE_DWELL           0x70u
#define TB710FU_MT2_STATE_TRACK           0x94u
#define TB710FU_MT2_STATE_STOP            0xF4u

#define TB710FU_MT2_FINGER_UNDEFINED      0u
#define TB710FU_MT2_FINGER_INDEX          2u
#define TB710FU_MT2_FINGER_LAST           5u

struct tb710fu_pogo_tp_contact {
    uint8_t id;         /* raw contact id, low nibble */
    uint8_t tip;        /* 1 = finger down, 0 = release record */
    uint16_t x;         /* raw X, 0..3211 */
    uint16_t y;         /* raw Y, 0..1879 */
};

struct tb710fu_pogo_tp_report {
    uint8_t length;
    uint8_t bytes[TB710FU_MT2_REPORT_MAX];
};

struct tb710fu_pogo_tp_state {
    uint16_t active;               /* raw ids currently down */
    uint8_t finger_type[TB710FU_POGO_TP_RAW_IDS];
    uint8_t age[TB710FU_POGO_TP_RAW_IDS]; /* consecutive frames, saturates at 4 */
    uint16_t last_x[TB710FU_POGO_TP_RAW_IDS];
    uint16_t last_y[TB710FU_POGO_TP_RAW_IDS];
    uint8_t last_button;
    uint8_t started;
    uint64_t epoch_ns;
};

extern const uint8_t tb710fu_pogo_tp_descriptor[];
extern const size_t tb710fu_pogo_tp_descriptor_bytes;

void tb710fu_pogo_tp_init(struct tb710fu_pogo_tp_state *state);
void tb710fu_pogo_tp_reset(struct tb710fu_pogo_tp_state *state, uint64_t now_ns);

/* Consume one raw Pogo touch frame.  `count` is the number of RAWPT entries
 * including Tip=0 release entries.  Returns 0..TB710FU_POGO_TP_MAX_REPORTS
 * complete HID input reports in timestamp order. */
unsigned tb710fu_pogo_tp_feed(struct tb710fu_pogo_tp_state *state,
                              uint64_t now_ns,
                              const struct tb710fu_pogo_tp_contact *contacts,
                              unsigned count, unsigned button,
                              struct tb710fu_pogo_tp_report *reports);

/* Lift every active contact and release the button (detach, disable, lease
 * handoff).  Equivalent to feeding an empty frame with button 0. */
unsigned tb710fu_pogo_tp_cancel(struct tb710fu_pogo_tp_state *state,
                                uint64_t now_ns,
                                struct tb710fu_pogo_tp_report *reports);

/* Build the reply to a host feature command received as report id 0x01. */
int tb710fu_pogo_tp_make_reply(const uint8_t *request, size_t request_len,
                               uint8_t *out, size_t out_capacity,
                               size_t *out_len);

/* Build the answer to a getReport(report_id) request.  Cached replies from a
 * preceding report id 0x01 command are returned for report_id 0x01.
 * Returns 1 when a response was produced, 0 for an unknown report id. */
int tb710fu_pogo_tp_get_report(uint8_t report_id,
                               const uint8_t *cached, size_t cached_len,
                               uint8_t *out, size_t out_capacity,
                               size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* TB710FU_POGO_TRACKPAD_H */
