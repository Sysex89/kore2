/*
 * Host tests for B4: firmware/common/screen.c and lcd.c with B4's main loop
 * (firmware/full/b4.c, linked as it is, without its main()), under gcc against the
 * mock register file. tests/model.h plays the USB core, tests/psoc.h the I2C
 * controller and the PSoCs, and this file the LCD controller: an ST7565-class
 * part as far as NI's init and blits use it (page, column, data with the
 * column moving on, 132 columns of RAM, the visible 128 from column 4), as
 * kore2view's fake device models it.
 *
 * The oracles: M5's init bytes (FIRMWARE_NOTES 5.5, as fw-A sent them on the
 * unit), the SysEx protocol in screen.h, written out here byte by byte, and
 * the display read back column by column against the font.
 */
#include "debug.h"
#include "desc.h"
#include "din.h"
#include "fx2regs.h"
#include "i2c.h"
#include "kore2_midi.h"
#include "lcd.h"
#include "leds.h"
#include "map.h"
#include "panel.h"
#include "screen.h"
#include "umidi.h"
#include "usb.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            if (fails < 40) {                                                                                          \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                            \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

#include "model.h"

void b4_pass(void);

/* ---- the UART: bytes sent are kept; nothing comes in ---- */
static uint8_t wire[256];
static int wire_n, leaving = -1;

void host_uart_tx(uint8_t b)
{
    leaving = b;
    if (wire_n < (int)sizeof wire)
        wire[wire_n] = b;
    wire_n++;
}

void host_uart_kick(void) { din_isr(); }

static void uart_tick(void)
{
    if (leaving < 0)
        return;
    leaving = -1;
    SCON0 |= SCON0_TI;
    din_isr();
}

#include "psoc.h"

/* ---- the LCD controller ---- */
#define PC0 0x01
#define PC4 0x10
static uint8_t ram[8][132];
static int lpage, lcol, lon, larg_for; /* larg_for: the command whose second byte comes next */
static uint8_t cmdlog[4096];
static int cmd_n, data_n, data_past; /* data_past: data written with the column past 131 */
static int contrast = -1;

void host_lcd_strobe(uint8_t ioc, uint8_t d)
{
    if (ioc & PC0) {
        data_n++;
        if (lcol >= 132) {
            data_past++;
            return;
        }
        ram[lpage][lcol++] = d;
        return;
    }
    if (cmd_n < (int)sizeof cmdlog)
        cmdlog[cmd_n] = d;
    cmd_n++;
    if (larg_for) {
        if (larg_for == 0x81)
            contrast = d;
        larg_for = 0;
        return;
    }
    if (d == 0x81)
        larg_for = 0x81;
    else if ((d & 0xF0) == 0xB0)
        lpage = d & 0x0F;
    else if ((d & 0xF0) == 0x10)
        lcol = (lcol & 0x0F) | (d & 0x0F) << 4;
    else if ((d & 0xF0) == 0x00)
        lcol = (lcol & 0xF0) | d;
    else if (d == 0xAF)
        lon = 1;
    else if (d == 0xAE)
        lon = 0;
}

/* The visible column x of page p. */
#define PIX(p, x) ram[p][(x) + 4]

/* Reads text back: n characters from column x of page p, small (6 columns a
 * character) or big (12, pages p and p + 1). '~' for a cell no glyph matches. */
static void read_text(int p, int x, int n, int big, char *out)
{
    for (int i = 0; i < n; i++) {
        out[i] = '~';
        for (int c = 0; c < 65; c++) {
            int ok = 1;
            for (int k = 0; k < 5 && ok; k++) {
                uint8_t g = screen_font[c][k];
                if (!big)
                    ok = PIX(p, x + 6 * i + k) == g;
                else {
                    uint8_t top = 0, bot = 0;
                    for (int b = 0; b < 4; b++) {
                        top |= (uint8_t)(((g >> b) & 1) * (3 << (2 * b)));
                        bot |= (uint8_t)(((g >> (b + 4)) & 1) * (3 << (2 * b)));
                    }
                    int cx = x + 12 * i + 2 * k;
                    ok = PIX(p, cx) == top && PIX(p, cx + 1) == top && PIX(p + 1, cx) == bot && PIX(p + 1, cx + 1) == bot;
                }
            }
            if (ok) {
                out[i] = (char)(' ' + c);
                break;
            }
        }
    }
    out[n] = 0;
    for (int i = n - 1; i >= 0 && out[i] == ' '; i--)
        out[i] = 0;
}

