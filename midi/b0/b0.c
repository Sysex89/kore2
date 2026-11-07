/*
 * fw-B milestone B0: the KORE 2 enumerates as a USB-MIDI class device with two
 * ports ("Controls" and "MIDI DIN", midi/common/desc.c) and echoes every event
 * the host sends back on the same port. Nothing on the panel is touched: no
 * I2C, no LCD, no UART. See midi/MILESTONES.md.
 */
#include "debug.h"
#include "desc.h"
#include "fx2regs.h"
#include "umidi.h"
#include "usb.h"

__code const char fw_id[] = "KORE2-FW-B B0 usb-midi loopback";

#define ECHO_PER_PASS 32 /* so a stream of events cannot hold up EP0 */

void main(void)
{
    uint8_t n;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz */
    debug_boot('0');
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    for (;;) {
        if (usb_poll())
            debug_setup();
        for (n = 0; n < ECHO_PER_PASS && umidi_can_put() && umidi_get(); n++)
            umidi_put(umidi_rx[0], umidi_rx[1], umidi_rx[2], umidi_rx[3]);
        umidi_flush();
        debug_state();
    }
}
