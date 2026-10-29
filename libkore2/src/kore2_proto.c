#include "kore2.h"
#include <string.h>

size_t k2_cmd_get_info(uint8_t *out)
{
    out[0] = K2_CMD_GET_INFO;
    return 1;
}

size_t k2_cmd_auto_msg(uint8_t *out, uint8_t io, uint8_t analog, uint8_t erp)
{
    out[0] = K2_CMD_AUTO_MSG;
    out[1] = io;
    out[2] = analog;
    out[3] = erp;
    return 4;
}

size_t k2_cmd_leds(uint8_t *out, const uint8_t led[K2_NUM_LEDS])
{
    out[0] = K2_CMD_LEDS;
    for (int i = 0; i < K2_NUM_LEDS; i++)
        out[1 + i] = led[i] > K2_LED_MAX ? K2_LED_MAX : led[i];
    return 1 + K2_NUM_LEDS;
}

size_t k2_cmd_config(uint8_t *out, const uint8_t touch[K2_NUM_KNOBS])
{
    memset(out, 0, 33);
    out[0] = K2_CMD_CONFIG;
    for (int i = 0; i < K2_NUM_KNOBS; i++)
        out[1 + i] = touch[i] ? touch[i] : 1;
    out[1 + 8] = 2;
    out[1 + 9] = 3;  /* both masks were 0x03 in NI's KORE 2 setup (5.2); use unknown */
    out[1 + 10] = 3;
    return 33;
}

size_t k2_cmd_lcd(uint8_t *out, int type, const uint8_t *data, size_t n)
{
    if (n > 32)
        n = 32;
    out[0] = K2_CMD_LCD;
    out[1] = (uint8_t)type;
    out[2] = (uint8_t)n;
    memcpy(out + 3, data, n);
    return 3 + n;
}

int k2_parse_info(const uint8_t *r, size_t n, k2_info *i)
{
    if (n < 15 || r[0] != K2_CMD_GET_INFO)
        return -1;
    i->fw_version = (uint16_t)(r[1] | (r[2] << 8));
    i->hw_subtype = r[3];
    i->num_erp = r[4];
    i->num_analog_in = r[5];
    i->num_digital_in = r[6];
    i->num_digital_out = r[7];
    i->audio_out_analog = r[8];
    i->audio_in_analog = r[9];
    i->audio_out_digital = r[10];
    i->audio_in_digital = r[11];
    i->num_midi_out = r[12];
    i->num_midi_in = r[13];
    i->data_alignment = r[14];
    return 0;
}

/* ---- LED tables (5.4) ---- */
const uint8_t k2_ring_led[K2_NUM_KNOBS] = {10, 14, 2, 6, 9, 13, 1, 5};
const uint8_t k2_softkey_led[K2_NUM_KNOBS] = {8, 12, 0, 4, 11, 15, 3, 7};
const uint8_t k2_button_led[16] = {28, 30, 26, 24, 27, 29, 31, 25,
                                   22, 20, 16, 18, 17, 19, 21, 23};

void k2_leds_clear(k2_leds *l) { memset(l->v, 0, sizeof l->v); }

void k2_leds_set(k2_leds *l, int i, int v)
{
    if (i < 0 || i >= K2_NUM_LEDS)
        return;
    l->v[i] = (uint8_t)(v < 0 ? 0 : v > K2_LED_MAX ? K2_LED_MAX : v);
}
void k2_leds_set_ring(k2_leds *l, int k, int v)
{
    if (k >= 0 && k < K2_NUM_KNOBS)
        k2_leds_set(l, k2_ring_led[k], v);
}
void k2_leds_set_softkey(k2_leds *l, int k, int v)
{
    if (k >= 0 && k < K2_NUM_KNOBS)
        k2_leds_set(l, k2_softkey_led[k], v);
}
void k2_leds_set_button(k2_leds *l, int b, int v)
{
    if (b >= 0 && b < 16)
        k2_leds_set(l, k2_button_led[b], v);
}
void k2_leds_set_backlight(k2_leds *l, int v) { k2_leds_set(l, K2_LED_BACKLIGHT, v); }

/* ---- input state ---- */
void k2_state_init(k2_state *s)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; i < K2_NUM_KNOBS; i++)
        k2_knob_init(&s->knob[i]);
}

int k2_state_feed(k2_state *s, const uint8_t *r, size_t n, k2_event *out, int max)
{
    int ne = 0;
#define EMIT(t, i, v) do { if (ne < max) { out[ne].type = (t); out[ne].index = (i); out[ne].value = (v); ne++; } } while (0)
    if (n < 1)
        return 0;
    const uint8_t *d = r + 1;
    switch (r[0]) {
    case K2_CMD_READ_ERP:
        if (n < 1 + 16)
            return 0;
        for (int k = 0; k < K2_NUM_KNOBS; k++) {
            int steps = k2_knob_update(&s->knob[k], d[k2_knob_pair[k][0]], d[k2_knob_pair[k][1]]);
            if (steps)
                EMIT(K2_EV_KNOB, k, steps);
        }
        break;
    case K2_CMD_READ_IO:
        if (n < 1 + 7)
            return 0;
        if (s->have_io) {
            for (int bit = 0; bit < 32; bit++) {
                int now = (d[bit >> 3] >> (bit & 7)) & 1, was = (s->io[bit >> 3] >> (bit & 7)) & 1;
                if (now != was)
                    EMIT(bit >= 24 ? K2_EV_TOUCH : K2_EV_BUTTON, bit >= 24 ? bit - 24 : bit, now);
            }
        }
        /* Wheel = byte 4, 8-bit absolute counter; NI reports -(wrapped delta) (5.3). */
        if (s->have_wheel) {
            int dl = (int)d[4] - (int)s->wheel;
            if (dl > 128) dl -= 256;
            else if (dl < -128) dl += 256;
            if (dl)
                EMIT(K2_EV_WHEEL, 0, -dl);
        }
        s->wheel = d[4];
        s->have_wheel = 1;
        memcpy(s->io, d, 7);
        s->have_io = 1;
        break;
    case K2_CMD_READ_ANALOG:
        if (n < 1 + 8)
            return 0;
        for (int i = 0; i < 4; i++) {
            uint16_t v = (uint16_t)((d[2 * i] << 8) | d[2 * i + 1]);
            if (!s->have_analog || v != s->analog[i])
                EMIT(K2_EV_ANALOG, i, v);
            s->analog[i] = v;
        }
        s->have_analog = 1;
        break;
    default:
        break;
    }
#undef EMIT
    return ne;
}
