/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Tb710fuPogoTrackpad.h"

#include <string.h>

/* Generic Desktop mouse report (id 0x02), then the Touch Pad collection and
 * the two vendor input collections (0x3f and 0x44) that make the device a
 * Magic Trackpad 2 compatible HID interface.  Descriptor items are written
 * out explicitly so the declared sizes can be checked on the host. */
const uint8_t tb710fu_pogo_tp_descriptor[] = {
    /* Generic Desktop / Mouse, physical pointer with three buttons. */
    0x05u, 0x01u,             /* Usage Page (Generic Desktop) */
    0x09u, 0x02u,             /* Usage (Mouse) */
    0xA1u, 0x01u,             /* Collection (Application) */
    0x09u, 0x01u,             /*   Usage (Pointer) */
    0xA1u, 0x00u,             /*   Collection (Physical) */
    0x05u, 0x09u,             /*     Usage Page (Button) */
    0x19u, 0x01u,             /*     Usage Minimum (1) */
    0x29u, 0x03u,             /*     Usage Maximum (3) */
    0x15u, 0x00u,             /*     Logical Minimum (0) */
    0x25u, 0x01u,             /*     Logical Maximum (1) */
    0x85u, 0x02u,             /*     Report ID (2) */
    0x95u, 0x03u,             /*     Report Count (3) */
    0x75u, 0x01u,             /*     Report Size (1) */
    0x81u, 0x02u,             /*     Input (Data,Var,Abs) */
    0x95u, 0x01u,             /*     Report Count (1) */
    0x75u, 0x05u,             /*     Report Size (5) */
    0x81u, 0x01u,             /*     Input (Const) */
    0x05u, 0x01u,             /*     Usage Page (Generic Desktop) */
    0x09u, 0x30u,             /*     Usage (X) */
    0x09u, 0x31u,             /*     Usage (Y) */
    0x15u, 0x81u,             /*     Logical Minimum (-127) */
    0x25u, 0x7Fu,             /*     Logical Maximum (127) */
    0x75u, 0x08u,             /*     Report Size (8) */
    0x95u, 0x02u,             /*     Report Count (2) */
    0x81u, 0x06u,             /*     Input (Data,Var,Rel) */
    0x95u, 0x04u,             /*     Report Count (4) */
    0x75u, 0x08u,             /*     Report Size (8) */
    0x81u, 0x01u,             /*     Input (Const) */
    0xC0u,                    /*   End Collection (Physical) */
    0xC0u,                    /* End Collection (Mouse) */
    /* Digitizers / Touch Pad, vendor input report 0x3f (16 bytes). */
    0x05u, 0x0Du,             /* Usage Page (Digitizers) */
    0x09u, 0x05u,             /* Usage (Touch Pad) */
    0xA1u, 0x01u,             /* Collection (Application) */
    0x06u, 0x00u, 0xFFu,      /*   Usage Page (Vendor Defined 0xFF00) */
    0x09u, 0x0Cu,             /*   Usage (0x0C) */
    0x15u, 0x00u,             /*   Logical Minimum (0) */
    0x26u, 0xFFu, 0x00u,      /*   Logical Maximum (255) */
    0x75u, 0x08u,             /*   Report Size (8) */
    0x95u, 0x10u,             /*   Report Count (16) */
    0x85u, 0x3Fu,             /*   Report ID (0x3F) */
    0x81u, 0x22u,             /*   Input (Data,Var,Abs,NoPreferred) */
    0xC0u,                    /* End Collection (Touch Pad) */
    /* Vendor collection with the large report 0x44 input array. */
    0x06u, 0x00u, 0xFFu,      /* Usage Page (Vendor Defined 0xFF00) */
    0x09u, 0x0Cu,             /* Usage (0x0C) */
    0xA1u, 0x01u,             /* Collection (Application) */
    0x06u, 0x00u, 0xFFu,      /*   Usage Page (Vendor Defined 0xFF00) */
    0x09u, 0x0Cu,             /*   Usage (0x0C) */
    0x15u, 0x00u,             /*   Logical Minimum (0) */
    0x26u, 0xFFu, 0x00u,      /*   Logical Maximum (255) */
    0x85u, 0x44u,             /*   Report ID (0x44) */
    0x75u, 0x08u,             /*   Report Size (8) */
    0x96u, 0x6Bu, 0x05u,      /*   Report Count (0x056B) */
    0x81u, 0x00u,             /*   Input (Data,Array,Abs) */
    0xC0u                     /* End Collection */
};

