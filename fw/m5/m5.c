/*
 * M5: the LCD (fw/MILESTONES.md). M4 plus stock's LCD path (fw/common/lcd.c:
 * the reset at power-up and command 08), and fw-A's first feature of its own,
 * the splash (fw/common/splash.c): the LCD shows animated scenes until the
 * host sends its first 08. Debug block: fw/common/debug.h, layout version 5.
 */
#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "inputs.h" /* the ISR prototypes, so their vectors are emitted */
#include "lcd.h"
#include "outputs.h"
#include "splash.h"
#include "usb.h"

__code const char fw_id[] = "KORE2-FW-A M5 lcd";

void main(void)
{
    uint8_t cfg = 0, alt = 0, r;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms and timer 0 count on 24 MHz */
    debug_boot('5');
    usb_renumerate();
    ep1_init();
    lcd_init(); /* stock: the LCD reset in hw_init, before the interrupts and the PSoC reads */
    splash_init();
    inputs_init(); /* sends the power-up touch config before its boot read */
    outputs_init();
    debug_inputs_boot();
    for (;;) {
        if (usb_poll()) {
            debug_setup();
            if (usb_config != cfg || usb_alt != alt) { /* as M2 */
                cfg = usb_config;
                alt = usb_alt;
                if (cfg)
                    ep1_init();
            }
        }
        r = ep1_poll();
        if (r == 1) {
            debug_ep1();
            if (ep1_last[1] == 0x0c || ep1_last[1] == 0x0f)
                debug_outputs();
        }
        outputs_anim_tick(); /* stock's main loop order: setup, EP1, suspend, animation, PE0 */
        splash_tick();       /* fw-A's own, after stock's work */
        inputs_tick();
        debug_state();
    }
}
