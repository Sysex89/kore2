/* Device-free test of fw-B's map (kore2_map.c): the table written out once
 * more here, by the names printed on the panel, so that a change to it is a
 * change made on purpose in both places; and the decode of what is not a
 * control's message. midi/tests/test_panel.c holds the firmware's copy to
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
        int note;
    } want[] = {{"S1", 36}, {"S2", 37}, {"S3", 38}, {"S4", 39}, {"S5", 40}, {"S6", 41}, {"S7", 42}, {"S8", 43},
                {"Control", 44}, {"Sound", 45}, {"F1", 46}, {"F2", 47}, {"Enter", 48}, {"Esc", 49}, {"Up", 50},
                {"Down", 51}, {"Left", 52}, {"Right", 53}, {"Stop", 54}, {"Play", 55}, {"Rec", 56}, {"Listen", 57}};
    int n = 0;
    for (int bit = 0; bit < 24; bit++) {
        if (!k2m_button_name[bit]) {
            CHECK(k2m_note[bit] == K2M_NOTE_NONE && (bit == 1 || bit == 7), "bit %d has no name and note %d", bit, k2m_note[bit]);
            continue;
        }
        int found = 0;
        for (size_t i = 0; i < sizeof want / sizeof *want; i++)
            if (!strcmp(want[i].name, k2m_button_name[bit])) {
                CHECK(k2m_note[bit] == want[i].note, "%s is note %d, not %d", want[i].name, k2m_note[bit], want[i].note);
                CHECK(k2m_note_bit(want[i].note) == bit, "note %d is bit %d, not %d", want[i].note, k2m_note_bit(want[i].note), bit);
                found = 1;
            }
        CHECK(found, "bit %d's name %s is not on the panel", bit, k2m_button_name[bit]);
        n++;
    }
    CHECK(n == 22, "%d buttons", n);
    CHECK(k2m_cc_analog[0] == 64 && k2m_cc_analog[1] == 66 && k2m_cc_analog[2] == 11 && k2m_cc_analog[3] == 4, "the jacks' controllers");
    CHECK(K2M_CC_KNOB == 16 && K2M_CC_TOUCH == 24 && K2M_CC_WHEEL == 15, "the knobs', touches' and wheel's controllers");

    k2_event e;
    static const uint8_t press[4] = {0x09, 0x90, 55, 127}, release[4] = {0x08, 0x80, 55, 0}, zero_vel[4] = {0x09, 0x90, 55, 0};
    CHECK(k2m_map_event(press, &e) && e.type == K2_EV_BUTTON && e.index == 14 && e.value == 1, "Play pressed");
    CHECK(k2m_map_event(release, &e) && e.type == K2_EV_BUTTON && e.index == 14 && e.value == 0, "Play released");
    CHECK(k2m_map_event(zero_vel, &e) && e.value == 0, "a note on with velocity 0 is a release");
    static const uint8_t cw[4] = {0x0B, 0xB0, 18, 67}, ccw[4] = {0x0B, 0xB0, 23, 1}, none[4] = {0x0B, 0xB0, 18, 64};
    CHECK(k2m_map_event(cw, &e) && e.type == K2_EV_KNOB && e.index == 2 && e.value == 3, "knob 3, three steps clockwise");
    CHECK(k2m_map_event(ccw, &e) && e.type == K2_EV_KNOB && e.index == 7 && e.value == -63, "knob 8, 63 steps back");
    CHECK(!k2m_map_event(none, &e), "a relative 64 is no movement");
    static const uint8_t touch[4] = {0x0B, 0xB0, 29, 127}, wheel[4] = {0x0B, 0xB0, 15, 63}, pedal[4] = {0x0B, 0xB0, 11, 127};
    CHECK(k2m_map_event(touch, &e) && e.type == K2_EV_TOUCH && e.index == 5 && e.value == 1, "knob 6 touched");
    CHECK(k2m_map_event(wheel, &e) && e.type == K2_EV_WHEEL && e.value == -1, "the wheel one click left");
    CHECK(k2m_map_event(pedal, &e) && e.type == K2_EV_ANALOG && e.index == 2 && e.value == 4095, "PEDAL 1 at the top is 4095");
    /* not a control's message */
    static const uint8_t din[4] = {0x19, 0x90, 55, 127}, ch2[4] = {0x09, 0x91, 55, 127}, low[4] = {0x09, 0x90, 35, 127},
                         cc[4] = {0x0B, 0xB0, 7, 100}, bend[4] = {0x0E, 0xE0, 0, 64}, sysex[4] = {0x04, 0xF0, 0x7D, 1};
    CHECK(!k2m_map_event(din, &e), "a note on the DIN port");
    CHECK(!k2m_map_event(ch2, &e), "a note on channel 2");
    CHECK(!k2m_map_event(low, &e), "a note below the buttons");
    CHECK(!k2m_map_event(cc, &e), "a controller the map does not use");
    CHECK(!k2m_map_event(bend, &e) && !k2m_map_event(sysex, &e), "pitch bend and SysEx");
    /* make: what fw-B sends */
    uint8_t ev[4];
    k2_event in = {K2_EV_KNOB, 0, 150};
    CHECK(k2m_map_make(&in, ev) && ev[0] == 0x0B && ev[1] == 0xB0 && ev[2] == 16 && ev[3] == 127, "150 steps make one message of 63");
    in = (k2_event){K2_EV_BUTTON, 1, 1};
    CHECK(!k2m_map_make(&in, ev), "bit 1 has no button");
    in = (k2_event){K2_EV_BUTTON, 19, 0};
    CHECK(k2m_map_make(&in, ev) && ev[0] == 0x08 && ev[1] == 0x80 && ev[2] == 36 && ev[3] == 0, "S1 released is a note off");
    printf("test_map: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