const size_t tb710fu_pogo_tp_descriptor_bytes = sizeof(tb710fu_pogo_tp_descriptor);

static const uint8_t kTrackpadD3[] = {
    0xD3u, 0x01u, 0x16u, 0x1Eu, 0x03u, 0x95u, 0x00u,
    0x14u, 0x1Eu, 0x62u, 0x05u, 0x00u, 0x00u
};
static const uint8_t kTrackpadD0[] = {
    0xD0u, 0x02u, 0x01u, 0x00u, 0x14u, 0x01u, 0x00u, 0x1Eu,
    0x00u, 0x02u, 0x14u, 0x02u, 0x01u, 0x0Eu, 0x02u, 0x00u
};
static const uint8_t kTrackpadA1[] = {
    0xA1u, 0x00u, 0x00u, 0x05u, 0x00u, 0xFCu, 0x01u
};
static const uint8_t kTrackpadD9Tail[] = {
    0x00u, 0x00u, 0x44u, 0xE3u, 0x52u, 0xFFu,
    0xBDu, 0x1Eu, 0xE4u, 0x26u
};
static const uint8_t kTrackpad7F[] = { 0x7Fu, 0x00u, 0x00u, 0x00u, 0x00u };

void tb710fu_pogo_tp_init(struct tb710fu_pogo_tp_state *state)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
}

void tb710fu_pogo_tp_reset(struct tb710fu_pogo_tp_state *state, uint64_t now_ns)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->epoch_ns = now_ns;
    state->started = 1u;
}

static unsigned raw_id(const struct tb710fu_pogo_tp_contact *contact)
{
    return (unsigned)contact->id & 0x0Fu;
}

static uint16_t scale_coordinate(uint16_t value, uint16_t input_max, uint16_t output_max)
{
    const uint64_t scaled = ((uint64_t)value * output_max + (uint64_t)input_max / 2u) /
                            (uint64_t)input_max;
    return (uint16_t)(scaled > output_max ? output_max : scaled);
}

static void header_timestamp(uint8_t *header, uint64_t now_ns, uint64_t epoch_ns)
{
    uint64_t ms;

    if (now_ns < epoch_ns) now_ns = epoch_ns;
    ms = (now_ns - epoch_ns) / 1000000ull;
    header[9] = (uint8_t)((ms << 3) | 0x04u);
    header[10] = (uint8_t)(ms >> 5);
    header[11] = (uint8_t)(ms >> 13);
}

struct encoded_finger {
    uint8_t bytes[TB710FU_MT2_FINGER_BYTES];
};

/* Steady-state touch field for the logical finger slots.  Real Magic
 * Trackpad 2 packets carry 0x94 for the first finger and decrement by four
 * for each further finger. */
static uint8_t steady_field(unsigned type)
{
    unsigned slot = 0u;

    if (type >= TB710FU_MT2_FINGER_INDEX && type <= TB710FU_MT2_FINGER_LAST) {
        slot = type - TB710FU_MT2_FINGER_INDEX;
    }
    return (uint8_t)(TB710FU_MT2_STATE_TRACK - 4u * slot);
}

