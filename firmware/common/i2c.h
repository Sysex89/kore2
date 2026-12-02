/*
 * I2C master reads on the FX2's I2C controller (B2 on). Copied from fw-A's
 * fw/common/i2c.c at 19e6921 (i2c_read, as it passed on the unit from M3 to
 * M6: stock v8's read sequence, FIRMWARE_NOTES 10.13), with one change: every
 * wait is bounded. Stock and fw-A wait for DONE and for STOP to clear with no
 * limit, so a bus that never answers hangs the firmware with USB dead (a
 * candidate for A11). Here a wait that runs out ends the read with
 * I2C_TIMEOUT and a STOP, and the caller counts it and carries on.
 *
 * The bus runs at whatever I2CTL holds (100 kHz on the unit, notes 10.14);
 * fw-B does not write it either.
 *
 * From B3 on, i2c_write (behind FWB_I2C_WRITE, so B2 links no write): fw-A's
 * (fw/common/i2c.c at 19e6921, stock v8's 0x0BE3, on the unit from M4 to M6)
 * with the same bounded waits. B3 writes only the LED PSoCs (0x25, 0x26) and
 * the touch config to 0x24, as M4 did.
 */
#ifndef FWB_I2C_H
#define FWB_I2C_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata in the host build */

#define I2C_OK 0
#define I2C_NACK 2    /* the slave did not acknowledge its address */
#define I2C_BERR 3    /* bus error */
#define I2C_TIMEOUT 4 /* DONE never came (fw-B's addition) */

/* Polls of I2CS one wait may take. A byte takes 90 us at 100 kHz and a poll
 * a few microseconds, so this is tens of milliseconds: far more than a slave
 * stretching the clock needs, and short enough that USB survives it. */
#define I2C_WAIT_POLLS 10000u

/* Reads len (1..255) bytes from the slave whose 8-bit read address is addr8
 * (7-bit address << 1 | 1) into buf. Returns I2C_OK, I2C_NACK, I2C_BERR or
 * I2C_TIMEOUT; on an error the bytes read so far are in buf and the rest is
 * untouched. */
uint8_t i2c_read(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len);

#ifdef FWB_I2C_WRITE
/* Writes len (0..255) bytes from buf to the slave whose 8-bit write address
 * is addr8 (7-bit address << 1), with a STOP at the end whatever happened.
 * Returns I2C_OK, I2C_NACK (address or a data byte not acknowledged),
 * I2C_BERR or I2C_TIMEOUT; the bytes after a failure are not sent. */
uint8_t i2c_write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len);
#endif

/* Waits for STOP that ran out (the bus may still be busy); stops at 255. */
extern __xdata uint8_t i2c_stop_timeouts;

#endif
