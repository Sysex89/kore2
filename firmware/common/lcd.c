/* See lcd.h. fw-A's lcd_init and lcd_write, unchanged; LCD_DATA is fw-B's. */
#include "lcd.h"

#define PC0 0x01 /* A0: 0 command, 1 data */
#define PC1 0x02 /* write strobe, idle high */
#define PC2 0x04 /* raised at reset and left high */
#define PC4 0x10 /* RESET, low pulse */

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

#ifdef FX2_HOST_TEST
void lcd_data(uint8_t b) /* LCD_DATA in the image, lcd.h */
{
    IOC |= PC0;
    IOC &= (uint8_t)~PC1;
    IOD = b;
    host_lcd_strobe(IOC, IOD);
    IOC |= PC1;
}
#endif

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
