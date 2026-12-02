/*
 * Host tests for firmware/common/din.c (B1's DIN port) and B1's main-loop pass
 * (tests/fixtures/b1_pass.c, B1's main loop from the tag research-2026-12), under gcc against the
 * mock register file, with tests/model.h playing the USB core.
 *
 * The test plays the UART: a received byte is SBUF0 plus RI (and RB8, the
 * stop bit) and a call of the ISR. A byte the firmware sends reaches
 * host_uart_tx() and is "leaving" until uart_tick(), which raises TI and calls
 * the ISR as the hardware would once the byte is out; with loop_cable set, the
 * byte also arrives at MIDI IN, as with the tester's cable from MIDI OUT to
 * MIDI IN. Setting TI by hand (the firmware's kick) calls the ISR at once.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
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
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

#include "model.h"

void b1_pass(void);

/* ---- the UART ---- */
static uint8_t wire[8192];
static int wire_n, leaving = -1, loop_cable;

void host_uart_tx(uint8_t b)
{
    CHECK(leaving < 0, "SBUF0 written while %02x was still leaving", leaving);
    leaving = b;
    if (wire_n < (int)sizeof wire)
        wire[wire_n] = b;
    wire_n++;
}

void host_uart_kick(void)
{
    CHECK(SCON0 & SCON0_TI, "kick without TI");
    din_isr();
    CHECK(!(SCON0 & SCON0_TI), "the ISR left TI set");
}

static void receive_stop(uint8_t b, int stop)
{
    SBUF0 = b;
    SCON0 |= SCON0_RI;
    if (stop)
        SCON0 |= SCON0_RB8;
    else
        SCON0 &= (uint8_t)~SCON0_RB8;
    din_isr();
    CHECK(!(SCON0 & SCON0_RI), "the ISR left RI set");
}

static void receive(uint8_t b) { receive_stop(b, 1); }

/* One byte time: the byte leaving is out (TI); with the cable, it comes in. */
static int uart_tick(void)
{
    if (leaving < 0)
        return 0;
    uint8_t b = (uint8_t)leaving;
    leaving = -1;
    SCON0 |= SCON0_TI;
    din_isr();
    CHECK(!(SCON0 & SCON0_TI), "the ISR left TI set");
    if (loop_cable)
        receive(b);
    return 1;
}

/* ---- helpers ---- */
static int hex(const char *s, uint8_t *out)
{
    int n = 0;
    while (*s) {
        char *end;
        long v = strtol(s, &end, 16);
        if (end == s)
            break;
        out[n++] = (uint8_t)v;
        s = end;
    }
    return n;
}

static void dump(const char *what, const uint8_t *p, int n)
{
    printf("  %s:", what);
    for (int i = 0; i < n && i < 48; i++)
        printf(" %02x", p[i]);
    printf("%s\n", n > 48 ? " ..." : "");
}

/* A fresh device: UART set up, configured, nothing waiting anywhere. */
static void fresh_device(void)
{
    reset_model();
    leaving = -1;
    wire_n = 0;
    loop_cable = 0;
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    umidi_init();
    din_init();
    usb_config = 0;
    setup(0x00, 9, 1, 0);
    CHECK(usb_config == 1, "not configured");
    in_taken_bytes = 0;
    rearms = 0;
}

/* Passes, one byte time each, the host reading everything, until `want` bytes
 * of IN data have come or `limit` passes. Returns the passes run. */
static int run(int want, int limit)
{
    int k;
    for (k = 0; k < limit && in_taken_bytes < want; k++) {
        b1_pass();
        uart_tick();
        while (host_take())
            ;
    }
    return k;
}

/* ---- 1. the UART's setup: fw-A's, which is stock's ---- */
static void test_init(void)
{
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    SCON0 = 0x03; /* TI and RI left set by whoever ran before */
    din_init();
    CHECK(SCON0 == 0x50 && T2CON == 0x34 && RCAP2H == 0xFF && RCAP2L == 0xE8,
          "SCON0 %02x T2CON %02x RCAP2 %02x%02x (stock: 50 34 ffe8)", SCON0, T2CON, RCAP2H, RCAP2L);
    CHECK((CKCON & 0x37) == 0x30, "CKCON %02x: timers 1 and 2 at CLKOUT/4, no MOVX stretch", CKCON);
    CHECK((IE & (IE_ES0 | IE_EA)) == (IE_ES0 | IE_EA) && (IE & ~(IE_ES0 | IE_EA)) == 0, "IE %02x: ES0 and EA only", IE);
    CHECK(IP & IP_PS0, "IP %02x: the UART at high priority", IP);
}

