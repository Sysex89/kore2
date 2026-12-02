/*
 * A test fixture, not a firmware image: the main-loop pass of fw-B's
 * milestone B1 (the image itself is in the tag research-2026-12).
 * tests/test_din.c drives din.c (the 5-pin port) and umidi.c through it, in
 * a smaller configuration than full/b4.c: port 1 echoes, as B0 and B1 did. The
 * shipped firmware's pass is full/b4.c's b4_pass, which tests/test_screen.c
 * drives.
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
