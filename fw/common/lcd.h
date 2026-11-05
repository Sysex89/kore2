/*
 * The LCD (M5), on the FX2's own pins, as stock v8 drives it (FIRMWARE_NOTES
 * 4.3, 10.17): an 8080-style parallel bus, data on Port D, PC0 = A0 (0
 * command, 1 data), PC1 = the write strobe (low, data out, high), PC2 = held
 * high (probably a chip select), PC4 = RESET (low pulse at power-up). Nothing
 * here touches I2C or a PSoC.
 *
 *   08 LCD   08 <type> <n> <n bytes>: each byte goes on the bus, as a command
 *            if type is 0, as data otherwise; reply: the echo (length 1)
 */
#ifndef FWA_LCD_H
#define FWA_LCD_H

#include <stdint.h>
#include "fx2regs.h"

#define LCD_CMD 0
#define LCD_DATA 1

/* Counters and copies for the debug block (fw/common/debug.h). */
extern __xdata uint16_t lcd_cmd_08;     /* commands 08 handled */
extern __xdata uint16_t lcd_host_bytes; /* bytes those 08s put on the bus */
extern __xdata uint8_t lcd_last_type, lcd_last_n; /* the last 08's EP1OUTBUF[1], EP1OUTBUF[2], as received */

/* Stock's port directions for the bus (v8 hw_init: OEC 0xF7, OED 0xFF), then
 * its reset pulse (v8 0x0E70). Stock calls it once, before the interrupts and
 * the PSoC reads; so does the clone. */
void lcd_init(void);

/* One byte on the bus (v8 0x0E59): PC0 = type, PC1 low, Port D = b, PC1 high. */
void lcd_write(uint8_t type, uint8_t b);

/* Command 08 from the packet in EP1OUTBUF (v8 0x0907). Returns the reply length (1). */
uint8_t lcd_cmd(void);

#endif
