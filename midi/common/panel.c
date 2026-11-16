/*
 * See panel.h. The interrupt handlers, the port setup and the block reads
 * are fw-A's (fw/common/inputs.c at 19e6921), which are stock v8's:
 *   INT0 ISR 0x09F0, INT1 ISR 0x0A17, ports_int_init 0x0A2E,
 *   block reads 0x0A7B (0x23), 0x0A8D (0x27), 0x0A9F (0x24),
 *   port directions in hw_init 0x00D4, the PE0 toggle in main 0x0148.
 */
#include "panel.h"
#include "desc.h"
#include "i2c.h"
#include "knob.h"
#include "map.h"
#include "umidi.h"
#include "usb.h"
#ifdef FWB_SCREEN
#include "screen.h"
#endif

#define I2C_ERP_RD 0x47    /* 0x23 << 1 | 1 */
#define I2C_IO_RD 0x49     /* 0x24 */
#define I2C_ANALOG_RD 0x4F /* 0x27 */

#define PE0 0x01
#define PE7 0x80 /* raised when INT0 flags the IO block, lowered once it is read */
#define PC3 0x08 /* INT0's source: high = IO block, low = analog */

#define HAVE_IO 0x01
#define HAVE_ANALOG 0x02

volatile uint8_t panel_pending;
static uint8_t dirty; /* something may be waiting to be sent */
/* In XDATA, to spare the 8051's directly addressed RAM: */
static volatile __xdata uint16_t int0_io, int0_analog, int1; /* the ISRs' counters */
static __xdata uint16_t pass;

static __xdata uint8_t blk[16]; /* the block being read */
static __xdata uint8_t have;    /* HAVE_* */
static __xdata uint8_t erp_th;     /* TH0 when erp_idle was last brought up to date */
static __xdata uint16_t erp_idle;  /* TH0 steps since the encoder block was last read */

/* Buttons, IO bits 0..23 in three bytes: the debounced state, what the host
 * has been told, and the releases waiting out the debounce with the TH0 at
 * which each began. */
__xdata uint8_t panel_btn[3];
static __xdata uint8_t btn_sent[3], rel_pend[3];
static __xdata uint8_t rel_t[24];
__xdata uint8_t panel_touch;
static __xdata uint8_t touch_sent; /* IO byte 3 */
static __xdata uint8_t wheel;             /* IO byte 4, the wheel's counter */
static __xdata int8_t wheel_owed;         /* clicks not yet sent */
static __xdata int16_t knob_owed[KNOB_N]; /* steps not yet sent */
static __xdata uint16_t an_raw[4];        /* each jack's reading when its value was last taken */
static __xdata uint8_t an_val[4], an_sent[4];

void panel_isr0(void) __interrupt(0)
{
    if (IOC & PC3) {
        panel_pending |= IN_IO;
        IOE |= PE7;
        int0_io++;
    } else {
        panel_pending |= IN_ANALOG;
        int0_analog++;
    }
    TCON_CLR(IE0); /* as stock and fw-A */
}

void panel_isr1(void) __interrupt(2)
{
    panel_pending |= IN_ERP;
    int1++;
    TCON_CLR(IE1);
}

/* 1 if the block is in blk[]. */
static uint8_t read_block(uint8_t addr8, uint8_t len)
{
    uint8_t st = i2c_read(addr8, blk, len);
    DBGP.i2c_last = st;
    if (st == I2C_OK)
        return 1;
    if (DBGP.i2c_errors != 0xFF)
        DBGP.i2c_errors++;
    if (st == I2C_TIMEOUT && DBGP.i2c_timeouts != 0xFF)
        DBGP.i2c_timeouts++;
    return 0;
}

/* The IO block. Its flag is cleared first (panel.h); PE7 goes low after the
 * read as in stock, unless the PSoC flagged the block again meanwhile. */
static uint8_t read_io(void)
{
    uint8_t ok, ea;
    panel_pending &= (uint8_t)~IN_IO;
    ok = read_block(I2C_IO_RD, 7);
    ea = IE & IE_EA;
    IE &= (uint8_t)~IE_EA;
    if (!(panel_pending & IN_IO))
        IOE &= (uint8_t)~PE7;
    IE |= ea;
    return ok;
}

