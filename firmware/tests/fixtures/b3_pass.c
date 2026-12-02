/*
 * A test fixture, not a firmware image: the main-loop pass of fw-B's
 * milestone B3 (the image itself is in the tag research-2026-12).
 * tests/test_leds.c drives leds.c (the LEDs) with the panel through it, in a
 * smaller configuration than full/b4.c: no display. The shipped firmware's
 * pass is full/b4.c's b4_pass, which tests/test_screen.c drives.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "leds.h"
#include "panel.h"
#include "umidi.h"
#include "usb.h"

#define FROM_HOST_PER_PASS 32 /* so a stream of events cannot hold up EP0 */

/* One main-loop pass; the host tests run it too (tests/test_leds.c). */
void b3_pass(void)
{
    uint8_t n, cable;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < FROM_HOST_PER_PASS && umidi_peek(); n++) {
        cable = umidi_rx[0] >> 4;
        if (cable == CABLE_CONTROLS) {
            DBGP.from_host++;
            leds_host();
        } else if (cable == CABLE_DIN) {
            if (!din_send())
                break; /* the send ring is full: the event stays in EP2 */
        } else if (umidi_no_port != 0xFF)
            umidi_no_port++;
        umidi_next();
    }
    din_in_poll();
    panel_poll();
    leds_poll();
    umidi_flush();
    debug_state();
    din_debug();
    panel_debug();
}
