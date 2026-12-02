/*
 * EE: read U101, the boot EEPROM, into RAM (eedump.h has the layout; the plan
 * and the bytes this puts on the bus are in tools/fx2/README.md "EE").
 *
 * What goes on the I2C bus, and nothing else:
 *   - eight 1-byte reads, one from each of 0x50..0x57, to see which address
 *     acknowledges (a 24Cxx answers a current-address read with one byte);
 *   - for each 128-byte chunk of the first 8 KB: START, the chip's write
 *     address, the two address bytes (one for a small part), a repeated
 *     START, its read address, 128 bytes, STOP; up to EE_TRIES tries;
 *   - one more such read of 32 bytes at 0x2000: a 24C64 ignores address bits
 *     above 8 KB and returns bytes 0x0000.., a larger part returns others.
 * No data byte is ever sent after the address bytes, so no write cycle can
 * start, and no i2c_write is linked into this image.
 *
 * Like M0 this image has no USB code: the core keeps stock's enumeration and
 * answers 0xA0 by itself, EP0 requests time out until a replug. The dump
 * takes about a second at 100 kHz; the host waits, then peeks the status
 * block and the buffer in one hold.
 */
#include "eedump.h"
#include "fx2regs.h"
#include "i2c.h"
#include "usb.h" /* delay_ms */

__code const char fw_id[] = "KORE2-FW-A EEDUMP U101 read";

#define ST (*(volatile __xdata struct ee_status *)FX2_XBUF(EE_STATUS_ADDR))
#define BUF FX2_XBUF(EE_BUF_ADDR)

static __xdata uint8_t probe_byte; /* the one byte of each address probe */

/* The last STOP must have left the bus before a new START (the TRM's STOP
 * bit reads 1 until then; i2c_read's error path does not wait for it). */
static void bus_idle(void)
{
    while (I2CS_GET() & I2CS_STOP)
        ;
}

/* One chunk, with retries. Counts the errors; returns the last status. */
static uint8_t read_chunk(uint16_t off, volatile __xdata uint8_t *dst, uint8_t len)
{
    uint8_t tries, st = I2C_OK;
    for (tries = 1; tries <= EE_TRIES; tries++) {
        bus_idle();
        st = i2c_read_at(ST.chip, ST.addr_bytes, off, dst, len);
        if (st == I2C_OK) {
            if (tries > ST.retries_max)
                ST.retries_max = tries;
            return I2C_OK;
        }
        ST.errors++;
        ST.last_err = st;
        delay_ms(2);
    }
    return st;
}

void eedump_run(void)
{
    volatile __xdata uint8_t *p = (volatile __xdata uint8_t *)&ST;
    uint8_t a, st, boots, i;
    uint16_t off, sum;

    if (ST.magic[0] == 'K' && ST.magic[1] == '2' && ST.magic[2] == 'E' && ST.magic[3] == 'E')
        boots = ST.boots + 1;
    else {
        ST.magic[0] = 'K';
        ST.magic[1] = '2';
        ST.magic[2] = 'E';
        ST.magic[3] = 'E';
        boots = 1;
    }
    for (i = 4; i < EE_STATUS_LEN; i++) /* everything but the magic */
        p[i] = 0;
    ST.version = EE_VERSION;
    ST.boots = boots;
    ST.buf_addr = EE_BUF_ADDR;
    ST.buf_len = EE_BUF_LEN;
    ST.i2ctl = I2CTL;

    /* which 0x5x address answers */
    ST.state = EE_ST_PROBE;
    for (a = 0; a < 8; a++) {
        bus_idle();
        st = i2c_read((uint8_t)((0x50 + a) << 1 | 1), &probe_byte, 1);
        if (st == I2C_OK)
            ST.ack_map |= (uint8_t)(1 << a);
        else if (st != I2C_NACK) {
            ST.errors++;
            ST.last_err = st;
        }
    }
    /* The FX2 boots from a two-byte-address part strapped to 001 (0x51) or a
     * one-byte part at 000 (0x50): try those first, then anything else. */
    if (ST.ack_map & 0x02) {
        ST.chip = 0x51;
        ST.addr_bytes = 2;
    } else if (ST.ack_map & 0x01) {
        ST.chip = 0x50;
        ST.addr_bytes = 1;
    } else if (ST.ack_map) {
        for (a = 0; !(ST.ack_map & (1 << a)); a++)
            ;
        ST.chip = (uint8_t)(0x50 + a);
        ST.addr_bytes = 2;
    } else {
        ST.state = EE_ST_NOCHIP;
        return;
    }

    ST.state = EE_ST_DUMP;
    for (off = 0; off < EE_BUF_LEN; off += EE_CHUNK) {
        if (read_chunk(off, BUF + off, EE_CHUNK) != I2C_OK) {
            ST.state = EE_ST_FAILED;
            return;
        }
        ST.done = off + EE_CHUNK;
    }

    /* the part's size: does 0x2000 read as 0x0000? */
    if (read_chunk(EE_BUF_LEN, ST.probe, sizeof ST.probe) != I2C_OK)
        ST.wrap = EE_WRAP_FAILED;
    else {
        ST.wrap = EE_WRAP_SAME;
        for (i = 0; i < sizeof ST.probe; i++)
            if (ST.probe[i] != BUF[i]) {
                ST.wrap = EE_WRAP_DIFFERENT;
                break;
            }
    }

    sum = 0;
    for (off = 0; off < EE_BUF_LEN; off++)
        sum += BUF[off];
    ST.sum = sum;
    ST.state = EE_ST_DONE;
}

#ifndef FX2_HOST_TEST
void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz, as every clone */
    eedump_run();
    for (;;)
        ;
}
#endif
