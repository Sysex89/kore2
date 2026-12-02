/* Device-free test of fw-B's map (kore2_map.c): the table written out once
 * more here, by the names printed on the panel, so that a change to it is a
 * change made on purpose in both places; and the decode of what is not a
 * control's message. firmware/tests/test_panel.c holds the firmware's copy to
 * the same numbers. */
#include "kore2_midi.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

int main(void)
{
    static const struct {
        const char *name;
        int cc;
    } want[] = {{"S1", 102}, {"S2", 103}, {"S3", 104}, {"S4", 105}, {"S5", 106}, {"S6", 107}, {"S7", 108},
                {"S8", 109}, {"Control", 110}, {"Sound", 111}, {"F1", 112}, {"F2", 113}, {"Enter", 114},
                {"Esc", 115}, {"Up", 116}, {"Down", 117}, {"Left", 118}, {"Right", 119}, {"Stop", 85},
                {"Play", 86}, {"Rec", 87}, {"Listen", 88}};
    int n = 0;
    for (int bit = 0; bit < 24; bit++) {
        if (!k2m_button_name[bit]) {
            CHECK(k2m_cc_button[bit] == K2M_CC_NONE && (bit == 1 || bit == 7), "bit %d has no name and CC %d", bit,
                  k2m_cc_button[bit]);
            continue;
        }
        int found = 0;
        for (size_t i = 0; i < sizeof want / sizeof *want; i++)
            if (!strcmp(want[i].name, k2m_button_name[bit])) {
                CHECK(k2m_cc_button[bit] == want[i].cc, "%s is CC %d, not %d", want[i].name, k2m_cc_button[bit], want[i].cc);
                CHECK(k2m_button_bit(want[i].cc) == bit, "CC %d is bit %d, not %d", want[i].cc, k2m_button_bit(want[i].cc), bit);
                /* MIDI's undefined controllers only (85..90, 102..119), none another control's */
                CHECK((want[i].cc >= 85 && want[i].cc <= 90) || (want[i].cc >= 102 && want[i].cc <= 119),
                      "%s's CC %d has a meaning in MIDI", want[i].name, want[i].cc);
                found = 1;
            }
        CHECK(found, "bit %d's name %s is not on the panel", bit, k2m_button_name[bit]);
        n++;
    }
    CHECK(n == 22, "%d buttons", n);
    CHECK(k2m_cc_analog[0] == 64 && k2m_cc_analog[1] == 66 && k2m_cc_analog[2] == 11 && k2m_cc_analog[3] == 4, "the jacks' controllers");
    CHECK(K2M_CC_KNOB == 16 && K2M_CC_TOUCH == 24 && K2M_CC_WHEEL == 15, "the knobs', touches' and wheel's controllers");

    k2_event e;
    static const uint8_t press[4] = {0x0B, 0xB0, 86, 127}, release[4] = {0x0B, 0xB0, 86, 0}, old_note[4] = {0x09, 0x90, 55, 127};
    CHECK(k2m_map_event(press, &e) && e.type == K2_EV_BUTTON && e.index == 14 && e.value == 1, "Play pressed");
    CHECK(k2m_map_event(release, &e) && e.type == K2_EV_BUTTON && e.index == 14 && e.value == 0, "Play released");
    CHECK(!k2m_map_event(old_note, &e), "a note (B2's old map) is no control's message");
    for (int i = 0; i < 24; i++) /* no button's controller is a knob's, touch's, the wheel's or a jack's */
        if (k2m_cc_button[i] != K2M_CC_NONE) {
            int cc = k2m_cc_button[i];
            CHECK(!(cc >= K2M_CC_WHEEL && cc < K2M_CC_TOUCH + K2_NUM_KNOBS) && cc != k2m_cc_analog[0] &&
                      cc != k2m_cc_analog[1] && cc != k2m_cc_analog[2] && cc != k2m_cc_analog[3],
                  "bit %d's CC %d is another control's", i, cc);
        }
    static const uint8_t cw[4] = {0x0B, 0xB0, 18, 67}, ccw[4] = {0x0B, 0xB0, 23, 1}, none[4] = {0x0B, 0xB0, 18, 64};
    CHECK(k2m_map_event(cw, &e) && e.type == K2_EV_KNOB && e.index == 2 && e.value == 3, "knob 3, three steps clockwise");
    CHECK(k2m_map_event(ccw, &e) && e.type == K2_EV_KNOB && e.index == 7 && e.value == -63, "knob 8, 63 steps back");
    CHECK(!k2m_map_event(none, &e), "a relative 64 is no movement");
    static const uint8_t touch[4] = {0x0B, 0xB0, 29, 127}, wheel[4] = {0x0B, 0xB0, 15, 63}, pedal[4] = {0x0B, 0xB0, 11, 127};
    CHECK(k2m_map_event(touch, &e) && e.type == K2_EV_TOUCH && e.index == 5 && e.value == 1, "knob 6 touched");
    CHECK(k2m_map_event(wheel, &e) && e.type == K2_EV_WHEEL && e.value == -1, "the wheel one click left");
    CHECK(k2m_map_event(pedal, &e) && e.type == K2_EV_ANALOG && e.index == 2 && e.value == 4095, "PEDAL 1 at the top is 4095");
    /* not a control's message */
    static const uint8_t din[4] = {0x1B, 0xB0, 86, 127}, ch2[4] = {0x0B, 0xB1, 86, 127}, low[4] = {0x0B, 0xB0, 84, 127},
                         cc[4] = {0x0B, 0xB0, 7, 100}, bend[4] = {0x0E, 0xE0, 0, 64}, sysex[4] = {0x04, 0xF0, 0x7D, 1};
    CHECK(!k2m_map_event(din, &e), "Play's CC on the DIN port");
    CHECK(!k2m_map_event(ch2, &e), "Play's CC on channel 2");
    CHECK(!k2m_map_event(low, &e), "CC 84, below the transport's");
    CHECK(!k2m_map_event(cc, &e), "a controller the map does not use");
    CHECK(!k2m_map_event(bend, &e) && !k2m_map_event(sysex, &e), "pitch bend and SysEx");
    /* make: what fw-B sends */
    uint8_t ev[4];
    k2_event in = {K2_EV_KNOB, 0, 150};
    CHECK(k2m_map_make(&in, ev) && ev[0] == 0x0B && ev[1] == 0xB0 && ev[2] == 16 && ev[3] == 127, "150 steps make one message of 63");
    in = (k2_event){K2_EV_BUTTON, 1, 1};
    CHECK(!k2m_map_make(&in, ev), "bit 1 has no button");
    in = (k2_event){K2_EV_BUTTON, 19, 0};
    CHECK(k2m_map_make(&in, ev) && ev[0] == 0x0B && ev[1] == 0xB0 && ev[2] == 102 && ev[3] == 0, "S1 released is CC 102 at 0");
    in = (k2_event){K2_EV_BUTTON, 14, 1};
    CHECK(k2m_map_make(&in, ev) && ev[2] == 86 && ev[3] == 127, "Play pressed is CC 86 at 127");

    /* B3's LEDs: each LED's CC is its own control's, from kore2.h's LED tables */
    int led_cc[K2_NUM_LEDS];
    for (int i = 0; i < K2_NUM_LEDS; i++)
        led_cc[i] = -1;
    for (int bit = 0; bit < 16; bit++)
        led_cc[k2_button_led[bit]] = bit == 1 ? K2M_CC_BACKLIGHT : bit == 7 ? K2M_CC_WHEEL : k2m_cc_button[bit];
    for (int k = 0; k < K2_NUM_KNOBS; k++) {
        led_cc[k2_ring_led[k]] = K2M_CC_KNOB + k;
        /* knob k's softkey: the button whose name is S(k+1) */
        for (int bit = 16; bit < 24; bit++)
            if (k2m_button_name[bit][1] - '1' == k)
                led_cc[k2_softkey_led[k]] = k2m_cc_button[bit];
    }
    CHECK(k2_button_led[1] == K2_LED_BACKLIGHT, "IO bit 1's LED is the backlight");
    for (int i = 0; i < K2_NUM_LEDS; i++) {
        CHECK(led_cc[i] >= 0 && k2m_led_cc[i] == led_cc[i], "LED %d: CC %d, the tables say %d", i, k2m_led_cc[i], led_cc[i]);
        CHECK(k2m_cc_led(k2m_led_cc[i]) == i, "CC %d is LED %d, not %d (used twice?)", k2m_led_cc[i], k2m_cc_led(k2m_led_cc[i]), i);
    }
    CHECK(k2m_cc_led(24) == -1 && k2m_cc_led(64) == -1 && k2m_cc_led(90) == -1, "touch, jack and spare CCs set no LED");
    CHECK(k2m_led_make(21, 63, ev) && ev[0] == 0x0B && ev[1] == 0xB0 && ev[2] == 86 && ev[3] == 127, "Play's LED full is CC 86 at 127");
    CHECK(k2m_led_make(30, 0, ev) && ev[2] == K2M_CC_BACKLIGHT && ev[3] == 0, "the backlight off");
    CHECK(k2m_led_make(10, 32, ev) && ev[2] == 16 && ev[3] == 64 && !k2m_led_make(32, 1, ev), "knob 1's ring at 32; LED 32");
    for (int v = 0; v <= 63; v++) /* the firmware takes value / 2 */
        CHECK(k2m_led_make(0, v, ev) && ev[3] >> 1 == v, "brightness %d made %d", v, ev[3]);
    /* B4's display SysEx */
    uint8_t sx[200], cols[128];
    for (int i = 0; i < 128; i++)
        cols[i] = (uint8_t)(i * 37 + 11);
    int len = k2m_lcd_pixels(3, 0, cols, 128, sx, sizeof sx);
    CHECK(len == K2M_LCD_PAGE_SYSEX && sx[0] == 0xF0 && sx[1] == 0x7D && sx[2] == 0x4B && sx[3] == 0x32 && sx[4] == 1 && sx[5] == 3 &&
              sx[6] == 0 && sx[len - 1] == 0xF7,
          "a page: %d bytes", len);
    int bad7 = 0, k = 7, back = 0;
    for (int i = 0; i < len - 1; i++)
        bad7 += i > 0 && sx[i] > 0x7F;
    for (int i = 0; i < 128; i += 7) { /* unpack, as the firmware does */
        uint8_t msbs = sx[k++];
        for (int j = 0; j < 7 && i + j < 128; j++)
            back += (uint8_t)(sx[k++] | ((msbs >> j) & 1) << 7) == cols[i + j];
    }
    CHECK(!bad7 && back == 128, "a page: %d data bytes over 7 bits, %d of 128 back", bad7, back);
    CHECK(k2m_lcd_pixels(8, 0, cols, 1, sx, sizeof sx) < 0 && k2m_lcd_pixels(0, 128, cols, 1, sx, sizeof sx) < 0 &&
              k2m_lcd_pixels(0, 0, cols, 128, sx, 100) < 0,
          "pixels out of range or too long for the buffer");
    len = k2m_lcd_text(2, 6, 1, "Hi", sx, sizeof sx);
    CHECK(len == 11 && sx[4] == 2 && sx[5] == 2 && sx[6] == 6 && sx[7] == 1 && sx[8] == 'H' && sx[9] == 'i' && sx[10] == 0xF7, "text: %d", len);
    CHECK(k2m_lcd_text(7, 0, 1, "X", sx, sizeof sx) < 0, "big text on the last page");
    CHECK(k2m_lcd_cmd(K2M_LCD_CONTRAST, 20, sx, sizeof sx) == 7 && sx[4] == 4 && sx[5] == 20 && sx[6] == 0xF7, "contrast");
    CHECK(k2m_lcd_cmd(K2M_LCD_CONTRAST, 64, sx, sizeof sx) < 0 && k2m_lcd_cmd(9, 0, sx, sizeof sx) < 0, "contrast 64, command 9");
    CHECK(k2m_lcd_cmd(K2M_LCD_LOCAL, 0, sx, sizeof sx) == 6 && sx[4] == 5 && sx[5] == 0xF7, "back to the view");
    printf("test_map: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
