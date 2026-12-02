/*
 * Host tests for EE, the U101 dumper: tools/fx2/eedump/eedump.c and i2c.c's
 * i2c_read_at (FWA_EEPROM) under gcc, against a model of the FX2's I2C
 * controller with 24Cxx EEPROMs on the bus.
 *
 * The model is written from the TRM's description of the controller (as
 * tests/test_inputs.c's) and a 24Cxx datasheet's view of the wire: after its
 * write address a part takes its address bytes (one or two), and a data byte
 * after those followed by STOP starts a write cycle. The model counts data
 * bytes and write cycles, which must both stay at zero whatever happens: that
 * is the image's safety argument, checked here rather than argued.
 */
#include "eedump.h"
#include "fx2regs.h"
#include "i2c.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static unsigned delays;
void delay_ms(uint16_t ms)
{
    (void)ms;
    delays++;
}

/* ---- the bus: up to 8 parts at 0x50..0x57 ---- */

typedef struct {
    int present;
    unsigned size;  /* bytes; the address pointer wraps at it */
    int abytes;     /* 1 or 2 */
    uint8_t mem[0x4000];
    unsigned ptr;
} part;
static part bus[8];

/* ---- the controller ---- */

static struct {
    int in_transfer;   /* between a START and the STOP that ended it */
    int addr_next;     /* the next I2DAT write is an address byte */
    int reading, writing;
    int addr7;         /* the part addressed (0..7 for 0x50..0x57, -1 other) */
    int abytes_got;    /* address bytes taken in this write */
    unsigned newptr;
    uint8_t shift;
    int done, ack, berr, lastrd, stop_req, stop_polls;
    /* what the firmware did */
    int starts, repeated_starts, stops;
    int data_bytes, write_cycles;    /* must stay 0 */
    int read_txns, addressed_reads;  /* read transactions; of which after a pointer write */
    int clocked, nacked_at, extra_clocks, read_after_stop, starts_while_stop;
    int bad_reads;                   /* read transactions that broke the sequence rules */
    /* injected faults */
    unsigned fail_ptr;
    int fail_left, fail_kind; /* I2C_NACK: the write address is not acknowledged; I2C_BERR: on the first byte read */
    int berr_pending;
} m;

static void bus_reset(void)
{
    memset(&m, 0, sizeof m);
    m.fail_ptr = 0xFFFFFFFFu;
    m.nacked_at = -1;
}

/* A read that ran to its end: exactly the bytes clocked in that were read,
 * the master's NACK on the last one only, and that one read after STOP. */
static void end_read_txn(void)
{
    if (!m.reading)
        return;
    int ok = m.clocked >= 1 && m.nacked_at == m.clocked - 1 && !m.extra_clocks && m.read_after_stop == 1;
    if (!ok)
        m.bad_reads++;
    m.reading = 0;
}

uint8_t host_i2cs_get(void)
{
    uint8_t v = (m.done ? I2CS_DONE : 0) | (m.ack ? I2CS_ACK : 0) | (m.berr ? I2CS_BERR : 0) |
                (m.lastrd ? I2CS_LASTRD : 0);
    if (m.stop_polls) {
        v |= I2CS_STOP;
        m.stop_polls--;
    }
    return v;
}

void host_i2cs_set(uint8_t v)
{
    if (v & I2CS_START) {
        if (m.stop_polls)
            m.starts_while_stop++;
        if (m.stop_req)
            m.in_transfer = 0; /* the last transaction ended with STOP (a read's error path too) */
        if (m.in_transfer)
            m.repeated_starts++; /* no STOP since the last START: the pointer just set still holds */
        else {
            m.starts++;
            m.abytes_got = 0;
        }
        m.in_transfer = 1;
        m.addr_next = 1;
        m.writing = m.reading = 0;
        m.done = m.ack = m.berr = 0;
        m.lastrd = 0;
        m.stop_req = 0;
        m.berr_pending = 0;
    }
    if (v & I2CS_LASTRD)
        m.lastrd = 1;
    if (v & I2CS_STOP) {
        if (m.writing && m.data_bytes)
            m.write_cycles++;
        if (!m.reading)
            m.in_transfer = 0; /* a read's STOP ends on the last I2DAT read */
        m.stop_req = 1;
        m.stop_polls = 3;
        m.stops++;
    }
}

