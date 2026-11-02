/*
 * Host tests for fw/common/ep1.c: the EP1 dispatcher under gcc against the
 * mock register file (fx2regs.h, FX2_HOST_TEST). The mock has no USB core,
 * so the test plays it: it puts a command in EP1OUTBUF, clears the BUSY bits
 * the core would clear, calls ep1_poll() and reads what would go to the host.
 *
 * Expected behaviour is stock v8's (dump 0x0788..0x09EF, FIRMWARE_NOTES 4.2)
 * and the device-info reply measured on the unit (4.1).
 */
#include "ep1.h"
#include "fx2regs.h"
#include <stdio.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];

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

#define UNTOUCHED 0xEE /* byte counts start here, so "not written" is visible */

static const uint8_t v8_info[15] = {0x01, 0x08, 0x00, 0x02, 0x08, 0x03, 0x20, 0x00,
                                    0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02};

/* A command has arrived: OUT holds it, both buffers belong to the firmware. */
static void arrive(const uint8_t *pkt, uint8_t n)
{
    memset(EP1OUTBUF, 0x77, EP1_SIZE); /* stale bytes past the packet */
    memcpy(EP1OUTBUF, pkt, n);
    memset(EP1INBUF, 0x55, EP1_SIZE); /* the previous reply's leftovers */
    EP1OUTBC = n;
    EP1INBC = UNTOUCHED;
    EP1OUTCS = 0;
    EP1INCS = 0;
}

/* Runs one command. Returns the reply length (0 = none) or -1 if not handled. */
static int run(const uint8_t *pkt, uint8_t n)
{
    arrive(pkt, n);
    if (!ep1_poll())
        return -1;
    CHECK(EP1OUTBC == 0, "cmd %02x: OUT not re-armed", pkt[0]);
    CHECK(EP1INBUF[0] == pkt[0], "cmd %02x: byte 0 is %02x, not the echo", pkt[0], EP1INBUF[0]);
    CHECK(ep1_last[0] == n && ep1_last[1] == pkt[0], "cmd %02x: ep1_last %02x %02x", pkt[0], ep1_last[0], ep1_last[1]);
    int len = EP1INBC == UNTOUCHED ? 0 : EP1INBC;
    CHECK(ep1_last_reply == len, "cmd %02x: ep1_last_reply %u, sent %d", pkt[0], ep1_last_reply, len);
    /* stock zeroes the whole IN buffer before every command, reply or not */
    int dirty = -1;
    for (int i = len ? len : 1; i < EP1_SIZE && dirty < 0; i++)
        if (EP1INBUF[i])
            dirty = i;
    CHECK(dirty < 0, "cmd %02x: IN byte %d is %02x, not zeroed", pkt[0], dirty, dirty < 0 ? 0 : EP1INBUF[dirty]);
    return len;
}

int main(void)
{
    /* init: both endpoints bulk, OUT armed */
    EP1OUTCFG = EP1INCFG = 0;
    EP1OUTBC = UNTOUCHED;
    ep1_init();
    CHECK(EP1OUTCFG == 0xA0 && EP1INCFG == 0xA0, "EP1 config %02x/%02x, stock writes a0/a0", EP1OUTCFG, EP1INCFG);
    CHECK(EP1OUTBC == 0, "ep1_init did not arm OUT");

    /* nothing happens while OUT is armed (empty) or IN still holds a reply */
    static const uint8_t info[1] = {0x01};
    arrive(info, 1);
    EP1OUTCS = EPCS_BUSY;
    CHECK(ep1_poll() == 0 && EP1INBC == UNTOUCHED && EP1INBUF[1] == 0x55, "handled a command with OUT empty");
    arrive(info, 1);
    EP1INCS = EPCS_BUSY;
    CHECK(ep1_poll() == 0 && EP1INBC == UNTOUCHED && EP1INBUF[1] == 0x55, "overwrote IN while the host had not taken it");
    CHECK(EP1OUTBC == 1, "re-armed OUT without handling the command");

    /* 01 GET_DEVICE_INFO: v8's 15 bytes */
    int n = run(info, 1);
    CHECK(n == 15 && !memcmp(EP1INBUF, v8_info, 15), "01: %d bytes, not v8's reply", n);

    /* 05 WRITE_IO: acknowledged, nothing else */
    static const uint8_t wio[4] = {0x05, 0x12, 0x34, 0x56};
    CHECK(run(wio, 4) == 1, "05: not a 1-byte ack");

    /* 0b AUTO_MSG: three flags stored, 1-byte ack */
    static const uint8_t am[4] = {0x0b, 0xff, 0x02, 0x05};
    CHECK(run(am, 4) == 1, "0b: not a 1-byte ack");
    CHECK(ep1_auto_io == 0xff && ep1_auto_analog == 0x02 && ep1_auto_erp == 0x05, "0b: flags %02x %02x %02x",
          ep1_auto_io, ep1_auto_analog, ep1_auto_erp);
    static const uint8_t off[4] = {0x0b, 0, 0, 0};
    run(off, 4);
    CHECK(!ep1_auto_io && !ep1_auto_analog && !ep1_auto_erp, "0b 00 00 00 did not clear the flags");
    /* a short 0b reads the stale buffer bytes, as stock does (it never checks the length) */
    static const uint8_t short_am[1] = {0x0b};
    run(short_am, 1);
    CHECK(ep1_auto_io == 0x77 && ep1_auto_analog == 0x77 && ep1_auto_erp == 0x77, "short 0b: flags %02x %02x %02x",
          ep1_auto_io, ep1_auto_analog, ep1_auto_erp);

    /* no reply: 09 (stock), the peripheral commands until their milestone, and stock's default */
    static const uint8_t silent[] = {0x09, 0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x0c,
                                     0x0f, 0x0a, 0x0d, 0x0e, 0x10, 0x7f, 0x80, 0xff};
    for (unsigned i = 0; i < sizeof silent; i++) {
        uint8_t pkt[33] = {silent[i]};
        int r = run(pkt, silent[i] == 0x0c ? 33 : 4);
        CHECK(r == 0, "%02x: replied %d bytes, expected none", silent[i], r);
    }

    /* a zero-length OUT packet dispatches on whatever byte 0 holds, like stock */
    arrive(info, 0);
    EP1OUTBUF[0] = 0x01; /* left over from an earlier 01 */
    CHECK(ep1_poll() == 1 && EP1INBC == 15 && ep1_last[0] == 0, "zero-length packet");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ep1 tests passed", checks, fails);
    return fails != 0;
}