static char txt[32];
static const char *small_at(int p, int x, int n)
{
    read_text(p, x, n, 0, txt);
    return txt;
}
static const char *big_at(int p, int x, int n)
{
    read_text(p, x, n, 1, txt);
    return txt;
}

/* ---- the panel, the passes, the host ---- */
static double th_acc;
static int pass_n;

static void psoc_io(void)
{
    IOC |= PC3;
    panel_isr0();
}

/* One pass, with the host reading; timer 0 overflows every 131 passes (a pass
 * of 250 us against its 32.8 ms) */
static void pump(void)
{
    th_acc += 0.25 / 0.128;
    TH0 = (uint8_t)(long)th_acc;
    if (++pass_n % 131 == 0)
        TCON |= TCON_TF0;
    b4_pass();
    uart_tick();
    while (host_take())
        ;
    in_taken_bytes = 0;
}

static void run(int passes)
{
    for (int i = 0; i < passes; i++)
        pump();
}

/* The start, in main()'s order. */
static void boot_only(int configured)
{
    reset_model();
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    memset(fx2_xdata + 0x3000, 0, 0x1000);
    memset(&m, 0, sizeof m);
    m.irq_at = -1;
    m.nacked_at = -1;
    memset(slave, 0, sizeof slave);
    memset(present, 0, sizeof present);
    present[A_ERP] = present[A_IO] = present[A_ANALOG] = present[0x25] = present[0x26] = 1;
    memset(ram, 0xA5, sizeof ram); /* what the controller's RAM held */
    lpage = lcol = lon = larg_for = 0;
    cmd_n = data_n = data_past = 0;
    contrast = -1;
    wn = 0;
    IOA = 0x03;
    leaving = -1;
    wire_n = 0;
    th_acc = 0;
    pass_n = 0;
    usb_config = 0;
    debug_boot('4');
    panel_debug_boot();
    leds_debug_boot();
    screen_debug_boot();
    lcd_init();
    umidi_init();
    din_init();
    leds_boot_config();
    panel_init();
    leds_init();
    screen_init();
    if (configured) {
        setup(0x00, 9, 1, 0);
        CHECK(usb_config == 1, "not configured");
    }
    in_taken_bytes = 0;
}

static void boot(void)
{
    boot_only(1);
    run(1400); /* the init (about 8 overflows of 131 passes), the sweep (137 passes), the first view */
}

/* The host's SysEx, as a class driver packs it: 3 bytes an event, the last
 * event 1, 2 or 3 bytes. */
static void host_sysex(const uint8_t *b, int n)
{
    uint8_t ev[4 * 400];
    int k = 0;
    for (int i = 0; i < n; i += 3) {
        int left = n - i, take = left < 3 ? left : 3;
        int end = i + take == n && b[n - 1] == 0xF7;
        ev[k] = (uint8_t)(end ? 0x04 + take : 0x04);
        memset(ev + k + 1, 0, 3);
        memcpy(ev + k + 1, b + i, (size_t)take);
        k += 4;
        if (k == sizeof ev) {
            host_send(ev, k);
            k = 0;
        }
    }
    for (int i = 0; i < k; i += 512)
        host_send(ev + i, k - i < 512 ? k - i : 512);
}

/* F0 7D 4B 32 cmd args... F7 */
static void k2sx(int cmd, const uint8_t *args, int n)
{
    uint8_t b[400] = {0xF0, 0x7D, 0x4B, 0x32, (uint8_t)cmd};
    memcpy(b + 5, args, (size_t)n);
    b[5 + n] = 0xF7;
    host_sysex(b, 6 + n);
}

/* 8-bit bytes packed 7 into 8, the top bits first (screen.h) */
static int pack(const uint8_t *in, int n, uint8_t *out)
{
    int k = 0;
    for (int i = 0; i < n; i += 7) {
        int g = n - i < 7 ? n - i : 7;
        uint8_t msbs = 0;
        for (int j = 0; j < g; j++)
            msbs |= (uint8_t)((in[i + j] >> 7) << j);
        out[k++] = msbs;
        for (int j = 0; j < g; j++)
            out[k++] = in[i + j] & 0x7F;
    }
    return k;
}