static void clock_in(void)
{
    if (m.nacked_at >= 0)
        m.extra_clocks++;
    part *p = m.addr7 >= 0 ? &bus[m.addr7] : NULL;
    m.shift = p ? p->mem[p->ptr % p->size] : 0xFF;
    if (p)
        p->ptr = (p->ptr + 1) % p->size;
    if (m.lastrd) {
        m.nacked_at = m.clocked;
        m.lastrd = 0;
    }
    if (m.berr_pending) {
        m.berr = 1;
        m.berr_pending = 0;
    }
    m.clocked++;
    m.done = 1;
}

void host_i2dat_set(uint8_t v)
{
    m.done = 0;
    if (m.addr_next) {
        m.addr_next = 0;
        int a7 = v >> 1;
        m.addr7 = a7 >= 0x50 && a7 < 0x58 ? a7 - 0x50 : -1;
        part *p = m.addr7 >= 0 ? &bus[m.addr7] : NULL;
        m.ack = p && p->present;
        if (v & 1) { /* a read */
            m.read_txns++;
            if (m.abytes_got && m.ack)
                m.addressed_reads++;
            m.reading = m.ack;
            m.clocked = m.extra_clocks = m.read_after_stop = 0;
            m.nacked_at = -1;
            if (p && m.ack && m.fail_left && m.fail_kind == I2C_BERR && p->ptr == m.fail_ptr) {
                m.berr_pending = 1;
                m.fail_left--;
            }
        } else {
            m.writing = m.ack;
            m.abytes_got = 0;
            m.newptr = 0;
            if (p && m.ack && m.fail_left && m.fail_kind == I2C_NACK && m.fail_ptr == 0xFFFFFFFEu) {
                m.ack = 0; /* the write address itself not acknowledged this time */
                m.writing = 0;
                m.fail_left--;
            }
        }
        m.done = 1;
        return;
    }
    if (m.writing) {
        part *p = &bus[m.addr7];
        if (m.abytes_got < p->abytes) {
            m.newptr = m.newptr << 8 | v;
            if (++m.abytes_got == p->abytes) {
                p->ptr = m.newptr % p->size;
                if (m.fail_left && m.fail_kind == I2C_NACK && p->ptr == m.fail_ptr) {
                    /* the NACK fault for a chunk: the part is busy, as after a write cycle */
                    m.ack = 0;
                    m.fail_left--;
                }
            }
        } else
            m.data_bytes++; /* a data byte: a write cycle would start at the STOP */
    }
    m.done = 1;
}

uint8_t host_i2dat_get(void)
{
    uint8_t v = m.shift;
    m.done = 0;
    if (!m.reading)
        return 0xA5;
    if (m.stop_req) {
        m.read_after_stop++;
        end_read_txn();
        m.in_transfer = 0;
        return v;
    }
    clock_in();
    return v;
}

/* ---- helpers ---- */

#define ST (*(volatile struct ee_status *)FX2_XBUF(EE_STATUS_ADDR))
#define BUF FX2_XBUF(EE_BUF_ADDR)

/* A C2 boot image as the FX2 reads it: header, records, the CPUCS record. */
static void fill_c2(uint8_t *mem, unsigned size)
{
    memset(mem, 0xFF, size);
    static const uint8_t head[8] = {0xC2, 0xcc, 0x17, 0x12, 0x47, 0x08, 0x00, 0x00};
    memcpy(mem, head, 8);
    unsigned off = 8;
    /* a 0x1200-byte record at 0x0000, a 0x40-byte one at 0x1400, then CPUCS */
    static const unsigned lens[2] = {0x1200, 0x40}, addrs[2] = {0x0000, 0x1400};
    for (int r = 0; r < 2; r++) {
        mem[off++] = (uint8_t)(lens[r] >> 8);
        mem[off++] = (uint8_t)lens[r];
        mem[off++] = (uint8_t)(addrs[r] >> 8);
        mem[off++] = (uint8_t)addrs[r];
        for (unsigned i = 0; i < lens[r]; i++)
            mem[off++] = (uint8_t)(0x11 * (r + 1) + i * 7);
    }
    static const uint8_t serial[] = {0x18, 0x03, 'S', 0, 'N', 0, '-', 0, '0', 0, '0', 0, '0', 0, '0', 0,
                                     't',  0,   'e', 0, 's', 0, 't', 0};
    memcpy(mem + 8 + 4 + 0x100, serial, sizeof serial); /* inside the first record */
    static const uint8_t cpucs[5] = {0x80, 0x01, 0xE6, 0x00, 0x00};
    memcpy(mem + off, cpucs, 5);
}

static void one_part(int idx, unsigned size, int abytes)
{
    memset(bus, 0, sizeof bus);
    if (idx >= 0) {
        bus[idx].present = 1;
        bus[idx].size = size;
        bus[idx].abytes = abytes;
        fill_c2(bus[idx].mem, size);
    }
}