/* ---- 2. the parser, byte stream to events ---- */
static void parse_case(const char *what, const char *in, const char *expect, int stray, int cut)
{
    uint8_t ib[64], eb[64], got[64];
    int ni = hex(in, ib), ne = hex(expect, eb), ng = 0;
    din_init();
    for (int i = 0; i < ni; i++) {
        uint8_t k = din_parse(ib[i]);
        CHECK(k <= 2, "%s: %u events from one byte", what, k);
        for (int j = 0; j < k && ng + 4 <= (int)sizeof got; j++, ng += 4)
            memcpy(got + ng, din_ev[j], 4);
    }
    int ok = ng == ne && !memcmp(got, eb, (size_t)ne) && din_rx_stray == stray && din_rx_cut == cut;
    CHECK(ok, "parser, %s: stray %u (expected %d), cut %u (expected %d)", what, din_rx_stray, stray, din_rx_cut, cut);
    if (!ok) {
        dump("in", ib, ni);
        dump("got", got, ng);
        dump("expected", eb, ne);
    }
}

static void test_parser(void)
{
    parse_case("note on", "90 3C 7F", "19 90 3C 7F", 0, 0);
    parse_case("running status", "90 3C 7F 3E 40", "19 90 3C 7F 19 90 3E 40", 0, 0);
    parse_case("program change, running", "C5 01 02", "1C C5 01 00 1C C5 02 00", 0, 0);
    parse_case("channel pressure", "D0 10", "1D D0 10 00", 0, 0);
    parse_case("pitch bend", "E3 00 40", "1E E3 00 40", 0, 0);
    parse_case("CC, poly pressure, note off", "B0 07 64 A1 3C 10 80 3C 00", "1B B0 07 64 1A A1 3C 10 18 80 3C 00", 0, 0);
    parse_case("status cuts an open message", "90 3C B0 07 64", "1B B0 07 64", 0, 0);
    parse_case("real time", "F8 FA FC FE FF", "1F F8 00 00 1F FA 00 00 1F FC 00 00 1F FE 00 00 1F FF 00 00", 0, 0);
    parse_case("undefined real time F9 FD", "F9 FD", "1F F9 00 00 1F FD 00 00", 0, 0);
    parse_case("real time inside a note", "90 3C F8 7F", "1F F8 00 00 19 90 3C 7F", 0, 0);
    parse_case("real time keeps running status", "90 3C 7F F8 3E 40", "19 90 3C 7F 1F F8 00 00 19 90 3E 40", 0, 0);
    parse_case("SysEx F0 F7", "F0 F7", "16 F0 F7 00", 0, 0);
    parse_case("SysEx of 3", "F0 01 F7", "17 F0 01 F7", 0, 0);
    parse_case("SysEx of 4", "F0 01 02 F7", "14 F0 01 02 15 F7 00 00", 0, 0);
    parse_case("B0's SysEx", "F0 7D 01 02 03 04 05 F7", "14 F0 7D 01 14 02 03 04 16 05 F7 00", 0, 0);
    parse_case("real time inside a SysEx", "F0 01 F8 02 F7", "1F F8 00 00 14 F0 01 02 15 F7 00 00", 0, 0);
    parse_case("SysEx cut by a note", "F0 01 02 03 04 90 3C 7F", "14 F0 01 02 16 03 04 00 19 90 3C 7F", 0, 1);
    parse_case("SysEx cut by F6: two events from one byte", "F0 01 F6", "16 F0 01 00 15 F6 00 00", 0, 1);
    parse_case("SysEx cut on a chunk boundary", "F0 01 02 F0 03 F7", "14 F0 01 02 17 F0 03 F7", 0, 1);
    parse_case("system common F1 F2 F3 F6", "F1 23 F2 01 02 F3 05 F6", "12 F1 23 00 13 F2 01 02 12 F3 05 00 15 F6 00 00", 0, 0);
    parse_case("undefined F4 F5", "F4 F5", "15 F4 00 00 15 F5 00 00", 0, 0);
    parse_case("system common ends running status", "90 3C 7F F6 3E 40", "19 90 3C 7F 15 F6 00 00", 2, 0);
    parse_case("F1 does not run", "F1 01 02", "12 F1 01 00", 1, 0);
    parse_case("data before any status", "3C 7F 90 3C 7F", "19 90 3C 7F", 2, 0);
    parse_case("data after a SysEx", "F0 01 F7 3C", "17 F0 01 F7", 1, 0);
    parse_case("F7 outside a SysEx", "F7", "15 F7 00 00", 0, 0);
}

