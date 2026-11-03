/*
 * M3: inputs (fw/MILESTONES.md). M2 plus stock's input path
 * (fw/common/inputs.c): the panel PSoCs raise INT0/INT1, the firmware reads
 * the block over I2C and sends reports 04 (buttons, touch, wheel), 02
 * (encoders) and 03 (analog jacks), as the host's AUTO_MSG allows, and
 * answers commands 02, 03 and 04. Reads only: nothing is written to the
 * PSoCs (their configuration is M4), and the LEDs and LCD stay as they are.
 * Debug block: fw/common/debug.h, layout version 3.
 */
#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "inputs.h" /* the ISR prototypes, so their vectors are emitted */
#include "usb.h"

__code const char fw_id[] = "KORE2-FW-A M3 inputs";

void main(void)
{
    uint8_t cfg = 0, alt = 0, r;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz */
    debug_boot('3');
    usb_renumerate();
    ep1_init();
    inputs_init();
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
        if (r == 1)
            debug_ep1();
        inputs_tick();
        debug_state();
    }
}
