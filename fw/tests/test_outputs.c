/*
 * Host tests for M4's output path: i2c_write in fw/common/i2c.c,
 * fw/common/outputs.c, and the FWA_OUTPUTS parts of ep1.c and inputs.c, under
 * gcc against the mock registers.
 *
 * The I2C controller model records every transfer: the address byte, each
 * data byte written, whether it ended with STOP and whether the firmware
 * waited for STOP to clear. A slave that is absent NACKs its address; a data
 * byte can be NACKed or raise a bus error on request. Reads (the boot read of
 * 0x24) are served from a block, without M3's protocol checks
 * (tests/test_inputs.c has those).
 *
 * The animation is checked against a second model written straight from the
 * v8 disassembly at 0x0EA7 (FIRMWARE_NOTES 10.15), with its 8-bit steps:
 * swap-and-mask shifts, 16-bit subtraction, the sign-flip comparisons.
 */
#include "ep1.h"
#include "fx2regs.h"
#include "i2c.h"
#include "inputs.h"
#include "outputs.h"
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

/* ---- the I2C controller model ---- */

#define MAXTX 1200
typedef struct {
    uint8_t addr8;
    uint8_t data[64];
    int n;          /* data bytes written (and offered to the slave) */
    int stopped;    /* ended with STOP */
    int waited;     /* the firmware polled STOP until it cleared */
    int reading;
} tx_rec;

static tx_rec tx[MAXTX];
static int ntx;
static uint8_t present[0x80];
static uint8_t io_block[7]; /* what 0x24 returns to a read */
static struct {
    int open, addr_next, done, ack, berr, lastrd, stop_polls, stop_req;
    int nack_data_at; /* data byte index (in the current transfer) that is NACKed, -1 none */
    int berr_data_at; /* data byte index that raises BERR, -1 none */
    int idx;
    uint8_t shift;
} m;

static void model_reset(void)
{
    memset(&m, 0, sizeof m);
    m.nack_data_at = m.berr_data_at = -1;
    ntx = 0;
}

uint8_t host_i2cs_get(void)
{
    uint8_t v = (m.done ? I2CS_DONE : 0) | (m.ack ? I2CS_ACK : 0) | (m.berr ? I2CS_BERR : 0);
    if (m.stop_polls) {
        v |= I2CS_STOP;
        if (--m.stop_polls == 0 && ntx > 0)
            tx[ntx - 1].waited = 1;
    }
    return v;
}

void host_i2cs_set(uint8_t v)
{
    if (v & I2CS_START) {
        if (ntx < MAXTX)
            memset(&tx[ntx++], 0, sizeof tx[0]);
        m.open = 1;
        m.addr_next = 1;
        m.done = m.ack = m.berr = m.lastrd = m.stop_req = 0;
        m.idx = 0;
    }
    if (v & I2CS_LASTRD)
        m.lastrd = 1;
    if (v & I2CS_STOP) {
        m.stop_req = 1;
        m.stop_polls = 3;
        if (ntx > 0)
            tx[ntx - 1].stopped = 1;
        m.open = 0;
    }
}

void host_i2dat_set(uint8_t v)
{
    tx_rec *t = &tx[ntx - 1];
    m.done = 1;
    if (m.addr_next) {
        m.addr_next = 0;
        t->addr8 = v;
        m.ack = present[v >> 1];
        t->reading = (v & 1) && m.ack;
        m.idx = 0;
        return;
    }
    if (t->n < 64)
        t->data[t->n] = v;
    m.ack = t->n != m.nack_data_at;
    m.berr = t->n == m.berr_data_at;
    t->n++;
}

uint8_t host_i2dat_get(void)
{
    uint8_t v = m.shift;
    m.done = 1;
    if (!m.stop_req)
        m.shift = (tx[ntx - 1].addr8 >> 1) == 0x24 && m.idx < 7 ? io_block[m.idx] : 0;
    m.idx++;
    return v;
}

/* ---- helpers ---- */

static void present_all(void)
{
    memset(present, 0, sizeof present);
    for (int a = 0x23; a <= 0x27; a++)
        present[a] = 1;
}

