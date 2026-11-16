/*
 * fw-B milestone B3: the LEDs. B2's controls, plus the panel's 32 LEDs
 * (common/leds.c): NI's startup sweep, then each LED follows its own control
 * (a button while held, a ring while its knob is touched; the wheel's LED and
 * the backlight lit) until the host sets it with the CC that control sends
 * (map.h). The first fw-B image that writes over I2C: the two LED PSoCs and,
 * once at the start, the touch config, as fw-A's M4. See midi/MILESTONES.md.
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

#ifndef FX2_HOST_TEST
__code const char fw_id[] = "KORE2-FW-B B3 usb-midi leds";

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms, the baud rate and the debounce clock count on 24 MHz */
    debug_boot('3');
    panel_debug_boot();
    leds_debug_boot();
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    din_init();
    leds_boot_config();
    panel_init();
    leds_init();
    for (;;)
        b3_pass();
}
#endif
