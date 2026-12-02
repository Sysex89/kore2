/*
 * Host tests for B3: firmware/common/leds.c and the I2C write, with B3's main-loop
 * pass (tests/fixtures/b3_pass.c, B3's main loop from the tag research-2026-12), under gcc against
 * the mock register file. tests/model.h plays the USB core, tests/psoc.h the
 * I2C controller and the PSoCs, which now keep what is written to them.
 *
 * The oracles: libkore2's LED tables (kore2.h, confirmed LED by LED on the
 * unit, FIRMWARE_NOTES 10.16) and map (kore2_midi.h) for which CC sets which
 * LED; M4's animation arithmetic (FIRMWARE_NOTES 10.15), written out again
 * here, for the startup sweep, and the 137 passes it took on the unit.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "i2c.h"
#include "kore2_midi.h"
#include "leds.h"
#include "map.h"
#include "panel.h"
#include "umidi.h"
#include "usb.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            if (fails < 40) {                                                                                          \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                            \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

#include "model.h"

void b3_pass(void);

/* ---- the UART: bytes sent are kept; nothing comes in ---- */
static uint8_t wire[256];
static int wire_n, leaving = -1;

void host_uart_tx(uint8_t b)
{
    leaving = b;
    if (wire_n < (int)sizeof wire)
        wire[wire_n] = b;
    wire_n++;
}

void host_uart_kick(void) { din_isr(); }

static void uart_tick(void)
{
    if (leaving < 0)
        return;
    leaving = -1;
    SCON0 |= SCON0_TI;
    din_isr();
}

#include "psoc.h"

#define A_LED_LO 0x25
#define A_LED_HI 0x26

static double th_acc;

static void psoc_io(void)
{
    IOC |= PC3;
    panel_isr0();
}

/* The host's events, raw. */
static uint8_t got[4096][4];
static int got_n;

static void host_read(void)
{
    while (host_take())
        ;
    for (int i = 0; i + 4 <= in_taken_bytes && got_n < 4096; i += 4)
        memcpy(got[got_n++], taken + i, 4);
    in_taken_bytes = 0;
}

static void pump(void)
{
    b3_pass();
    uart_tick();
    host_read();
}

/* `ms` milliseconds, a pass every 250 us. */
static void run_ms(double ms)
{
    for (int i = 0; i < (int)(ms * 4 + 0.5); i++) {
        th_acc += 0.25 / 0.128;
        TH0 = (uint8_t)(long)th_acc;
        pump();
    }
}

/* The start, in main()'s order. */
static void boot_only(const uint8_t io[7], int configured)
{
    reset_model();
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    memset(fx2_xdata + 0x3000, 0, 0x1000);
    memset(&m, 0, sizeof m);
    m.irq_at = -1;
    m.nacked_at = -1;
    memset(slave, 0, sizeof slave);
    memset(present, 0, sizeof present);
    present[A_ERP] = present[A_IO] = present[A_ANALOG] = present[A_LED_LO] = present[A_LED_HI] = 1;
    if (io)
        memcpy(slave[A_IO], io, 7);
    memset(led_state, 0xEE, sizeof led_state); /* not written yet */
    touch_cfg_n = 0;
    wn = 0;
    IOA = 0x03;
    leaving = -1;
    wire_n = 0;
    got_n = 0;
    th_acc = 0;
    usb_config = 0;
    debug_boot('3');
    panel_debug_boot();
    leds_debug_boot();
    umidi_init();
    din_init();
    CHECK(DBGL.boot_cfg == 0xFF, "the config status before the write: %02x", DBGL.boot_cfg);
    leds_boot_config();
    CHECK(m.reads[A_IO] == 0 && wn == 1, "the touch config is not the first I2C transfer");
    panel_init();
    leds_init();
    if (configured) {
        setup(0x00, 9, 1, 0);
        CHECK(usb_config == 1, "not configured");
    }
    in_taken_bytes = 0;
}

/* The start and the whole animation. Returns its passes. */
static int boot(int configured)
{
    boot_only(NULL, configured);
    int n = 0;
    while (!(DBGL.flags & LEDS_ANIM_DONE) && n < 1000) {
        pump();
        n++;
    }
    pump(); /* the panel's LEDs after it */
    return n;
}

