/*
 * fw-B milestone B1: the DIN port. Port 2 ("MIDI DIN", cable 1) is now the
 * 5-pin jacks: what comes in on MIDI IN goes to the host, and what the host
 * sends goes out on MIDI OUT (common/din.c). Port 1 ("Controls", cable 0)
 * still echoes, as in B0. Nothing on the panel is touched: no I2C, no LCD.
 * See midi/MILESTONES.md.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "umidi.h"
#include "usb.h"

#define FROM_HOST_PER_PASS 32 /* so a stream of events cannot hold up EP0 */

/* One main-loop pass; the host tests run it too (tests/test_din.c). */
void b1_pass(void)
{
    uint8_t n, cable;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < FROM_HOST_PER_PASS && umidi_peek(); n++) {
        cable = umidi_rx[0] >> 4;
        if (cable == CABLE_CONTROLS) {
            if (!umidi_put(umidi_rx[0], umidi_rx[1], umidi_rx[2], umidi_rx[3]))
                break; /* EP6 is full: the event stays in EP2 */
        } else if (cable == CABLE_DIN) {
            if (!din_send())
                break; /* the send ring is full: likewise */
        } else if (umidi_no_port != 0xFF)
            umidi_no_port++;
        umidi_next();
    }
    din_in_poll();
    umidi_flush();
    debug_state();
    din_debug();
}

#ifndef FX2_HOST_TEST
__code const char fw_id[] = "KORE2-FW-B B1 usb-midi din";

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms and the baud rate count on 24 MHz */
    debug_boot('1');
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    din_init();
    for (;;)
        b1_pass();
}
#endif