static void encode_finger(struct encoded_finger *finger, unsigned id,
                          uint16_t raw_x, uint16_t raw_y, unsigned field,
                          unsigned age, unsigned pressure, int lifted)
{
    const uint16_t x = scale_coordinate(raw_x, TB710FU_POGO_TP_X_MAX, TB710FU_MT2_MAX_X);
    const uint16_t y = scale_coordinate(raw_y, TB710FU_POGO_TP_Y_MAX, TB710FU_MT2_MAX_Y);
    const int16_t signed_x = (int16_t)((int32_t)x - TB710FU_MT2_MAX_X / 2);
    const int16_t signed_y = (int16_t)-((int32_t)y - TB710FU_MT2_MAX_Y / 2);
    /* The state pattern is ORed into byte 3 bits 2..7, on top of the top
     * two bits of the signed y coordinate. */
    const uint32_t word = ((uint32_t)signed_x & 0x1FFFu) |
                          (((uint32_t)signed_y & 0x1FFFu) << 13) |
                          ((field & 0xFCu) << 24);
    const unsigned identifier = (id % 15u) + 1u;

    memset(finger, 0, sizeof(*finger));
    finger->bytes[0] = (uint8_t)(word & 0xFFu);
    finger->bytes[1] = (uint8_t)((word >> 8) & 0xFFu);
    finger->bytes[2] = (uint8_t)((word >> 16) & 0xFFu);
    finger->bytes[3] = (uint8_t)((word >> 24) & 0xFFu);
    if (!lifted) {
        finger->bytes[4] = 128u; /* touch major */
        finger->bytes[5] = 128u; /* touch minor */
        /* Tool size grows as the engine acquires the contact. */
        finger->bytes[6] = (uint8_t)(age <= 1u ? 0u :
                                     age == 2u ? 8u :
                                     age == 3u ? 16u : 32u);
        finger->bytes[7] = (uint8_t)pressure;
    }
    finger->bytes[8] = (uint8_t)((identifier & 0x0Fu) | (0x04u << 5));
}

static void build_report(struct tb710fu_pogo_tp_report *report,
                         const struct tb710fu_pogo_tp_state *state,
                         uint64_t at_ns, unsigned button, unsigned active,
                         const struct encoded_finger *fingers, unsigned count)
{
    unsigned i;

    memset(report, 0, sizeof(*report));
    report->bytes[0] = 0x02u;
    report->bytes[1] = button ? 1u : 0u;
    report->bytes[7] = active ? 0x03u : 0x02u;
    report->bytes[8] = 0x31u;
    header_timestamp(report->bytes, at_ns, state->epoch_ns);
    for (i = 0u; i < count; ++i) {
        memcpy(report->bytes + TB710FU_MT2_HEADER_BYTES +
                   i * TB710FU_MT2_FINGER_BYTES,
               fingers[i].bytes, TB710FU_MT2_FINGER_BYTES);
    }
    report->length = (uint8_t)(TB710FU_MT2_HEADER_BYTES +
                               count * TB710FU_MT2_FINGER_BYTES);
}

static int finger_type_in_use(const struct tb710fu_pogo_tp_state *state,
                              unsigned type, uint16_t ignore_active)
{
    unsigned id;

    for (id = 0u; id < TB710FU_POGO_TP_RAW_IDS; ++id) {
        if (ignore_active & (uint16_t)(1u << id)) continue;
        if (state->finger_type[id] == type) return 1;
    }
    return 0;
}

unsigned tb710fu_pogo_tp_feed(struct tb710fu_pogo_tp_state *state,
                              uint64_t now_ns,
                              const struct tb710fu_pogo_tp_contact *contacts,
                              unsigned count, unsigned button,
                              struct tb710fu_pogo_tp_report *reports)
{
    uint16_t prior;
    uint16_t next_active = 0u;
    uint16_t leaving;
    uint16_t seen = 0u;
    uint16_t assigned = 0u;
    uint8_t old_type[TB710FU_POGO_TP_RAW_IDS];
    uint8_t used_types = 0u;
    struct encoded_finger fingers[TB710FU_MT2_MAX_FINGERS];
    unsigned finger_count = 0u;
    unsigned any_active = 0u;
    unsigned pressed = button ? 1u : 0u;
    unsigned emitted = 0u;
    unsigned i;

    if (!state || !reports) return 0u;
    if (!contacts) count = 0u;
    if (count > TB710FU_POGO_TP_FINGERS_MAX) count = TB710FU_POGO_TP_FINGERS_MAX;
    if (!state->started) {
        state->epoch_ns = now_ns;
        state->started = 1u;
    }