static void host_cc(int cable, int status, int cc, int value)
{
    const uint8_t ev[4] = {(uint8_t)(cable << 4 | 0xB), (uint8_t)status, (uint8_t)cc, (uint8_t)value};
    host_send(ev, 4);
}

/* What every LED shows with nothing held and nothing from the host. */
static int at_rest(void)
{
    for (int i = 0; i < 32; i++)
        if (led_state[i] != ((i == 25 || i == 30) ? 63 : 0))
            return 0;
    return 1;
}

/* ---- 1. the tables, against libkore2 ---- */
static void test_tables(void)
{
    for (int i = 0; i < 32; i++) {
        int cc = k2m_led_cc[i], want;
        CHECK(map_led_cc[i] == cc, "LED %d: CC %d in the firmware, %d in libkore2", i, map_led_cc[i], cc);
        if (cc == K2M_CC_WHEEL || cc == K2M_CC_BACKLIGHT)
            want = LOCAL_ON;
        else if (cc >= K2M_CC_KNOB && cc < K2M_CC_KNOB + 8)
            want = LOCAL_TOUCH | k2_touch_bit[cc - K2M_CC_KNOB];
        else
            want = k2m_button_bit(cc);
        CHECK(want >= 0 && map_led_local[i] == want, "LED %d follows %02x, should follow %02x", i, map_led_local[i], want);
    }
    CHECK(MAP_CC_BACKLIGHT == K2M_CC_BACKLIGHT, "the backlight's CC");
}

/* ---- 2. the start: the touch config, the sweep, then the panel's LEDs ---- */
static int anim_ref(int phase, int step_i) /* M4's arithmetic, FIRMWARE_NOTES 10.15 */
{
    int t = phase - 16 * step_i;
    if (t > 64)
        t = 128 - t;
    return t < 0 ? 0 : t;
}

static void test_start(void)
{
    static const int8_t steps[10][4] = {
        {8, 10, 9, 11}, {12, 14, 13, 15}, {0, 2, 1, 3}, {4, 6, 5, 7}, {-1, -1, 18, 23},
        {30, 16, 20, 21}, {-1, -1, 22, 19}, {26, 27, 24, 17}, {25, -1, -1, -1}, {31, 28, 29, -1},
    };
    boot_only(NULL, 1);
    CHECK(touch_cfg_n == 9 && wlog[0].addr7 == A_IO && wlog[0].len == 10 && DBGL.boot_cfg == I2C_OK,
          "the touch config: %d bytes to %02x", wlog[0].len, wlog[0].addr7);
    int cfg_ok = 1;
    for (int i = 0; i < 8; i++)
        cfg_ok &= touch_cfg[i] == 0x6E;
    CHECK(cfg_ok && touch_cfg[8] == 0x02, "the touch config's bytes (10, eight 6e, 02)");
    CHECK(DBG.version == LEDS_DEBUG_VERSION && !memcmp((const char *)DBG.magic, "K2B3", 4), "debug block: version %d", DBG.version);

    int phase = 0, passes = 0, bad = 0, peak = 0, wrong_writes = 0;
    while (!(DBGL.flags & LEDS_ANIM_DONE) && passes < 1000) {
        int w0 = wn;
        pump();
        passes++;
        if (wn - w0 != 2 || wlog[w0].addr7 != A_LED_LO || wlog[w0 + 1].addr7 != A_LED_HI || wlog[w0].len != 17 ||
            wlog[w0 + 1].len != 17 || wlog[w0].b[0] != 0x20 || wlog[w0 + 1].b[0] != 0x20)
            wrong_writes++;
        for (int s = 0; s < 10; s++)
            for (int j = 0; j < 4; j++)
                if (steps[s][j] >= 0) {
                    int v = led_state[steps[s][j]];
                    if (v != anim_ref(phase, s))
                        bad++;
                    if (v > peak)
                        peak = v;
                }
        phase += 2;
    }
    CHECK(passes == 137, "the sweep took %d passes (137 on the unit under M4)", passes);
    CHECK(bad == 0 && wrong_writes == 0 && peak == 64, "the sweep: %d wrong LEDs, %d wrong passes, peak %d", bad, wrong_writes, peak);
    CHECK(DBGL.anim_passes == 137 && !(DBGL.flags & LEDS_ANIM_SLOW), "debug: %d passes, flags %02x", DBGL.anim_passes, DBGL.flags);
    int w0 = wn;
    pump();
    CHECK(at_rest() && wn == w0 + 1 && wlog[w0].addr7 == A_LED_HI, "after the sweep: the backlight and the wheel's LED, one write");
    pump();
    pump();
    CHECK(wn == w0 + 1, "writes with nothing changed: %d", wn - w0 - 1);
    CHECK(DBGL.writes == 1 + 2 * 137 + 1 && DBGL.write_errors == 0, "debug: %d writes, %d failed", DBGL.writes, DBGL.write_errors);
    for (int i = 0; i < 32; i++)
        CHECK(DBGL.led[i] == led_state[i], "debug block LED %d: %d, the PSoC has %d", i, DBGL.led[i], led_state[i]);

    /* S5 held at the start: half speed (v8 0x0E95) */
    static const uint8_t s5[7] = {0, 0, 0x10, 0, 0, 0, 0};
    boot_only(s5, 1);
    int n = 0;
    while (!(DBGL.flags & LEDS_ANIM_DONE) && n < 1000) {
        pump();
        n++;
    }
    CHECK(n == 273 && (DBGL.flags & LEDS_ANIM_SLOW), "S5 held: %d passes", n);
    /* and S5's own LED (11) lit once the sweep is over, since it is held */
    pump();
    CHECK(led_state[11] == 63, "S5 held after the sweep: its LED at %d", led_state[11]);
}

