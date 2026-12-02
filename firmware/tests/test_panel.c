/*
 * Host tests for the controls: firmware/common/panel.c, i2c.c and map.c with the
 * stored image's main-loop pass (stored/s1.c, B2's configuration), under gcc against
 * the mock register file. tests/model.h plays the USB core; this file plays
 * the I2C controller, the three panel PSoCs behind it with their interrupt
 * pins, the clock (TH0, 128 us a step) and the UART.
 *
 * The oracle is libkore2: the stock firmware sends the PSoC blocks to the
 * host raw and libkore2 decodes them (k2_state_feed_at); fw-B decodes them
 * itself and sends MIDI, which libkore2's map (k2m_map_event) turns back into
 * the same kind of event. So every capture of the tester's unit goes through
 * both, block by block at its recorded times, and the two event streams are
 * compared.
 *
 * Usage: test_panel CAPTURES_DIR
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "i2c.h"
#include "knob.h"
#include "kore2_midi.h"
#include "map.h"
#include "panel.h"
#include "umidi.h"
#include "usb.h"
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

void s1_pass(void);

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

/* ---- the panel, as the test moves it ---- */
static double th_acc; /* TH0 as a real number */

static void psoc_io(void)
{
    IOC |= PC3;
    panel_isr0();
}
static void psoc_analog(void)
{
    IOC &= (uint8_t)~PC3;
    panel_isr0();
}
/* the encoder PSoC has news: INT1, if a read has armed it (psoc.h) */
static void psoc_erp(void)
{
    if (!m.erp_armed || m.erp_dead)
        return;
    m.erp_armed = 0;
    panel_isr1();
}

/* The events the host has read, decoded by libkore2's map. */
#define EVMAX 20000
static k2_event got[EVMAX];
static uint8_t got_raw[EVMAX][4];
static int got_n, undecoded;

static void host_read(void)
{
    while (host_take())
        ;
    for (int i = 0; i + 4 <= in_taken_bytes; i += 4) {
        if (got_n == EVMAX)
            break;
        memcpy(got_raw[got_n], taken + i, 4);
        if (k2m_map_event(taken + i, &got[got_n]))
            got_n++;
        else
            undecoded++;
    }
    in_taken_bytes = 0;
}

