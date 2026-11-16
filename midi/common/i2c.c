/*
 * See i2c.h. The sequence is the FX2 TRM's, as stock v8 does it (dump
 * 0x0C34..0x0D0D, byte helpers 0x0B9C and 0x0BC0):
 *
 *   START, address byte, check ACK;
 *   one dummy read of I2DAT, which clocks in the first byte;
 *   each read of I2DAT returns a byte and clocks in the next, with LASTRD set
 *   before the read that clocks in the last byte, so the master NACKs it;
 *   STOP before reading the last byte, so no further byte is clocked in,
 *   with interrupts off for those two steps; then wait for STOP to clear.
 *
 * On a NACK or bus error stock sets STOP and returns at once; so does this,
 * and on a timeout too.
 */
#include "i2c.h"
#include "fx2regs.h"

static __xdata uint8_t dummy; /* the TRM's dummy first read lands here */
__xdata uint8_t i2c_stop_timeouts;

/* Waits for DONE. Returns I2CS as last read, or 0 (DONE clear) on a timeout. */
static uint8_t done(void)
{
    uint16_t n = I2C_WAIT_POLLS;
    uint8_t cs;
    do {
        cs = I2CS_GET();
        if (cs & I2CS_DONE)
            return cs;
    } while (--n);
    return 0;
}

/* Send one byte, wait for DONE, then check ACK before BERR (v8 0x0B9C). */
static uint8_t put(uint8_t b)
{
    uint8_t cs;
    I2DAT_SET(b);
    cs = done();
    if (!cs)
        return I2C_TIMEOUT;
    if (!(cs & I2CS_ACK))
        return I2C_NACK;
    if (cs & I2CS_BERR)
        return I2C_BERR;
    return I2C_OK;
}

/* Take the byte in I2DAT (which clocks in the next), wait for DONE (v8 0x0BC0). */
static uint8_t get(volatile __xdata uint8_t *dst)
{
    uint8_t cs;
    *dst = I2DAT_GET();
    cs = done();
    if (!cs)
        return I2C_TIMEOUT;
    return (cs & I2CS_BERR) ? I2C_BERR : I2C_OK;
}

uint8_t i2c_read(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st, i, ea;
    uint16_t n;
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
    for (n = I2C_WAIT_POLLS; (I2CS_GET() & I2CS_STOP) && --n;)
        ;
    if (!n && i2c_stop_timeouts != 0xFF)
        i2c_stop_timeouts++;
    return I2C_OK;
fail:
    I2CS_SET(I2CS_STOP);
    return st;
}

#ifdef FWB_I2C_WRITE
uint8_t i2c_write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st, i;
    uint16_t n;
    I2CS_SET(I2CS_START);
    st = put(addr8);
    for (i = 0; st == I2C_OK && i < len; i++)
        st = put(buf[i]);
    I2CS_SET(I2CS_STOP); /* stock's no-STOP flag is only for its command 00, which fw-B does not have */
    for (n = I2C_WAIT_POLLS; (I2CS_GET() & I2CS_STOP) && --n;)
        ;
    if (!n && i2c_stop_timeouts != 0xFF)
        i2c_stop_timeouts++;
    return st;
}
#endif