static int tx_is(int i, uint8_t addr8, const uint8_t *data, int n)
{
    return i < ntx && tx[i].addr8 == addr8 && tx[i].n == n && !memcmp(tx[i].data, data, (size_t)n) && tx[i].stopped &&
           tx[i].waited;
}

static void hex(const char *what, const uint8_t *b, int n)
{
    printf("    %s:", what);
    for (int i = 0; i < n; i++)
        printf(" %02x", b[i]);
    printf("\n");
}

static void ep1_idle(void)
{
    memset(EP1INBUF, 0x55, EP1_SIZE);
    EP1INBC = 0xEE;
    EP1INCS = 0;
    EP1OUTCS = EPCS_BUSY;
    EP1OUTBC = 0xEE;
}

static void command(const uint8_t *pkt, uint8_t n)
{
    memset(EP1OUTBUF, 0x77, EP1_SIZE);
    memcpy(EP1OUTBUF, pkt, n);
    EP1OUTBC = n;
    EP1OUTCS = 0;
}

static int zero_tail(int from)
{
    for (int i = from; i < EP1_SIZE; i++)
        if (EP1INBUF[i])
            return 0;
    return 1;
}

/* ---- v8's animation, at the byte level of 0x0EA7 ---- */

static uint8_t ref_led[33]; /* 0x36DD..0x36FD */
static unsigned ref_phase;  /* IRAM 0x44 (low), 0x45 (high) */
static int ref_done, ref_step;
static const uint8_t ref_table[40] = {/* 0x0FB8 */
                                      0x08, 0x0a, 0x09, 0x0b, 0x0c, 0x0e, 0x0d, 0x0f, 0x00, 0x02, 0x01, 0x03, 0x04, 0x06,
                                      0x05, 0x07, 0xff, 0xff, 0x12, 0x17, 0x1e, 0x10, 0x14, 0x15, 0xff, 0xff, 0x16, 0x13,
                                      0x1a, 0x1b, 0x18, 0x11, 0x19, 0xff, 0xff, 0xff, 0x1f, 0x1c, 0x1d, 0xff};

/* (hi:lo) < (bh:bl) as signed 16-bit, the way v8 computes it: subtract the
 * low bytes, then the high bytes with bit 7 flipped, and look at the borrow. */
static int v8_signed_less(uint8_t ah, uint8_t al, uint8_t bh, uint8_t bl)
{
    int borrow = al < bl;
    int a = (ah ^ 0x80), b = (bh ^ 0x80) + borrow;
    return a < b;
}

/* One call of v8's 0x0EA7; returns 1 if it sent the buffer (two writes). */
static int ref_tick(uint8_t frame[2][17])
{
    int still = 1; /* 0x36DC */
    if (ref_done)
        return 0;
    for (uint8_t r2 = 0; r2 < 10; r2++) {
        uint8_t lo = ref_phase & 0xFF, hi = ref_phase >> 8;
        uint16_t s = (uint16_t)((hi << 8 | lo) >> 4);            /* the swap/xrl dance: phase >> 4 */
        s = (uint16_t)(s - r2);                                  /* subb r5, r6 */
        s = (uint16_t)(s << 4);                                  /* swap/anl #f0 */
        s = (uint16_t)(s + (lo & 0x0F));                         /* + (0x44 & 0x0f) */
        uint8_t r3 = s & 0xFF, r4 = s >> 8;
        if (v8_signed_less(0x00, 0x40, r4, r3)) {                /* 0x40 < t */
            uint16_t d = (uint16_t)((uint16_t)(s + 0xFFC0) << 1); /* (t - 64) * 2 */
            s = (uint16_t)(s - d);
            r3 = s & 0xFF;
            r4 = s >> 8;
        }
        if (r4 & 0x80) /* negative */
            r3 = r4 = 0;
        if (v8_signed_less(0x00, 0x00, r4, r3)) /* 0 < t */
            still = 0;
        for (int r6 = 0; r6 < 4; r6++) {
            uint8_t idx = ref_table[r2 * 4 + r6];
            if (idx != 0xFF)
                ref_led[1 + idx] = r3;
        }
    }
    ref_led[0] = 0x20;
    memcpy(frame[0], ref_led, 17);
    ref_led[16] = 0x20;
    memcpy(frame[1], ref_led + 16, 17);
    if (still && ref_phase)
        ref_done = 1;
    ref_phase = (ref_phase + (unsigned)ref_step) & 0xFFFF;
    return 1;
}

