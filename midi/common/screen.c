/*
 * See screen.h. The init bytes, their waits and the column offset are fw-A's
 * M5 (fw/common/splash.c at b3ddb74, which sends NI's own sequence,
 * FIRMWARE_NOTES 5.5; on the unit from 2026-11-07), and so are the font and
 * the bit-doubling table of the big text (fw/common/gfx.c). The rest is new.
 *
 * Direct RAM is nearly gone from B3 on, so the state is in XDATA and the
 * helpers take at most one argument.
 */
#include "screen.h"
#include "lcd.h"
#include "leds.h"
#include "map.h"
#include "umidi.h"

#define COLUMN_OFFSET 4 /* visible column 0 is the controller's column 4 */
#define LCD_RAM_COLUMNS 132
#define PAGES 8
#define W 128

#ifdef FX2_HOST_TEST
#define TIMER0_OVERFLOWED() (TCON & TCON_TF0)
#else
#define TIMER0_OVERFLOWED() TF0
#endif

/* ' ' to '`', five columns each, bit 0 the top row (fw-A's gfx.c). */
const __code uint8_t screen_font[65][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00}, {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00}, {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06}, {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04},
    {0x40, 0x40, 0x40, 0x40, 0x40}, {0x0C, 0x1E, 0x3C, 0x1E, 0x0C},
};

/* Each 4-bit value with every bit doubled, for the big text. */
static const __code uint8_t doubled[16] = {0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F,
                                           0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF};

static const __code uint8_t init1[] = {0xE2, 0xA1, 0xC8, 0xA2, 0x2C};
static const __code uint8_t init3[] = {0x2F, 0x27, 0x81, SCREEN_CONTRAST, 0xA6, 0x88, 0xEF};

/* The buttons' names by IO bit (libkore2's k2m_button_name, upper case). */
static const __code char n_f2[] = "F2", n_control[] = "CONTROL", n_enter[] = "ENTER", n_f1[] = "F1", n_esc[] = "ESC",
                         n_sound[] = "SOUND", n_right[] = "RIGHT", n_down[] = "DOWN", n_up[] = "UP", n_left[] = "LEFT",
                         n_listen[] = "LISTEN", n_rec[] = "REC", n_play[] = "PLAY", n_stop[] = "STOP", n_s4[] = "S4",
                         n_s3[] = "S3", n_s2[] = "S2", n_s1[] = "S1", n_s5[] = "S5", n_s6[] = "S6", n_s7[] = "S7",
                         n_s8[] = "S8", n_none[] = "?";
static const __code char *const __code button_name[24] = {
    n_f2,   n_none, n_control, n_enter, n_f1, n_esc, n_sound, n_none, n_right, n_down, n_up, n_left,
    n_listen, n_rec, n_play, n_stop, n_s4, n_s3, n_s2, n_s1, n_s5, n_s6, n_s7, n_s8};
static const __code char *const __code jack_name[4] = {"FS 1", "FS 2", "PEDAL 1", "PEDAL 2"};

/* init */
#define I_START 0
#define I_WAIT1 1
#define I_WAIT2 2
#define I_CLEAR 3
#define I_DONE 4
static __xdata uint8_t istate, ipage, ticks, mark;

/* the firmware's view */
#define TITLE_N 10
#define SUB_N 21
#define VALUE_N 10
#define NO_BAR 0xFF
static __xdata char title[TITLE_N], sub[SUB_N], value[VALUE_N];
static __xdata uint8_t bar, dirty; /* dirty: a bit per page */
static __xdata char tb[SUB_N];     /* the text being built */
static __xdata uint8_t tn;

/* the host's SysEx */
#define S_IDLE 0
#define S_ID0 1
#define S_ID1 2
#define S_ID2 3
#define S_CMD 4
#define S_ARGS 5
#define S_DATA 6
#define S_SKIP 7
static __xdata uint8_t sstate, cmd, nargs, args[3], x, page, group, msbs;

/* A u8 counter of the debug block that stops at 255. */
static void sat(volatile __xdata uint8_t *c)
{
    if (*c != 0xFF)
        (*c)++;
}

/* ---- the bus ---- */

/* page and x: the next byte goes to visible column x of that page */
static __xdata uint8_t at_page;
static void lcd_at(uint8_t col)
{
    lcd_write(LCD_CMD, 0xB0 | at_page);
    col += COLUMN_OFFSET;
    lcd_write(LCD_CMD, 0x10 | (col >> 4));
    lcd_write(LCD_CMD, col & 0x0F);
}

