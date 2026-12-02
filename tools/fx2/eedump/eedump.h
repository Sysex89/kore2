/*
 * EE: the U101 dumper (tools/fx2/README.md "EE"). A RAM-only image with no USB
 * code, like M0: at start it reads the boot EEPROM over the FX2's I2C
 * controller into RAM and then idles. The host reads RAM back with the 0xA0
 * peek the FX2 core answers in hardware (kore2view's bench, kore2_load peek).
 * The image contains no routine that can write the EEPROM (no i2c_write is
 * linked, and i2c_read_at never sends a data byte).
 *
 * Status block at 0x3E00 (0x38 bytes; u16 little-endian):
 *   0x00  magic       "K2EE"
 *   0x04  version     EE_VERSION
 *   0x05  boots       1 on the first run, +1 on each restart (a peek restarts it)
 *   0x06  state       EE_ST_*
 *   0x07  chip        7-bit address the dump came from, 0 if none answered
 *   0x08  ack_map     bit i set: 0x50 + i acknowledged its read address
 *   0x09  addr_bytes  1 or 2 (the EEPROM's address size)
 *   0x0A  done        u16, bytes in the buffer so far
 *   0x0C  errors      u16, I2C statuses other than OK, retries included
 *   0x0E  last_err    the last such status (2 NACK, 3 bus error)
 *   0x0F  wrap        EE_WRAP_*: what a read at 0x2000 returned
 *   0x10  sum         u16, sum of the buffer's bytes, written when done
 *   0x12  i2ctl       I2CTL as read at start (bit 0: 400 kHz)
 *   0x13  retries_max most tries any one chunk needed (1 = none retried)
 *   0x14  probe       the 32 bytes read at EEPROM address 0x2000
 *   0x34  buf_addr    u16, where the buffer is (EE_BUF_ADDR)
 *   0x36  buf_len     u16, its size (EE_BUF_LEN)
 * Buffer: EE_BUF_LEN bytes at EE_BUF_ADDR, the EEPROM's bytes 0x0000.. in order.
 */
#ifndef EEDUMP_H
#define EEDUMP_H

#include <stdint.h>

#define EE_STATUS_ADDR 0x3E00
#define EE_STATUS_LEN 0x38
#define EE_BUF_ADDR 0x1800
#define EE_BUF_LEN 0x2000 /* a 24C64 holds 8 KB; a larger part shows in `wrap` */
#define EE_CHUNK 128      /* bytes per random-address read; each chunk re-sends its address */
#define EE_TRIES 3        /* tries per chunk before the dump gives up */
#define EE_VERSION 1

enum { EE_ST_START = 0, EE_ST_PROBE, EE_ST_DUMP, EE_ST_DONE, EE_ST_NOCHIP, EE_ST_FAILED };
enum { EE_WRAP_UNKNOWN = 0, EE_WRAP_SAME, EE_WRAP_DIFFERENT, EE_WRAP_FAILED };

struct ee_status {
    char magic[4];
    uint8_t version, boots, state, chip, ack_map, addr_bytes;
    uint16_t done, errors;
    uint8_t last_err, wrap;
    uint16_t sum;
    uint8_t i2ctl, retries_max;
    uint8_t probe[32];
    uint16_t buf_addr, buf_len;
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;

/* Probes 0x50..0x57, dumps the EEPROM into the buffer, fills the status
 * block, and returns. main() calls it once and idles; the host tests and the
 * fake device call it directly. */
void eedump_run(void);

#endif
