/*
 * Host tests for M3's input path: fw/common/i2c.c, fw/common/inputs.c and the
 * FWA_INPUTS part of fw/common/ep1.c, under gcc against the mock registers.
 *
 * The I2C controller is a model written from the FX2 TRM's description of a
 * read: the address byte goes out on an I2DAT write; every I2DAT read returns
 * the byte last clocked in and clocks in the next one, unless STOP has been
 * requested; LASTRD makes the master NACK the next byte it clocks in. Besides
 * serving the bytes, the model checks the sequence: exactly len bytes clocked
 * in, the NACK on the last one only, STOP requested before the last read, and
 * interrupts off between the two.
 *
 * Expected behaviour is stock v8's (FIRMWARE_NOTES 10.13).
 */
#include "ep1.h"
#include "fx2regs.h"
#include "i2c.h"
#include "inputs.h"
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

static uint8_t slave[0x80][32]; /* register contents per 7-bit address, read from 0 */
static uint8_t present[0x80];
static struct {
    int addr_next;   /* the next I2DAT write is an address byte */
    int reading;     /* in a read transfer */
    int addr7, idx;  /* slave and next byte to clock in */
    uint8_t shift;   /* the byte last clocked in */
    int done, ack, berr, lastrd, stop_req, stop_polls;
    int berr_at;     /* clock-in number that raises BERR (-1 none) */
    /* what the firmware did, for the checks */
    int clocked, nacked_at, extra_clocks, read_after_stop, ea_on_last, starts, stops;
} m;

static void i2c_reset_model(void)
{
    memset(&m, 0, sizeof m);
    m.berr_at = -1;
    m.nacked_at = -1;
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
    if (v & I2CS_START) { /* a new transfer: forget the last one's state */
        m.addr_next = 1;
        m.reading = 0;
        m.done = m.ack = m.berr = 0;
        m.lastrd = m.stop_req = 0;
        m.clocked = m.extra_clocks = m.read_after_stop = 0;
        m.nacked_at = -1;
        m.starts++;
    }
    if (v & I2CS_LASTRD)
        m.lastrd = 1;
    if (v & I2CS_STOP) {
        m.stop_req = 1;
        m.stop_polls = 3; /* the STOP bit reads 1 for a few polls */
        m.stops++;
    }
}

static void clock_in(void)
{
    if (m.nacked_at >= 0)
        m.extra_clocks++; /* the master already NACKed: the slave is no longer sending */
    m.shift = slave[m.addr7][m.idx++ & 31];
    if (m.lastrd) {
        m.nacked_at = m.clocked;
        m.lastrd = 0;
    }
    if (m.clocked == m.berr_at)
        m.berr = 1;
    m.clocked++;
    m.done = 1;
}

void host_i2dat_set(uint8_t v)
{
    m.done = 0;
    if (m.addr_next) {
        m.addr_next = 0;
        m.addr7 = v >> 1;
        m.ack = present[m.addr7];
        m.reading = (v & 1) && m.ack;
        m.idx = 0;
        m.done = 1;
        return;
    }
    m.done = 1; /* a data byte written: M3 never does this */
}

uint8_t host_i2dat_get(void)
{
    uint8_t v = m.shift;
    m.done = 0;
    if (!m.reading)
        return 0xA5;
    if (m.stop_req) {
        m.read_after_stop++;
        m.ea_on_last = (IE & IE_EA) != 0;
        m.reading = 0;
        return v;
    }
    clock_in();
    return v;
}

/* ---- helpers ---- */

static void fill_slaves(void)
{
    memset(present, 0, sizeof present);
    present[0x23] = present[0x24] = present[0x25] = present[0x26] = present[0x27] = 1;
    for (int i = 0; i < 32; i++) {
        slave[0x23][i] = (uint8_t)(i < 16 ? 0x40 + i : 0);
        slave[0x24][i] = (uint8_t)(i < 16 ? 0x10 + i : 0);
        slave[0x27][i] = (uint8_t)(i < 16 ? 0x70 + i : 0);
    }
}

static __xdata uint8_t rbuf[40];

