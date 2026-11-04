/*
 * M4: outputs (fw/MILESTONES.md). M3 plus stock's first writes to the panel
 * PSoCs (fw/common/outputs.c): the touch config at power-up, the startup LED
 * animation, and commands 0c (LEDs) and 0f (config). The LCD stays as it is
 * (M5). Debug block: fw/common/debug.h, layout version 4.
 */
#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "inputs.h" /* the ISR prototypes, so their vectors are emitted */
#include "outputs.h"
#include "usb.h"

__code const char fw_id[] = "KORE2-FW-A M4 outputs";

void main(void)
{
    uint8_t cfg = 0, alt = 0, r;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz */
    debug_boot('4');
    usb_renumerate();
    ep1_init();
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
        inputs_tick();
        debug_state();
    }
}
