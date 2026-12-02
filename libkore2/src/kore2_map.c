/* fw-B's map between the panel's controls and MIDI messages (kore2_midi.h).
 * Pure. The firmware's copy is firmware/common/map.c. */
#include "kore2_midi.h"
#include <string.h>

#define N K2M_CC_NONE
/* IO bit:                                0    1    2    3    4    5    6   7 */
const uint8_t k2m_cc_button[24] = {113, N, 110, 114, 112, 115, 111, N,
                                   /*     8    9   10   11   12   13   14   15 */
                                   119, 117, 116, 118, 88, 87, 86, 85,
                                   /*    16   17   18   19   20   21   22   23 */
                                   105, 104, 103, 102, 106, 107, 108, 109};
#undef N

const char *const k2m_button_name[24] = {"F2", NULL, "Control", "Enter", "F1", "Esc", "Sound", NULL,
                                         "Right", "Down", "Up", "Left", "Listen", "Rec", "Play", "Stop",
                                         "S4", "S3", "S2", "S1", "S5", "S6", "S7", "S8"};

const uint8_t k2m_cc_analog[4] = {64, 66, 11, 4};

/* LED -> CC (B3). tests/test_map.c derives it again from kore2.h's LED tables. */
const uint8_t k2m_led_cc[K2_NUM_LEDS] = {104, 22, 18, 108, 105, 23, 19, 109, 102, 20, 16, 106, 103, 21, 17, 107,
                                         116, 88, 118, 87, 117, 86, 119, 85, 114, 15, 110, 112, 113, 115, 89, 111};

int k2m_cc_led(int cc)
{
    for (int i = 0; i < K2_NUM_LEDS; i++)
        if (k2m_led_cc[i] == cc)
            return i;
    return -1;
}

int k2m_led_make(int led, int value, uint8_t ev[4])
{
    if (led < 0 || led >= K2_NUM_LEDS)
        return 0;
    value = value < 0 ? 0 : value > K2_LED_MAX ? K2_LED_MAX : value;
    ev[0] = (uint8_t)(K2M_CABLE_CONTROLS << 4 | 0xB);
    ev[1] = 0xB0 | K2M_CHANNEL;
    ev[2] = k2m_led_cc[led];
    ev[3] = (uint8_t)(value == K2_LED_MAX ? 127 : value * 2);
    return 1;
}

int k2m_button_bit(int cc)
{
    for (int bit = 0; bit < 24; bit++)
        if (k2m_cc_button[bit] == cc)
            return bit;
    return -1;
}

int k2m_map_event(const uint8_t ev[4], k2_event *out)
{
    if (K2M_CABLE(ev) != K2M_CABLE_CONTROLS || (ev[1] & 0x0F) != K2M_CHANNEL)
        return 0;
    int kind = ev[1] & 0xF0, d1 = ev[2] & 0x7F, d2 = ev[3] & 0x7F;
    if (kind != 0xB0)
        return 0;
    int bit = k2m_button_bit(d1);
    if (bit >= 0) {
        *out = (k2_event){K2_EV_BUTTON, bit, d2 >= 64};
        return 1;
    }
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
        if (in->index < 0 || in->index > 23 || k2m_cc_button[in->index] == K2M_CC_NONE)
            return 0;
        d1 = k2m_cc_button[in->index];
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

/* ---- fw-B's display (B4) ---- */

static int lcd_head(int cmd, uint8_t *out, size_t cap)
{
    if (cap < 6)
        return -1;
    out[0] = 0xF0;
    out[1] = 0x7D;
    out[2] = 0x4B;
    out[3] = 0x32;
    out[4] = (uint8_t)cmd;
    return 5;
}

int k2m_lcd_pixels(int page, int x, const uint8_t *cols, int n, uint8_t *out, size_t cap)
{
    if (page < 0 || page > 7 || x < 0 || x > 127 || n < 0 || n > 128)
        return -1;
    size_t need = 5 + 2 + (size_t)n + ((size_t)n + 6) / 7 + 1;
    if (cap < need || lcd_head(K2M_LCD_PIXELS, out, cap) < 0)
        return -1;
    size_t k = 5;
    out[k++] = (uint8_t)page;
    out[k++] = (uint8_t)x;
    for (int i = 0; i < n; i += 7) { /* 7 into 8: a byte of top bits, then up to 7 low parts */
        int g = n - i < 7 ? n - i : 7;
        uint8_t msbs = 0;
        for (int j = 0; j < g; j++)
            msbs |= (uint8_t)((cols[i + j] >> 7) << j);
        out[k++] = msbs;
        for (int j = 0; j < g; j++)
            out[k++] = cols[i + j] & 0x7F;
    }
    out[k++] = 0xF7;
    return (int)k;
}

int k2m_lcd_text(int page, int x, int big, const char *s, uint8_t *out, size_t cap)
{
    size_t n = strlen(s);
    if (page < 0 || page > (big ? 6 : 7) || x < 0 || x > 127 || cap < 5 + 3 + n + 1 || lcd_head(K2M_LCD_TEXT, out, cap) < 0)
        return -1;
    size_t k = 5;
    out[k++] = (uint8_t)page;
    out[k++] = (uint8_t)x;
    out[k++] = big ? 1 : 0;
    for (size_t i = 0; i < n; i++)
        out[k++] = (uint8_t)s[i] & 0x7F;
    out[k++] = 0xF7;
    return (int)k;
}

int k2m_lcd_cmd(int cmd, int arg, uint8_t *out, size_t cap)
{
    int contrast = cmd == K2M_LCD_CONTRAST;
    if ((cmd != K2M_LCD_CLEAR && cmd != K2M_LCD_LOCAL && cmd != K2M_LCD_LEDS && !contrast) || (contrast && (arg < 0 || arg > 63)) ||
        cap < (size_t)(contrast ? 7 : 6) || lcd_head(cmd, out, cap) < 0)
        return -1;
    size_t k = 5;
    if (contrast)
        out[k++] = (uint8_t)arg;
    out[k++] = 0xF7;
    return (int)k;
}