static void run(void)
{
    delays = 0;
    IE |= IE_EA;
    eedump_run();
}

static unsigned sum_of(const uint8_t *b, unsigned n)
{
    unsigned s = 0;
    for (unsigned i = 0; i < n; i++)
        s += b[i];
    return s & 0xFFFF;
}

static void check_safety(const char *what)
{
    CHECK(m.data_bytes == 0, "%s: %d data bytes written to a part", what, m.data_bytes);
    CHECK(m.write_cycles == 0, "%s: %d write cycles", what, m.write_cycles);
    CHECK(m.bad_reads == 0, "%s: %d reads broke the controller sequence", what, m.bad_reads);
    CHECK(m.starts_while_stop == 0, "%s: %d STARTs while STOP was still on the bus", what, m.starts_while_stop);
    CHECK(IE & IE_EA, "%s: interrupts left off", what);
}

int main(void)
{
    /* ---- the layout the bench reads ---- */
    CHECK(sizeof(struct ee_status) == EE_STATUS_LEN, "status is %zu bytes, documented %d", sizeof(struct ee_status),
          EE_STATUS_LEN);
    CHECK(offsetof(struct ee_status, done) == 0x0A && offsetof(struct ee_status, errors) == 0x0C &&
              offsetof(struct ee_status, wrap) == 0x0F && offsetof(struct ee_status, sum) == 0x10 &&
              offsetof(struct ee_status, probe) == 0x14 && offsetof(struct ee_status, buf_addr) == 0x34,
          "field offsets differ from eedump.h's table");
    CHECK(EE_BUF_ADDR + EE_BUF_LEN <= 0x3800, "the buffer runs into the variables");

    /* ---- a 24C64 at 0x51, as the board is expected to be wired ---- */
    memset(fx2_xdata, 0, sizeof fx2_xdata);
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    I2CTL = 0x00;
    one_part(1, 0x2000, 2);
    bus_reset();
    run();
    CHECK(!memcmp((const void *)ST.magic, "K2EE", 4) && ST.version == EE_VERSION && ST.boots == 1, "first run: magic/version/boots");
    CHECK(ST.state == EE_ST_DONE, "24C64: state %u", ST.state);
    CHECK(ST.chip == 0x51 && ST.addr_bytes == 2 && ST.ack_map == 0x02, "24C64: chip %02x, %u address bytes, ack %02x",
          ST.chip, ST.addr_bytes, ST.ack_map);
    CHECK(ST.done == EE_BUF_LEN && ST.errors == 0 && ST.last_err == 0 && ST.retries_max == 1,
          "24C64: done %u errors %u last %u retries %u", ST.done, ST.errors, ST.last_err, ST.retries_max);
    CHECK(!memcmp(BUF, bus[1].mem, EE_BUF_LEN), "24C64: the buffer differs from the part");
    CHECK(ST.sum == sum_of(bus[1].mem, EE_BUF_LEN), "24C64: sum %04x", ST.sum);
    CHECK(ST.wrap == EE_WRAP_SAME && !memcmp((const void *)ST.probe, bus[1].mem, 32), "24C64: wrap %u", ST.wrap);
    CHECK(ST.i2ctl == 0 && ST.buf_addr == EE_BUF_ADDR && ST.buf_len == EE_BUF_LEN, "24C64: i2ctl/buf fields");
    CHECK(m.starts == 8 + 65 && m.repeated_starts == 65 && m.stops == 8 + 65,
          "24C64: %d STARTs, %d repeated, %d STOPs (wanted 73, 65, 73)", m.starts, m.repeated_starts, m.stops);
    CHECK(m.read_txns == 8 + 65 && m.addressed_reads == 65, "24C64: %d read transactions, %d addressed", m.read_txns,
          m.addressed_reads);
    CHECK(delays == 0, "24C64: %u retry delays with no fault", delays);
    check_safety("24C64");

    /* ---- a restart keeps the magic and counts ---- */
    bus_reset();
    run();
    CHECK(ST.boots == 2 && ST.state == EE_ST_DONE && !memcmp(BUF, bus[1].mem, EE_BUF_LEN), "restart: boots %u state %u",
          ST.boots, ST.state);
    check_safety("restart");

    /* ---- I2CTL's 400 kHz bit is just recorded ---- */
    I2CTL = 0x01;
    bus_reset();
    run();
    CHECK(ST.i2ctl == 0x01 && ST.state == EE_ST_DONE, "i2ctl recorded: %02x", ST.i2ctl);
    I2CTL = 0x00;

    /* ---- a 24C128 (16 KB): the read at 0x2000 differs ---- */
    one_part(1, 0x4000, 2);
    bus[1].mem[0x2000] = 0x5A;
    bus_reset();
    run();
    CHECK(ST.state == EE_ST_DONE && ST.wrap == EE_WRAP_DIFFERENT && ST.probe[0] == 0x5A, "24C128: wrap %u probe %02x",
          ST.wrap, ST.probe[0]);
    CHECK(!memcmp(BUF, bus[1].mem, EE_BUF_LEN), "24C128: first 8 KB");
    check_safety("24C128");

    /* ---- a small part at 0x50 (one address byte) ---- */
    one_part(0, 0x100, 1);
    bus_reset();
    run();
    CHECK(ST.state == EE_ST_DONE && ST.chip == 0x50 && ST.addr_bytes == 1 && ST.ack_map == 0x01,
          "small: state %u chip %02x abytes %u ack %02x", ST.state, ST.chip, ST.addr_bytes, ST.ack_map);
    CHECK(!memcmp(BUF, bus[0].mem, 0x100) && !memcmp(BUF + 0x100, bus[0].mem, 0x100), "small: repeats every 256 B");
    check_safety("small");

    /* ---- two parts: 0x51 wins ---- */
    one_part(1, 0x2000, 2);
    bus[4].present = 1;
    bus[4].size = 0x2000;
    bus[4].abytes = 2;
    bus_reset();
    run();
    CHECK(ST.state == EE_ST_DONE && ST.chip == 0x51 && ST.ack_map == 0x12, "two parts: chip %02x ack %02x", ST.chip,
          ST.ack_map);
    check_safety("two parts");

    /* ---- no part at all ---- */
    one_part(-1, 0, 0);
    bus_reset();
    run();
    CHECK(ST.state == EE_ST_NOCHIP && ST.chip == 0 && ST.ack_map == 0 && ST.done == 0 && ST.errors == 0,
          "no part: state %u chip %02x ack %02x done %u errors %u", ST.state, ST.chip, ST.ack_map, ST.done, ST.errors);
    CHECK(m.starts == 8 && m.stops == 8 && m.repeated_starts == 0, "no part: %d STARTs %d STOPs", m.starts, m.stops);
    check_safety("no part");

    /* ---- one chunk not acknowledged once: retried ---- */
    one_part(1, 0x2000, 2);
    bus_reset();
    m.fail_kind = I2C_NACK;
    m.fail_ptr = 0x0400;
    m.fail_left = 1;
    run();
    CHECK(ST.state == EE_ST_DONE && ST.errors == 1 && ST.last_err == I2C_NACK && ST.retries_max == 2,
          "one NACK: state %u errors %u last %u retries %u", ST.state, ST.errors, ST.last_err, ST.retries_max);
    CHECK(!memcmp(BUF, bus[1].mem, EE_BUF_LEN) && ST.sum == sum_of(bus[1].mem, EE_BUF_LEN), "one NACK: data");
    CHECK(delays == 1, "one NACK: %u delays", delays);
    check_safety("one NACK");

    /* ---- the write address not acknowledged once ---- */
    bus_reset();
    m.fail_kind = I2C_NACK;
    m.fail_ptr = 0xFFFFFFFEu;
    m.fail_left = 1;
    run();
    CHECK(ST.state == EE_ST_DONE && ST.errors == 1 && !memcmp(BUF, bus[1].mem, EE_BUF_LEN),
          "address NACK: state %u errors %u", ST.state, ST.errors);
    check_safety("address NACK");

    /* ---- bus errors on every try of one chunk: the dump stops there ---- */
    bus_reset();
    m.fail_kind = I2C_BERR;
    m.fail_ptr = 0x1000;
    m.fail_left = EE_TRIES;
    memset(BUF, 0xEE, EE_BUF_LEN);
    run();
    CHECK(ST.state == EE_ST_FAILED && ST.done == 0x1000 && ST.errors == EE_TRIES && ST.last_err == I2C_BERR,
          "3 BERR: state %u done %04x errors %u last %u", ST.state, ST.done, ST.errors, ST.last_err);
    CHECK(!memcmp(BUF, bus[1].mem, 0x1000), "3 BERR: the bytes before the fault");
    CHECK(ST.sum == 0 && ST.wrap == EE_WRAP_UNKNOWN, "3 BERR: sum %04x wrap %u left unset", ST.sum, ST.wrap);
    CHECK(delays == EE_TRIES, "3 BERR: %u delays", delays);
    check_safety("3 BERR");

    printf("test_eedump: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
