/*
 * M0: the smallest image that proves "our code runs on the KORE 2".
 * It touches no peripheral: no USB, no I2C, no LCD, no ports.
 *
 * It keeps three things in XDATA at fixed addresses, so the host can read them
 * back with kore2_load peek (the 8051 must be held while reading, see
 * FIRMWARE_NOTES.md 10.2):
 *
 *   0x3E00  "K2M0"          magic, set by the first run
 *   0x3E04  boots           1 on the first run, +1 on every restart (each
 *                           kore2_load peek is a hold and release, so it counts up)
 *   0x3E08  spin (u32 LE)   incremented forever; RAM is cleared by kore2_load
 *                           load, so a non-zero value can only come from this code
 *
 * Expected result: after "kore2_load load build/m0.ihx --yes-load-ram", wait a
 * second, then "kore2_load peek 0x3e00 16" shows 4b 32 4d 30, boots 01 and a
 * spin value above zero; a second peek shows boots 02 and a larger spin.
 *
 * This image does not touch CPUCS, so it runs at the clock the stock firmware
 * set: 24 MHz on the tester's unit (the 0xA0 release does not clear the clock
 * bits; FIRMWARE_NOTES.md 10.8). The USB core still holds stock v8's enumeration, but nothing
 * services EP0 setup packets, so host requests other than 0xA0 will time out
 * until the device is unplugged. That is expected for M0.
 */
#include <stdint.h>

__xdata __at(0x3E00) volatile uint8_t magic[4];
__xdata __at(0x3E04) volatile uint8_t boots;
__xdata __at(0x3E08) volatile uint32_t spin;

/* Appears in the image so a held read of code RAM identifies it. */
__code const char fw_id[] = "KORE2-FW-A M0 test image";

void main(void)
{
    if (magic[0] == 'K' && magic[1] == '2' && magic[2] == 'M' && magic[3] == '0') {
        boots++;
    } else {
        magic[0] = 'K';
        magic[1] = '2';
        magic[2] = 'M';
        magic[3] = '0';
        boots = 1;
        spin = 0;
    }
    for (;;)
        spin++;
}
