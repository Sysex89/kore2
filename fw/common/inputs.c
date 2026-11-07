/*
 * Written from stock v8 (FIRMWARE_NOTES 10.13; dump addresses below):
 *   INT0 ISR 0x09F0, INT1 ISR 0x0A17, ports_int_init 0x0A2E,
 *   block reads 0x0A7B (0x23), 0x0A8D (0x27), 0x0A9F (0x24),
 *   reports 0x0746 (03), 0x075C (04), 0x0772 (02), their order in 0x0788,
 *   port directions in hw_init 0x00D4, the PE0 toggle in main 0x0148.
 */
#include "inputs.h"
#include "ep1.h"
#include "i2c.h"
#ifdef FWA_OUTPUTS
#include "outputs.h"
#endif

#define I2C_ERP_RD 0x47    /* 0x23 << 1 | 1 */
#define I2C_IO_RD 0x49     /* 0x24 */
#define I2C_ANALOG_RD 0x4F /* 0x27 */

#define PE0 0x01
#define PE7 0x80 /* raised when INT0 flags the IO block, lowered once it is read */
#define PC3 0x08 /* INT0's source: high = IO block, low = analog */

volatile uint8_t inputs_pending;
volatile uint16_t inputs_int0_io, inputs_int0_analog, inputs_int1;
uint16_t inputs_reports[3];
uint8_t inputs_i2c_errors, inputs_i2c_last;
uint8_t inputs_boot_pins;
uint8_t inputs_last_report;

static uint16_t pass;
__xdata uint8_t inputs_boot_io[7]; /* stock reads the IO block once at power-up (0x0E95) */

void inputs_isr0(void) __interrupt(0)
{
    if (IOC & PC3) {
        inputs_pending |= IN_IO;
        IOE |= PE7;
        inputs_int0_io++;
    } else {
        inputs_pending |= IN_ANALOG;
        inputs_int0_analog++;
    }
    TCON_CLR(IE0); /* stock clears it too (anl TCON), though entering the ISR already has; a bit write here */
}

void inputs_isr1(void) __interrupt(2)
{
    inputs_pending |= IN_ERP;
    inputs_int1++;
    TCON_CLR(IE1);
}

static void read_block(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st = i2c_read(addr8, buf, len);
    inputs_i2c_last = st;
    if (st != I2C_OK && inputs_i2c_errors != 0xFF)
        inputs_i2c_errors++;
}

/* Stock clears each flag after the read, and sends the report whatever the
 * read returned. An edge that arrives during the read is lost with it; the
 * data read then most likely holds the change anyway. Copied as it is. */
static void read_io(volatile __xdata uint8_t *buf)
{
    read_block(I2C_IO_RD, buf, 7);
    inputs_pending &= (uint8_t)~IN_IO;
    IOE &= (uint8_t)~PE7;
}

static uint8_t arm(uint8_t kind, uint8_t len)
{
    inputs_reports[kind]++;
    inputs_last_report = EP1INBUF[0];
    EP1INBC = len;
    SYNCDELAY;
    return len;
}

uint8_t inputs_send_io(void)
{
    EP1INBUF[0] = 0x04;
    read_io(EP1INBUF + 1);
    return arm(0, REPORT_IO_LEN);
}

uint8_t inputs_send_analog(void)
{
    EP1INBUF[0] = 0x03;
    read_block(I2C_ANALOG_RD, EP1INBUF + 1, 9);
    inputs_pending &= (uint8_t)~IN_ANALOG;
    return arm(1, REPORT_ANALOG_LEN);
}

uint8_t inputs_send_erp(void)
{
    EP1INBUF[0] = 0x02;
    read_block(I2C_ERP_RD, EP1INBUF + 1, 16);
    inputs_pending &= (uint8_t)~IN_ERP;
    return arm(2, REPORT_ERP_LEN);
}

uint8_t inputs_report(void)
{
    uint8_t p = inputs_pending;
    if ((p & IN_IO) && ep1_auto_io)
        inputs_send_io();
    else if ((p & IN_ERP) && ep1_auto_erp)
        inputs_send_erp();
    else if ((p & IN_ANALOG) && ep1_auto_analog)
        inputs_send_analog();
    else
        return 0;
    return 1;
}

void inputs_init(void)
{
    uint8_t pins;
    /* v8 hw_init: only PA3 out on port A, PC3 the only input on port C; B, D, E out */
    OEA = 0x08;
    OEB = 0xFF;
    OEC = 0xF7;
    OED = 0xFF;
    OEE = 0xFF;
    INTSETUP = 0;
    /* v8 ports_int_init */
    PORTACFG |= 0x03;
    TCON_SET(IT0);
    TCON_SET(IT1);
    IE |= IE_EX0 | IE_EX1;
    IOE &= (uint8_t)~PE7;
    inputs_pending = 0;
    IE |= IE_EA;
#ifdef FWA_OUTPUTS
    outputs_boot_config(); /* M4: stock writes the touch config here, before its boot read */
#endif
    read_io(inputs_boot_io);
    /* the clone addition (inputs.h): pins held low count as pending */
    pins = (IOA & 0x03) | (IOC & PC3);
    inputs_boot_pins = pins;
    if (!(pins & 0x02))
        inputs_pending |= IN_ERP;
    if (!(pins & 0x01)) {
        if (pins & PC3) {
            inputs_pending |= IN_IO;
            IOE |= PE7; /* as the INT0 ISR would */
        } else
            inputs_pending |= IN_ANALOG;
    }
}

void inputs_tick(void)
{
    if ((pass & 0x0FFF) == 0) {
        if (pass & 0x1000)
            IOE &= (uint8_t)~PE0;
        else
            IOE |= PE0;
    }
    pass++;
}