static void take_io(void)
{
    uint8_t i, bit, m, cur, st, now;
    int8_t d;
    int16_t w;
    for (i = 0; i < 7; i++)
        DBGP.io[i] = blk[i];
    DBGP.reads_io++;
    if (!(have & HAVE_IO)) { /* the baseline: what is held now sends nothing */
        for (i = 0; i < 3; i++) {
            panel_btn[i] = blk[i];
            btn_sent[i] = blk[i];
            rel_pend[i] = 0;
        }
        panel_touch = blk[3];
        touch_sent = blk[3];
        wheel = blk[4];
        have |= HAVE_IO;
        return;
    }
    now = TH0;
    for (i = 0; i < 3; i++) {
        cur = blk[i];
        st = panel_btn[i];
        m = rel_pend[i] & cur; /* back within the debounce: a bounce, no release */
        if (m) {
            rel_pend[i] &= (uint8_t)~m;
            if (DBGP.bounces != 0xFF)
                DBGP.bounces++;
        }
        panel_btn[i] = st | cur; /* presses count at once */
        m = st & (uint8_t)~cur & (uint8_t)~rel_pend[i]; /* newly low: the release waits */
        if (m) {
            rel_pend[i] |= m;
            for (bit = 0; bit < 8; bit++)
                if (m & (uint8_t)(1 << bit))
                    rel_t[(uint8_t)(i * 8 + bit)] = now;
        }
    }
    panel_touch = blk[3];
    d = (int8_t)(blk[4] - wheel);
    wheel = blk[4];
    if (d) {
        w = (int16_t)wheel_owed - d; /* negated, as NI's host reports it */
        if (w > MAP_REL_MAX || w < -MAP_REL_MAX) { /* more than one message holds: the host is not reading */
            w = w > 0 ? MAP_REL_MAX : -MAP_REL_MAX;
            if (DBGP.late != 0xFF)
                DBGP.late++;
        }
        wheel_owed = (int8_t)w;
    }
    dirty = 1;
}

/* polled: the read came from the poll, not from INT1. Such a block, if it
 * equals the last one, is not given to the knobs (panel.h). */
static void take_erp(uint8_t polled)
{
    uint8_t k, i, can = umidi_can_put(), news = 0;
    int16_t steps, lim = can ? PANEL_OWED_MAX : MAP_REL_MAX;
    for (i = 0; i < 16; i++)
        if (DBGP.erp[i] != blk[i]) { /* the debug block's copy is the last block read */
            DBGP.erp[i] = blk[i];
            news = 1;
        }
    DBGP.reads_erp++;
    if (polled) {
        if (!news)
            return;
        if (DBGP.erp_poll_news != 0xFF)
            DBGP.erp_poll_news++;
    }
    for (k = 0; k < KNOB_N; k++) {
        steps = knob_update(k, blk[knob_pair[k][0]], blk[knob_pair[k][1]]);
        if (!steps)
            continue;
        steps += knob_owed[k];
        if (steps > lim || steps < -lim) {
            steps = steps > 0 ? lim : -lim;
            if (DBGP.late != 0xFF)
                DBGP.late++;
        }
        knob_owed[k] = steps;
        dirty = 1;
    }
}

static void take_analog(void)
{
    uint8_t i, v;
    uint16_t raw, d;
    for (i = 0; i < 8; i++)
        DBGP.analog[i] = blk[i];
    DBGP.reads_analog++;
    for (i = 0; i < 4; i++) {
        raw = (uint16_t)blk[(uint8_t)(2 * i)] << 8 | blk[(uint8_t)(2 * i + 1)];
        if (raw > 4095)
            raw = 4095;
        v = (uint8_t)(raw >> 5);
        if (!(have & HAVE_ANALOG)) { /* the baseline */
            an_raw[i] = raw;
            an_val[i] = v;
            an_sent[i] = v;
            continue;
        }
        if (v == an_val[i])
            continue;
        d = raw > an_raw[i] ? raw - an_raw[i] : an_raw[i] - raw;
        if (d >= PANEL_ANALOG_HYST || v == 0 || v == 127) { /* the ends are always reached */
            an_raw[i] = raw;
            an_val[i] = v;
            dirty = 1;
        }
    }
    have |= HAVE_ANALOG;
}

/* Releases whose 20 ms are over. The window to see one is the rest of TH0's
 * lap, 12 ms; a pass that came later still catches it a lap on. */
static void releases(void)
{
    uint8_t i, bit, m, now;
    if (!(rel_pend[0] | rel_pend[1] | rel_pend[2]))
        return;
    now = TH0;
    for (i = 0; i < 3; i++) {
        if (!rel_pend[i])
            continue;
        for (bit = 0; bit < 8; bit++) {
            m = (uint8_t)(1 << bit);
            if ((rel_pend[i] & m) && (uint8_t)(now - rel_t[(uint8_t)(i * 8 + bit)]) >= PANEL_DEBOUNCE_TICKS) {
                rel_pend[i] &= (uint8_t)~m;
                panel_btn[i] &= (uint8_t)~m;
                dirty = 1;
            }
        }
    }
}

