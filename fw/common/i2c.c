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
 * waiting; so does this. One change: stock's dummy read lands at 0x0FB7, an
 * address inside its own code (its startup helper); this one is a variable.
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
