/*
 * Host tests for fw/common/midi.c and its place in ep1.c (M6): the UART
 * setup, the receive ring and its ISR, report 06 and its priority over the
 * input reports, and commands 06 and 07, under gcc against the mock register
 * file (fx2regs.h, FX2_HOST_TEST). The test plays the UART: a received byte is
 * SBUF0 plus RI and a call of the ISR; every byte sent reaches host_uart_tx,
 * which can raise TI and call the ISR as the hardware would once it left.
 *
 * Expected behaviour is stock v8's (FIRMWARE_NOTES 10.21), with midi.h's three
 * changes (07 stops at the packet's end, a full ring drops new bytes, a send
 * gives up waiting after about 2 ms).
 */
#include "ep1.h"
#include "fx2regs.h"
#include "inputs.h"
#include "midi.h"
#include <stdio.h>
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

#define UNTOUCHED 0xEE

/* ---- the input side, stubbed: one IO report can be made pending ---- */
static int input_pending;
uint8_t inputs_report(void)
{
    if (!input_pending)
        return 0;
    input_pending = 0;
    EP1INBUF[0] = 0x04;
    EP1INBC = 9;
    return 1;
}
uint8_t inputs_send_io(void) { return 0; }
uint8_t inputs_send_analog(void) { return 0; }
uint8_t inputs_send_erp(void) { return 0; }

/* ---- the UART ---- */
static uint8_t sent[256];
static int nsent, auto_ti = 1;
void host_uart_tx(uint8_t b)
{
    if (nsent < (int)sizeof sent)
        sent[nsent] = b;
    nsent++;
    if (auto_ti) { /* the byte leaves: TI, and the ISR */
        SCON0 |= SCON0_TI;
        midi_isr();
    }
}

static void receive(uint8_t b)
{
    SBUF0 = b;
    SCON0 |= SCON0_RI;
    midi_isr();
    CHECK(!(SCON0 & SCON0_RI), "the ISR left RI set");
}

/* EP1 IN is free and no command is waiting: what does a pass send? */
static int idle_pass(void)
{
    EP1INCS = 0;
    EP1OUTCS = EPCS_BUSY; /* OUT armed, empty */
    EP1INBC = UNTOUCHED;
    memset(EP1INBUF, 0x55, EP1_SIZE);
    return ep1_poll();
}

/* A command arrives and is handled; returns the reply length (0: none). */
static int command(const uint8_t *pkt, uint8_t n)
{
    memset(EP1OUTBUF, 0x77, EP1_SIZE);
    memcpy(EP1OUTBUF, pkt, n);
    memset(EP1INBUF, 0x55, EP1_SIZE);
    EP1OUTBC = n;
    EP1INBC = UNTOUCHED;
    EP1OUTCS = 0;
    EP1INCS = 0;
    CHECK(ep1_poll() == 1, "cmd %02x not handled", pkt[0]);
    CHECK(EP1OUTBC == 0, "cmd %02x: OUT not re-armed", pkt[0]);
    return EP1INBC == UNTOUCHED ? 0 : EP1INBC;
}

static int ring_bytes(void) { return (midi_w + MIDI_RING - midi_r) % MIDI_RING; }

static void test_init(void)
{
    memset(fx2_sfr, 0xAA, sizeof fx2_sfr);
    CKCON = 0x01; /* its reset value: MOVX stretch 1 */
    IE = 0;
    IP = 0;
    midi_init();
    CHECK(TL2 == 0 && TH2 == 0 && RCAP2H == 0xFF && RCAP2L == 0xE8, "timer 2: reload ffe8 (24), %02x%02x", RCAP2H,
          RCAP2L);
    CHECK(T2CON == 0x34, "T2CON %02x, stock 34 (RCLK, TCLK, TR2)", T2CON);
    CHECK(SCON0 == 0x50, "SCON0 %02x, stock 50 (mode 1, receive on, TI and RI clear)", SCON0);
    CHECK(CKCON == 0x31, "CKCON %02x: timers 1 and 2 at CLKOUT/4, the stretch left at 1 (stock writes f7)", CKCON);
    CHECK(IE == IE_ES0 && IP == IP_PS0, "IE %02x, IP %02x: the UART interrupt on, high priority, EA left alone", IE, IP);
    CHECK(!midi_pending() && midi_rx_bytes == 0 && midi_tx_bytes == 0, "nothing waiting");
}