/* One pass with the host reading. */
static void pump(void)
{
    s1_pass();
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

static uint8_t boot_io[7]; /* what the IO PSoC holds when the firmware starts */
/* What the encoder PSoC holds then: every knob at boot_turn, or boot_erp if
 * boot_erp_set. The firmware reads it at the start as its knobs' baseline. */
static double boot_turn[8] = {3.0, 3.0, 3.0, 3.0, 3.0, 3.0, 3.0, 3.0};
static uint8_t boot_erp[16];
static int boot_erp_set;

/* a knob's two wipers at `turn` turns: triangles a quarter turn apart */
static uint8_t tri(double x)
{
    x -= (long)x;
    double v = x < 0.5 ? x * 2 : 2 - x * 2;
    return (uint8_t)(v * 254 + 0.5);
}

static void set_knob(int k, double turn)
{
    slave[A_ERP][knob_pair[k][0]] = tri(turn);
    slave[A_ERP][knob_pair[k][1]] = tri(turn + 0.25);
}

static void boot(int configured)
{
    reset_model();
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    memset(fx2_xdata + 0x3000, 0, 0x1000);
    memset(&m, 0, sizeof m);
    m.irq_at = -1;
    m.nacked_at = -1;
    memset(slave, 0, sizeof slave);
    memset(present, 0, sizeof present);
    present[A_ERP] = present[A_IO] = present[A_ANALOG] = 1;
    memcpy(slave[A_IO], boot_io, 7);
    for (int k = 0; k < 8; k++)
        set_knob(k, boot_turn[k]);
    if (boot_erp_set)
        memcpy(slave[A_ERP], boot_erp, 16);
    IOA = 0x03; /* both interrupt pins high: nothing waiting */
    leaving = -1;
    wire_n = 0;
    got_n = undecoded = 0;
    th_acc = 0;
    usb_config = 0;
    debug_boot('8'); /* stored/s1.c's main */
    panel_debug_boot();
    umidi_init();
    din_init();
    panel_init();
    if (configured) {
        setup(0x00, 9, 1, 0);
        CHECK(usb_config == 1, "not configured");
    }
    in_taken_bytes = 0;
}

static int is(int i, k2_event_type t, int index, int value)
{
    return i < got_n && got[i].type == t && got[i].index == index && got[i].value == value;
}

/* ---- 1. the map: the firmware's tables against libkore2's ---- */
static void test_map(void)
{
    int seen[128] = {0}, buttons = 0;
    for (int bit = 0; bit < 24; bit++) {
        CHECK(map_cc_button[bit] == k2m_cc_button[bit], "IO bit %d: CC %d in the firmware, %d in libkore2", bit,
              map_cc_button[bit], k2m_cc_button[bit]);
        if (map_cc_button[bit] == MAP_NONE)
            continue;
        CHECK(map_cc_button[bit] < 120 && !seen[map_cc_button[bit]], "IO bit %d: CC %d out of range or used twice", bit,
              map_cc_button[bit]);
        seen[map_cc_button[bit]] = 1;
        CHECK(k2m_button_name[bit] != NULL, "IO bit %d has a CC and no name", bit);
        buttons++;
    }
    CHECK(buttons == 22 && map_cc_button[1] == MAP_NONE && map_cc_button[7] == MAP_NONE, "%d buttons", buttons);
    for (int i = 0; i < 8; i++) {
        CHECK(map_touch_knob[i] == k2_touch_knob[i], "touch bit %d: knob %d, libkore2 %d", i, map_touch_knob[i], k2_touch_knob[i]);
        CHECK(knob_pair[i][0] == k2_knob_pair[i][0] && knob_pair[i][1] == k2_knob_pair[i][1], "knob %d's pair", i + 1);
    }
    for (int i = 0; i < 4; i++)
        CHECK(map_cc_analog[i] == k2m_cc_analog[i], "analog %d: CC %d, libkore2 %d", i, map_cc_analog[i], k2m_cc_analog[i]);
    CHECK(MAP_CC_KNOB == K2M_CC_KNOB && MAP_CC_TOUCH == K2M_CC_TOUCH && MAP_CC_WHEEL == K2M_CC_WHEEL &&
              MAP_CHANNEL == K2M_CHANNEL && MAP_REL_ZERO == K2M_REL_ZERO && MAP_REL_MAX == K2M_REL_MAX,
          "the controller numbers differ");
    /* no controller is used twice */
    int cc[128] = {0};
    for (int i = 0; i < 8; i++) {
        cc[MAP_CC_KNOB + i]++;
        cc[MAP_CC_TOUCH + i]++;
    }
    cc[MAP_CC_WHEEL]++;
    for (int i = 0; i < 4; i++)
        cc[map_cc_analog[i]]++;
    for (int i = 0; i < 128; i++)
        CHECK(cc[i] <= 1, "CC %d is used %d times", i, cc[i]);
    /* libkore2's make and its decode are inverses */
    for (int type = 0; type < 5; type++)
        for (int index = 0; index < 24; index++)
            for (int v = -70; v <= 70; v += 7) {
                k2_event in = {(k2_event_type)type, type == K2_EV_WHEEL ? 0 : index, type == K2_EV_ANALOG ? (v + 70) * 29 : v}, out;
                uint8_t ev[4];
                if (!k2m_map_make(&in, ev))
                    continue;
                CHECK(k2m_map_event(ev, &out) && out.type == in.type && out.index == in.index, "make/decode type %d index %d", type, index);
                if (type == K2_EV_KNOB || type == K2_EV_WHEEL)
                    CHECK(out.value == (v > 63 ? 63 : v < -63 ? -63 : v), "relative %d came back %d", v, out.value);
                if (type == K2_EV_BUTTON || type == K2_EV_TOUCH)
                    CHECK(out.value == (v != 0), "switch %d came back %d", v, out.value);
            }
}

/* ---- 2. the start: stock's ports and pins, the baseline read ---- */
static void test_init(void)
{
    boot(0);
    CHECK(OEA == 0x08 && OEB == 0xFF && OEC == 0xF7 && OED == 0xFF && OEE == 0xFF, "port directions %02x %02x %02x %02x %02x",
          OEA, OEB, OEC, OED, OEE);
    CHECK((PORTACFG & 0x03) == 0x03 && INTSETUP == 0, "PORTACFG %02x", PORTACFG);
    CHECK((TCON & (TCON_IT0 | TCON_IT1)) == (TCON_IT0 | TCON_IT1), "INT0/INT1 not edge-triggered: TCON %02x", TCON);
    CHECK((IE & (IE_EX0 | IE_EX1 | IE_EA | IE_ES0)) == (IE_EX0 | IE_EX1 | IE_EA | IE_ES0), "IE %02x", IE);
    CHECK((TMOD & 0x0F) == TMOD_T0_16BIT && (TCON & TCON_TR0), "timer 0: TMOD %02x TCON %02x", TMOD, TCON);
    CHECK(m.reads[A_IO] == 1 && m.reads[A_ERP] == 1 && m.reads[A_ANALOG] == 0, "boot reads: IO %d, encoders %d, analog %d",
          m.reads[A_IO], m.reads[A_ERP], m.reads[A_ANALOG]);
    CHECK(m.clocked == 16 && m.nacked_at == 15 && m.extra_clocks == 0 && !m.ea_on_last, "the boot read of the encoders: %d bytes, NACK at %d",
          m.clocked, m.nacked_at);
    CHECK(m.erp_armed && DBGP.reads_erp == 1 && DBGP.erp_polls == 1 && DBGP.erp_poll_news == 0 && DBGP.int1 == 0,
          "the encoder PSoC not answered at the start: armed %d, reads %d, polls %d, news %d", m.erp_armed, DBGP.reads_erp, DBGP.erp_polls,
          DBGP.erp_poll_news);
    CHECK(!(IOE & PE7) && panel_pending == 0, "PE7 or a flag left after the start");
    CHECK(DBG.version == PANEL_DEBUG_VERSION && DBG.magic[3] == '8', "debug block version %d", DBG.version);
    CHECK(DBGP.boot_pins == 0x03 && DBGP.reads_io == 1, "boot pins %02x", DBGP.boot_pins);

    /* held at the start: the baseline, nothing sent, and the release later says so */
    boot(0);
    reset_model();
    slave[A_IO][2] = 0x08; /* S1 held */
    slave[A_IO][4] = 0x5A;
    panel_init();
    setup(0x00, 9, 1, 0);
    run_ms(50);
    CHECK(got_n == 0 && undecoded == 0, "%d events for what was held at the start", got_n);
    slave[A_IO][2] = 0;
    psoc_io();
    run_ms(50);
    CHECK(got_n == 1 && is(0, K2_EV_BUTTON, 19, 0), "the held button's release: %d events", got_n);

    /* pins low at the start count as pending (fw-A's rule) */
    boot(0);
    IOA = 0x00;
    IOC |= PC3;
    panel_init();
    CHECK(panel_pending == (IN_ERP | IN_IO) && (IOE & PE7), "pins low at the start: pending %02x", panel_pending);
    IOA = 0x03;
    pump();
    pump();
    CHECK(panel_pending == 0 && m.reads[A_ERP] == 3 && !(IOE & PE7), "pending %02x after two passes", panel_pending);
}

/* ---- 3. buttons: their CCs, the release debounce, bits with no button ---- */
static void test_buttons(void)
{
    boot(1);
    slave[A_IO][2] = 0x08; /* bit 19, S1 */
    psoc_io();
    CHECK((IOE & PE7) && panel_pending == IN_IO, "the ISR: PE7 and the flag");
    pump();
    CHECK(m.pe7_at_read && !(IOE & PE7) && panel_pending == 0, "PE7 high through the read, low after");
    CHECK(got_n == 1 && got_raw[0][0] == 0x0B && got_raw[0][1] == 0xB0 && got_raw[0][2] == 102 && got_raw[0][3] == 127,
          "S1 pressed: %d events, %02x %02x %02x %02x", got_n, got_raw[0][0], got_raw[0][1], got_raw[0][2], got_raw[0][3]);
    slave[A_IO][2] = 0;
    psoc_io();
    run_ms(19);
    CHECK(got_n == 1, "a release before its 20 ms: %d events", got_n);
    run_ms(2);
    CHECK(got_n == 2 && got_raw[1][0] == 0x0B && got_raw[1][1] == 0xB0 && got_raw[1][2] == 102 && got_raw[1][3] == 0,
          "S1 released: %d events, %02x %02x %02x %02x", got_n, got_raw[1][0], got_raw[1][1], got_raw[1][2], got_raw[1][3]);

    /* a bounce: down, up for 2 ms, down, up for 2 ms, down, then up for good (the capture's Listen press) */
    got_n = 0;
    for (int i = 0; i < 3; i++) {
        slave[A_IO][1] = 0x10;
        psoc_io();
        run_ms(i == 2 ? 180 : 14);
        slave[A_IO][1] = 0;
        psoc_io();
        run_ms(2);
    }
    run_ms(30);
    CHECK(got_n == 2 && is(0, K2_EV_BUTTON, 12, 1) && is(1, K2_EV_BUTTON, 12, 0), "a bouncing press gave %d events", got_n);
    CHECK(DBGP.bounces == 2, "%d bounces counted", DBGP.bounces);

    /* every bit in turn */
    for (int bit = 0; bit < 24; bit++) {
        got_n = 0;
        int before = DBGP.unmapped;
        slave[A_IO][bit >> 3] = (uint8_t)(1 << (bit & 7));
        psoc_io();
        run_ms(5);
        slave[A_IO][bit >> 3] = 0;
        psoc_io();
        run_ms(30);
        if (k2m_cc_button[bit] == K2M_CC_NONE)
            CHECK(got_n == 0 && DBGP.unmapped == before + 2, "bit %d has no button: %d events, %d counted", bit, got_n,
                  DBGP.unmapped - before);
        else
            CHECK(got_n == 2 && is(0, K2_EV_BUTTON, bit, 1) && is(1, K2_EV_BUTTON, bit, 0), "bit %d (%s): %d events", bit,
                  k2m_button_name[bit], got_n);
    }
    CHECK(undecoded == 0, "%d events libkore2's map does not know", undecoded);

    /* three at once, and a release that the lap of TH0 (32.8 ms) must not lose */
    got_n = 0;
    slave[A_IO][0] = 0x44;
    slave[A_IO][1] = 0x80;
    psoc_io();
    pump();
    CHECK(got_n == 3, "three presses in one block: %d events", got_n);
    slave[A_IO][0] = slave[A_IO][1] = 0;
    psoc_io();
    pump();
    th_acc += 300; /* the main loop was away for 38 ms: past the window */
    TH0 = (uint8_t)(long)th_acc;
    run_ms(40);
    CHECK(got_n == 6, "releases after a long pass: %d events", got_n);
}

/* ---- 4. touches and the wheel ---- */
static void test_touch_wheel(void)
{
    boot(1);
    for (int k = 0; k < 8; k++) {
        got_n = 0;
        slave[A_IO][3] = (uint8_t)(1 << k2_touch_bit[k]);
        psoc_io();
        pump();
        slave[A_IO][3] = 0;
        psoc_io();
        pump();
        CHECK(got_n == 2 && is(0, K2_EV_TOUCH, k, 1) && is(1, K2_EV_TOUCH, k, 0), "touch on knob %d: %d events", k + 1, got_n);
        CHECK(got_raw[0][1] == 0xB0 && got_raw[0][2] == 24 + k && got_raw[0][3] == 127 && got_raw[1][3] == 0, "touch %d's bytes", k + 1);
    }
    /* the wheel's counter: down is right (+1), through the wrap */
    got_n = 0;
    slave[A_IO][4] = 0xFF;
    psoc_io();
    pump();
    CHECK(got_n == 1 && is(0, K2_EV_WHEEL, 0, 1) && got_raw[0][2] == 15 && got_raw[0][3] == 65, "wheel 00 to ff: %d events", got_n);
    slave[A_IO][4] = 0xFC;
    psoc_io();
    pump();
    slave[A_IO][4] = 0x01;
    psoc_io();
    pump();
    CHECK(got_n == 3 && is(1, K2_EV_WHEEL, 0, 3) && is(2, K2_EV_WHEEL, 0, -5), "wheel ff fc 01: %d events", got_n);
    CHECK(DBGP.ev_wheel == 3 && DBGP.ev_touch == 16, "counted %d wheel and %d touch events", DBGP.ev_wheel, DBGP.ev_touch);
}

/* ---- 5. the rear jacks ---- */
static void set_analog(int i, int raw)
{
    slave[A_ANALOG][2 * i] = (uint8_t)(raw >> 8);
    slave[A_ANALOG][2 * i + 1] = (uint8_t)raw;
}

static void test_analog(void)
{
    boot(1);
    set_analog(2, 1000);
    psoc_analog();
    pump();
    CHECK(got_n == 0 && m.reads[A_ANALOG] == 1 && m.clocked == 9, "the first analog block is the baseline: %d events", got_n);
    set_analog(2, 2000);
    psoc_analog();
    pump();
    CHECK(got_n == 1 && got_raw[0][1] == 0xB0 && got_raw[0][2] == 11 && got_raw[0][3] == 2000 >> 5, "pedal 1 to 2000: %02x %02x",
          got_raw[0][2], got_raw[0][3]);
    CHECK(is(0, K2_EV_ANALOG, 2, (62 << 5) | (62 >> 2)), "libkore2 reads it as analog 2");
    /* jitter across a value's edge: 2015 is value 62, 2017 is 63, and 24 counts are needed */
    for (int i = 0; i < 20; i++) {
        set_analog(2, i & 1 ? 2017 : 2010);
        psoc_analog();
        pump();
    }
    CHECK(got_n == 1, "jitter across an edge sent %d more events", got_n - 1);
    set_analog(2, 4095);
    set_analog(0, 4000);
    set_analog(1, 0x7FFF); /* past 12 bits: taken as the top */
    set_analog(3, 64);
    psoc_analog();
    pump();
    CHECK(got_n == 5 && got_raw[1][2] == 64 && got_raw[1][3] == 125 && got_raw[2][2] == 66 && got_raw[2][3] == 127 &&
              got_raw[3][2] == 11 && got_raw[3][3] == 127 && got_raw[4][2] == 4 && got_raw[4][3] == 2,
          "four jacks: %d events", got_n);
    set_analog(3, 10); /* the bottom is reached though it is fewer than 24 counts away... */
    psoc_analog();
    pump();
    CHECK(got_n == 6 && got_raw[5][3] == 0, "the bottom end: %d events", got_n);
    CHECK(DBGP.ev_analog == 6 && DBGP.reads_analog == 24, "%d analog events, %d reads", DBGP.ev_analog, DBGP.reads_analog);
}

/* ---- 6. knobs: relative CCs, a fast turn split, the per-pass share ---- */
static void test_knobs(void)
{
    for (int k = 0; k < 8; k++)
        boot_turn[k] = 10.1 + k * 0.11;
    boot(1);
    for (int k = 0; k < 8; k++)
        boot_turn[k] = 3.0;
    k2_knob ref[8];
    long want[8] = {0}, have[8] = {0};
    for (int k = 0; k < 8; k++) {
        k2_knob_init(&ref[k]);
        k2_knob_update(&ref[k], slave[A_ERP][knob_pair[k][0]], slave[A_ERP][knob_pair[k][1]]); /* the read at the start */
    }
    psoc_erp();
    pump();
    for (int k = 0; k < 8; k++)
        k2_knob_update(&ref[k], slave[A_ERP][knob_pair[k][0]], slave[A_ERP][knob_pair[k][1]]);
    CHECK(got_n == 0 && m.reads[A_ERP] == 2 && m.clocked == 16, "the encoder block as at the start: %d events", got_n);
    /* knob 3 turns slowly one way, knob 6 fast the other */
    for (int i = 1; i <= 400; i++) {
        set_knob(2, 10.1 + 2 * 0.11 + i * 0.004);
        set_knob(5, 10.1 + 5 * 0.11 - i * 0.07);
        psoc_erp();
        pump();
        for (int k = 0; k < 8; k++)
            want[k] += k2_knob_update(&ref[k], slave[A_ERP][knob_pair[k][0]], slave[A_ERP][knob_pair[k][1]]);
    }
    run_ms(5);
    int big = 0;
    for (int i = 0; i < got_n; i++) {
        CHECK(got[i].type == K2_EV_KNOB && got[i].value != 0 && abs(got[i].value) <= 63, "event %d: type %d value %d", i, got[i].type,
              got[i].value);
        have[got[i].index] += got[i].value;
        big += abs(got[i].value) > 20;
    }
    for (int k = 0; k < 8; k++)
        CHECK(labs(have[k] - want[k]) <= 1 && (k == 2 || k == 5 || have[k] == 0), "knob %d: %ld steps, libkore2 %ld", k + 1, have[k],
              want[k]);
    CHECK(have[2] < -500 && have[5] > 3000 && big > 300, "knob 3 %ld, knob 6 %ld steps, %d large", have[2], have[5], big);
    CHECK(DBGP.ev_knob == got_n && DBGP.late == 0, "%d knob events counted, %d read; %d cut", DBGP.ev_knob, got_n, DBGP.late);

    /* a jump of about 150 steps goes out as 63 + 63 + the rest, in that pass */
    boot(1);
    set_knob(0, 3.0);
    psoc_erp();
    pump();
    set_knob(0, 3.0 - 150.0 / 400);
    psoc_erp();
    pump();
    /* (the decode of a triangle pair is not quite linear: about 145 steps here) */
    CHECK(got_n == 3 && is(0, K2_EV_KNOB, 0, 63) && is(1, K2_EV_KNOB, 0, 63) && got[2].value > 10 && got[2].value < 30,
          "a 150-step jump: %d events, %d %d %d", got_n, got[0].value, got[1].value, got[2].value);
    CHECK(got_raw[0][0] == 0x0B && got_raw[0][1] == 0xB0 && got_raw[0][2] == 16 && got_raw[0][3] == 127, "its first event's bytes");

    /* all eight moved by 150 steps in one report: 24 events, at most 8 a pass */
    boot(1);
    for (int k = 0; k < 8; k++)
        set_knob(k, 3.0);
    psoc_erp();
    pump();
    for (int k = 0; k < 8; k++)
        set_knob(k, 3.0 + 150.0 / 400);
    psoc_erp();
    pump();
    CHECK(got_n == 8, "the first pass sent %d events", got_n);
    pump();
    pump();
    CHECK(got_n == 24, "three passes sent %d events", got_n);
    pump();
    CHECK(got_n == 24, "a fourth pass sent more");
}

/* ---- 7. a host that does not read, and a device not configured ---- */
static void test_backpressure(void)
{
    boot(1);
    /* 40 presses and releases of Play while the host reads nothing. Each pass
     * sends what it has as a packet, so EP6's two buffers hold the first press
     * and its release, and then nothing more can be queued. */
    for (int i = 0; i < 40; i++) {
        slave[A_IO][1] = 0x40;
        psoc_io();
        s1_pass();
        slave[A_IO][1] = 0;
        psoc_io();
        for (int p = 0; p < 100; p++) {
            th_acc += 2;
            TH0 = (uint8_t)(long)th_acc;
            s1_pass();
        }
    }
    CHECK((EP6CS & EPCS_FULL) && DBGP.ev_buttons == 2, "the host not reading: %d events queued", DBGP.ev_buttons);
    /* then one press it never hears of, and a touch and a turn */
    slave[A_IO][1] = 0x40;
    slave[A_IO][3] = 0x40;
    psoc_io();
    s1_pass();
    set_knob(0, 3.0);
    psoc_erp();
    s1_pass();
    for (int i = 1; i <= 10; i++) {
        set_knob(0, 3.0 - i * 0.1); /* 40 steps a report, 400 in all */
        psoc_erp();
        s1_pass();
    }
    CHECK(DBGP.ev_buttons == 2 && DBGP.ev_knob == 0 && DBGP.late > 0, "queued while full: %d buttons, %d knob", DBGP.ev_buttons, DBGP.ev_knob);
    host_read();
    CHECK(got_n == 2 && is(0, K2_EV_BUTTON, 14, 1) && is(1, K2_EV_BUTTON, 14, 0), "the host read %d events", got_n);
    got_n = 0;
    run_ms(5);
    /* what is true now arrives: Play down, knob 1 touched, and one message of the turn */
    CHECK(got_n == 3 && is(0, K2_EV_BUTTON, 14, 1) && is(1, K2_EV_TOUCH, 0, 1) && is(2, K2_EV_KNOB, 0, 63), "after the host came back: %d events",
          got_n);
    slave[A_IO][1] = 0;
    psoc_io();
    run_ms(30);
    CHECK(got_n == 4 && is(3, K2_EV_BUTTON, 14, 0), "and the release for it: %d events", got_n);

    /* not configured: the panel is still read, and nothing waits for the host */
    boot(0);
    slave[A_IO][1] = 0x40;
    slave[A_IO][4] = 0x10;
    psoc_io();
    s1_pass();
    set_knob(0, 3.0);
    psoc_erp();
    s1_pass();
    set_knob(0, 3.3);
    psoc_erp();
    s1_pass();
    CHECK(m.reads[A_IO] == 2 && m.reads[A_ERP] == 3 && panel_pending == 0, "not configured: the blocks are still read");
    setup(0x00, 9, 1, 0);
    run_ms(30);
    CHECK(got_n == 0 && in_waiting == 0, "configured later: %d stale events", got_n);
    slave[A_IO][1] = 0;
    psoc_io();
    run_ms(30);
    CHECK(got_n == 1 && is(0, K2_EV_BUTTON, 14, 0), "the release after it: %d events", got_n);
}

/* ---- 8. I2C going wrong: counted, bounded, and the loop carries on ---- */
static void test_i2c_errors(void)
{
    boot(1);
    present[A_IO] = 0; /* no answer */
    slave[A_IO][1] = 0x40;
    psoc_io();
    pump();
    CHECK(got_n == 0 && DBGP.i2c_errors == 1 && DBGP.i2c_last == I2C_NACK && panel_pending == 0 && !(IOE & PE7),
          "a NACK: %d errors, last %d", DBGP.i2c_errors, DBGP.i2c_last);
    present[A_IO] = 1;
    psoc_io();
    pump();
    CHECK(got_n == 1 && DBGP.i2c_last == I2C_OK, "the next read works: %d events", got_n);

    /* DONE never comes: the read gives up after its bound and says so */
    m.stuck = 1;
    psoc_erp();
    int stops = m.stops;
    pump();
    CHECK(DBGP.i2c_errors == 2 && DBGP.i2c_timeouts == 1 && DBGP.i2c_last == I2C_TIMEOUT, "a dead bus: %d errors, %d timeouts, last %d",
          DBGP.i2c_errors, DBGP.i2c_timeouts, DBGP.i2c_last);
    CHECK(m.polls >= (int)I2C_WAIT_POLLS && m.polls <= (int)I2C_WAIT_POLLS + 2 && m.stops == stops + 1, "it polled %d times and sent %d STOP",
          m.polls, m.stops - stops);
    CHECK(panel_pending == 0, "the flag stayed set: the loop would spin on it");
    m.stuck = 0;
    /* the bus dies in the middle of a block: nothing of it is used */
    boot(1);
    set_knob(0, 3.0);
    psoc_erp();
    pump();
    set_knob(0, 3.2);
    psoc_erp();
    m.stuck = 1;
    pump();
    m.stuck = 0;
    run_ms(2);
    CHECK(got_n == 0 && DBGP.reads_erp == 2 && DBGP.i2c_timeouts == 1, "a block cut short was used: %d events", got_n);
    /* STOP never clears: counted, and the block still counts */
    m.stop_stuck = 1;
    slave[A_IO][1] = 0x40;
    psoc_io();
    pump();
    m.stop_stuck = 0;
    pump();
    CHECK(got_n == 1 && DBGP.i2c_stop_timeouts == 1 && DBGP.i2c_errors == 1, "STOP stuck: %d events, %d counted", got_n,
          DBGP.i2c_stop_timeouts);

    /* the PSoC signals again in the middle of the read: read again on the next pass */
    boot(1);
    slave[A_IO][1] = 0x40;
    psoc_io();
    m.irq_at = 5;
    pump();
    CHECK(panel_pending == IN_IO && (IOE & PE7) && m.reads[A_IO] == 2, "an interrupt during the read: pending %02x, PE7 %02x", panel_pending,
          IOE & PE7);
    pump();
    CHECK(panel_pending == 0 && !(IOE & PE7) && m.reads[A_IO] == 3 && got_n == 1, "the second read: %d reads, %d events", m.reads[A_IO], got_n);
    CHECK(DBGP.int0_io == 2 && DBGP.reads_io == 3, "%d IO interrupts, %d reads", DBGP.int0_io, DBGP.reads_io);
}

/* ---- 9. the rest of the main loop: the host's events, the DIN port, PE0, the debug block ---- */
static void test_loop(void)
{
    boot(1);
    static const uint8_t pkt[] = {0x09, 0x90, 36, 127, 0x0B, 0xB0, 16, 100, 0x19, 0x90, 60, 100, 0x29, 0x90, 1, 1};
    host_send(pkt, sizeof pkt);
    for (int i = 0; i < 10; i++)
        pump();
    CHECK(got_n == 0 && undecoded == 0, "the Controls port echoed %d events", got_n + undecoded);
    CHECK(DBGP.from_host == 2 && DBG.no_port == 1 && DBG.out_events == 4, "from the host: %d for Controls, %d with no port, %d in all",
          DBGP.from_host, DBG.no_port, DBG.out_events);
    CHECK(wire_n == 3 && wire[0] == 0x90 && wire[1] == 60 && wire[2] == 100, "the DIN port sent %d bytes", wire_n);
    /* DIN IN still reaches the host, on cable 1, with a control between */
    SBUF0 = 0xF8;
    SCON0 |= SCON0_RI | SCON0_RB8;
    din_isr();
    slave[A_IO][2] = 0x01;
    psoc_io();
    s1_pass();
    while (host_take())
        ;
    CHECK(in_taken_bytes == 8 && taken[0] == 0x1F && taken[1] == 0xF8 && taken[4] == 0x0B && taken[6] == 105, "DIN IN and a button in one packet: %d bytes",
          in_taken_bytes);
    in_taken_bytes = 0;
    /* PE0: high for 4096 passes, low for 4096 */
    boot(1);
    s1_pass();
    CHECK(IOE & 0x01, "PE0 low after the first pass");
    for (int i = 0; i < 4096; i++)
        s1_pass();
    CHECK(!(IOE & 0x01), "PE0 high after 4097 passes");
    for (int i = 0; i < 4096; i++)
        s1_pass();
    CHECK(IOE & 0x01, "PE0 low after 8193 passes");
    /* the debug block's fixed places */
    CHECK(sizeof(struct fwb_debug_panel) == PANEL_DEBUG_LEN && PANEL_DEBUG_ADDR == DEBUG_ADDR + DEBUG_LEN, "the panel block's size");
    boot(1);
    slave[A_IO][0] = 0x04;
    slave[A_IO][4] = 0x77;
    for (int i = 0; i < 16; i++)
        slave[A_ERP][i] = (uint8_t)(0x50 + i);
    set_analog(3, 0x0123);
    psoc_io();
    pump();
    psoc_erp();
    pump();
    psoc_analog();
    pump();
    const uint8_t *d = FX2_XBUF(DEBUG_ADDR);
    CHECK(!memcmp(d, "K2B8", 4) && d[4] == 3, "magic and version");
    CHECK(d[0x80] == 1 && d[0x82] == 1 && d[0x84] == 1, "interrupt counts at 0x80: %d %d %d", d[0x80], d[0x82], d[0x84]);
    CHECK(d[0x86] == 2 && d[0x88] == 1 && d[0x8A] == 2, "read counts at 0x86: %d %d %d", d[0x86], d[0x88], d[0x8A]);
    CHECK(d[0x8C] == 0 && d[0x8D] == 0 && d[0x8F] == 0x03, "I2C status and boot pins");
    CHECK(d[0x90] == 1 && d[0x96] == 1, "event counts at 0x90: buttons %d, wheel %d", d[0x90], d[0x96]);
    CHECK(d[0xA0] == 0x04 && d[0xA4] == 0x77 && d[0xA8] == 0x50 && d[0xB7] == 0x5F && d[0xBE] == 0x01 && d[0xBF] == 0x23,
          "the last blocks at 0xA0, 0xA8, 0xB8");
    CHECK(d[0xC3] == 0x03, "baselines at 0xC3: %02x", d[0xC3]);
    CHECK(d[0xCB] == 1 && d[0xCC] == 0 && d[0xCD] == 0, "encoder polls at 0xCB: %d, news at 0xCD: %d", d[0xCB], d[0xCD]);
}

/* ---- 6b. the encoder PSoC that waits for a read (B3 and B4 on the unit, notes 10.28) ---- */
static void test_erp_wait(void)
{
    /* it starts unarmed; the read at the start arms it, so the first turn is heard */
    boot(1);
    CHECK(m.erp_armed, "the read at the start left the encoder PSoC waiting");
    set_knob(0, 3.02);
    psoc_erp();
    run_ms(5);
    long sum = 0;
    for (int i = 0; i < got_n; i++)
        sum += got[i].type == K2_EV_KNOB && got[i].index == 0 ? got[i].value : 0;
    CHECK(got_n >= 1 && sum < -3 && DBGP.int1 == 1 && m.erp_armed, "the first turn after the start: %d events, %ld steps, %d INT1", got_n, sum,
          DBGP.int1);
    /* a turn reported every 20 ms: no poll in between */
    unsigned polls = DBGP.erp_polls;
    for (int i = 1; i <= 50; i++) {
        set_knob(0, 3.02 + i * 0.005);
        psoc_erp();
        run_ms(20);
    }
    CHECK(DBGP.erp_polls == polls && DBGP.int1 == 51, "a poll while INT1 came every 20 ms: %d polls, %d INT1", DBGP.erp_polls - polls,
          DBGP.int1);
    /* at rest: a read every 100 ms, nothing sent, nothing new */
    got_n = 0;
    unsigned reads = DBGP.reads_erp;
    run_ms(1000);
    CHECK(got_n == 0 && DBGP.reads_erp - reads >= 9 && DBGP.reads_erp - reads <= 10 && DBGP.erp_poll_news == 0,
          "1 s at rest: %d events, %d reads, %d news", got_n, DBGP.reads_erp - reads, DBGP.erp_poll_news);
    /* INT1 dead: the poll alone carries a turn, within 100 ms */
    m.erp_dead = 1;
    got_n = 0;
    set_knob(0, 3.6);
    run_ms(101);
    sum = 0;
    for (int i = 0; i < got_n; i++)
        sum += got[i].type == K2_EV_KNOB && got[i].index == 0 ? got[i].value : 0;
    CHECK(sum < -100 && DBGP.erp_poll_news == 1 && DBGP.int1 == 51, "INT1 dead: %ld steps in 101 ms, %d polled news", sum, DBGP.erp_poll_news);
    m.erp_dead = 0;
    /* a read at the start that fails: the poll asks again */
    boot_erp_set = 0;
    boot(1);
    CHECK(DBGP.reads_erp == 1, "the read at the start");
    present[A_ERP] = 0;
    reset_model();
    panel_debug_boot();
    panel_init();
    setup(0x00, 9, 1, 0);
    present[A_ERP] = 1;
    CHECK(DBGP.reads_erp == 0 && DBGP.i2c_errors == 1, "a NACK at the start: %d reads, %d errors", DBGP.reads_erp, DBGP.i2c_errors);
    run_ms(101);
    CHECK(DBGP.reads_erp == 1 && m.erp_armed && got_n == 0, "the poll read it: %d reads, %d events", DBGP.reads_erp, got_n);
}

/* ---- 10. the captures: the firmware's MIDI against libkore2's events ---- */
static int capture(const char *dir, const char *name)
{
    char path[600], line[1500];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    /* The firmware's baseline is its read at the start, libkore2's the first
     * report: so the PSoC holds the capture's first IO block from the start. */
    while (fgets(line, sizeof line, f)) {
        unsigned v[9];
        if (sscanf(line, "%*d %x %x %x %x %x %x %x %x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8 && v[0] == 4) {
            for (int i = 0; i < 7; i++)
                boot_io[i] = (uint8_t)v[i + 1];
            break;
        }
    }
    /* the encoder PSoC holds the capture's first encoder block from the start too */
    rewind(f);
    while (fgets(line, sizeof line, f)) {
        unsigned v[17];
        if (sscanf(line, "%*d %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                   &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15], &v[16]) == 17 &&
            v[0] == 2) {
            for (int i = 0; i < 16; i++)
                boot_erp[i] = (uint8_t)v[i + 1];
            boot_erp_set = 1;
            break;
        }
    }
    rewind(f);
    boot(1);
    memset(boot_io, 0, sizeof boot_io);
    boot_erp_set = 0;
    k2_state st;
    k2_state_init(&st);
    static k2_event want[EVMAX];
    int want_n = 0, reports = 0;
    long now = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *end;
        long ms = strtol(p, &end, 10);
        if (end == p)
            continue;
        uint8_t b[64];
        int nb = 0;
        for (p = end; nb < 64; nb++) {
            unsigned long v = strtoul(p, &end, 16);
            if (end == p)
                break;
            b[nb] = (uint8_t)v;
            p = end;
        }
        /* time passes for both: the firmware's loop, and libkore2's poll for due releases */
        while (now < ms) {
            now++;
            run_ms(1);
            want_n += k2_state_poll(&st, now, want + want_n, EVMAX - want_n);
        }
        if (nb < 8)
            continue;
        if (b[0] == 0x04) {
            memcpy(slave[A_IO], b + 1, 7);
            psoc_io();
        } else if (b[0] == 0x02 && nb >= 17) {
            memcpy(slave[A_ERP], b + 1, 16);
            psoc_erp();
        } else if (b[0] == 0x03 && nb >= 10) {
            memcpy(slave[A_ANALOG], b + 1, 9);
            psoc_analog();
        } else
            continue;
        reports++;
        pump();
        want_n += k2_state_feed_at(&st, now, b, (size_t)nb, want + want_n, EVMAX - want_n);
    }
    fclose(f);
    for (int i = 0; i < 40; i++) {
        now++;
        run_ms(1);
        want_n += k2_state_poll(&st, now, want + want_n, EVMAX - want_n);
    }
    /* buttons and touches: the same events in the same order; the wheel: the same clicks in the same order */
    int gi = 0, n_sw = 0;
    for (int wi = 0; wi < want_n; wi++) {
        if (want[wi].type == K2_EV_KNOB || want[wi].type == K2_EV_ANALOG)
            continue;
        if (want[wi].type == K2_EV_BUTTON && k2m_cc_button[want[wi].index] == K2M_CC_NONE)
            continue;
        while (gi < got_n && got[gi].type == K2_EV_KNOB)
            gi++;
        CHECK(gi < got_n && got[gi].type == want[wi].type && got[gi].index == want[wi].index && got[gi].value == want[wi].value,
              "%s: libkore2's event %d is type %d index %d value %d; the firmware's is type %d index %d value %d", name, wi, want[wi].type,
              want[wi].index, want[wi].value, gi < got_n ? (int)got[gi].type : -1, gi < got_n ? got[gi].index : -1,
              gi < got_n ? got[gi].value : -1);
        gi++;
        n_sw++;
    }
    while (gi < got_n && got[gi].type == K2_EV_KNOB)
        gi++;
    CHECK(gi == got_n, "%s: the firmware sent %d more events than libkore2 has", name, got_n - gi);
    /* knobs: the same steps per knob (one apart at a tie, tests/test_knob.c) */
    long ws[8] = {0}, gs[8] = {0};
    int n_knob = 0;
    for (int i = 0; i < want_n; i++)
        if (want[i].type == K2_EV_KNOB)
            ws[want[i].index] += want[i].value;
    for (int i = 0; i < got_n; i++)
        if (got[i].type == K2_EV_KNOB) {
            gs[got[i].index] += got[i].value;
            n_knob++;
        }
    for (int k = 0; k < 8; k++)
        CHECK(labs(ws[k] - gs[k]) <= 1, "%s: knob %d, %ld steps, libkore2 %ld", name, k + 1, gs[k], ws[k]);
    CHECK(undecoded == 0 && DBGP.i2c_errors == 0 && DBGP.late == 0, "%s: %d unknown events, %d I2C errors, %d cut", name, undecoded,
          DBGP.i2c_errors, DBGP.late);
    printf("  %-12s %4d blocks: %3d button, touch and wheel events, %4d knob events; %d bounces merged\n", name, reports, n_sw, n_knob,
           DBGP.bounces);
    return reports;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "../captures";
    test_map();
    test_init();
    test_buttons();
    test_touch_wheel();
    test_analog();
    test_knobs();
    test_erp_wait();
    test_backpressure();
    test_i2c_errors();
    test_loop();
    static const char *files[] = {"idle.txt", "buttons.txt", "touch.txt", "wheel.txt", "knob1.txt", "knob2.txt",
                                  "knob3.txt", "knob4.txt", "knob5.txt", "knob6.txt", "knob7.txt", "knob8.txt"};
    int found = 0;
    printf("captures in %s, the firmware's MIDI against libkore2's events:\n", dir);
    for (size_t i = 0; i < sizeof files / sizeof *files; i++)
        found += capture(dir, files[i]) > 0;
    CHECK(found == 12, "%d of 12 captures found in %s", found, dir);
    printf("test_panel: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