static uint8_t put(uint8_t status, uint8_t d1, uint8_t d2)
{
#ifdef FWB_SCREEN
    if (!umidi_put((uint8_t)((CABLE_CONTROLS << 4) | (status >> 4)), (uint8_t)(status | MAP_CHANNEL), d1, d2))
        return 0;
    screen_sent(d1, d2); /* B4: the display shows the last control sent */
    return 1;
#else
    return umidi_put((uint8_t)((CABLE_CONTROLS << 4) | (status >> 4)), (uint8_t)(status | MAP_CHANNEL), d1, d2);
#endif
}

/* Queues what differs from what the host was told, in the order buttons,
 * touches, knobs, wheel, jacks. Stops when EP6 has no room or the pass has
 * had its share; `dirty` stays set then, and the rest goes later. */
static void send(void)
{
    uint8_t n = PANEL_EVENTS_PER_PASS, i, bit, m, diff, cc;
    int16_t s, c;
    for (i = 0; i < 3; i++) {
        diff = panel_btn[i] ^ btn_sent[i];
        if (!diff)
            continue;
        for (bit = 0; bit < 8; bit++) {
            m = (uint8_t)(1 << bit);
            if (!(diff & m))
                continue;
            cc = map_cc_button[(uint8_t)(i * 8 + bit)];
            if (cc == MAP_NONE) {
                if (DBGP.unmapped != 0xFF)
                    DBGP.unmapped++;
            } else {
                if (!n || !put(0xB0, cc, (panel_btn[i] & m) ? 127 : 0))
                    return;
                n--;
                DBGP.ev_buttons++;
            }
            btn_sent[i] ^= m;
        }
    }
    diff = panel_touch ^ touch_sent;
    if (diff)
        for (bit = 0; bit < 8; bit++) {
            m = (uint8_t)(1 << bit);
            if (!(diff & m))
                continue;
            if (!n || !put(0xB0, MAP_CC_TOUCH + map_touch_knob[bit], (panel_touch & m) ? 127 : 0))
                return;
            n--;
            DBGP.ev_touch++;
            touch_sent ^= m;
        }
    for (i = 0; i < KNOB_N; i++) {
        s = knob_owed[i];
        while (s) {
            c = s > MAP_REL_MAX ? MAP_REL_MAX : s < -MAP_REL_MAX ? -MAP_REL_MAX : s;
            if (!n || !put(0xB0, MAP_CC_KNOB + i, (uint8_t)(MAP_REL_ZERO + c)))
                return;
            n--;
            DBGP.ev_knob++;
            s -= c;
            knob_owed[i] = s;
        }
    }
    if (wheel_owed) {
        if (!n || !put(0xB0, MAP_CC_WHEEL, (uint8_t)(MAP_REL_ZERO + wheel_owed)))
            return;
        n--;
        DBGP.ev_wheel++;
        wheel_owed = 0;
    }
    for (i = 0; i < 4; i++)
        if (an_val[i] != an_sent[i]) {
            if (!n || !put(0xB0, map_cc_analog[i], an_val[i]))
                return;
            n--;
            DBGP.ev_analog++;
            an_sent[i] = an_val[i];
        }
    dirty = 0;
}

/* Not configured: nobody to tell, so nothing is owed. */
static void forget(void)
{
    uint8_t i;
    for (i = 0; i < 3; i++)
        btn_sent[i] = panel_btn[i];
    touch_sent = panel_touch;
    for (i = 0; i < KNOB_N; i++)
        knob_owed[i] = 0;
    wheel_owed = 0;
    for (i = 0; i < 4; i++)
        an_sent[i] = an_val[i];
    dirty = 0;
}

/* The encoder block: flagged by INT1, polled, or the one at the start. */
#define ERP_INT1 0
#define ERP_POLL 1
#define ERP_BOOT 2
static void read_erp(uint8_t why)
{
    panel_pending &= (uint8_t)~IN_ERP;
    erp_idle = 0;
    if (why != ERP_INT1)
        DBGP.erp_polls++;
    if (read_block(I2C_ERP_RD, 16))
        take_erp(why == ERP_POLL);
}