/* ---- 1. the init ---- */
static void test_init(void)
{
    boot_only(1);
    static const uint8_t first[] = {0xE2, 0xA1, 0xC8, 0xA2, 0x2C};
    static const uint8_t third[] = {0x2F, 0x27, 0x81, SCREEN_CONTRAST, 0xA6, 0x88, 0xEF};
    pump();
    CHECK(cmd_n == 5 && !memcmp(cmdlog, first, 5), "the init's first bytes: %d commands", cmd_n);
    /* SysEx sent now waits */
    k2sx(SCREEN_CMD_CLEAR, NULL, 0);
    int passes = 1;
    while (cmd_n == 5 && passes < 2000) {
        pump();
        passes++;
    }
    CHECK(cmdlog[5] == 0x2E && passes >= 3 * 131 && passes <= 5 * 131, "2E after %d passes (4 overflows: at least 98 ms)", passes);
    int p2 = passes;
    while (cmd_n == 6 && passes < 4000) {
        pump();
        passes++;
    }
    CHECK(!memcmp(cmdlog + 6, third, sizeof third) && passes - p2 >= 3 * 131, "the init's last bytes, %d passes after 2E",
          passes - p2);
    CHECK(!screen_ready() && DBGS.sysex == 0 && umidi_out_events == 0, "the SysEx was taken during the init");
    for (int i = 0; i < 8; i++)
        pump();
    int clear = 1;
    for (int p = 0; p < 8; p++)
        for (int c = 0; c < 132; c++)
            if (ram[p][c] && !(p <= 1 || p == 3)) /* the idle view may already draw pages 0, 1, 3 */
                clear = 0;
    CHECK(screen_ready() && lon && (DBGS.state & SCREEN_READY) && clear, "after the clear: ready %d, on %d, clear %d", screen_ready(), lon,
          clear);
    CHECK(DBGS.init_ticks >= 8 && DBGS.contrast == SCREEN_CONTRAST && contrast == SCREEN_CONTRAST, "init ticks %d, contrast %d",
          DBGS.init_ticks, DBGS.contrast);
    int on_at = 0;
    for (int i = 0; i < cmd_n; i++)
        if (cmdlog[i] == 0xAF)
            on_at = i;
    CHECK(on_at > 12 + 8 * 3 - 1, "display on (AF) before the RAM was cleared");
    run(20);
    CHECK(DBGS.cmds[SCREEN_CMD_CLEAR - 1] == 1 && DBGS.sysex == 1 && (DBGS.state & SCREEN_HOST), "the SysEx after the init: %d",
          DBGS.sysex);
    CHECK(DBG.version == SCREEN_DEBUG_VERSION && !memcmp((const char *)DBG.magic, "K2B4", 4), "debug block: version %d", DBG.version);
}