    prior = state->active;
    for (i = 0u; i < count; ++i) {
        if (contacts[i].tip) next_active |= (uint16_t)(1u << raw_id(&contacts[i]));
    }
    leaving = (uint16_t)(prior & ~next_active);

    /* The engine expects to see a contact settle over several frames: a
     * zero-size start, a larger dwell frame, then a steady tracking field.
     * Track how many consecutive frames each raw id has been down. */
    for (i = 0u; i < TB710FU_POGO_TP_RAW_IDS; ++i) {
        const uint16_t bit = (uint16_t)(1u << i);
        if ((next_active & bit) == 0u) {
            state->age[i] = 0u;
        } else if ((prior & bit) == 0u || state->age[i] == 0u) {
            state->age[i] = 1u;
        } else if (state->age[i] < 4u) {
            ++state->age[i];
        }
    }

    /* Keep the old type for Stop records, then release types of contacts that
     * are leaving.  Ids outside the prior active set must not carry stale
     * types into a new gesture. */
    memset(old_type, 0, sizeof(old_type));
    for (i = 0u; i < TB710FU_POGO_TP_RAW_IDS; ++i) {
        const uint16_t bit = (uint16_t)(1u << i);
        old_type[i] = state->finger_type[i];
        if (!(prior & bit) || (leaving & bit)) state->finger_type[i] = 0u;
        if ((leaving & bit) && old_type[i] != 0u) {
            used_types |= (uint8_t)(1u << old_type[i]);
        } else if (state->finger_type[i] != 0u) {
            used_types |= (uint8_t)(1u << state->finger_type[i]);
        }
    }

    /* Stable index/middle/ring/little types for new contacts.  Prefer a type
     * that is not also being used by a Stop record in this same report. */
    for (i = 0u; i < count; ++i) {
        const unsigned id = raw_id(&contacts[i]);
        const uint16_t bit = (uint16_t)(1u << id);
        unsigned type;
        if (!contacts[i].tip || !(next_active & bit)) continue;
        if (assigned & bit) continue;
        if ((prior & bit) && state->finger_type[id] != 0u) continue;
        assigned |= bit;
        for (type = TB710FU_MT2_FINGER_INDEX; type <= TB710FU_MT2_FINGER_LAST; ++type) {
            if ((used_types & (uint8_t)(1u << type)) == 0u &&
                !finger_type_in_use(state, type, 0u)) break;
        }
        if (type > TB710FU_MT2_FINGER_LAST) {
            for (type = TB710FU_MT2_FINGER_INDEX; type <= TB710FU_MT2_FINGER_LAST; ++type) {
                if (!finger_type_in_use(state, type, 0u)) break;
            }
        }
        if (type > TB710FU_MT2_FINGER_LAST) type = TB710FU_MT2_FINGER_INDEX;
        state->finger_type[id] = (uint8_t)type;
        used_types |= (uint8_t)(1u << type);
    }

    /* Raw entries keep their order; Tip=0 release records appear where the
     * hardware reported them.  Further Stops for contacts that vanished from
     * the frame are appended using their last known position. */
    for (i = 0u; i < count && finger_count < TB710FU_MT2_MAX_FINGERS; ++i) {
        const unsigned id = raw_id(&contacts[i]);
        const uint16_t bit = (uint16_t)(1u << id);
        if (seen & bit) continue;
        if (next_active & bit) {
            const unsigned age = state->age[id];
            const uint8_t type = state->finger_type[id];
            unsigned field;
            unsigned pressure;

            if (age <= 1u) field = TB710FU_MT2_STATE_START;
            else if (age == 2u) field = TB710FU_MT2_STATE_DWELL;
            else field = steady_field(type);
            /* Only the first finger reflects a physical click in pressure. */
            pressure = ((any_active == 0u) && pressed != 0u) ? 120u : 30u;
            encode_finger(&fingers[finger_count], id, contacts[i].x, contacts[i].y,
                          field, age, pressure, 0);
            state->last_x[id] = contacts[i].x;
            state->last_y[id] = contacts[i].y;
            any_active = 1u;
            seen |= bit;
            ++finger_count;
        } else if ((leaving & bit) && old_type[id] != 0u) {
            encode_finger(&fingers[finger_count], id, contacts[i].x, contacts[i].y,
                          TB710FU_MT2_STATE_STOP, 0u, 0u, 1);
            seen |= bit;
            ++finger_count;
        }
    }
    for (i = 0u; i < TB710FU_POGO_TP_RAW_IDS && finger_count < TB710FU_MT2_MAX_FINGERS; ++i) {
        const uint16_t bit = (uint16_t)(1u << i);
        if ((leaving & bit) && !(seen & bit) && old_type[i] != 0u) {
            encode_finger(&fingers[finger_count], i, state->last_x[i], state->last_y[i],
                          TB710FU_MT2_STATE_STOP, 0u, 0u, 1);
            seen |= bit;
            ++finger_count;
        }
    }
    state->active = next_active;

