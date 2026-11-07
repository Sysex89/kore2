/*
 * M6: MIDI (fw/MILESTONES.md). M5 plus stock's UART path (fw/common/midi.c):
 * MIDI in as report 06, command 06, and command 07 to MIDI out, at 31,250
 * baud on UART0. Debug block: fw/common/debug.h, layout version 6.
 */
#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "inputs.h" /* the ISR prototypes, so their vectors are emitted */
#include "lcd.h"
#include "midi.h"   /* the UART ISR's too */
#include "outputs.h"
#include "splash.h"
#include "usb.h"

__code const char fw_id[] = "KORE2-FW-A M6 midi";

void main(void)
{
    uint8_t cfg = 0, alt = 0, r;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms, timer 0 and the baud rate count on 24 MHz */
    debug_boot('6');
    usb_renumerate();
    ep1_init();
    midi_init(); /* stock: uart_init in hw_init, after the endpoints and before the LCD reset */
    lcd_init();
    splash_init();
    inputs_init(); /* sends the power-up touch config before its boot read; turns EA on */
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