/* ---- 2. the firmware's view ---- */
static void test_view(void)
{
    boot();
    CHECK(!strcmp(big_at(0, 0, 10), "KORE 2") && !strcmp(small_at(3, 0, 21), "USB MIDI  FW-B B4"), "idle: '%s' / '%s'",
          big_at(0, 0, 10), small_at(3, 0, 21));
    CHECK(DBGS.last_cc == 0xFF, "a control before any was moved");
    /* Play */
    slave[A_IO][1] = 0x40;
    psoc_io();
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "PLAY") && !strcmp(small_at(3, 0, 21), "CC 86") && !strcmp(big_at(4, 0, 10), "ON"),
          "Play: '%s' '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21), big_at(4, 0, 10));
    slave[A_IO][1] = 0;
    psoc_io();
    run(200);
    CHECK(!strcmp(big_at(4, 0, 10), "OFF") && DBGS.last_cc == 86 && DBGS.last_value == 0, "Play let go: '%s'", big_at(4, 0, 10));
    /* S1, a touch, the wheel */
    slave[A_IO][2] = 0x08;
    psoc_io();
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "S1") && !strcmp(small_at(3, 0, 21), "CC 102"), "S1: '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21));
    slave[A_IO][2] = 0;
    psoc_io();
    run(200); /* S1's release, after its debounce */
    slave[A_IO][3] = (uint8_t)(1 << k2_touch_bit[2]);
    psoc_io();
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "KNOB 3") && !strcmp(small_at(3, 0, 21), "CC 26 TOUCH") && !strcmp(big_at(4, 0, 10), "ON"),
          "knob 3 touched: '%s' '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21), big_at(4, 0, 10));
    slave[A_IO][3] = 0;
    slave[A_IO][4] = (uint8_t)(slave[A_IO][4] - 3); /* three clicks right (NI's sign, panel.h) */
    psoc_io();
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "WHEEL") && !strcmp(small_at(3, 0, 21), "CC 15 TURN") && !strcmp(big_at(4, 0, 10), "+3"),
          "the wheel: '%s' '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21), big_at(4, 0, 10));
    for (int x = 0; x < 128; x++)
        CHECK(PIX(7, x) == 0, "a bar for the wheel at column %d", x);
    /* a jack: the value and its bar */
    slave[A_ANALOG][4] = 0x07;
    slave[A_ANALOG][5] = 0xD0; /* PEDAL 1 at 2000 of 4095: 62 */
    IOC &= (uint8_t)~PC3;
    panel_isr0();
    run(10);
    IOC &= (uint8_t)~PC3;
    slave[A_ANALOG][4] = 0x0F;
    slave[A_ANALOG][5] = 0xFF; /* the first block is the baseline: now to the top */
    panel_isr0();
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "PEDAL 1") && !strcmp(small_at(3, 0, 21), "CC 11") && !strcmp(big_at(4, 0, 10), "127"),
          "PEDAL 1: '%s' '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21), big_at(4, 0, 10));
    CHECK(PIX(7, 0) == 0x7E && PIX(7, 127) == 0x7E && PIX(7, 100) == 0x7E, "the bar at 127");
    slave[A_ANALOG][4] = 0x07;
    slave[A_ANALOG][5] = 0xD0;
    panel_isr0();
    run(10);
    CHECK(!strcmp(big_at(4, 0, 10), "62") && PIX(7, 62) == 0x7E && PIX(7, 63) == 0x42, "PEDAL 1 at 62: '%s', bar %02x %02x",
          big_at(4, 0, 10), PIX(7, 62), PIX(7, 63));
    /* only changed pages are drawn */
    int pages = DBGS.pages;
    run(50);
    CHECK(DBGS.pages == pages, "%d pages drawn with nothing new", DBGS.pages - pages);
    /* a knob's steps (the decode itself is test_panel's): what panel.c hands over */
    screen_sent(18, 69);
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "KNOB 3") && !strcmp(small_at(3, 0, 21), "CC 18 TURN") && !strcmp(big_at(4, 0, 10), "+5"),
          "knob 3, five steps: '%s' '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21), big_at(4, 0, 10));
    screen_sent(18, 1);
    run(10);
    CHECK(!strcmp(big_at(4, 0, 10), "-63"), "63 steps back: '%s'", big_at(4, 0, 10));
    screen_sent(107, 127);
    run(10);
    CHECK(!strcmp(big_at(0, 0, 10), "S6") && !strcmp(small_at(3, 0, 21), "CC 107"), "S6: '%s' '%s'", big_at(0, 0, 10), small_at(3, 0, 21));
}