/* One read with the protocol checks. */
static uint8_t checked_read(int addr7, uint8_t len, const char *what)
{
    i2c_reset_model();
    IE |= IE_EA;
    memset(rbuf, 0xCC, sizeof rbuf);
    uint8_t st = i2c_read((uint8_t)(addr7 << 1 | 1), rbuf, len);
    if (st == I2C_OK) {
        CHECK(m.clocked == len, "%s: %d bytes clocked in, wanted %u", what, m.clocked, len);
        CHECK(m.nacked_at == len - 1, "%s: NACK on byte %d, wanted the last (%u)", what, m.nacked_at, len - 1);
        CHECK(m.extra_clocks == 0, "%s: %d bytes clocked after the NACK", what, m.extra_clocks);
        CHECK(m.read_after_stop == 1, "%s: last byte read %d times after STOP", what, m.read_after_stop);
        CHECK(!m.ea_on_last, "%s: interrupts on during STOP + last read", what);
        CHECK(m.stop_polls == 0, "%s: returned before STOP cleared", what);
        CHECK(memcmp(rbuf, slave[addr7], len) == 0, "%s: data differs", what);
        CHECK(rbuf[len] == 0xCC, "%s: wrote past the buffer", what);
    }
    CHECK(m.starts == 1 && m.stops == 1, "%s: %d STARTs, %d STOPs", what, m.starts, m.stops);
    CHECK(IE & IE_EA, "%s: interrupts left off", what);
    return st;
}

/* EP1 as the USB core leaves it: IN free and holding old bytes, OUT armed and empty. */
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

static void reset_inputs(void)
{
    inputs_pending = 0;
    memset(inputs_reports, 0, sizeof inputs_reports);
    inputs_i2c_errors = inputs_i2c_last = 0;
    ep1_auto_io = ep1_auto_analog = ep1_auto_erp = 0;
}

/* The ISR as the core would run it: hardware sets IEx, the handler runs. */
static void int0(int pc3)
{
    IOC = pc3 ? (IOC | 0x08) : (IOC & ~0x08);
    TCON |= TCON_IE0;
    inputs_isr0();
    TCON &= ~TCON_IE0; /* hardware clears it on entry; harmless here */
}

static void int1(void)
{
    TCON |= TCON_IE1;
    inputs_isr1();
}