    if (finger_count > 0u) {
        build_report(&reports[emitted], state, now_ns, pressed, any_active,
                     fingers, finger_count);
        ++emitted;
        if (any_active == 0u) {
            /* A lift is the 0xF4 stop records immediately followed by an
             * empty header-only report, both stamped with this frame. */
            build_report(&reports[emitted], state, now_ns, pressed, 0u, fingers, 0u);
            ++emitted;
        }
    } else if (pressed != state->last_button) {
        build_report(&reports[emitted], state, now_ns, pressed, 0u, fingers, 0u);
        ++emitted;
    }
    state->last_button = (uint8_t)pressed;
    return emitted;
}

unsigned tb710fu_pogo_tp_cancel(struct tb710fu_pogo_tp_state *state,
                                uint64_t now_ns,
                                struct tb710fu_pogo_tp_report *reports)
{
    if (!state || !reports) return 0u;
    return tb710fu_pogo_tp_feed(state, now_ns, NULL, 0u, 0u, reports);
}

static int put_bytes(uint8_t *out, size_t out_capacity, size_t *position,
                     const uint8_t *bytes, size_t count)
{
    if (!out || !position || *position > out_capacity ||
        count > out_capacity - *position) return 0;
    if (count > 0u) memcpy(out + *position, bytes, count);
    *position += count;
    return 1;
}

static int put_byte(uint8_t *out, size_t out_capacity, size_t *position, uint8_t value)
{
    return put_bytes(out, out_capacity, position, &value, 1u);
}

static int append_surface_description(uint8_t *out, size_t out_capacity,
                                      size_t *position)
{
    uint8_t block[17];
    const uint16_t width = TB710FU_POGO_TP_PHYSICAL_X;
    const uint16_t height = TB710FU_POGO_TP_PHYSICAL_Y;

    block[0] = 0xD9u;
    block[1] = (uint8_t)(width & 0xFFu);
    block[2] = (uint8_t)(width >> 8);
    block[3] = 0u;
    block[4] = 0u;
    block[5] = (uint8_t)(height & 0xFFu);
    block[6] = (uint8_t)(height >> 8);
    memcpy(block + 7u, kTrackpadD9Tail, sizeof(kTrackpadD9Tail));
    return put_bytes(out, out_capacity, position, block, sizeof(block));
}

static int append_configuration(uint8_t *out, size_t out_capacity, size_t *position)
{
    const uint8_t header[4] = { 0xDBu, 0x01u, 0x02u, 0x00u };
    const uint8_t d1[2] = { 0xD1u, 0x81u };
    const uint8_t lengthD3[2] = { 0x0Du, 0x00u };
    const uint8_t lengthD0[2] = { 0x10u, 0x00u };
    const uint8_t lengthA1[2] = { 0x07u, 0x00u };
    const uint8_t lengthD9[2] = { 0x11u, 0x00u };

    return put_bytes(out, out_capacity, position, header, sizeof(header)) &&
           put_bytes(out, out_capacity, position, d1, sizeof(d1)) &&
           put_bytes(out, out_capacity, position, lengthD3, sizeof(lengthD3)) &&
           put_bytes(out, out_capacity, position, kTrackpadD3, sizeof(kTrackpadD3)) &&
           put_bytes(out, out_capacity, position, lengthD0, sizeof(lengthD0)) &&
           put_bytes(out, out_capacity, position, kTrackpadD0, sizeof(kTrackpadD0)) &&
           put_bytes(out, out_capacity, position, lengthA1, sizeof(lengthA1)) &&
           put_bytes(out, out_capacity, position, kTrackpadA1, sizeof(kTrackpadA1)) &&
           put_bytes(out, out_capacity, position, lengthD9, sizeof(lengthD9)) &&
           append_surface_description(out, out_capacity, position) &&
           put_bytes(out, out_capacity, position, kTrackpad7F, sizeof(kTrackpad7F));
}