/* ---- 3. the host's SysEx ---- */
static void test_host(void)
{
    boot();
    /* text, small and big */
    const uint8_t t1[] = {2, 3, 0, 'H', 'e', 'l', 'l', 'o', ' ', '1', '2', '3'};
    k2sx(SCREEN_CMD_TEXT, t1, sizeof t1);
    run(5);
    CHECK(!strcmp(small_at(2, 3, 9), "HELLO 123") && (DBGS.state & SCREEN_HOST), "small text: '%s'", small_at(2, 3, 9));
    const uint8_t t2[] = {5, 4, 1, 'B', 'i', 'g'};
    k2sx(SCREEN_CMD_TEXT, t2, sizeof t2);
    run(5);
    CHECK(!strcmp(big_at(5, 4, 3), "BIG"), "big text: '%s'", big_at(5, 4, 3));
    const uint8_t t3[] = {0, 120, 0, 'A', 'B', 'C'}; /* one character fits */
    k2sx(SCREEN_CMD_TEXT, t3, sizeof t3);
    run(5);
    CHECK(!strcmp(small_at(0, 120, 1), "A") && data_past == 0, "text cut at the edge: '%s', %d past", small_at(0, 120, 1), data_past);
    const uint8_t t4[] = {1, 0, 0, 0x7E, 0x01}; /* '~' and a control code print as '?' */
    k2sx(SCREEN_CMD_TEXT, t4, sizeof t4);
    run(5);
    CHECK(!strcmp(small_at(1, 0, 2), "??"), "unknown characters: '%s'", small_at(1, 0, 2));
    /* the panel no longer draws */
    int pages = DBGS.pages;
    slave[A_IO][1] = 0x40;
    psoc_io();
    run(20);
    CHECK(DBGS.pages == pages && !strcmp(small_at(2, 3, 9), "HELLO 123"), "the view drew under the host");
    slave[A_IO][1] = 0;
    psoc_io();
    run(200);
    /* pixels: a whole page, every byte value's top bit both ways */
    uint8_t pix[128], packed[160];
    for (int i = 0; i < 128; i++)
        pix[i] = (uint8_t)(i * 37 + 11);
    uint8_t args[2 + 160] = {6, 0};
    int n = pack(pix, 128, args + 2);
    CHECK(n == 147, "a page packs to %d bytes", n);
    k2sx(SCREEN_CMD_PIXELS, args, 2 + n);
    run(5);
    int same = 1;
    for (int x = 0; x < 128; x++)
        same &= PIX(6, x) == pix[x];
    CHECK(same && data_past == 0, "a page of pixels");
    /* the same through libkore2's builder (the bench's way), every page */
    for (int p = 0; p < 8; p++) {
        uint8_t sx[K2M_LCD_PAGE_SYSEX], cols[128];
        for (int i = 0; i < 128; i++)
            cols[i] = (uint8_t)(p * 31 + i * 7);
        int len = k2m_lcd_pixels(p, 0, cols, 128, sx, sizeof sx);
        host_sysex(sx, len);
        run(4);
        int ok = len == K2M_LCD_PAGE_SYSEX;
        for (int x = 0; x < 128; x++)
            ok &= PIX(p, x) == cols[x];
        CHECK(ok, "libkore2's page %d did not come out on the display", p);
    }
    uint8_t tsx[40];
    host_sysex(tsx, k2m_lcd_text(0, 0, 1, "k2m", tsx, sizeof tsx));
    run(3);
    CHECK(!strcmp(big_at(0, 0, 3), "K2M"), "libkore2's text: '%s'", big_at(0, 0, 3));
    /* from column 120: 8 columns, the rest dropped */
    memset(pix, 0xFF, sizeof pix);
    args[0] = 4;
    args[1] = 120;
    n = pack(pix, 20, args + 2);
    int before = data_n;
    k2sx(SCREEN_CMD_PIXELS, args, 2 + n);
    run(5);
    CHECK(data_n - before == 8 && PIX(4, 127) == 0xFF && data_past == 0, "pixels at the edge: %d written", data_n - before);
    (void)packed;
    /* contrast, clear */
    const uint8_t c1[] = {20};
    k2sx(SCREEN_CMD_CONTRAST, c1, 1);
    run(3);
    CHECK(contrast == 20 && DBGS.contrast == 20, "contrast %d", contrast);
    k2sx(SCREEN_CMD_CLEAR, NULL, 0);
    run(3);
    int clear = 1;
    for (int p = 0; p < 8; p++)
        for (int c = 0; c < 132; c++)
            clear &= ram[p][c] == 0;
    CHECK(clear, "03 left pixels");
    /* back to the view: all of it drawn again */
    k2sx(SCREEN_CMD_LOCAL, NULL, 0);
    run(12);
    CHECK(!(DBGS.state & SCREEN_HOST) && !strcmp(big_at(0, 0, 10), "PLAY") && !strcmp(big_at(4, 0, 10), "OFF"), "05: '%s' '%s'",
          big_at(0, 0, 10), big_at(4, 0, 10));
    /* 06: the LEDs back to the panel */
    const uint8_t cc[4] = {0x0B, 0xB0, 86, 0}; /* Play's LED off, by the host */
    host_send(cc, 4);
    run(3);
    slave[A_IO][1] = 0x40;
    psoc_io();
    run(3);
    CHECK(led_state[21] == 0, "Play's LED under the host: %d", led_state[21]);
    k2sx(SCREEN_CMD_LEDS, NULL, 0);
    run(4);
    CHECK(led_state[21] == 63 && !DBGL.owned[2], "06: Play's LED follows the button again: %d", led_state[21]);
    slave[A_IO][1] = 0;
    psoc_io();
    run(200);
    for (int c = 1; c <= 6; c++)
        CHECK(DBGS.cmds[c - 1] >= 1, "command %d not counted", c);
}