/* ---- 3. the panel's LEDs: held buttons and touched knobs, with no host ---- */
static void test_local(void)
{
    boot(0); /* not even configured: the LEDs need no host */
    slave[A_IO][1] = 0x40; /* Play */
    psoc_io();
    pump();
    CHECK(led_state[21] == 63, "Play held: its LED at %d", led_state[21]);
    slave[A_IO][1] = 0;
    psoc_io();
    run_ms(19);
    CHECK(led_state[21] == 63, "Play let go, inside the debounce: %d", led_state[21]);
    run_ms(3);
    CHECK(led_state[21] == 0 && at_rest(), "Play let go: %d", led_state[21]);

    /* each button's LED, one at a time */
    for (int bit = 0; bit < 24; bit++) {
        if (k2m_cc_button[bit] == K2M_CC_NONE)
            continue;
        int led = k2m_cc_led(k2m_cc_button[bit]);
        memset(slave[A_IO], 0, 3);
        slave[A_IO][bit / 8] = (uint8_t)(1 << (bit % 8));
        psoc_io();
        pump();
        pump();
        int lit = 0;
        for (int i = 0; i < 32; i++)
            lit += led_state[i] && i != 25 && i != 30;
        CHECK(led >= 0 && led_state[led] == 63 && lit == 1, "%s held: its LED %d at %d, %d lit", k2m_button_name[bit], led,
              led >= 0 ? led_state[led] : -1, lit);
        slave[A_IO][bit / 8] = 0;
        psoc_io();
        run_ms(25);
        CHECK(at_rest(), "%s let go: not all dark", k2m_button_name[bit]);
    }
    /* each knob's ring while it is touched */
    for (int k = 0; k < 8; k++) {
        slave[A_IO][3] = (uint8_t)(1 << k2_touch_bit[k]);
        psoc_io();
        pump();
        pump();
        CHECK(led_state[k2_ring_led[k]] == 63, "knob %d touched: ring LED %d at %d", k + 1, k2_ring_led[k], led_state[k2_ring_led[k]]);
        slave[A_IO][3] = 0;
        psoc_io();
        pump();
        pump();
        CHECK(at_rest(), "knob %d let go: not all dark", k + 1);
    }
}

