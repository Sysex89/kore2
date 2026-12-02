/*
 * Busy-wait milliseconds on Timer 0. CKCON's reset value clocks the timer at
 * CLKOUT/12, i.e. 2 MHz with the 24 MHz core every image sets first
 * (CPUCS_24MHZ_CLKOUT; copied from fw/common), so one millisecond is 2000 ticks. Not for the host tests.
 */
#include "usb.h"

__sfr __at(0x89) TMOD;
__sfr __at(0x8A) TL0;
__sfr __at(0x8C) TH0;
__sbit __at(0x8C) TR0;
__sbit __at(0x8D) TF0;

#define TICKS_PER_MS 2000u

void delay_ms(uint16_t ms)
{
    TMOD = (TMOD & 0xF0) | 0x01; /* timer 0: 16-bit, gated by TR0 only */
    while (ms--) {
        TR0 = 0;
        TF0 = 0;
        TH0 = (uint8_t)((65536u - TICKS_PER_MS) >> 8);
        TL0 = (uint8_t)(65536u - TICKS_PER_MS);
        TR0 = 1;
        while (!TF0)
            ;
    }
    TR0 = 0;
}