/* Data bytes are counted in the debug block by whoever sends them, a glyph
 * or a page at a time: an increment per byte would double a page's time. */
#define data(b) LCD_PUT(b)

static void zeros(uint8_t n)
{
    DBGS.lcd_bytes += n;
    while (n--)
        data(0);
}

/* One character at the bus's column: 5 columns and a gap, or for a half of
 * the big text (half 1 the top, 2 the bottom) 10 and 2. */
static __xdata uint8_t half;
static void glyph(uint8_t c)
{
    const __code uint8_t *g;
    uint8_t i, b;
    if (c >= 'a' && c <= 'z')
        c -= 'a' - 'A';
    if (c < ' ' || c > '`')
        c = '?';
    c -= ' ';
    g = &screen_font[0][0] + ((uint16_t)c << 2) + c; /* c * 5, without the library's multiply */
    for (i = 0; i < 5; i++) {
        b = g[i];
        if (half) {
            b = doubled[(half == 1 ? b : b >> 4) & 0x0F];
            data(b);
        }
        data(b);
    }
    DBGS.lcd_bytes += half ? 10 : 5;
    zeros(half ? 2 : 1);
}

/* ---- the firmware's view ---- */

static void t_char(char c)
{
    if (tn < SUB_N)
        tb[tn++] = c;
}

static void t_str(const __code char *s)
{
    while (*s)
        t_char(*s++);
}

static void t_num(uint8_t n) /* 0..255, no library division */
{
    uint8_t h = 0, t = 0;
    while (n >= 100) {
        n -= 100;
        h++;
    }
    while (n >= 10) {
        n -= 10;
        t++;
    }
    if (h)
        t_char((char)('0' + h));
    if (h || t)
        t_char((char)('0' + t));
    t_char((char)('0' + n));
}

/* Moves the built text into dst (n characters, padded with spaces); marks
 * the pages in mask if it changed. Starts the next text. */
static __xdata uint8_t t_mask;
static void t_put(__xdata char *dst, uint8_t n)
{
    uint8_t i;
    char c;
    for (i = 0; i < n; i++) {
        c = i < tn ? tb[i] : ' ';
        if (dst[i] != c) {
            dst[i] = c;
            dirty |= t_mask;
        }
    }
    tn = 0;
}

#define PUT(dst, mask) (t_mask = (mask), t_put(dst, sizeof dst))

static void show_idle(void)
{
    tn = 0;
    t_str("KORE 2");
    PUT(title, 0x03);
    t_str("USB MIDI  FW-B B4");
    PUT(sub, 0x08);
    PUT(value, 0x30);
    bar = NO_BAR;
    dirty = 0xFF;
}

void screen_sent(uint8_t cc, uint8_t v)
{
    uint8_t i, kind = 0, k; /* kind: 0 a switch, 1 relative, 2 absolute */
    const __code char *what = "";
    tn = 0;
    if (cc >= MAP_CC_KNOB && cc < MAP_CC_KNOB + 8) {
        t_str("KNOB ");
        t_char((char)('1' + cc - MAP_CC_KNOB));
        what = " TURN";
        kind = 1;
    } else if (cc >= MAP_CC_TOUCH && cc < MAP_CC_TOUCH + 8) {
        t_str("KNOB ");
        t_char((char)('1' + cc - MAP_CC_TOUCH));
        what = " TOUCH";
    } else if (cc == MAP_CC_WHEEL) {
        t_str("WHEEL");
        what = " TURN";
        kind = 1;
    } else {
        for (i = 0; i < 4; i++)
            if (map_cc_analog[i] == cc) {
                t_str(jack_name[i]);
                kind = 2;
            }
        if (!kind) {
            for (i = 0; i < 24 && map_cc_button[i] != cc; i++)
                ;
            t_str(i < 24 ? button_name[i] : n_none);
        }
    }
    PUT(title, 0x03);
    t_str("CC ");
    t_num(cc);
    t_str(what);
    PUT(sub, 0x08);
    if (kind == 1) {
        k = v >= MAP_REL_ZERO ? v - MAP_REL_ZERO : MAP_REL_ZERO - v;
        t_char(v >= MAP_REL_ZERO ? '+' : '-');
        t_num(k);
    } else if (kind == 2)
        t_num(v);
    else
        t_str(v ? "ON" : "OFF");
    PUT(value, 0x30);
    k = kind == 2 ? v : NO_BAR;
    if (k != bar) {
        bar = k;
        dirty |= 0x80;
    }
    DBGS.last_cc = cc;
    DBGS.last_value = v;
}

