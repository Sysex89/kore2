/*
 * Written from stock v8's read routine (dump 0x0C34..0x0D0D, with its byte
 * helpers 0x0B9C and 0x0BC0), which follows the FX2 TRM's read sequence:
 *
 *   START, address byte, check ACK;
 *   one dummy read of I2DAT, which clocks in the first byte;
 *   each read of I2DAT returns a byte and clocks in the next, with LASTRD set
 *   before the read that clocks in the last byte, so the master NACKs it;
 *   STOP before reading the last byte, so no further byte is clocked in,
 *   with interrupts off for those two steps; then wait for STOP to clear.
 *
 * On a NACK or bus error stock sets STOP and returns at once, without
 * waiting; so does this. One change: stock's dummy read lands at 0x0FB7, a
 * byte in its code area (between its startup helper and the LED animation
 * table, FIRMWARE_NOTES 10.15); this one is a variable.
 *
 * With FWA_OUTPUTS (M4 on) also the write, from v8 0x0BE3: START, the address
 * byte, then the data bytes while each is acknowledged, then STOP and a wait
 * for it to clear, also after a NACK or a bus error.
 */
#include "i2c.h"
#include "fx2regs.h"

static __xdata uint8_t dummy; /* the TRM's dummy first read lands here */

/* v8 0x0B9C: send one byte, wait for DONE, then check ACK before BERR. */
static uint8_t put(uint8_t b)
{
    uint8_t cs;
    I2DAT_SET(b);
    do
        cs = I2CS_GET();
    while (!(cs & I2CS_DONE));
    if (!(cs & I2CS_ACK))
        return I2C_NACK;
    if (cs & I2CS_BERR)
        return I2C_BERR;
    return I2C_OK;
}

/* v8 0x0BC0: take the byte in I2DAT (which clocks in the next), wait for DONE. */
static uint8_t get(volatile __xdata uint8_t *dst)
{
    uint8_t cs;
    *dst = I2DAT_GET();
    do
        cs = I2CS_GET();
    while (!(cs & I2CS_DONE));
    return (cs & I2CS_BERR) ? I2C_BERR : I2C_OK;
}

uint8_t i2c_read(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st, i, ea;
    I2CS_SET(I2CS_START);
    st = put(addr8);
    if (st != I2C_OK)
        goto fail;
    if (len == 1)
        I2CS_SET(I2CS_GET() | I2CS_LASTRD);
    st = get(&dummy);
    if (st != I2C_OK)
        goto fail;
    for (i = 0; i + 1 < len; i++) {
        if (i + 2 == len)
            I2CS_SET(I2CS_GET() | I2CS_LASTRD);
        st = get(buf + i);
        if (st != I2C_OK)
            goto fail;
    }
    ea = IE & IE_EA;
    IE &= (uint8_t)~IE_EA;
    I2CS_SET(I2CS_STOP);
    buf[len - 1] = I2DAT_GET();
    IE |= ea;
    while (I2CS_GET() & I2CS_STOP)
        ;
    return I2C_OK;
fail:
    I2CS_SET(I2CS_STOP);
    return st;
}

#ifdef FWA_EEPROM
uint8_t i2c_read_at(uint8_t addr7, uint8_t abytes, uint16_t addr, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st;
    I2CS_SET(I2CS_START);
    st = put((uint8_t)(addr7 << 1)); /* a write: it only sets the part's address pointer */
    if (st == I2C_OK && abytes == 2)
        st = put((uint8_t)(addr >> 8));
    if (st == I2C_OK)
        st = put((uint8_t)addr);
    if (st != I2C_OK) {
        I2CS_SET(I2CS_STOP);
        while (I2CS_GET() & I2CS_STOP)
            ;
        return st;
    }
    /* i2c_read sets START again before its address byte; with no STOP sent
     * the controller puts a repeated START on the bus (FX2 TRM, I2C
     * controller; the same sequence Cypress's own EEPROM read uses). */
    return i2c_read((uint8_t)(addr7 << 1 | 1), buf, len);
}
#endif

#ifdef FWA_OUTPUTS
uint8_t i2c_write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st, i;
    I2CS_SET(I2CS_START);
    st = put(addr8);
    for (i = 0; st == I2C_OK && i < len; i++)
        st = put(buf[i]);
    I2CS_SET(I2CS_STOP); /* stock's no-STOP flag is only for command 00, which fw-A does not implement */
    while (I2CS_GET() & I2CS_STOP)
        ;
    return st;
}
#endif
