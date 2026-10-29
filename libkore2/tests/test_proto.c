/* Unit tests for the pure protocol layer. No device, no libusb. */
#include "kore2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void test_info(void)
{
    /* Reply measured on a real unit (stock v8), FIRMWARE_NOTES.md 3.3. */
    const uint8_t r[15] = {0x01, 0x08, 0x00, 0x02, 0x08, 0x03, 0x20, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02};
    k2_info i;
    CHECK(k2_parse_info(r, 15, &i) == 0);
    CHECK(i.fw_version == 8 && i.hw_subtype == 2 && i.num_erp == 8);
    CHECK(i.num_analog_in == 3 && i.num_digital_in == 32);
    CHECK(i.num_midi_out == 1 && i.num_midi_in == 1 && i.data_alignment == 2);
    CHECK(k2_parse_info(r, 14, &i) != 0);
}

static void test_builders(void)
{
    uint8_t b[64], led[K2_NUM_LEDS] = {0}, touch[K2_NUM_KNOBS] = {0, 0x6e};
    CHECK(k2_cmd_get_info(b) == 1 && b[0] == 0x01);
    CHECK(k2_cmd_auto_msg(b, 0xff, 2, 5) == 4 && !memcmp(b, "\x0b\xff\x02\x05", 4));
    led[30] = 200;
    CHECK(k2_cmd_leds(b, led) == 33 && b[0] == 0x0c && b[1 + 30] == 63);
    CHECK(k2_cmd_config(b, touch) == 33 && b[1] == 1 && b[2] == 0x6e && b[9] == 2);
}

static void test_led_map(void)
{
    int seen[K2_NUM_LEDS] = {0};
    for (int i = 0; i < 8; i++) { seen[k2_ring_led[i]]++; seen[k2_softkey_led[i]]++; }
    for (int i = 0; i < 16; i++) seen[k2_button_led[i]]++;
    for (int i = 0; i < K2_NUM_LEDS; i++) CHECK(seen[i] == 1); /* a permutation of 0..31 */
    k2_leds l;
    k2_leds_clear(&l);
    k2_leds_set_backlight(&l, 63);
    k2_leds_set_ring(&l, 0, 10);
    CHECK(l.v[30] == 63 && l.v[10] == 10);
}

static void test_io_events(void)
{
    k2_state s;
    k2_event ev[16];
    k2_state_init(&s);
    uint8_t r[8] = {K2_CMD_READ_IO, 0, 0, 0, 0, 100, 0, 0};
    CHECK(k2_state_feed(&s, r, 8, ev, 16) == 0); /* first report: baseline */
    r[1] = 0x04; /* bit 2 */
    r[3] = 0x80; /* softkey bit 23 */
    r[4] = 0x02; /* touch bit 1 (byte 3 = r[4]) */
    r[5] = 103;  /* wheel +3 */
    int n = k2_state_feed(&s, r, 8, ev, 16);
    CHECK(n == 4);
    int btn = 0, touch = 0, wheel = 0;
    for (int i = 0; i < n; i++) {
        if (ev[i].type == K2_EV_BUTTON && ev[i].index == 2 && ev[i].value == 1) btn++;
        if (ev[i].type == K2_EV_BUTTON && ev[i].index == 23 && ev[i].value == 1) btn++;
        if (ev[i].type == K2_EV_TOUCH && ev[i].index == 1) touch++;
        if (ev[i].type == K2_EV_WHEEL && ev[i].value == -3) wheel++;
    }
    CHECK(btn == 2 && touch == 1 && wheel == 1);
    r[5] = 2; /* wrap: 103 -> 2 is +155 -> wraps to -101... delta = 2-103 = -101 */
    n = k2_state_feed(&s, r, 8, ev, 16);
    CHECK(n == 1 && ev[0].type == K2_EV_WHEEL && ev[0].value == 101);
    r[5] = 250; /* 2 -> 250: +248 wraps to -8, reported negated = 8 */
    n = k2_state_feed(&s, r, 8, ev, 16);
    CHECK(n == 1 && ev[0].value == 8);
}

static void test_analog(void)
{
    k2_state s;
    k2_event ev[8];
    k2_state_init(&s);
    uint8_t r[10] = {K2_CMD_READ_ANALOG, 0x0f, 0xff, 0, 0, 0, 0, 0, 0, 0};
    CHECK(k2_state_feed(&s, r, 10, ev, 8) == 4); /* first report: all four items */
    CHECK(ev[0].index == 0 && ev[0].value == 4095);
    CHECK(k2_state_feed(&s, r, 10, ev, 8) == 0);
}