/* ---- 4. the host's LEDs ---- */
static void test_host(void)
{
    boot(1);
    int w0 = wn;
    host_cc(0, 0xB0, 86, 127); /* Play's CC */
    pump();
    CHECK(led_state[21] == 63 && DBGL.from_host == 1 && (DBGL.owned[2] & 0x20), "CC 86 127: Play's LED at %d", led_state[21]);
    CHECK(wn == w0 + 1 && wlog[w0].addr7 == A_LED_HI, "one write for one LED: %d", wn - w0);
    /* held and let go: the host's value holds */
    slave[A_IO][1] = 0x40;
    psoc_io();
    pump();
    slave[A_IO][1] = 0;
    psoc_io();
    run_ms(25);
    CHECK(led_state[21] == 63, "Play pressed and let go under the host: %d", led_state[21]);
    CHECK(got_n == 2 && got[0][2] == 86 && got[0][3] == 127 && got[1][3] == 0, "Play still sends its CC: %d events", got_n);
    host_cc(0, 0xB0, 86, 0);
    pump();
    slave[A_IO][1] = 0x40;
    psoc_io();
    pump();
    pump();
    CHECK(led_state[21] == 0, "the host set it dark, and a press leaves it dark: %d", led_state[21]);
    slave[A_IO][1] = 0;
    psoc_io();
    run_ms(25);
    /* a ring, the wheel's LED, the backlight; the value is halved */
    host_cc(0, 0xB0, 16, 64);
    host_cc(0, 0xB0, 15, 11);
    host_cc(0, 0xB0, 89, 0);
    pump();
    pump();
    CHECK(led_state[10] == 32 && led_state[25] == 5 && led_state[30] == 0, "ring %d, wheel %d, backlight %d", led_state[10],
          led_state[25], led_state[30]);
    slave[A_IO][3] = (uint8_t)(1 << k2_touch_bit[0]);
    psoc_io();
    pump();
    pump();
    CHECK(led_state[10] == 32, "knob 1 touched under the host: ring at %d", led_state[10]);
    /* the others still follow the panel */
    slave[A_IO][2] = 0x08; /* S1 */
    psoc_io();
    pump();
    pump();
    CHECK(led_state[8] == 63, "S1, not set by the host, lights when held: %d", led_state[8]);
    slave[A_IO][2] = 0;
    slave[A_IO][3] = 0;
    psoc_io();
    run_ms(25);
    CHECK(led_state[8] == 0, "S1 let go");

    /* what sets no LED: a note, a touch's CC, another channel, an unused CC, a jack's CC */
    uint8_t before[32];
    memcpy(before, led_state, 32);
    int ign = DBGL.ignored, fh = DBGL.from_host, fp = DBGP.from_host;
    const uint8_t note[4] = {0x09, 0x90, 60, 127};
    host_send(note, 4);
    host_cc(0, 0xB0, 24, 127);
    host_cc(0, 0xB1, 86, 127);
    host_cc(0, 0xB0, 90, 127);
    host_cc(0, 0xB0, 64, 127);
    w0 = wn;
    pump();
    pump();
    CHECK(!memcmp(before, led_state, 32) && wn == w0, "an event that sets no LED changed one");
    CHECK(DBGL.ignored == ign + 5 && DBGL.from_host == fh && DBGP.from_host == fp + 5, "counted: %d ignored, %d set", DBGL.ignored - ign,
          DBGL.from_host - fh);
    /* Play's CC on the DIN port goes out of MIDI OUT, not to the LEDs */
    wire_n = 0;
    host_cc(1, 0xB0, 86, 127);
    for (int i = 0; i < 10; i++)
        pump();
    CHECK(wire_n == 3 && wire[0] == 0xB0 && wire[1] == 86 && wire[2] == 127 && led_state[21] == 0, "the DIN port: %d bytes, Play's LED %d",
          wire_n, led_state[21]);

    /* every LED in one packet: two writes */
    uint8_t pkt[128];
    for (int i = 0; i < 32; i++)
        k2m_led_make(i, 40, pkt + 4 * i);
    w0 = wn;
    host_send(pkt, sizeof pkt);
    for (int i = 0; i < 5; i++)
        pump();
    int all = 1;
    for (int i = 0; i < 32; i++)
        all &= led_state[i] == 40;
    CHECK(all && wn == w0 + 2, "32 LEDs in one packet: %d writes, all at 40: %d", wn - w0, all);
    CHECK(DBGL.owned[0] == 0xFF && DBGL.owned[1] == 0xFF && DBGL.owned[2] == 0xFF && DBGL.owned[3] == 0xFF, "the host owns them all");

    /* the host's CCs during the sweep take effect when it ends */
    boot_only(NULL, 1);
    host_cc(0, 0xB0, 102, 127); /* S1 */
    host_cc(0, 0xB0, 89, 20);   /* the backlight */
    for (int i = 0; i < 20; i++)
        pump();
    CHECK(!(DBGL.flags & LEDS_ANIM_DONE), "the sweep ended early");
    while (!(DBGL.flags & LEDS_ANIM_DONE))
        pump();
    pump(); /* one bank a pass */
    pump();
    CHECK(led_state[8] == 63 && led_state[30] == 10 && led_state[25] == 63, "after the sweep: S1 %d, backlight %d, wheel %d", led_state[8],
          led_state[30], led_state[25]);
}