void panel_poll(void)
{
    uint8_t p = panel_pending, now = TH0;
    erp_idle += (uint8_t)(now - erp_th); /* passes are far shorter than TH0's 32.8 ms lap */
    erp_th = now;
    if (p & IN_IO) {
        if (read_io())
            take_io();
    } else if (p & IN_ERP) {
        read_erp(ERP_INT1);
    } else if (erp_idle >= PANEL_ERP_POLL_TICKS) {
        read_erp(ERP_POLL);
    } else if (p & IN_ANALOG) {
        panel_pending &= (uint8_t)~IN_ANALOG;
        if (read_block(I2C_ANALOG_RD, 9))
            take_analog();
    }
    releases();
    /* stock drives PE0 from its pass counter, high for 4096 passes, low for
     * 4096 (dump 0x0148); what it is wired to is not known. Copied, as fw-A. */
    if ((pass & 0x0FFF) == 0) {
        if (pass & 0x1000)
            IOE &= (uint8_t)~PE0;
        else
            IOE |= PE0;
    }
    pass++;
    if (!usb_config) {
        if (dirty)
            forget();
        return;
    }
    if (dirty)
        send();
}

void panel_debug_boot(void)
{
    uint8_t i;
    for (i = 0; i < PANEL_DEBUG_LEN; i++)
        FX2_XBUF(PANEL_DEBUG_ADDR)[i] = 0;
    DBG.version = PANEL_DEBUG_VERSION;
}

void panel_debug(void)
{
    uint8_t ea = IE & IE_EA;
    IE &= (uint8_t)~IE_EA; /* the ISRs' 16-bit counters, read whole */
    DBGP.int0_io = int0_io;
    DBGP.int0_analog = int0_analog;
    DBGP.int1 = int1;
    IE |= ea;
    DBGP.pending = panel_pending;
    DBGP.pins = (uint8_t)((IOA & 0x03) | (IOC & PC3));
    DBGP.i2ctl = I2CTL;
    DBGP.ioe = IOE;
    DBGP.i2c_stop_timeouts = i2c_stop_timeouts;
    DBGP.have = have;
}

void panel_init(void)
{
    uint8_t i, pins;
    panel_pending = 0;
    int0_io = 0;
    int0_analog = 0;
    int1 = 0;
    dirty = 0;
    pass = 0;
    have = 0;
    for (i = 0; i < 3; i++) {
        panel_btn[i] = 0;
        btn_sent[i] = 0;
        rel_pend[i] = 0;
    }
    panel_touch = 0;
    touch_sent = 0;
    wheel = 0;
    wheel_owed = 0;
    for (i = 0; i < KNOB_N; i++)
        knob_owed[i] = 0;
    erp_idle = 0;
    for (i = 0; i < 4; i++) {
        an_raw[i] = 0;
        an_val[i] = 0;
        an_sent[i] = 0;
    }
    knob_init();
    /* timer 0, 16 bits, free-running at CLKOUT / 12 = 2 MHz: TH0 steps every
     * 128 us and laps every 32.8 ms (as fw-A's splash clock, on the unit in M5) */
    TMOD = (TMOD & 0xF0) | TMOD_T0_16BIT;
    TL0 = 0;
    TH0 = 0;
    TCON_SET(TR0);
    /* v8 hw_init: only PA3 out on port A, PC3 the only input on port C; B, D, E out */
    OEA = 0x08;
    OEB = 0xFF;
    OEC = 0xF7;
    OED = 0xFF;
    OEE = 0xFF;
    INTSETUP = 0;
    /* v8 ports_int_init */
    PORTACFG |= 0x03;
    TCON_SET(IT0);
    TCON_SET(IT1);
    IE |= IE_EX0 | IE_EX1;
    IOE &= (uint8_t)~PE7;
    IE |= IE_EA;
    /* stock reads the IO block once at power-up (0x0E95); here it is the baseline */
    if (read_io())
        take_io();
    /* fw-B's: the encoder block too, so a PSoC waiting for a read is answered
     * (panel.h); the first sample of each knob sends nothing */
    erp_th = TH0;
    read_erp(ERP_BOOT);
    dirty = 0;
    for (i = 0; i < 7; i++)
        DBGP.boot_io[i] = DBGP.io[i];
    /* fw-A's addition: pins held low count as pending */
    pins = (uint8_t)((IOA & 0x03) | (IOC & PC3));
    DBGP.boot_pins = pins;
    if (!(pins & 0x02))
        panel_pending |= IN_ERP;
    if (!(pins & 0x01)) {
        if (pins & PC3) {
            panel_pending |= IN_IO;
            IOE |= PE7; /* as the INT0 ISR would */
        } else
            panel_pending |= IN_ANALOG;
    }
}