/* ---- 3. round trip: random MIDI through the parser, and back to bytes with
 * the class's lengths, gives the stream with every status byte written out ---- */
static uint32_t rng = 12345;
static uint32_t rnd(uint32_t n)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 16) % n;
}

static void test_roundtrip(void)
{
    static const uint8_t len_by_cin[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1}; /* USB MIDI 1.0, table 4-1 */
    static uint8_t in[60000], canon[60000], back[60000];
    int ni = 0, nc = 0, nb = 0, msgs = 0;
    uint8_t running = 0;
    while (ni < 59000) {
        uint32_t kind = rnd(10);
        msgs++;
        if (kind < 6) { /* channel message, with running status when it can */
            uint8_t st = (uint8_t)(0x80 + rnd(7) * 0x10 + rnd(16)), nd = (st & 0xE0) == 0xC0 ? 1 : 2;
            if (st != running || rnd(2))
                in[ni++] = st;
            canon[nc++] = st;
            running = st;
            for (int i = 0; i < nd; i++) {
                uint8_t d = (uint8_t)rnd(128);
                in[ni++] = d;
                canon[nc++] = d;
            }
        } else if (kind < 8) { /* SysEx, 0..40 data bytes */
            int n = (int)rnd(41);
            in[ni++] = canon[nc++] = 0xF0;
            for (int i = 0; i < n; i++)
                in[ni++] = canon[nc++] = (uint8_t)rnd(128);
            in[ni++] = canon[nc++] = 0xF7;
            running = 0;
        } else if (kind < 9) { /* system common */
            static const uint8_t sc[] = {0xF1, 0xF2, 0xF3, 0xF6};
            uint8_t st = sc[rnd(4)], nd = st == 0xF2 ? 2 : st == 0xF6 ? 0 : 1;
            in[ni++] = canon[nc++] = st;
            for (int i = 0; i < nd; i++)
                in[ni++] = canon[nc++] = (uint8_t)rnd(128);
            running = 0;
        } else { /* real time, between messages */
            in[ni++] = canon[nc++] = (uint8_t)(0xF8 + rnd(8));
        }
    }
    din_init();
    int bad_cable = 0;
    for (int i = 0; i < ni; i++) {
        uint8_t k = din_parse(in[i]);
        for (int j = 0; j < k; j++) {
            bad_cable += din_ev[j][0] >> 4 != CABLE_DIN;
            for (int b = 0; b < len_by_cin[din_ev[j][0] & 15]; b++)
                back[nb++] = din_ev[j][1 + b];
        }
    }
    CHECK(nb == nc && !memcmp(back, canon, (size_t)nc) && !bad_cable && !din_rx_stray && !din_rx_cut,
          "round trip of %d messages (%d bytes, %d with every status): %d bytes back, cable errors %d", msgs, ni, nc,
          nb, bad_cable);
    printf("  round trip: %d random messages, %d bytes in, %d bytes with every status, same bytes back\n", msgs, ni,
           nc);
}

/* ---- 4. the send ring: what fits, and nothing written over ---- */
static void put_rx(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3)
{
    umidi_rx[0] = b0;
    umidi_rx[1] = b1;
    umidi_rx[2] = b2;
    umidi_rx[3] = b3;
}

static void test_send_ring(void)
{
    fresh_device();
    int k;
    for (k = 0; k < 100; k++) {
        put_rx(0x19, 0x90, (uint8_t)k, 0x40);
        if (!din_send())
            break;
    }
    /* the first event's first byte left at once (the kick): 2 + 3 * 41 = 125 of 127 */
    CHECK(k == 42 && wire_n == 1 && din_tx_waits == 1, "send ring: %d 3-byte events taken (expected 42), waits %u", k,
          din_tx_waits);
    put_rx(0x1C, 0xC0, 0x05, 0);
    CHECK(din_send(), "a 2-byte event fits the last 2 slots");
    put_rx(0x1F, 0xF8, 0, 0);
    CHECK(!din_send(), "a 1-byte event with the ring full");
    uart_tick();
    CHECK(din_send(), "a 1-byte event after one byte left");
    while (uart_tick())
        ;
    int ok = wire_n == 1 + 125 + 2 + 1;
    for (int i = 0; i < 42 && ok; i++)
        ok = wire[3 * i] == 0x90 && wire[3 * i + 1] == i && wire[3 * i + 2] == 0x40;
    ok = ok && wire[126] == 0xC0 && wire[127] == 0x05 && wire[128] == 0xF8;
    CHECK(ok, "send ring: %d bytes on the wire, in order", wire_n);
    CHECK(din_tx_bytes == wire_n && din_tx_events == 44, "tx counters: %u bytes, %u events", din_tx_bytes,
          din_tx_events);
    put_rx(0x19, 0x90, 1, 2);
    CHECK(din_send() && wire_n == 129 + 1, "after the ring ran dry, a new event starts at once");
    while (uart_tick())
        ;
    CHECK(wire_n == 132, "and all of it leaves: %d", wire_n);
}

