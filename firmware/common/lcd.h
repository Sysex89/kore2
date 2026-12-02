/*
 * The LCD's bus (B4 on). Copied from fw-A's fw/common/lcd.c at b3ddb74
 * (stock v8's reset 0x0E70 and byte write 0x0E59, FIRMWARE_NOTES 10.17; on
 * the unit from M5 on): an 8080-style parallel bus on the FX2's own pins,
 * data on Port D, PC0 = A0 (0 command, 1 data), PC1 = the write strobe (low,
 * data out, high), PC2 = held high (probably a chip select), PC4 = RESET (a
 * low pulse at power-up). No I2C, no PSoC. fw-A's command 08 is not copied:
 * fw-B has no EP1 commands.
 */
#ifndef FWB_LCD_H
#define FWB_LCD_H

#include <stdint.h>
#include "fx2regs.h"

#define LCD_CMD 0
#define LCD_DATA 1

/* Stock's port directions for the bus (OEC 0xF7, OED 0xFF), then its reset
 * pulse. Once, before panel_init (which sets the same directions). */
void lcd_init(void);

/* One byte on the bus: PC0 = type, PC1 low, Port D = b, PC1 high. */
void lcd_write(uint8_t type, uint8_t b);

/* lcd_write(LCD_DATA, b) inline, for the many data bytes of a page (fw-B's
 * addition): the same three steps on the bus as lcd_write, with PC0 set
 * first, but no call and no argument through memory, which made a page take
 * three times as long. The host tests call lcd_data, which their bus model
 * sees. */
#ifdef FX2_HOST_TEST
void lcd_data(uint8_t b);
#define LCD_PUT(b) lcd_data(b)
#else
#define LCD_PUT(b)                                                                                                     \
    do {                                                                                                               \
        IOC |= 0x01;            /* PC0: data */                                                                        \
        IOC &= (uint8_t)~0x02;  /* PC1: strobe low */                                                                  \
        IOD = (b);                                                                                                     \
        IOC |= 0x02;            /* strobe high: the controller takes the byte */                                       \
    } while (0)
#endif

#endif