/* Runs the clone's animation to the end against the reference. Returns passes. */
static int run_anim(int step, const char *what)
{
    uint8_t frame[2][17];
    int passes = 0, mismatch = -1, saw_peak = 0;
    memset(ref_led, 0, sizeof ref_led);
    ref_phase = 0;
    ref_done = 0;
    ref_step = step;
    CHECK(outputs_anim_step == step, "%s: step %u, wanted %d", what, outputs_anim_step, step);
    for (int i = 0; i < 2000 && !outputs_anim_done; i++) {
        model_reset();
        outputs_anim_tick();
        int sent = ref_tick(frame);
        CHECK(sent, "%s: pass %d: stock would not send", what, i);
        if (ntx != 2 || !tx_is(0, 0x4A, frame[0], 17) || !tx_is(1, 0x4C, frame[1], 17)) {
            if (mismatch < 0) {
                mismatch = i;
                printf("    %s: pass %d, phase %u differs\n", what, i, ref_phase - (unsigned)step);
                hex("stock 0x25", frame[0], 17);
                hex("clone 0x25", tx[0].data, tx[0].n);
                hex("stock 0x26", frame[1], 17);
                hex("clone 0x26", tx[1].data, tx[1].n);
            }
        }
        for (int k = 1; k < 17; k++)
            if (frame[0][k] == 0x40 || frame[1][k] == 0x40)
                saw_peak = 1;
        passes++;
    }
    CHECK(mismatch < 0, "%s: frames differ from stock's from pass %d", what, mismatch);
    CHECK(outputs_anim_done && ref_done, "%s: done clone %u stock %d", what, outputs_anim_done, ref_done);
    CHECK(saw_peak, "%s: the 0x40 peak was never sent", what);
    CHECK(outputs_anim_passes == passes, "%s: passes counted %u, ran %d", what, outputs_anim_passes, passes);
    int zero = 1;
    for (int k = 1; k < 17; k++)
        if (tx[0].data[k] || (k > 0 && tx[1].data[k]))
            zero = 0;
    CHECK(zero, "%s: the last frame is not all off", what);
    model_reset();
    outputs_anim_tick();
    CHECK(ntx == 0, "%s: %d writes after the end", what, ntx);
    return passes;
}

