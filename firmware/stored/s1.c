/*
 * S1, the first cut of the stored image (Path B, stored/README.md): fw-B's
 * controls and DIN jacks, without the LEDs and the display, so that it can
 * fit, compressed, in the boot EEPROM U101 beside a starter. It is B2's
 * configuration (the tag research-2026-12 has B2's image): the panel's
 * buttons, touches, knobs, wheel and pedals send the MIDI map on port 1, and
 * port 2 is the DIN jacks. The host's LED and LCD messages on port 1 are
 * counted and dropped.
 *
 * bcdDevice 0xB081 (common/desc.h): the 0xB0nn family every host tool takes
 * as fw-B, with the low byte's top bit marking the stored line. The debug
 * block's magic is K2B8. Like every image here it runs from RAM and can be
 * loaded with tools/kore2_load; nothing writes U101.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "panel.h"
#include "umidi.h"
#include "usb.h"

#define FROM_HOST_PER_PASS 32 /* so a stream of events cannot hold up EP0 */

/* One main-loop pass; the host tests run it too (tests/test_panel.c). */
void s1_pass(void)
{
    uint8_t n, cable;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < FROM_HOST_PER_PASS && umidi_peek(); n++) {
        cable = umidi_rx[0] >> 4;
        if (cable == CABLE_CONTROLS)
            DBGP.from_host++;
        else if (cable == CABLE_DIN) {
            if (!din_send())
                break; /* the send ring is full: the event stays in EP2 */
        } else if (umidi_no_port != 0xFF)
            umidi_no_port++;
        umidi_next();
    }
    din_in_poll();
    panel_poll();
    umidi_flush();
    debug_state();
    din_debug();
    panel_debug();
}

#ifndef FX2_HOST_TEST
__code const char fw_id[] = "KORE2-FW-B S1 stored controls din";

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms, the baud rate and the debounce clock count on 24 MHz */
    debug_boot('8');
    panel_debug_boot();
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    din_init();
    panel_init();
    for (;;)
        s1_pass();
}
#endif