int main(void)
{
    fill_slaves();

    /* ---- i2c_read ---- */
    CHECK(checked_read(0x24, 7, "0x24 x7") == I2C_OK, "0x24 x7 failed");
    CHECK(checked_read(0x23, 16, "0x23 x16") == I2C_OK, "0x23 x16 failed");
    CHECK(checked_read(0x27, 9, "0x27 x9") == I2C_OK, "0x27 x9 failed");
    CHECK(checked_read(0x23, 1, "0x23 x1") == I2C_OK, "0x23 x1 failed");
    CHECK(checked_read(0x23, 2, "0x23 x2") == I2C_OK, "0x23 x2 failed");
    CHECK(checked_read(0x24, 32, "0x24 x32") == I2C_OK, "0x24 x32 failed");
    /* no slave: NACK, STOP at once, buffer untouched */
    CHECK(checked_read(0x50, 7, "0x50 (absent)") == I2C_NACK, "absent slave not NACK");
    CHECK(rbuf[0] == 0xCC, "absent slave: buffer written");
    CHECK(m.clocked == 0, "absent slave: %d bytes clocked", m.clocked);
    /* bus error on the third byte clocked in (the dummy read clocks byte 0) */
    i2c_reset_model();
    m.berr_at = 2;
    memset(rbuf, 0xCC, sizeof rbuf);
    uint8_t st = i2c_read(0x24 << 1 | 1, rbuf, 7);
    CHECK(st == I2C_BERR, "bus error: status %u", st);
    CHECK(m.stops == 1, "bus error: %d STOPs", m.stops);
    CHECK(rbuf[0] == 0x10 && rbuf[1] == 0x11 && rbuf[2] == 0xCC, "bus error: bytes %02x %02x %02x", rbuf[0], rbuf[1],
          rbuf[2]);

    /* ---- inputs_init: stock's ports, the boot read, the pin check ---- */
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    IOA = 0x03; /* both INT pins high: nothing waiting */
    IOC = 0x08;
    IOE = 0x80;
    PORTACFG = 0x40;
    INTSETUP = 0x0F;
    reset_inputs();
    i2c_reset_model();
    inputs_init();
    CHECK(OEA == 0x08 && OEB == 0xFF && OEC == 0xF7 && OED == 0xFF && OEE == 0xFF, "port directions %02x %02x %02x %02x %02x",
          OEA, OEB, OEC, OED, OEE);
    CHECK(PORTACFG == 0x43, "PORTACFG %02x: INT0/INT1 not selected, or other bits lost", PORTACFG);
    CHECK(INTSETUP == 0, "INTSETUP %02x", INTSETUP);
    CHECK((TCON & (TCON_IT0 | TCON_IT1)) == (TCON_IT0 | TCON_IT1), "INT0/INT1 not edge-triggered");
    CHECK((IE & (IE_EX0 | IE_EX1 | IE_EA)) == (IE_EX0 | IE_EX1 | IE_EA), "interrupts not enabled: IE %02x", IE);
    CHECK(!(IOE & 0x80), "PE7 left high");
    CHECK(memcmp(inputs_boot_io, slave[0x24], 7) == 0, "boot read of 0x24 missing");
    CHECK(m.addr7 == 0x24 && m.clocked == 7, "boot read: slave %02x, %d bytes", m.addr7, m.clocked);
    CHECK(inputs_pending == 0, "pending %02x with both pins high", inputs_pending);
    CHECK(inputs_boot_pins == 0x0B, "boot pins %02x", inputs_boot_pins);
    /* pins held low before the load count as pending */
    IOA = 0x00; /* both low */
    IOC = 0x08; /* INT0 source: IO */
    reset_inputs();
    inputs_init();
    CHECK(inputs_pending == (IN_IO | IN_ERP), "pins low, PC3 high: pending %02x", inputs_pending);
    CHECK(IOE & 0x80, "pins low, PC3 high: PE7 not raised");
    IOA = 0x02; /* PA0 low */
    IOC = 0x00; /* INT0 source: analog */
    reset_inputs();
    inputs_init();
    CHECK(inputs_pending == IN_ANALOG, "PA0 low, PC3 low: pending %02x", inputs_pending);
    IOA = 0x03;

    /* ---- the ISRs ---- */
    reset_inputs();
    IOE = 0;
    uint16_t io0 = inputs_int0_io, an0 = inputs_int0_analog, e0 = inputs_int1;
    int0(1);
    CHECK(inputs_pending == IN_IO && (IOE & 0x80), "INT0, PC3 high: pending %02x, IOE %02x", inputs_pending, IOE);
    int0(0);
    CHECK(inputs_pending == (IN_IO | IN_ANALOG), "INT0, PC3 low: pending %02x", inputs_pending);
    int1();
    CHECK(inputs_pending == (IN_IO | IN_ANALOG | IN_ERP), "INT1: pending %02x", inputs_pending);
    CHECK(!(TCON & TCON_IE1), "INT1 flag not cleared");
    CHECK(inputs_int0_io == io0 + 1 && inputs_int0_analog == an0 + 1 && inputs_int1 == e0 + 1, "interrupt counters");

    /* ---- reports: none until AUTO_MSG allows them ---- */
    ep1_idle();
    CHECK(ep1_poll() == 0, "a report went out with AUTO_MSG off");
    CHECK(EP1INBC == 0xEE, "IN armed with AUTO_MSG off");
    /* AUTO_MSG on, as snd-usb-caiaq sends it (01 0a 05): the command comes first,
     * since its pass finds IN free but nothing allowed yet */
    static const uint8_t auto_on[4] = {0x0b, 0x01, 0x0a, 0x05};
    command(auto_on, 4);
    CHECK(ep1_poll() == 1 && EP1INBC == 1 && EP1INBUF[0] == 0x0b, "AUTO_MSG not acknowledged");
    /* the host takes the ack; the next passes send IO, then encoders, then analog */
    static const struct {
        uint8_t cmd, len, addr7, n, flag, kind;
    } order[3] = {{0x04, 9, 0x24, 7, IN_IO, 0}, {0x02, 33, 0x23, 16, IN_ERP, 2}, {0x03, 33, 0x27, 9, IN_ANALOG, 1}};
    for (int k = 0; k < 3; k++) {
        ep1_idle();
        IOE |= 0x80;
        int r = ep1_poll();
        CHECK(r == 2, "report %02x: ep1_poll returned %d", order[k].cmd, r);
        CHECK(EP1INBUF[0] == order[k].cmd && EP1INBC == order[k].len, "report %d: %02x, %u bytes; wanted %02x, %u", k,
              EP1INBUF[0], EP1INBC, order[k].cmd, order[k].len);
        CHECK(memcmp(EP1INBUF + 1, slave[order[k].addr7], order[k].n) == 0, "report %02x: data", order[k].cmd);
        /* stock does not clear the buffer for a report: the bytes after the block are old */
        int stale = 1;
        for (int i = 1 + order[k].n; i < EP1_SIZE; i++)
            stale &= EP1INBUF[i] == 0x55;
        CHECK(stale, "report %02x: tail not left as it was", order[k].cmd);
        CHECK(!(inputs_pending & order[k].flag), "report %02x: flag not cleared", order[k].cmd);
        CHECK(inputs_reports[order[k].kind] == 1, "report %02x: counter %u", order[k].cmd, inputs_reports[order[k].kind]);
        CHECK(EP1OUTBC == 0xEE, "report %02x: OUT touched", order[k].cmd);
        CHECK(inputs_last_report == order[k].cmd, "report %02x: last_report %02x", order[k].cmd, inputs_last_report);
        if (order[k].cmd == 0x04)
            CHECK(!(IOE & 0x80), "IO report: PE7 not lowered");
        else
            CHECK(IOE & 0x80, "report %02x: PE7 touched", order[k].cmd);
    }
    ep1_idle();
    CHECK(ep1_poll() == 0, "a report with nothing pending");

    /* IN busy (the host has not taken the last report): nothing, command or report */
    int0(1);
    ep1_idle();
    EP1INCS = EPCS_BUSY;
    static const uint8_t info[1] = {0x01};
    command(info, 1);
    CHECK(ep1_poll() == 0 && EP1INBC == 0xEE && EP1OUTBC == 1, "IN busy: something was sent");
    /* IN free with a command waiting and a report pending: the report goes first,
     * the command waits for the next pass */
    EP1INCS = 0;
    CHECK(ep1_poll() == 2 && EP1INBUF[0] == 0x04, "report did not go before the command");
    CHECK(EP1OUTBC == 1, "the command was taken in the report's pass");
    EP1INCS = 0;
    CHECK(ep1_poll() == 1 && EP1INBUF[0] == 0x01 && EP1INBC == 15, "command not handled after the report");

    /* a kind the host disabled keeps its flag and goes out once enabled */
    static const uint8_t io_only[4] = {0x0b, 0x01, 0x00, 0x00};
    ep1_idle();
    command(io_only, 4);
    ep1_poll();
    int1();
    ep1_idle();
    CHECK(ep1_poll() == 0 && (inputs_pending & IN_ERP), "encoders sent while disabled");
    command(auto_on, 4);
    ep1_poll();
    ep1_idle();
    CHECK(ep1_poll() == 2 && EP1INBUF[0] == 0x02, "held encoder report not sent once enabled");

    /* ---- commands 02, 03, 04: zeroed buffer, block, length, flag cleared ---- */
    static const struct {
        uint8_t cmd, len, addr7, n, flag;
    } rd[3] = {{0x02, 33, 0x23, 16, IN_ERP}, {0x03, 33, 0x27, 9, IN_ANALOG}, {0x04, 9, 0x24, 7, IN_IO}};
    for (int k = 0; k < 3; k++) {
        static const uint8_t off[4] = {0x0b, 0, 0, 0};
        ep1_idle();
        command(off, 4);
        ep1_poll();
        inputs_pending = rd[k].flag;
        ep1_idle();
        uint8_t pkt[1] = {rd[k].cmd};
        command(pkt, 1);
        int r = ep1_poll();
        CHECK(r == 1, "cmd %02x: ep1_poll %d", rd[k].cmd, r);
        CHECK(EP1INBUF[0] == rd[k].cmd && EP1INBC == rd[k].len, "cmd %02x: %02x, %u bytes", rd[k].cmd, EP1INBUF[0],
              EP1INBC);
        CHECK(memcmp(EP1INBUF + 1, slave[rd[k].addr7], rd[k].n) == 0, "cmd %02x: data", rd[k].cmd);
        int zero = 1;
        for (int i = 1 + rd[k].n; i < EP1_SIZE; i++)
            zero &= EP1INBUF[i] == 0;
        CHECK(zero, "cmd %02x: reply tail not zero (the dispatcher zeroes it)", rd[k].cmd);
        CHECK(EP1OUTBC == 0, "cmd %02x: OUT not re-armed", rd[k].cmd);
        CHECK(ep1_last_reply == rd[k].len, "cmd %02x: last_reply %u", rd[k].cmd, ep1_last_reply);
        CHECK(!(inputs_pending & rd[k].flag), "cmd %02x: flag not cleared (stock clears it)", rd[k].cmd);
    }

    /* a failed read still sends its report, as stock does, and is counted */
    present[0x24] = 0;
    uint8_t errs = inputs_i2c_errors;
    ep1_idle();
    command(auto_on, 4);
    ep1_poll();
    int0(1);
    ep1_idle();
    CHECK(ep1_poll() == 2 && EP1INBUF[0] == 0x04 && EP1INBC == 9, "IO report not sent after a NACK");
    CHECK(inputs_i2c_errors == errs + 1 && inputs_i2c_last == I2C_NACK, "NACK not counted: %u, last %u",
          inputs_i2c_errors, inputs_i2c_last);
    present[0x24] = 1;

    /* ---- PE0 follows the pass counter: high 4096 passes, low 4096 ---- */
    IOE = 0;
    int ok = 1;
    for (long p = 0; p < 3 * 8192L && ok; p++) {
        inputs_tick();
        int want = (p % 8192) < 4096;
        if (((IOE & 1) != 0) != want) {
            ok = 0;
            printf("pass %ld: PE0 %d\n", p, IOE & 1);
        }
    }
    CHECK(ok, "PE0 does not follow stock's pattern");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "input tests passed", checks, fails);
    return fails != 0;
}