int tb710fu_pogo_tp_get_report(uint8_t report_id,
                               const uint8_t *cached, size_t cached_len,
                               uint8_t *out, size_t out_capacity,
                               size_t *out_len)
{
    size_t position = 0u;
    int ok = 0;

    if (!out || !out_len) return 0;
    *out_len = 0u;
    switch (report_id) {
    case 0x00u:
        ok = put_byte(out, out_capacity, &position, 0x00u) &&
             put_byte(out, out_capacity, &position, 0x01u);
        break;
    case 0x01u:
        if (!cached || cached_len == 0u) return 0;
        ok = put_bytes(out, out_capacity, &position, cached, cached_len);
        break;
    case 0x02u:
        ok = put_byte(out, out_capacity, &position, 0x02u) &&
             put_byte(out, out_capacity, &position, 0x01u);
        break;
    case 0xD1u:
        ok = put_byte(out, out_capacity, &position, 0xD1u) &&
             put_byte(out, out_capacity, &position, 0x81u);
        break;
    case 0xD3u:
        ok = put_bytes(out, out_capacity, &position, kTrackpadD3, sizeof(kTrackpadD3));
        break;
    case 0xD0u:
        ok = put_bytes(out, out_capacity, &position, kTrackpadD0, sizeof(kTrackpadD0));
        break;
    case 0xA1u:
        ok = put_bytes(out, out_capacity, &position, kTrackpadA1, sizeof(kTrackpadA1));
        break;
    case 0xD9u:
        ok = append_surface_description(out, out_capacity, &position);
        break;
    case 0x7Fu:
        ok = put_bytes(out, out_capacity, &position, kTrackpad7F, sizeof(kTrackpad7F));
        break;
    case 0xC8u:
        ok = put_byte(out, out_capacity, &position, 0xC8u) &&
             put_byte(out, out_capacity, &position, 0x08u);
        break;
    case 0xDBu:
        ok = append_configuration(out, out_capacity, &position);
        break;
    default:
        return 0;
    }
    if (!ok) return 0;
    *out_len = position;
    return 1;
}

int tb710fu_pogo_tp_make_reply(const uint8_t *request, size_t request_len,
                               uint8_t *out, size_t out_capacity,
                               size_t *out_len)
{
    uint8_t command;
    uint8_t header[5];

    if (!out || !out_len) return 0;
    *out_len = 0u;
    if (!request || request_len < 2u) return 0;
    command = request[1];
    if (command == 0xD9u) {
        size_t position = 0u;
        if (!append_surface_description(out, out_capacity, &position)) return 0;
        *out_len = position;
        return 1;
    }
    header[0] = 0x01u;
    header[1] = command;
    header[2] = 0x00u;
    switch (command) {
    case 0xDBu: header[3] = 0x49u; header[4] = 0x00u; break;
    case 0xD1u: header[3] = 0x01u; header[4] = 0x00u; break;
    case 0xD3u: header[3] = 0x0Cu; header[4] = 0x00u; break;
    case 0xD0u: header[3] = 0x0Fu; header[4] = 0x00u; break;
    case 0xA1u: header[3] = 0x06u; header[4] = 0x00u; break;
    case 0x7Fu: header[3] = 0x04u; header[4] = 0x00u; break;
    case 0xC8u: header[3] = 0x01u; header[4] = 0x00u; break;
    default: return 0;
    }
    if (out_capacity < sizeof(header)) return 0;
    memcpy(out, header, sizeof(header));
    *out_len = sizeof(header);
    return 1;
}
