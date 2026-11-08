/*
 * A model of the FX2's USB core on fw-B's two data endpoints, for the host
 * tests (test_umidi.c, test_din.c). Included once per test program; it uses
 * the program's CHECK().
 *   EP2 OUT  the host's packets wait in a queue; one at a time sits in
 *            EP2FIFOBUF with EMPTY clear, and the next comes in when the
 *            firmware gives the buffer back (EP2_REARM).
 *   EP6 IN   two buffers; each commit takes one, FULL is set when both wait
 *            for the host, and the host takes them in order (host_take).
 * EP0: setup() hands usb_poll() one SETUP packet.
 */
#ifndef FWB_TEST_MODEL_H
#define FWB_TEST_MODEL_H

#include "debug.h"
#include "fx2regs.h"
#include "usb.h"
#include <string.h>

void host_ep0_arm(uint8_t n) { (void)n; }
void delay_ms(uint16_t ms) { (void)ms; }

/* ---- EP2 OUT: the host's packets ---- */
#define QMAX 64
static uint8_t q[QMAX][512];
static int qlen[QMAX], qhead, qtail, rearms;

static void ep2_load(void)
{
    if (qhead == qtail) {
        EP2CS |= EPCS_EMPTY;
        return;
    }
    memcpy(EP2FIFOBUF, q[qhead % QMAX], (size_t)qlen[qhead % QMAX]);
    EP2BCH = (uint8_t)(qlen[qhead % QMAX] >> 8);
    EP2BCL = (uint8_t)qlen[qhead % QMAX];
    qhead++;
    EP2CS &= ~EPCS_EMPTY;
}

void host_ep2_rearm(void)
{
    rearms++;
    ep2_load();
}

static void host_send(const uint8_t *p, int n)
{
    memcpy(q[qtail % QMAX], p, (size_t)n);
    qlen[qtail % QMAX] = n;
    qtail++;
    if (EP2CS & EPCS_EMPTY)
        ep2_load();
}

/* ---- EP6 IN: two buffers, then FULL ---- */
static uint8_t inbuf[2][64];
static int inlen[2], in_waiting, in_taken_bytes;
static uint8_t taken[8192];

void host_ep6_commit(uint8_t n)
{
    CHECK(in_waiting < 2, "commit with both EP6 buffers full");
    CHECK(n > 0 && n <= 64 && n % 4 == 0, "EP6 packet of %u bytes", n);
    memcpy(inbuf[in_waiting], EP6FIFOBUF, n);
    inlen[in_waiting] = n;
    in_waiting++;
    if (in_waiting == 2)
        EP6CS |= EPCS_FULL;
}

/* The host reads one IN packet, if there is one. Returns its length. */
static int host_take(void)
{
    if (!in_waiting)
        return 0;
    int n = inlen[0];
    memcpy(taken + in_taken_bytes, inbuf[0], (size_t)n);
    in_taken_bytes += n;
    memmove(inbuf[0], inbuf[1], 64);
    inlen[0] = inlen[1];
    in_waiting--;
    EP6CS &= ~EPCS_FULL;
    return n;
}

static void reset_model(void)
{
    qhead = qtail = rearms = 0;
    in_waiting = in_taken_bytes = 0;
    EP2CS = EPCS_EMPTY;
    EP6CS = 0;
}

static void setup(uint8_t type, uint8_t req, uint16_t value, uint16_t index)
{
    uint8_t s[8] = {type, req, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)index, (uint8_t)(index >> 8), 0, 0};
    memcpy(SETUPDAT, s, 8);
    USBIRQ |= USBIRQ_SUDAV;
    if (usb_poll())
        debug_setup();
}

#endif
