/*
 * Host tests for firmware/common/umidi.c (the USB-MIDI event stream) and debug.c,
 * under gcc against a mock register file, with tests/model.h standing in for
 * the FX2's core on both data endpoints. The loopback is B0's main loop body
 * (B0's b0.c, tag research-2026-12), copied here.
 */
#include "debug.h"
#include "desc.h"
#include "fx2regs.h"
#include "umidi.h"
#include "usb.h"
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

#include "model.h"

/* B0's main loop body. */
static void pass(void)
{
    uint8_t n;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < 32 && umidi_can_put() && umidi_get(); n++)
        umidi_put(umidi_rx[0], umidi_rx[1], umidi_rx[2], umidi_rx[3]);
    umidi_flush();
    debug_state();
}

static void ev(uint8_t *p, int i)
{
    p[0] = (uint8_t)(((i & 1) << 4) | CIN_NOTE_ON); /* alternate cables 0 and 1 */
    p[1] = 0x90;
    p[2] = (uint8_t)(i & 0x7F);
    p[3] = (uint8_t)((i >> 7) + 1);
}

static void test_unconfigured(void)
{
    reset_model();
    umidi_init();
    usb_config = 0;
    uint8_t p[4];
    ev(p, 0);
    host_send(p, 4);
    CHECK(!umidi_get(), "event taken before configuration");
    CHECK(!umidi_can_put() && !umidi_put(0x09, 0x90, 1, 1), "event queued before configuration");
}

static void test_configure(void)
{
    reset_model();
    setup(0x00, 9, 1, 0);
    CHECK(usb_config == 1 && rearms == 2, "configured, EP2 armed %d times", rearms);
}

static void test_small_packet(void)
{
    uint8_t p[12];
    for (int i = 0; i < 3; i++)
        ev(p + 4 * i, i);
    rearms = 0;
    host_send(p, 12);
    for (int i = 0; i < 3; i++) {
        CHECK(umidi_get() == 1 && !memcmp(umidi_rx, p + 4 * i, 4), "event %d of 3", i);
        CHECK(rearms == (i == 2), "EP2 given back after event %d: %d", i, rearms);
    }
    CHECK(!umidi_get(), "a fourth event from a 3-event packet");
}

static void test_padding_and_empty(void)
{
    uint8_t p[16] = {0};
    ev(p, 5);
    ev(p + 12, 6); /* p[4..11]: two all-zero events, as a host might pad */
    uint16_t sk = umidi_skipped;
    host_send(p, 16);
    CHECK(umidi_get() && umidi_rx[2] == 5, "first event before the padding");
    CHECK(umidi_get() && umidi_rx[2] == 6, "event after the padding");
    CHECK(umidi_skipped == sk + 2, "padding skipped: %u", umidi_skipped - sk);
    rearms = 0;
    host_send(p, 0); /* a zero-length packet */
    CHECK(!umidi_get() && rearms == 1, "zero-length packet: given back %d times", rearms);
    host_send(p, 3); /* shorter than one event */
    CHECK(!umidi_get() && rearms == 2, "3-byte packet: given back");
}

static void test_peek(void)
{
    uint8_t p[12] = {0};
    ev(p, 40);
    ev(p + 8, 41); /* p[4..7]: padding */
    rearms = 0;
    uint16_t before = umidi_out_events;
    host_send(p, 12);
    CHECK(umidi_peek() && umidi_rx[2] == 40, "peek: first event");
    CHECK(umidi_peek() && umidi_rx[2] == 40 && umidi_out_events == before, "peek again: the same event, not taken");
    umidi_next();
    CHECK(umidi_out_events == before + 1 && rearms == 0, "next: taken, buffer kept");
    CHECK(umidi_peek() && umidi_rx[2] == 41, "peek after next: padding skipped, second event");
    CHECK(rearms == 0, "buffer given back before its last event was taken");
    umidi_next();
    CHECK(rearms == 1 && umidi_out_events == before + 2, "next on the last event: buffer given back");
    umidi_next(); /* nothing peeked: no effect */
    CHECK(rearms == 1 && umidi_out_events == before + 2, "next with nothing peeked changed something");
    CHECK(!umidi_peek(), "peek on an empty endpoint");
}

static void test_loopback_512(void)
{
    uint8_t p[512];
    for (int i = 0; i < 128; i++)
        ev(p + 4 * i, i);
    in_taken_bytes = 0;
    rearms = 0;
    host_send(p, 512);
    host_send(p, 512);
    int passes = 0;
    while (in_taken_bytes < 1024 && passes < 100) {
        pass();
        passes++;
        while (host_take())
            ;
    }
    CHECK(in_taken_bytes == 1024, "loopback: %d of 1024 bytes back", in_taken_bytes);
    CHECK(!memcmp(taken, p, 512) && !memcmp(taken + 512, p, 512), "loopback: events changed or reordered");
    CHECK(rearms == 2, "loopback: EP2 given back %d times for 2 packets", rearms);
    printf("  512-byte packets: 1024 bytes echoed in %d passes\n", passes);
}

