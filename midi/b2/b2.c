/*
 * fw-B milestone B2: the controls send MIDI. Port 1 ("Controls", cable 0)
 * now carries the panel: buttons as notes, knobs, touches, the wheel and the
 * rear jacks as controllers (common/panel.c, common/map.h). It no longer
 * echoes: what the host sends to it is counted and dropped until B3 gives it
 * the LEDs. Port 2 is the 5-pin jacks, as in B1. The panel is only read: no
 * I2C write, nothing to the LEDs or the LCD. See midi/MILESTONES.md.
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
void b2_pass(void)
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
__code const char fw_id[] = "KORE2-FW-B B2 usb-midi controls";

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms, the baud rate and the debounce clock count on 24 MHz */
    debug_boot('2');
    panel_debug_boot();
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    din_init();
    panel_init();
    for (;;)
        b2_pass();
}
#endif