/* ---- 5. B1 end to end, with the cable from MIDI OUT to MIDI IN ---- */
static int events_equal(const uint8_t *a, const uint8_t *b, int n) { return !memcmp(a, b, (size_t)n); }

static void test_loop_small(void)
{
    uint8_t p[64];
    int n = hex("09 90 3C 7F  14 F0 7D 01 14 02 03 04 16 05 F7 00  19 90 40 50", p);
    fresh_device();
    loop_cable = 1;
    host_send(p, n);
    int passes = run(n, 200);
    CHECK(in_taken_bytes == n && events_equal(taken, p, n),
          "loop: a note on Controls and a SysEx and a note on MIDI DIN come back the same (%d of %d bytes, %d passes)",
          in_taken_bytes, n, passes);
    if (in_taken_bytes != n || !events_equal(taken, p, n))
        dump("back", taken, in_taken_bytes);
    uint8_t w[16];
    int nw = hex("F0 7D 01 02 03 04 05 F7 90 40 50", w);
    CHECK(wire_n == nw && !memcmp(wire, w, (size_t)nw), "loop: the bytes on the wire (%d)", wire_n);
    CHECK(din_rx_bytes == nw && din_rx_events == 4 && din_tx_events == 4 && !din_rx_dropped && !din_framing &&
              !din_rx_stray && !din_rx_cut,
          "loop counters: rx %u bytes %u events, tx %u events", din_rx_bytes, din_rx_events, din_tx_events);
    CHECK(rearms == 1, "loop: EP2 given back %d times for one packet", rearms);
}

static void test_loop_big_sysex(void)
{
    /* one SysEx of 1000 data bytes: F0, 1000 bytes, F7 = 1002 bytes, 334
     * events, 1336 bytes of USB packets (512, 512, 312) */
    static uint8_t p[2048], bytes[1100];
    int nb = 0, np = 0;
    bytes[nb++] = 0xF0;
    for (int i = 0; i < 1000; i++)
        bytes[nb++] = (uint8_t)(i * 7 & 0x7F);
    bytes[nb++] = 0xF7;
    for (int i = 0; i < nb; i += 3) {
        int left = nb - i;
        p[np++] = (uint8_t)(CABLE_DIN << 4 | (left > 3 ? CIN_SYSEX_START : CIN_SYSEX_START + left));
        for (int j = 0; j < 3; j++)
            p[np++] = j < left ? bytes[i + j] : 0;
    }
    fresh_device();
    loop_cable = 1;
    host_send(p, 512);
    host_send(p + 512, 512);
    host_send(p + 1024, np - 1024);
    run(np, 10);
    CHECK(rearms == 0, "big SysEx: EP2 given back (%d) while the send ring was full", rearms);
    int passes = 10 + run(np, 5000);
    CHECK(in_taken_bytes == np && events_equal(taken, p, np), "big SysEx: %d of %d bytes back in %d passes",
          in_taken_bytes, np, passes);
    CHECK(wire_n == nb && !memcmp(wire, bytes, (size_t)nb), "big SysEx: %d of %d bytes on the wire", wire_n, nb);
    CHECK(rearms == 3, "big SysEx: EP2 given back %d times for 3 packets", rearms);
    CHECK(din_tx_waits > 0 && !din_rx_dropped && din_rx_peak <= 32, "big SysEx: waits %u, dropped %u, ring peak %u",
          din_tx_waits, din_rx_dropped, din_rx_peak);
    printf("  big SysEx: 1002 bytes through the cable in %d passes, the host held %u times\n", passes, din_tx_waits);
}