static void test_receive_and_report(void)
{
    midi_init();
    CHECK(idle_pass() == 0, "nothing to send, nothing sent");
    receive(0x90);
    receive(0x3C);
    receive(0x64);
    CHECK(midi_pending() && midi_rx_bytes == 3, "three bytes waiting");
    CHECK(idle_pass() == 2, "a pass sends the report");
    static const uint8_t want[6] = {0x06, 0x00, 0x03, 0x90, 0x3C, 0x64};
    CHECK(EP1INBC == 6 && !memcmp(EP1INBUF, want, 6), "report: 06 00 03 90 3c 64, length 6 (%u)", EP1INBC);
    CHECK(EP1INBUF[6] == 0x55, "the bytes past the report are left as they were, as on stock");
    CHECK(!midi_pending() && midi_reports == 1, "the ring is empty, one report counted");

    /* while IN holds the report, nothing more is sent */
    receive(0xF8);
    EP1INCS = EPCS_BUSY;
    EP1OUTCS = EPCS_BUSY;
    EP1INBC = UNTOUCHED;
    CHECK(ep1_poll() == 0 && EP1INBC == UNTOUCHED && midi_pending(), "IN busy: the byte waits");
    CHECK(idle_pass() == 2 && EP1INBC == 4 && EP1INBUF[3] == 0xF8, "then goes in the next pass");

    /* MIDI before the input reports, as stock's ep1_service */
    receive(0xFE);
    input_pending = 1;
    CHECK(idle_pass() == 2 && EP1INBUF[0] == 0x06, "MIDI and an input report waiting: MIDI first (%02x)",
          EP1INBUF[0]);
    CHECK(idle_pass() == 2 && EP1INBUF[0] == 0x04, "then the input report (%02x)", EP1INBUF[0]);

    /* 70 bytes: 61, then 9, in order */
    for (int i = 0; i < 70; i++)
        receive((uint8_t)i);
    int ok = idle_pass() == 2 && EP1INBC == 64 && EP1INBUF[2] == 61;
    for (int i = 0; i < 61; i++)
        ok &= EP1INBUF[3 + i] == i;
    CHECK(ok, "70 bytes: the first report carries 61 (%u)", EP1INBUF[2]);
    ok = idle_pass() == 2 && EP1INBC == 12 && EP1INBUF[2] == 9;
    for (int i = 0; i < 9; i++)
        ok &= EP1INBUF[3 + i] == 61 + i;
    CHECK(ok, "and the second the other 9, in order");
}

static void test_ring_full(void)
{
    midi_init();
    for (int i = 0; i < 205; i++)
        receive((uint8_t)(i + 1));
    CHECK(ring_bytes() == MIDI_RING - 1 && midi_rx_bytes == MIDI_RING - 1 && midi_rx_dropped == 6,
          "205 bytes into 200 slots: %d kept, %u dropped (one slot stays empty)", ring_bytes(), midi_rx_dropped);
    int got = 0, ok = 1;
    while (idle_pass() == 2 && got < 400) {
        for (int i = 0; i < EP1INBUF[2]; i++)
            ok &= EP1INBUF[3 + i] == (uint8_t)(got + i + 1);
        got += EP1INBUF[2];
    }
    CHECK(got == MIDI_RING - 1 && ok, "the 199 kept come out in order (%d), the newest dropped", got);
    for (int i = 0; i < 600; i++)
        receive(0);
    CHECK(midi_rx_dropped == 255, "the drop count stops at 255 (%u)", midi_rx_dropped);
    while (idle_pass() == 2)
        ;
    receive(0x42);
    CHECK(idle_pass() == 2 && EP1INBUF[2] == 1 && EP1INBUF[3] == 0x42 && midi_w != 0,
          "after wrapping round, still in order (indices %u/%u)", midi_w, midi_r);
}

