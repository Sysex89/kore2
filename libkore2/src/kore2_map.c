/* fw-B's map between the panel's controls and MIDI messages (kore2_midi.h).
 * Pure. The firmware's copy is midi/common/map.c. */
#include "kore2_midi.h"

#define N K2M_NOTE_NONE
/* IO bit:                          0   1   2   3   4   5   6   7 */
const uint8_t k2m_note[24] = {47, N, 44, 48, 46, 49, 45, N,
                              /*    8   9  10  11  12  13  14  15 */
                              53, 51, 50, 52, 57, 56, 55, 54,
                              /*   16  17  18  19  20  21  22  23 */
                              39, 38, 37, 36, 40, 41, 42, 43};
#undef N

const char *const k2m_button_name[24] = {"F2", NULL, "Control", "Enter", "F1", "Esc", "Sound", NULL,
                                         "Right", "Down", "Up", "Left", "Listen", "Rec", "Play", "Stop",
                                         "S4", "S3", "S2", "S1", "S5", "S6", "S7", "S8"};

const uint8_t k2m_cc_analog[4] = {64, 66, 11, 4};

int k2m_note_bit(int note)
{
    for (int bit = 0; bit < 24; bit++)
        if (k2m_note[bit] == note)
            return bit;
    return -1;
}

int k2m_map_event(const uint8_t ev[4], k2_event *out)
{
    if (K2M_CABLE(ev) != K2M_CABLE_CONTROLS || (ev[1] & 0x0F) != K2M_CHANNEL)
        return 0;
    int kind = ev[1] & 0xF0, d1 = ev[2] & 0x7F, d2 = ev[3] & 0x7F;
    if (kind == 0x90 || kind == 0x80) {
        int bit = k2m_note_bit(d1);
        if (bit < 0)
            return 0;
        *out = (k2_event){K2_EV_BUTTON, bit, kind == 0x90 && d2 > 0};
        return 1;
    }
    if (kind != 0xB0)
        return 0;
    if (d1 >= K2M_CC_KNOB && d1 < K2M_CC_KNOB + K2_NUM_KNOBS) {
        if (d2 == K2M_REL_ZERO)
            return 0;
        *out = (k2_event){K2_EV_KNOB, d1 - K2M_CC_KNOB, d2 - K2M_REL_ZERO};
        return 1;
    }
    if (d1 >= K2M_CC_TOUCH && d1 < K2M_CC_TOUCH + K2_NUM_KNOBS) {
        *out = (k2_event){K2_EV_TOUCH, d1 - K2M_CC_TOUCH, d2 >= 64};
        return 1;
    }
    if (d1 == K2M_CC_WHEEL) {
        if (d2 == K2M_REL_ZERO)
            return 0;
        *out = (k2_event){K2_EV_WHEEL, 0, d2 - K2M_REL_ZERO};
        return 1;
    }
    for (int i = 0; i < 4; i++)
        if (d1 == k2m_cc_analog[i]) {
            *out = (k2_event){K2_EV_ANALOG, i, d2 << 5 | d2 >> 2};
            return 1;
        }
    return 0;
}

static int rel(int steps)
{
    if (steps > K2M_REL_MAX) steps = K2M_REL_MAX;
    if (steps < -K2M_REL_MAX) steps = -K2M_REL_MAX;
    return K2M_REL_ZERO + steps;
}

int k2m_map_make(const k2_event *in, uint8_t ev[4])
{
    int status = 0xB0 | K2M_CHANNEL, d1, d2;
    switch (in->type) {
    case K2_EV_BUTTON:
        if (in->index < 0 || in->index > 23 || k2m_note[in->index] == K2M_NOTE_NONE)
            return 0;
        status = (in->value ? 0x90 : 0x80) | K2M_CHANNEL;
        d1 = k2m_note[in->index];
        d2 = in->value ? 127 : 0;
        break;
    case K2_EV_KNOB:
        if (in->index < 0 || in->index >= K2_NUM_KNOBS || !in->value)
            return 0;
        d1 = K2M_CC_KNOB + in->index;
        d2 = rel(in->value);
        break;
    case K2_EV_TOUCH:
        if (in->index < 0 || in->index >= K2_NUM_KNOBS)
            return 0;
        d1 = K2M_CC_TOUCH + in->index;
        d2 = in->value ? 127 : 0;
        break;
    case K2_EV_WHEEL:
        if (!in->value)
            return 0;
        d1 = K2M_CC_WHEEL;
        d2 = rel(in->value);
        break;
    case K2_EV_ANALOG:
        if (in->index < 0 || in->index > 3)
            return 0;
        d1 = k2m_cc_analog[in->index];
        d2 = in->value < 0 ? 0 : in->value > 4095 ? 127 : in->value >> 5;
        break;
    default:
        return 0;
    }
    ev[0] = (uint8_t)(K2M_CABLE_CONTROLS << 4 | status >> 4);
    ev[1] = (uint8_t)status;
    ev[2] = (uint8_t)d1;
    ev[3] = (uint8_t)d2;
    return 1;
}