/* ---- 5. failed writes ---- */
static void test_errors(void)
{
    boot(1);
    present[A_LED_LO] = 0; /* no answer */
    int w = DBGL.writes, e = DBGL.write_errors;
    host_cc(0, 0xB0, 104, 127); /* LED 0 */
    for (int i = 0; i < 10; i++)
        pump();
    CHECK(DBGL.writes == w + LEDS_WRITE_TRIES && DBGL.write_errors == e + LEDS_WRITE_TRIES && DBGL.write_last == I2C_NACK &&
              DBGL.write_bad == 0x4A,
          "a missing LED PSoC: %d writes, %d failed, last %d, address %02x", DBGL.writes - w, DBGL.write_errors - e, DBGL.write_last,
          DBGL.write_bad);
    present[A_LED_LO] = 1;
    for (int i = 0; i < 5; i++)
        pump();
    CHECK(DBGL.writes == w + LEDS_WRITE_TRIES, "it kept trying after giving up");
    host_cc(0, 0xB0, 104, 126);
    pump();
    CHECK(led_state[0] == 63 && DBGL.write_last == I2C_OK, "the next change goes through: %d", led_state[0]);
    /* a data byte NACKed */
    m.nack_data = 1;
    host_cc(0, 0xB0, 104, 0);
    pump();
    m.nack_data = 0;
    pump();
    CHECK(led_state[0] == 0 && DBGL.write_last == I2C_OK, "the retry after a data NACK: %d", led_state[0]);
    /* the bus dies: each write gives up after its bound; the controls still work */
    m.stuck = 1;
    host_cc(0, 0xB0, 86, 127);
    pump();
    CHECK(DBGL.write_last == I2C_TIMEOUT && m.polls >= (int)I2C_WAIT_POLLS && m.polls <= (int)I2C_WAIT_POLLS + 5, "a dead bus: last %d, %d polls",
          DBGL.write_last, m.polls);
    for (int i = 0; i < 5; i++)
        pump();
    m.stuck = 0;
    got_n = 0;
    slave[A_IO][2] = 0x08;
    psoc_io();
    pump();
    CHECK(got_n == 1 && got[0][2] == 102 && got[0][3] == 127, "S1 after the dead bus: %d events", got_n);
    /* the touch config refused at the start */
    boot_only(NULL, 1);
    present[A_IO] = 0;
    leds_boot_config();
    CHECK(DBGL.boot_cfg == I2C_NACK, "the touch config refused: status %d", DBGL.boot_cfg);
}

/* ---- 6. the debug block's layout ---- */
static void test_debug(void)
{
    CHECK(offsetof(struct fwb_debug_leds, writes) == 0x00 && offsetof(struct fwb_debug_leds, boot_cfg) == 0x05 &&
              offsetof(struct fwb_debug_leds, anim_passes) == 0x06 && offsetof(struct fwb_debug_leds, flags) == 0x08 &&
              offsetof(struct fwb_debug_leds, from_host) == 0x0A && offsetof(struct fwb_debug_leds, owned) == 0x0C &&
              offsetof(struct fwb_debug_leds, led) == 0x10 && sizeof(struct fwb_debug_leds) == LEDS_DEBUG_LEN,
          "the LEDs' part of the debug block moved");
    CHECK(LEDS_DEBUG_ADDR == PANEL_DEBUG_ADDR + PANEL_DEBUG_LEN && LEDS_DEBUG_ADDR + LEDS_DEBUG_LEN == 0x3F00,
          "the LEDs' part does not follow the panel's");
}

int main(void)
{
    test_tables();
    test_start();
    test_local();
    test_host();
    test_errors();
    test_debug();
    printf("test_leds: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