/* ---- 6. DIN IN while the host does not read ---- */
static void test_in_backpressure(void)
{
    fresh_device();
    receive(0x90);
    for (int i = 0; i < 100; i++) { /* 100 notes with running status: 201 bytes */
        receive((uint8_t)i);
        receive(0x40);
    }
    for (int k = 0; k < 20; k++)
        b1_pass(); /* the host reads nothing */
    /* each pass flushes what it staged, so the first packet leaves with the
     * 15 notes of pass 1's 32 bytes; the second fills up with 16 */
    CHECK(in_waiting == 2 && inlen[0] + inlen[1] == 4 * din_rx_events && din_rx_events == 31,
          "EP6 full: %d buffers wait (%d + %d bytes), %u events made", in_waiting, inlen[0], inlen[1], din_rx_events);
    CHECK(din_rx_peak == 201 && !din_rx_dropped, "the rest waits in the ring: peak %u, dropped %u", din_rx_peak,
          din_rx_dropped);
    run(400, 100);
    int ok = in_taken_bytes == 400;
    for (int i = 0; i < 100 && ok; i++)
        ok = taken[4 * i] == 0x19 && taken[4 * i + 1] == 0x90 && taken[4 * i + 2] == i && taken[4 * i + 3] == 0x40;
    CHECK(ok, "all 100 notes, in order, once the host reads (%d bytes)", in_taken_bytes);

    /* a full ring: 255 bytes kept, the rest dropped and counted */
    fresh_device();
    for (int i = 0; i < 300; i++)
        receive(0xF8);
    CHECK(din_rx_bytes == 255 && din_rx_dropped == 45, "ring full: %u kept, %u dropped", din_rx_bytes, din_rx_dropped);
    for (int i = 0; i < 300; i++)
        receive(0xF8);
    CHECK(din_rx_dropped == 255, "dropped stops at 255: %u", din_rx_dropped);
    run(255 * 4, 100);
    CHECK(in_taken_bytes == 255 * 4, "the 255 kept arrive: %d events", in_taken_bytes / 4);
}

/* ---- 7. before configuration, and the odd cases ---- */
static void test_unconfigured(void)
{
    fresh_device();
    usb_config = 0;
    receive(0x90);
    receive(0x3C);
    b1_pass();
    CHECK(din_rx_events == 0 && in_waiting == 0, "unconfigured: nothing sent");
    setup(0x00, 9, 1, 0);
    receive(0x7F); /* would end the note if the parser had kept "90 3C" */
    run(4, 5);
    CHECK(in_taken_bytes == 0 && din_rx_stray == 1, "bytes from before the configuration are gone (stray %u)",
          din_rx_stray);
    receive_stop(0xFE, 0);
    CHECK(din_framing == 1, "a stop bit of 0 is counted: %u", din_framing);
}

static void test_no_port(void)
{
    uint8_t p[12];
    int n = hex("29 90 3C 7F  F9 90 3C 7F  09 90 3D 7F", p);
    fresh_device();
    host_send(p, n);
    run(4, 5);
    CHECK(in_taken_bytes == 4 && taken[2] == 0x3D && umidi_no_port == 2 && rearms == 1,
          "cables 2 and 15 dropped (%u), cable 0 still echoed", umidi_no_port);
}

static void test_debug_block(void)
{
    const uint8_t *d = FX2_XBUF(DEBUG_ADDR);
    fresh_device();
    debug_boot('1');
    CHECK(!memcmp(d, "K2B1", 4) && d[4] == 2, "debug block: magic K2B1, layout 2");
    loop_cable = 1;
    uint8_t p[16];
    int n = hex("19 90 3C 7F 1F F8 00 00", p);
    host_send(p, n);
    run(n, 50);
    receive_stop(0x80, 0); /* a stray byte, with a bad stop bit */
    b1_pass();
    const struct fwb_debug *g = (const struct fwb_debug *)d;
    CHECK(g->din_rx_bytes == 5 && g->din_rx_events == 2 && g->din_tx_bytes == 4 && g->din_tx_events == 2,
          "debug block: rx %u bytes %u events, tx %u bytes %u events", g->din_rx_bytes, g->din_rx_events,
          g->din_tx_bytes, g->din_tx_events);
    CHECK(g->din_framing == 1 && g->din_rx_stray == 0 && g->din_rx_dropped == 0, "debug block: framing %u",
          g->din_framing);
    CHECK(d[0x60] == 5 && d[0x6D] == 1, "debug block: offsets 0x60 and 0x6D");
    uint8_t rx[5] = {0x90, 0x3C, 0x7F, 0xF8, 0x80}, tx[4] = {0x90, 0x3C, 0x7F, 0xF8};
    CHECK(!memcmp(g->din_rx_last, rx, 5) && !memcmp(g->din_tx_last, tx, 4) && d[0x70] == 0x90 && d[0x78] == 0x90,
          "debug block: the last bytes each way");
}

int main(void)
{
    test_init();
    test_parser();
    test_roundtrip();
    test_send_ring();
    test_loop_small();
    test_loop_big_sysex();
    test_in_backpressure();
    test_unconfigured();
    test_no_port();
    test_debug_block();
    printf("test_din: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