/* Page p of the view, all 128 columns. */
static void draw_page(uint8_t p)
{
    uint8_t i;
    at_page = p;
    lcd_at(0);
    half = 0;
    if (p <= 1 || p == 4 || p == 5) {
        half = (p & 1) + 1;
        for (i = 0; i < TITLE_N; i++)
            glyph((uint8_t)(p <= 1 ? title[i] : value[i]));
        zeros(W - 12 * TITLE_N);
    } else if (p == 3) {
        for (i = 0; i < SUB_N; i++)
            glyph((uint8_t)sub[i]);
        zeros(W - 6 * SUB_N);
    } else if (p == 7 && bar != NO_BAR) {
        data(0x7E); /* the ends */
        for (i = 1; i < W - 1; i++)
            data(i <= bar ? 0x7E : 0x42);
        data(0x7E);
        DBGS.lcd_bytes += W;
    } else
        zeros(W);
}

/* ---- the host ---- */

static void take_display(void)
{
    DBGS.state |= SCREEN_HOST;
    dirty = 0;
}

static void count_cmd(void)
{
    sat(&DBGS.cmds[cmd - 1]);
}

/* The arguments are in: check them, and start a stream. 0 if they are bad. */
static uint8_t args_done(void)
{
    if (cmd == SCREEN_CMD_PIXELS || cmd == SCREEN_CMD_TEXT) {
        page = args[0];
        x = args[1];
        if (page >= PAGES || x >= W || (cmd == SCREEN_CMD_TEXT && (args[2] & 1) && page == PAGES - 1))
            return 0;
        take_display();
        at_page = page;
        lcd_at(x);
        group = 0;
        half = cmd == SCREEN_CMD_TEXT && (args[2] & 1);
        sstate = S_DATA;
    } else if (cmd == SCREEN_CMD_CONTRAST && args[0] > 63)
        return 0;
    return 1;
}

/* At F7: what 03..06 do; the count. */
static void end(void)
{
    uint8_t i;
    if (cmd == SCREEN_CMD_CLEAR) {
        take_display();
        for (i = 0; i < PAGES; i++) {
            lcd_write(LCD_CMD, 0xB0 | i);
            lcd_write(LCD_CMD, 0x10);
            lcd_write(LCD_CMD, 0x00);
            zeros(LCD_RAM_COLUMNS);
        }
    } else if (cmd == SCREEN_CMD_CONTRAST) {
        lcd_write(LCD_CMD, 0x81);
        lcd_write(LCD_CMD, args[0]);
        DBGS.contrast = args[0];
    } else if (cmd == SCREEN_CMD_LOCAL) {
        DBGS.state &= (uint8_t)~SCREEN_HOST;
        dirty = 0xFF;
    } else if (cmd == SCREEN_CMD_LEDS)
        leds_release();
    count_cmd();
    DBGS.sysex++;
}

/* A byte of the stream: a pixel column, or a character. */
static void stream(uint8_t b)
{
    if (cmd == SCREEN_CMD_PIXELS) {
        if (!group) {
            msbs = b;
            group = 1;
            return;
        }
        if (msbs & 1)
            b |= 0x80;
        msbs >>= 1;
        group = group == 7 ? 0 : group + 1;
        if (x < W) {
            data(b);
            DBGS.lcd_bytes++;
            x++;
        }
        return;
    }
    if (!half) { /* small: the bus's column moves on by itself */
        if (x <= W - 6) {
            glyph(b);
            x += 6;
        }
        return;
    }
    if (x > W - 12)
        return;
    half = 1;
    at_page = page;
    lcd_at(x);
    glyph(b);
    half = 2;
    at_page = page + 1;
    lcd_at(x);
    glyph(b);
    x += 12;
}

