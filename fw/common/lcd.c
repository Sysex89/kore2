/*
 * Written from stock v8 (FIRMWARE_NOTES 10.17; dump addresses below): command
 * 08 at 0x0907, the byte write at 0x0E59, the reset at 0x0E70 (called once
 * from hw_init at 0x0105).
 *
 * One change: stock takes n from EP1OUTBUF[2] unchecked, so n above 61 reads
 * past the 64-byte packet into EP1 IN's buffer and the reserved space after
 * it. The clone stops at the packet's end. NI's host sends at most 32 bytes.
 */
#include "lcd.h"

#define PC0 0x01 /* A0: 0 command, 1 data */
#define PC1 0x02 /* write strobe, idle high */
#define PC2 0x04 /* raised at reset and left high */
#define PC4 0x10 /* RESET, low pulse */

__xdata uint16_t lcd_cmd_08, lcd_host_bytes;
__xdata uint8_t lcd_last_type, lcd_last_n;

#ifdef FX2_HOST_TEST
/* The test's bus model: called while the strobe is low, with Port D driven. */
void host_lcd_strobe(uint8_t ioc, uint8_t iod);
#define NOPS12()
#else
#define NOPS12() __asm__("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop")
#endif

void lcd_init(void)
{
    OEC = 0xF7;
    OED = 0xFF;
    /* v8 0x0E70: PC4 low, 12 nops, PC2 high, PC1 high, 12 nops, PC4 high */
    IOC &= (uint8_t)~PC4;
    NOPS12();
    IOC |= PC2;
    IOC |= PC1;
    NOPS12();
    IOC |= PC4;
}

void lcd_write(uint8_t type, uint8_t b)
{
    if (type)
        IOC |= PC0;
    else
        IOC &= (uint8_t)~PC0;
    IOC &= (uint8_t)~PC1;
    IOD = b;
#ifdef FX2_HOST_TEST
    host_lcd_strobe(IOC, IOD);
#endif
    IOC |= PC1;
}

uint8_t lcd_cmd(void)
{
    uint8_t i, n = EP1OUTBUF[2];
    lcd_last_type = EP1OUTBUF[1];
    lcd_last_n = n;
    if (n > EP1_SIZE - 3)
        n = EP1_SIZE - 3;
    for (i = 0; i < n; i++)
        lcd_write(EP1OUTBUF[1], EP1OUTBUF[3 + i]); /* stock rereads the type for each byte */
    lcd_cmd_08++;
    lcd_host_bytes += n;
    return 1;
}
