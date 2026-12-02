/*
 * The FX2's I2C controller and the panel PSoCs behind it, for the host tests
 * of B2 on (test_panel.c, test_leds.c). Included once per test program,
 * after panel.h (it raises the IO interrupt through panel_isr0). Reads follow
 * the FX2 TRM's sequence as fw/tests/test_inputs.c modelled it (tag research-2026-12); writes (B3 on)
 * are logged per transfer, and the LED PSoCs' state and the touch config kept.
 *
 * The encoder PSoC (0x23) is modelled as B3 and B4 on the unit suggest
 * (FIRMWARE_NOTES 10.28): it raises INT1 once, then not again until its block
 * has been read (m.erp_armed), and it starts unarmed, as the firmware found it
 * after the RAM load. A test raises it through psoc_erp(), which respects that.
 */
#ifndef FWB_TEST_PSOC_H
#define FWB_TEST_PSOC_H

#include <string.h>

#define A_ERP 0x23
#define A_IO 0x24
#define A_ANALOG 0x27
#define PC3 0x08
#define PE7 0x80

static uint8_t slave[0x80][16];
static uint8_t present[0x80];
static struct {
    int addr_next, reading, addr7, idx;
    uint8_t shift;
    int done, ack, berr, lastrd, stop_req, stop_polls;
    int stuck;       /* DONE never comes */
    int stop_stuck;  /* STOP never clears */
    int clocked, nacked_at, extra_clocks, ea_on_last, starts, stops;
    int polls;       /* I2CS reads since the last START */
    int reads[0x80]; /* transfers addressed to each slave */
    int irq_at;      /* raise the IO interrupt when this many bytes are clocked in (-1 never) */
    int pe7_at_read; /* PE7 when the IO block's transfer started */
    int writing;     /* a write transfer is open: its bytes go to wcur */
    int nack_data;   /* the slave NACKs data bytes of writes (its address still ACKed) */
    int erp_armed;   /* the encoder PSoC's block has been read since its last INT1 */
    int erp_dead;    /* its INT1 never comes, read or not */
} m;

/* Writes, as each slave received them (B3 on): every transfer ended by a STOP
 * with its address acknowledged, the bytes after the address. */
#define WMAX 4096
static struct {
    uint8_t addr7, len, b[40];
} wlog[WMAX];
static int wn;
static uint8_t wcur[40];
static int wcur_n;
static uint8_t led_state[32]; /* what the LED PSoCs hold: register 20, then 16 bytes */
static uint8_t touch_cfg[16];
static int touch_cfg_n;

static void write_done(void)
{
    if (wn < WMAX) {
        wlog[wn].addr7 = (uint8_t)m.addr7;
        wlog[wn].len = (uint8_t)wcur_n;
        memcpy(wlog[wn].b, wcur, (size_t)wcur_n);
    }
    wn++;
    if ((m.addr7 == 0x25 || m.addr7 == 0x26) && wcur_n == 17 && wcur[0] == 0x20)
        memcpy(led_state + (m.addr7 == 0x25 ? 0 : 16), wcur + 1, 16);
    if (m.addr7 == 0x24 && wcur_n >= 1 && wcur[0] == 0x10) {
        touch_cfg_n = wcur_n - 1;
        memcpy(touch_cfg, wcur + 1, (size_t)touch_cfg_n);
    }
}

uint8_t host_i2cs_get(void)
{
    uint8_t v = (uint8_t)((m.done && !m.stuck ? I2CS_DONE : 0) | (m.ack ? I2CS_ACK : 0) | (m.berr ? I2CS_BERR : 0));
    m.polls++;
    if (m.stop_stuck && m.stop_req)
        v |= I2CS_STOP;
    else if (m.stop_polls) {
        v |= I2CS_STOP;
        m.stop_polls--;
    }
    return v;
}

void host_i2cs_set(uint8_t v)
{
    if (v & I2CS_START) {
        m.writing = 0;
        m.addr_next = 1;
        m.reading = 0;
        m.done = m.ack = m.berr = m.lastrd = m.stop_req = 0;
        m.clocked = m.extra_clocks = 0;
        m.nacked_at = -1;
        m.polls = 0;
        m.starts++;
    }
    if (v & I2CS_LASTRD)
        m.lastrd = 1;
    if (v & I2CS_STOP) {
        if (m.writing)
            write_done();
        m.writing = 0;
        m.stop_req = 1;
        m.stop_polls = 3;
        m.stops++;
    }
}

static void clock_in(void)
{
    if (m.nacked_at >= 0)
        m.extra_clocks++;
    m.shift = slave[m.addr7][m.idx++ & 15];
    if (m.lastrd) {
        m.nacked_at = m.clocked;
        m.lastrd = 0;
    }
    m.clocked++;
    m.done = 1;
    if (m.clocked == m.irq_at) { /* the PSoC has news in the middle of the read */
        m.irq_at = -1;
        IOC |= PC3;
        panel_isr0();
    }
}

void host_i2dat_set(uint8_t v)
{
    m.done = 1;
    if (!m.addr_next) {
        if (m.writing) {
            if (wcur_n < (int)sizeof wcur)
                wcur[wcur_n++] = v;
            m.ack = !m.nack_data;
        }
        return;
    }
    m.addr_next = 0;
    m.addr7 = v >> 1;
    m.ack = present[m.addr7];
    m.reading = (v & 1) && m.ack;
    m.writing = !(v & 1) && m.ack;
    wcur_n = 0;
    if (!(v & 1))
        return; /* reads[] counts read transfers only */
    m.idx = 0;
    m.reads[m.addr7]++;
    if (m.addr7 == A_ERP)
        m.erp_armed = 1;
    if (m.addr7 == A_IO)
        m.pe7_at_read = IOE & PE7;
}

uint8_t host_i2dat_get(void)
{
    uint8_t v = m.shift;
    m.done = 0;
    if (!m.reading)
        return v;
    if (m.stop_req) {
        m.ea_on_last = IE & IE_EA;
        m.done = 1;
        return v;
    }
    clock_in();
    return v;
}


#endif