/* ---- 4. what is not fw-B's, or not right ---- */
static void test_bad(void)
{
    boot();
    int sx = DBGS.sysex;
    const uint8_t gm_on[] = {0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7};
    const uint8_t other7d[] = {0xF0, 0x7D, 0x01, 0x02, 0x03, 0xF7};
    host_sysex(gm_on, sizeof gm_on);
    host_sysex(other7d, sizeof other7d);
    run(3);
    CHECK(DBGS.foreign == 2 && DBGS.sysex == sx && !(DBGS.state & SCREEN_HOST), "foreign: %d", DBGS.foreign);
    k2sx(9, NULL, 0); /* no such command */
    const uint8_t p8[] = {8, 0, 0x00, 1};
    k2sx(SCREEN_CMD_PIXELS, p8, sizeof p8); /* page 8 */
    const uint8_t big7[] = {7, 0, 1, 'X'};
    k2sx(SCREEN_CMD_TEXT, big7, sizeof big7); /* big text on the last page */
    const uint8_t c64[] = {64};
    k2sx(SCREEN_CMD_CONTRAST, c64, 1);
    const uint8_t few[] = {3};
    k2sx(SCREEN_CMD_PIXELS, few, 1); /* one argument of two */
    const uint8_t extra[] = {1};
    k2sx(SCREEN_CMD_CLEAR, extra, 1); /* an argument where none belongs */
    run(5);
    CHECK(DBGS.bad == 6 && DBGS.sysex == sx && !(DBGS.state & SCREEN_HOST) && contrast == SCREEN_CONTRAST, "bad: %d, contrast %d",
          DBGS.bad, contrast);
    /* cut short: a new F0, then a whole message after it works */
    const uint8_t cut[] = {0xF0, 0x7D, 0x4B, 0x32, 0x04, 0xF0, 0x7D, 0x4B, 0x32, 0x04, 30, 0xF7};
    host_sysex(cut, sizeof cut);
    run(3);
    CHECK(DBGS.cut == 1 && contrast == 30 && DBGS.sysex == sx + 1, "cut: %d, contrast %d", DBGS.cut, contrast);
    /* a message cut short does nothing: 03 with no F7, then another SysEx */
    const uint8_t no_end[] = {0xF0, 0x7D, 0x4B, 0x32, 0x03};
    uint8_t ev[8] = {0x04, 0xF0, 0x7D, 0x4B, 0x06, 0x32, 0x03, 0x00};
    (void)no_end;
    host_send(ev, 8);
    host_sysex(gm_on, sizeof gm_on);
    run(3);
    CHECK(!(DBGS.state & SCREEN_HOST) && DBGS.cut == 2, "a cut 03 cleared the display, cut %d", DBGS.cut);
    /* the bytes, all counted */
    CHECK(DBGS.bytes > 0 && rearms > 0, "bytes %d", DBGS.bytes);
}

/* ---- 5. the debug block's layout ---- */
static void test_debug(void)
{
    CHECK(offsetof(struct fwb_debug_screen, foreign) == 0x04 && offsetof(struct fwb_debug_screen, state) == 0x07 &&
              offsetof(struct fwb_debug_screen, lcd_bytes) == 0x08 && offsetof(struct fwb_debug_screen, cmds) == 0x0C &&
              offsetof(struct fwb_debug_screen, contrast) == 0x12 && offsetof(struct fwb_debug_screen, init_ticks) == 0x16 &&
              sizeof(struct fwb_debug_screen) == SCREEN_DEBUG_LEN,
          "the display's part of the debug block moved");
    CHECK(SCREEN_DEBUG_ADDR == LEDS_DEBUG_ADDR + LEDS_DEBUG_LEN, "the display's part does not follow the LEDs'");
}

int main(void)
{
    test_init();
    test_view();
    test_host();
    test_bad();
    test_debug();
    printf("test_screen: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