static void test_knob_decode_parity(void)
{
    /* Values from tools/knob_model.py decode(). */
    static const struct { int a, b; double v; } t[] = {
        {7, 5, 0.771818182}, {100, 200, 0.186875}, {250, 10, 0.719090909}, {0, 0, 0.762727273},
        {130, 130, 0.750909091}, {268, 0, 0.737272727}, {40, 230, 0.153465909}, {180, 90, 0.633011364}};
    for (size_t i = 0; i < sizeof t / sizeof *t; i++)
        CHECK(fabs(k2_knob_decode(t[i].a, t[i].b) - t[i].v) < 1e-8);
}

static int tri(double x)
{
    const double R = 275, L = -7, H = 268;
    x = fmod(x, 2 * R);
    if (x < 0) x += 2 * R;
    int v = (int)lround(x <= R ? L + x : H - (x - R));
    return v < 0 ? 0 : v > 255 ? 255 : v; /* raw bytes saturate */
}

static void test_knob_motion(void)
{
    k2_knob k;
    /* Noise only: +-2 counts around a fixed position reports (almost) nothing. */
    k2_knob_init(&k);
    srand(1);
    int a0 = tri(100), b0 = tri(100 + 137.5), moved = 0;
    k2_knob_update(&k, a0, b0);
    for (int i = 0; i < 2000; i++)
        moved += k2_knob_update(&k, a0 + rand() % 5 - 2, b0 + rand() % 5 - 2) != 0;
    CHECK(moved < 40);
    /* One full turn in steps of 3 counts of the underlying phase. */
    k2_knob_init(&k);
    long total = 0;
    for (int ph = 0; ph <= 2 * 275; ph += 3)
        total += k2_knob_update(&k, tri(ph), tri(ph + 137.5));
    printf("  one turn: %ld steps (expect about +-400)\n", total);
    CHECK(labs(total) > 350 && labs(total) < 450);
    /* A reversed turn gives the opposite sign. */
    long rev = 0;
    for (int ph = 2 * 275; ph >= 0; ph -= 3)
        rev += k2_knob_update(&k, tri(ph), tri(ph + 137.5));
    CHECK(rev * total < 0);
}

struct cap { int n; uint8_t pkt[256][40]; size_t len[256]; unsigned delays; };
static int cap_send(void *c, const uint8_t *p, size_t n)
{
    struct cap *k = c;
    if (k->n < 256) { memcpy(k->pkt[k->n], p, n); k->len[k->n] = n; }
    k->n++;
    return (int)n;
}
static void cap_delay(void *c, unsigned ms) { ((struct cap *)c)->delays += ms; }

static void test_lcd(void)
{
    static struct cap c;
    k2_lcd l;
    uint8_t fb[K2_LCD_BYTES] = {0};
    k2_lcd_setup(&l, cap_send, cap_delay, &c);
    CHECK(k2_lcd_init(&l, 45, 0) >= 0);
    CHECK(c.n == 13 && c.delays == 200); /* E2 A1 C8 A2 2C 2E 2F 27 81xx A6 88 EF AF */
    CHECK(!memcmp(c.pkt[8], "\x08\x00\x02\x81\x2d", 5));
    c.n = 0;
    CHECK(k2_lcd_blit(&l, fb) >= 0);
    CHECK(c.n == 8 * 4 * 3); /* first blit sends everything */
    CHECK(!memcmp(c.pkt[0], "\x08\x00\x01\xb0", 4));
    CHECK(!memcmp(c.pkt[1], "\x08\x00\x02\x10\x04", 5)); /* column 4 */
    CHECK(c.pkt[2][1] == 1 && c.pkt[2][2] == 32);
    c.n = 0;
    CHECK(k2_lcd_blit(&l, fb) >= 0 && c.n == 0); /* unchanged: nothing sent */
    fb[2 * 128 + 70] = 0xff; /* page 2, chunk 2 (cols 64..95) */
    CHECK(k2_lcd_blit(&l, fb) >= 0 && c.n == 3);
    CHECK(!memcmp(c.pkt[0], "\x08\x00\x01\xb2", 4));
    CHECK(!memcmp(c.pkt[1], "\x08\x00\x02\x14\x04", 5)); /* col 68 = 0x44 */
}

int main(void)
{
    test_info();
    test_builders();
    test_led_map();
    test_io_events();
    test_analog();
    test_knob_decode_parity();
    test_knob_motion();
    test_lcd();
    puts(fails ? "FAILED" : "all tests passed");
    return fails != 0;
}
