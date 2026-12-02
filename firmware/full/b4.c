/*
 * The full image, Path A (firmware/README.md, "Two paths"), loaded into RAM
 * at every plug-in by loader/kore2-midi. fw-B milestone B4: the display. B3's controls and LEDs, plus the LCD
 * (common/screen.c): NI's init, then the firmware's own view of the last
 * control sent until the host writes the display with fw-B's SysEx on the
 * Controls port (screen.h has the protocol). fw-A's splash is not copied.
 * See firmware/MILESTONES.md.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "lcd.h"
#include "leds.h"
#include "panel.h"
#include "screen.h"
#include "umidi.h"
#include "usb.h"

#define FROM_HOST_PER_PASS 32 /* so a stream of events cannot hold up EP0 */

/* One main-loop pass; the host tests run it too (tests/test_screen.c). */
void b4_pass(void)
{
    uint8_t n, cable, cin;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < FROM_HOST_PER_PASS && umidi_peek(); n++) {
        cable = umidi_rx[0] >> 4;
        if (cable == CABLE_CONTROLS) {
            cin = umidi_rx[0] & 0x0F;
            if (cin >= CIN_SYSEX_START && cin <= CIN_SYSEX_END_3) {
                if (!screen_ready())
                    break; /* the display's init is still running: the SysEx waits in EP2 */
                screen_host();
            } else
                leds_host();
            DBGP.from_host++;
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
    screen_poll();
    umidi_flush();
    debug_state();
    din_debug();
    panel_debug();
}

#ifndef FX2_HOST_TEST
__code const char fw_id[] = "KORE2-FW-B B4 usb-midi display";

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms, the baud rate and the debounce clock count on 24 MHz */
    debug_boot('4');
    panel_debug_boot();
    leds_debug_boot();
    screen_debug_boot();
    lcd_init(); /* stock resets the LCD once, early (v8 hw_init) */
    usb_renumerate();
    usb_ep_init();
    umidi_init();
    din_init();
    leds_boot_config();
    panel_init();
    leds_init();
    screen_init();
    for (;;)
        b4_pass();
}
#endif