static void sysex_byte(uint8_t b)
{
    DBGS.bytes++;
    if (b == 0xF0) {
        if (sstate != S_IDLE)
            sat(&DBGS.cut);
        sstate = S_ID0;
        return;
    }
    if (b == 0xF7) {
        if (sstate == S_DATA || (sstate == S_ARGS && !nargs))
            end();
        else if (sstate == S_ARGS || (sstate >= S_ID0 && sstate <= S_CMD))
            sat(&DBGS.bad); /* fw-B's header with too few arguments, or a header cut short */
        sstate = S_IDLE;
        return;
    }
    if (b & 0x80) { /* another status byte: the SysEx is over */
        if (sstate != S_IDLE)
            sat(&DBGS.cut);
        sstate = S_IDLE;
        return;
    }
    switch (sstate) {
    case S_ID0:
    case S_ID1:
    case S_ID2:
        if (b != (sstate == S_ID0 ? SCREEN_ID0 : sstate == S_ID1 ? SCREEN_ID1 : SCREEN_ID2)) {
            sat(&DBGS.foreign);
            sstate = S_SKIP;
        } else
            sstate++;
        break;
    case S_CMD:
        cmd = b;
        nargs = b == SCREEN_CMD_PIXELS ? 2 : b == SCREEN_CMD_TEXT ? 3 : b == SCREEN_CMD_CONTRAST ? 1 : 0;
        if (!b || b > SCREEN_CMD_LEDS) {
            sat(&DBGS.bad);
            sstate = S_SKIP;
            break;
        }
        group = 0; /* arguments taken so far */
        sstate = S_ARGS;
        break;
    case S_ARGS:
        if (!nargs) { /* a byte where none belongs */
            sat(&DBGS.bad);
            sstate = S_SKIP;
            break;
        }
        args[group++] = b;
        if (group == nargs) {
            nargs = 0;
            if (!args_done()) {
                sat(&DBGS.bad);
                sstate = S_SKIP;
            }
        }
        break;
    case S_DATA:
        stream(b);
        break;
    default: /* S_IDLE: a data byte with no F0; S_SKIP */
        break;
    }
}

void screen_host(void)
{
    uint8_t n, i;
    switch (umidi_rx[0] & 0x0F) {
    case CIN_SYSEX_END_1:
        n = 1;
        break;
    case CIN_SYSEX_END_2:
        n = 2;
        break;
    default: /* CIN_SYSEX_START, CIN_SYSEX_END_3 */
        n = 3;
    }
    for (i = 0; i < n; i++)
        sysex_byte(umidi_rx[1 + i]);
}

/* ---- the start and the passes ---- */

void screen_debug_boot(void)
{
    uint8_t i;
    for (i = 0; i < SCREEN_DEBUG_LEN; i++)
        FX2_XBUF(SCREEN_DEBUG_ADDR)[i] = 0;
    DBGS.last_cc = 0xFF;
    DBG.version = SCREEN_DEBUG_VERSION;
}

void screen_init(void)
{
    istate = I_START;
    ticks = 0;
    sstate = S_IDLE;
    for (tn = 0; tn < SUB_N; tn++) {
        sub[tn] = 0;
        if (tn < TITLE_N) {
            title[tn] = 0;
            value[tn] = 0;
        }
    }
    show_idle();
}

uint8_t screen_ready(void) { return istate == I_DONE; }

static void commands(const __code uint8_t *c, uint8_t n)
{
    while (n--)
        lcd_write(LCD_CMD, *c++);
}

void screen_poll(void)
{
    uint8_t p, t0, dt;
    if (TIMER0_OVERFLOWED()) {
        TCON_CLR(TF0); /* a bit write: leaves IE0/IE1 alone */
        ticks++;
    }
    switch (istate) {
    case I_START:
        commands(init1, sizeof init1);
        mark = ticks;
        istate = I_WAIT1;
        return;
    case I_WAIT1: /* 4 overflows are at least 98 ms; NI waits 100 ms */
        if ((uint8_t)(ticks - mark) >= 4) {
            lcd_write(LCD_CMD, 0x2E);
            mark = ticks;
            istate = I_WAIT2;
        }
        return;
    case I_WAIT2:
        if ((uint8_t)(ticks - mark) >= 4) {
            commands(init3, sizeof init3);
            DBGS.contrast = SCREEN_CONTRAST;
            ipage = 0;
            istate = I_CLEAR;
        }
        return;
    case I_CLEAR: /* all 132 columns, so nothing the RAM held shows */
        lcd_write(LCD_CMD, 0xB0 | ipage);
        lcd_write(LCD_CMD, 0x10);
        lcd_write(LCD_CMD, 0x00);
        zeros(LCD_RAM_COLUMNS);
        if (++ipage == PAGES) {
            lcd_write(LCD_CMD, 0xAF);
            DBGS.init_ticks = ticks;
            DBGS.state |= SCREEN_READY;
            istate = I_DONE;
        }
        return;
    }
    if (!dirty || (DBGS.state & SCREEN_HOST))
        return;
    for (p = 0; !(dirty & (uint8_t)(1 << p)); p++)
        ;
    dirty &= (uint8_t)~(1 << p);
    t0 = TH0;
    draw_page(p);
    dt = TH0 - t0;
    if (dt > DBGS.page_max)
        DBGS.page_max = dt;
    DBGS.pages++;
}