static void test_backpressure(void)
{
    uint8_t p[256];
    for (int i = 0; i < 64; i++)
        ev(p + 4 * i, i);
    in_taken_bytes = 0;
    rearms = 0;
    host_send(p, 256);
    for (int k = 0; k < 10; k++) /* the host reads nothing */
        pass();
    CHECK(in_waiting == 2 && (EP6CS & EPCS_FULL), "backpressure: %d buffers waiting", in_waiting);
    CHECK(rearms == 0, "backpressure: EP2 given back while its events wait");
    uint16_t before = umidi_out_events;
    pass();
    CHECK(umidi_out_events == before, "backpressure: events taken with nowhere to put them");
    for (int k = 0; k < 20; k++) {
        while (host_take())
            ;
        pass();
    }
    while (host_take())
        ;
    CHECK(in_taken_bytes == 256 && !memcmp(taken, p, 256), "backpressure: %d of 256 bytes back, in order",
          in_taken_bytes);
    CHECK(rearms == 1, "backpressure: EP2 given back %d times", rearms);
}

static void test_flush_partial(void)
{
    in_taken_bytes = 0;
    CHECK(umidi_put(0x0B, 0xB0, 7, 100), "put one event");
    CHECK(in_waiting == 0, "one event sent before the flush");
    umidi_flush();
    CHECK(host_take() == 4 && taken[0] == 0x0B && taken[3] == 100, "flushed one 4-byte packet");
    umidi_flush();
    CHECK(in_waiting == 0, "an empty flush sent a packet");
}

static void test_reset_midstream(void)
{
    uint8_t p[64];
    for (int i = 0; i < 16; i++)
        ev(p + 4 * i, i);
    host_send(p, 64);
    CHECK(umidi_get() && umidi_get(), "two of 16 events read");
    CHECK(umidi_put(0x09, 0x90, 1, 1) && umidi_put(0x09, 0x90, 2, 1), "two events staged");
    /* the host resets the interface: the FIFOs are emptied (the model: queue and buffers dropped) */
    qhead = qtail;
    EP2CS |= EPCS_EMPTY;
    in_waiting = 0;
    EP6CS = 0;
    setup(0x01, 11, 0, 1);
    CHECK(usb_ep_fresh == 1, "SET_INTERFACE 1 did not reset the endpoints");
    umidi_flush();
    CHECK(in_waiting == 0, "staged events sent after the endpoint reset");
    CHECK(!umidi_get(), "half-read packet still read after the endpoint reset");
    CHECK(usb_ep_fresh == 0, "fresh flag not cleared");
    ev(p, 99);
    host_send(p, 4);
    CHECK(umidi_get() && umidi_rx[2] == 99, "new packet after the reset");
}

static void test_debug_block(void)
{
    const uint8_t *d = FX2_XBUF(DEBUG_ADDR);
    memset(FX2_XBUF(DEBUG_ADDR), 0xEE, DEBUG_LEN);
    debug_boot('0');
    CHECK(!memcmp(d, "K2B0", 4) && d[4] == DEBUG_VERSION && d[5] == 1, "debug block after the first boot");
    debug_boot('0');
    CHECK(d[5] == 2, "boots %u after the second boot", d[5]);
    debug_boot('1');
    CHECK(d[3] == '1' && d[5] == 1, "another milestone starts the count again");
    for (int i = 6; i < DEBUG_LEN; i++)
        CHECK(d[i] == 0, "debug byte %02x not cleared", i);
    USBCS = USBCS_HSM;
    setup(0x00, 9, 1, 0);
    setup(0x40, 1, 0, 0); /* stalled */
    debug_state();
    CHECK(d[6] == 3, "flags %02x", d[6]);
    CHECK(d[8] == 2 && d[9] == 0 && d[0x0A] == 1, "setups %u, stalls %u", d[8], d[0x0A]);
    CHECK(d[0x18] == 0x40 && d[0x19] == 1, "stalled SETUP %02x %02x", d[0x18], d[0x19]);
    CHECK(d[0x20] == 0x00 && d[0x21] == 9 && d[0x28] == 0x40 && d[0x0D] == 2, "trace");
    CHECK((d[0x10] | d[0x11] << 8) == umidi_out_events && (d[0x14] | d[0x15] << 8) == umidi_in_events,
          "event counters");
    CHECK(d[0x0C] == usb_ep_resets, "endpoint resets");
}

int main(void)
{
    test_unconfigured();
    test_configure();
    test_small_packet();
    test_padding_and_empty();
    test_peek();
    test_loopback_512();
    test_backpressure();
    test_flush_partial();
    test_reset_midstream();
    test_debug_block();
    printf("test_umidi: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
