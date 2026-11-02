/*
 * M2: EP1 core (fw/MILESTONES.md). M1's enumeration plus stock's EP1 command
 * dispatcher (fw/common/ep1.c): GET_DEVICE_INFO answers as v8 does, AUTO_MSG
 * and WRITE_IO are acknowledged, everything that needs a peripheral is
 * silently dropped until its milestone. There are no input reports yet, so a
 * host sees a KORE 2 that never moves. Debug block: fw/common/debug.h.
 */
#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "usb.h"

/* Lets the bench's image scan, or a held read of code RAM, identify the image. */
__code const char fw_id[] = "KORE2-FW-A M2 EP1 core";

void main(void)
{
    uint8_t cfg = 0, alt = 0;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz */
    debug_boot('2');
    usb_renumerate();
    ep1_init();
    for (;;) {
        if (usb_poll()) {
            debug_setup();
            /* Stock arms EP1 OUT once at boot. Arming it again whenever the host
             * (re)selects a configuration or alt setting costs nothing and
             * cannot leave OUT unarmed after a reset or a SET_INTERFACE. */
            if (usb_config != cfg || usb_alt != alt) {
                cfg = usb_config;
                alt = usb_alt;
                if (cfg)
                    ep1_init();
            }
        }
        if (ep1_poll())
            debug_ep1();
        debug_state();
    }
}
