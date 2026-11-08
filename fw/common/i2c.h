/*
 * I2C master reads on the FX2's I2C controller, as stock v8 does them
 * (FIRMWARE_NOTES 10.13). The bus runs at whatever I2CTL holds; stock never
 * writes it, and neither does fw-A.
 */
#ifndef FWA_I2C_H
#define FWA_I2C_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata in the host build */

#define I2C_OK 0
#define I2C_NACK 2 /* the slave did not acknowledge its address */
#define I2C_BERR 3 /* bus error */

/* Reads len (1..255) bytes from the slave whose 8-bit read address is addr8
 * (7-bit address << 1 | 1) into buf. Returns I2C_OK, I2C_NACK or I2C_BERR; on
 * an error the bytes read so far are in buf and the rest is untouched. */
uint8_t i2c_read(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len);

#ifdef FWA_OUTPUTS
/* Writes len (0..255) bytes from buf to the slave whose 8-bit write address is
 * addr8 (7-bit address << 1). Returns I2C_OK, I2C_NACK (address or a data byte
 * not acknowledged; the rest is not sent) or I2C_BERR. Always ends with STOP. */
uint8_t i2c_write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len);
#endif

#ifdef FWA_EEPROM
/* A random-address read from a 24Cxx EEPROM (fw/eedump only): START, the
 * slave's write address (addr7 << 1), abytes (1 or 2) address bytes, most
 * significant first, then a repeated START with no STOP in between and a read
 * of len bytes as i2c_read does it. No data byte ever follows the address
 * bytes, so the part's write cycle cannot start: the 24Cxx family begins a
 * write only after at least one data byte and a STOP. On an error the bus gets
 * a STOP (and the wait for it) and the status says where it failed. */
uint8_t i2c_read_at(uint8_t addr7, uint8_t abytes, uint16_t addr, volatile __xdata uint8_t *buf, uint8_t len);
#endif

#endif