static void test_cmd06(void)
{
    midi_init();
    static const uint8_t rd0[2] = {0x06, 0x00};
    CHECK(command(rd0, 2) == 3 && EP1INBUF[0] == 6 && EP1INBUF[1] == 0 && EP1INBUF[2] == 0 && EP1INBUF[3] == 0,
          "06 with nothing waiting: 06 00 00, length 3");
    /* bytes waiting when a 06 arrives: as on stock, the pass sends them as the
     * report first and leaves the command for the next pass, which then finds
     * the ring empty */
    receive(0xB0);
    receive(0x07);
    static const uint8_t rd1[2] = {0x06, 0x01};
    memcpy(EP1OUTBUF, rd1, 2);
    EP1OUTBC = 2;
    EP1OUTCS = 0;
    EP1INCS = 0;
    EP1INBC = UNTOUCHED;
    static const uint8_t want[5] = {0x06, 0x00, 0x02, 0xB0, 0x07};
    CHECK(ep1_poll() == 2 && EP1INBC == 5 && !memcmp(EP1INBUF, want, 5) && EP1OUTBC == 2,
          "06 01 with two bytes waiting: the report goes first (port 0), the command waits");
    int n = command(rd1, 2);
    CHECK(n == 3 && EP1INBUF[1] == 1 && EP1INBUF[2] == 0 && ep1_last_reply == 3,
          "then the 06 01 itself: 06 01 00, its port echoed (%d)", n);
}

static void test_cmd07(void)
{
    midi_init();
    nsent = 0;
    static const uint8_t wr[7] = {0x07, 0x00, 0x04, 0xF0, 0x7D, 0x01, 0xF7};
    int n = command(wr, 7);
    CHECK(n == 3 && EP1INBUF[0] == 7 && EP1INBUF[1] == 0 && EP1INBUF[2] == 4 && EP1INBUF[3] == 0,
          "07 00 04: reply 07 00 04, length 3 (%d: %02x %02x %02x)", n, EP1INBUF[0], EP1INBUF[1], EP1INBUF[2]);
    CHECK(nsent == 4 && !memcmp(sent, wr + 3, 4), "the four bytes went out in order (%d)", nsent);
    CHECK(midi_tx_bytes == 4 && midi_tx_timeouts == 0, "counted, no waits gave up");

    nsent = 0;
    static const uint8_t wr1[5] = {0x07, 0x01, 0x02, 0x90, 0x40};
    CHECK(command(wr1, 5) == 3 && EP1INBUF[1] == 1 && EP1INBUF[2] == 0 && nsent == 0,
          "07 on port 1: nothing sent, reply 07 01 00");

    /* n past the packet: stock would read on; the clone stops at 61 */
    nsent = 0;
    uint8_t big[64] = {0x07, 0x00, 200};
    for (int i = 3; i < 64; i++)
        big[i] = (uint8_t)i;
    CHECK(command(big, 64) == 3 && EP1INBUF[2] == 61 && nsent == 61 && !memcmp(sent, big + 3, 61),
          "07 with n 200: 61 bytes sent, the packet's own (%d)", nsent);

    /* no TI ever: each send after the first gives up waiting, and still goes */
    midi_init();
    nsent = 0;
    auto_ti = 0;
    static const uint8_t wr3[6] = {0x07, 0x00, 0x03, 0xFA, 0xFB, 0xFC};
    CHECK(command(wr3, 6) == 3 && EP1INBUF[2] == 3 && nsent == 3, "no TI: all three still sent (%d)", nsent);
    CHECK(midi_tx_timeouts == 2, "two waits gave up (%u)", midi_tx_timeouts);
    SCON0 |= SCON0_TI;
    midi_isr();
    CHECK(!(SCON0 & SCON0_TI), "a late TI is cleared by the ISR");
    auto_ti = 1;
    nsent = 0;
    static const uint8_t wr4[4] = {0x07, 0x00, 0x01, 0xFE};
    CHECK(command(wr4, 4) == 3 && nsent == 1 && midi_tx_timeouts == 2, "and the next send does not wait");
}

int main(void)
{
    ep1_init();
    test_init();
    test_receive_and_report();
    test_ring_full();
    test_cmd06();
    test_cmd07();
    printf("midi tests: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