int main(void)
{
    present_all();

    /* ---- i2c_write ---- */
    static __xdata uint8_t w[20];
    for (int i = 0; i < 20; i++)
        w[i] = (uint8_t)(0xA0 + i);
    model_reset();
    CHECK(i2c_write(0x4A, w, 17) == I2C_OK, "write 0x25 x17 failed");
    CHECK(ntx == 1 && tx_is(0, 0x4A, w, 17), "write 0x25 x17: %d transfers, %d bytes, stop %d waited %d", ntx, tx[0].n,
          tx[0].stopped, tx[0].waited);
    model_reset();
    CHECK(i2c_write(0x4A, w, 0) == I2C_OK && ntx == 1 && tx[0].n == 0 && tx[0].stopped, "write of 0 bytes");
    model_reset();
    CHECK(i2c_write(0xA0, w, 4) == I2C_NACK, "absent slave: not NACK");
    CHECK(tx[0].n == 0 && tx[0].stopped && tx[0].waited, "absent slave: %d data bytes, stop %d waited %d", tx[0].n,
          tx[0].stopped, tx[0].waited);
    model_reset();
    m.nack_data_at = 2;
    CHECK(i2c_write(0x4C, w, 10) == I2C_NACK, "NACK on byte 2: not NACK");
    CHECK(tx[0].n == 3 && tx[0].stopped && tx[0].waited, "NACK on byte 2: %d bytes sent (wanted 3), stop %d waited %d",
          tx[0].n, tx[0].stopped, tx[0].waited);
    model_reset();
    m.berr_data_at = 0;
    CHECK(i2c_write(0x4C, w, 10) == I2C_BERR, "bus error: not BERR");
    CHECK(tx[0].n == 1 && tx[0].stopped, "bus error: %d bytes, stop %d", tx[0].n, tx[0].stopped);

    /* ---- power-up: the config write before the boot read ---- */
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    IOA = 0x03;
    IOC = 0x08;
    memset(io_block, 0, sizeof io_block);
    model_reset();
    inputs_init();
    static const uint8_t boot_cfg[10] = {0x10, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x02};
    CHECK(ntx == 2, "power-up: %d transfers (wanted the config write, then the boot read)", ntx);
    CHECK(tx_is(0, 0x48, boot_cfg, 10), "power-up: config write to 0x24 wrong");
    if (ntx)
        hex("power-up write", tx[0].data, tx[0].n);
    CHECK(ntx > 1 && tx[1].addr8 == 0x49 && tx[1].reading, "power-up: the boot read of 0x24 does not follow");
    CHECK(outputs_boot_status == I2C_OK, "power-up: status %u", outputs_boot_status);
    outputs_init();
    CHECK(outputs_anim_done == 0 && outputs_anim_phase == 0, "animation not armed");

    /* power-up with the 0x24 PSoC missing: the status says so, the read still runs */
    present[0x24] = 0;
    model_reset();
    outputs_writes = 0;
    outputs_write_errors = 0;
    inputs_init();
    CHECK(outputs_boot_status == I2C_NACK && outputs_write_errors == 1 && outputs_write_bad == 0x48,
          "power-up NACK: status %u, errors %u, bad %02x", outputs_boot_status, outputs_write_errors, outputs_write_bad);
    present_all();

    /* ---- the animation, against stock's arithmetic ---- */
    memset(io_block, 0, sizeof io_block);
    model_reset();
    inputs_init();
    outputs_init();
    int p2 = run_anim(2, "animation, step 2");
    io_block[2] = 0x10; /* softkey bit 4 held at power-up */
    model_reset();
    inputs_init();
    outputs_init();
    int p1 = run_anim(1, "animation, step 1");
    printf("    animation: %d passes at step 2, %d at step 1\n", p2, p1);
    CHECK(p2 == 137 && p1 == 273, "pass counts %d %d (from the arithmetic: 137, 273)", p2, p1);
    io_block[2] = 0;

    /* ---- command 0c ---- */
    uint8_t pkt[64];
    pkt[0] = 0x0c;
    for (int i = 0; i < 32; i++)
        pkt[1 + i] = (uint8_t)(i + 1); /* LED i = i + 1, so LED 15 = 0x10 shows if the overlap goes wrong */
    ep1_idle();
    command(pkt, 33);
    model_reset();
    outputs_writes = 0;
    outputs_write_errors = 0;
    outputs_cmd_0c = 0;
    CHECK(ep1_poll() == 1, "0c not handled");
    uint8_t lo[17], hi[17];
    lo[0] = hi[0] = 0x20;
    for (int i = 0; i < 16; i++) {
        lo[1 + i] = (uint8_t)(i + 1);
        hi[1 + i] = (uint8_t)(i + 17);
    }
    CHECK(ntx == 2 && tx_is(0, 0x4A, lo, 17) && tx_is(1, 0x4C, hi, 17), "0c: writes wrong");
    if (!(ntx == 2 && tx_is(0, 0x4A, lo, 17) && tx_is(1, 0x4C, hi, 17))) {
        hex("0x25", tx[0].data, tx[0].n);
        hex("0x26", tx[1].data, tx[1].n);
    }
    CHECK(EP1INBC == 1 && EP1INBUF[0] == 0x0c && zero_tail(1), "0c: reply %u bytes, %02x", EP1INBC, EP1INBUF[0]);
    CHECK(EP1OUTBC == 0, "0c: OUT not re-armed");
    CHECK(!memcmp(outputs_last_leds, pkt + 1, 32), "0c: the debug copy differs from the packet");
    CHECK(outputs_cmd_0c == 1 && outputs_writes == 2 && outputs_write_errors == 0, "0c: counters %u %u %u",
          outputs_cmd_0c, outputs_writes, outputs_write_errors);

    /* 0c with the 0x25 chip missing: both writes tried, the reply as usual */
    present[0x25] = 0;
    ep1_idle();
    command(pkt, 33);
    model_reset();
    ep1_poll();
    CHECK(ntx == 2 && tx[0].n == 0 && tx_is(1, 0x4C, hi, 17), "0c, 0x25 absent: the 0x26 write was not still sent");
    CHECK(EP1INBC == 1 && outputs_write_errors == 1 && outputs_write_bad == 0x4A && outputs_write_last == I2C_OK,
          "0c, 0x25 absent: reply %u, errors %u, bad %02x, last %u", EP1INBC, outputs_write_errors, outputs_write_bad,
          outputs_write_last);
    present_all();

    /* ---- command 0f ---- */
    memset(pkt, 0, sizeof pkt);
    pkt[0] = 0x0f;
    for (int i = 0; i < 11; i++)
        pkt[1 + i] = (uint8_t)(0x61 + i); /* buf[i] = 0x61 + i */
    ep1_idle();
    command(pkt, 33);
    model_reset();
    outputs_cmd_0f = 0;
    CHECK(ep1_poll() == 1, "0f not handled");
    static const uint8_t to24[10] = {0x10, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69};
    static const uint8_t to27[4] = {0x10, 0x69, 0x6a, 0x6b}; /* buf[8] goes to both */
    CHECK(ntx == 2 && tx_is(0, 0x48, to24, 10) && tx_is(1, 0x4E, to27, 4), "0f: writes wrong");
    if (ntx == 2) {
        hex("0x24", tx[0].data, tx[0].n);
        hex("0x27", tx[1].data, tx[1].n);
    }
    CHECK(EP1INBC == 1 && EP1INBUF[0] == 0x0f && zero_tail(1), "0f: reply %u bytes", EP1INBC);
    CHECK(outputs_cmd_0f == 1 && !memcmp(outputs_last_cfg, pkt + 1, 11), "0f: counter or debug copy wrong");

    /* NI's own 0f (libkore2 k2_cmd_config, defaults): 6e x8, 02, 03, 03 */
    memset(pkt, 0, sizeof pkt);
    pkt[0] = 0x0f;
    for (int i = 0; i < 8; i++)
        pkt[1 + i] = 0x6e;
    pkt[9] = 2;
    pkt[10] = pkt[11] = 3;
    ep1_idle();
    command(pkt, 33);
    model_reset();
    ep1_poll();
    static const uint8_t ni24[10] = {0x10, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x02};
    static const uint8_t ni27[4] = {0x10, 0x02, 0x03, 0x03};
    CHECK(ntx == 2 && tx_is(0, 0x48, ni24, 10) && tx_is(1, 0x4E, ni27, 4), "NI's 0f: writes wrong");
    CHECK(!memcmp(ni24, boot_cfg, 10), "the power-up write is not NI's default 0x24 write");

    /* ---- 00 stays silent, and touches no I2C ---- */
    static const uint8_t raw[5] = {0x00, 0xA0, 0x04, 0x00, 0x00};
    ep1_idle();
    command(raw, 5);
    model_reset();
    CHECK(ep1_poll() == 1, "00 not consumed");
    CHECK(ntx == 0 && EP1INBC == 0xEE && EP1OUTBC == 0, "00: %d transfers, IN %u", ntx, EP1INBC);

    /* ---- the stock commands still behave (01) ---- */
    static const uint8_t info[1] = {0x01};
    ep1_idle();
    command(info, 1);
    model_reset();
    ep1_poll();
    CHECK(ntx == 0 && EP1INBC == 15 && EP1INBUF[1] == 0x08, "01 after M4: %u bytes", EP1INBC);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL test_outputs" : "test_outputs ok", checks, fails);
    return fails != 0;
}
