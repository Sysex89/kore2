/*
 * Host tests for M5's LCD path: fw/common/lcd.c (the bus and command 08),
 * gfx.c (the drawing kit), splash.c (the splash), and the FWA_LCD and
 * FWA_SPLASH parts of ep1.c and outputs.c, under gcc against the mock
 * registers.
 *
 * The LCD controller model sits on the bus (lcd.c calls host_lcd_strobe while
 * the strobe is low): it keeps every byte with its A0 level, and decodes them
 * as an ST7565-class controller would, page (B0..B8), column (1x, 0x) and
 * data into a 132 x 8 page RAM with the column counting up. That NI's host
 * and the splash use the same commands is FIRMWARE_NOTES 5.5; what the real
 * controller does with them is D4.
 *
 * With --render DIR it also writes frames of each scene, as decoded from the
 * bus by the model, to DIR/scene<s>-<frame>.pgm (4x scale), so the scenes can
 * be looked at without a device.
 */
#include "ep1.h"
#include "fx2regs.h"
#include "gfx.h"
#include "i2c.h"
#include "inputs.h"
#include "lcd.h"
#include "outputs.h"
#include "splash.h"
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
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

/* ---- I2C: a recording model, every slave present (tests/test_outputs.c checks the protocol) ---- */

#define MAXTX 64
static struct {
    uint8_t addr8, data[32];
    int n;
} tx[MAXTX];
static int ntx, addr_next, done;

uint8_t host_i2cs_get(void) { return (done ? I2CS_DONE : 0) | I2CS_ACK; }
void host_i2cs_set(uint8_t v)
{
    if (v & I2CS_START) {
        if (ntx < MAXTX)
            memset(&tx[ntx++], 0, sizeof tx[0]);
        addr_next = 1;
        done = 0;
    }
}
void host_i2dat_set(uint8_t v)
{
    done = 1;
    if (!ntx)
        return;
    if (addr_next) {
        addr_next = 0;
        tx[ntx - 1].addr8 = v;
    } else if (tx[ntx - 1].n < 32)
        tx[ntx - 1].data[tx[ntx - 1].n++] = v;
}
uint8_t host_i2dat_get(void)
{
    done = 1;
    return 0;
}

/* ---- the LCD controller model ---- */

#define BUSMAX 4096
static struct {
    uint8_t a0, b;
} bus[BUSMAX];
static int nbus, bad_strobe;
static uint8_t ram[8][132];
static int lpage, lcol;

void host_lcd_strobe(uint8_t ioc, uint8_t iod)
{
    if (ioc & 0x02)
        bad_strobe++; /* PC1 must be low while the byte is driven */
    if (nbus < BUSMAX) {
        bus[nbus].a0 = ioc & 0x01;
        bus[nbus].b = iod;
    }
    nbus++;
    if (ioc & 0x01) {
        if (lpage < 8 && lcol < 132)
            ram[lpage][lcol] = iod;
        lcol++;
    } else if ((iod & 0xF0) == 0xB0)
        lpage = iod & 0x0F;
    else if ((iod & 0xF0) == 0x10)
        lcol = (lcol & 0x0F) | (iod & 0x0F) << 4;
    else if ((iod & 0xF0) == 0x00)
        lcol = (lcol & 0xF0) | (iod & 0x0F);
}

static void bus_reset(void) { nbus = bad_strobe = 0; }

/* The bus since bus_reset equals these bytes, all with this A0. */
static int bus_is(uint8_t a0, const uint8_t *b, int n)
{
    if (nbus != n)
        return 0;
    for (int i = 0; i < n; i++)
        if (bus[i].a0 != a0 || bus[i].b != b[i])
            return 0;
    return 1;
}

static void hexbus(const char *what)
{
    printf("    %s (%d bytes):", what, nbus);
    for (int i = 0; i < nbus && i < 24; i++)
        printf(" %c%02x", bus[i].a0 ? 'd' : 'c', bus[i].b);
    printf("%s\n", nbus > 24 ? " ..." : "");
}

/* ---- helpers ---- */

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

static void tick(void) { TCON |= TCON_TF0; } /* timer 0 overflowed */

static int fb_pixel(const uint8_t *fb, int x, int y) { return fb[(y >> 3) * 128 + x] >> (y & 7) & 1; }
static int fb_count(const uint8_t *fb)
{
    int n = 0;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 128; x++)
            n += fb_pixel(fb, x, y);
    return n;
}

/* Starts the clone's outputs and the splash from power-up. */
static void boot(void)
{
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    ntx = 0;
    lcd_init();
    splash_init();
    inputs_init();
    outputs_init();
}

/* Runs passes (animation, splash) until the splash is idle again with a frame
 * sent; returns the passes it took, -1 if it never did. */
static int run_to_frame(void)
{
    uint16_t want = splash_frames + 1;
    for (int pass = 0; pass < 200; pass++) {
        if (pass % 4 == 3)
            tick();
        outputs_anim_tick();
        splash_tick();
        if (splash_frames == want && splash_state == SPLASH_IDLE)
            return pass + 1;
    }
    return -1;
}

/* ---- tests ---- */

static void test_bus(void)
{
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    IOC = 0xFF;
    lcd_init();
    CHECK(OEC == 0xF7 && OED == 0xFF, "port directions OEC %02x OED %02x, stock's are f7 ff", OEC, OED);
    CHECK((IOC & 0x16) == 0x16, "after the reset PC1, PC2, PC4 are high: IOC %02x", IOC);
    IOC = 0x08;
    bus_reset();
    lcd_write(LCD_CMD, 0xA5);
    CHECK(nbus == 1 && bus[0].a0 == 0 && bus[0].b == 0xA5 && !bad_strobe, "a command byte: A0 low, strobe low");
    CHECK((IOC & 0x03) == 0x02 && IOD == 0xA5, "after a command: PC1 high, PC0 low, Port D holds it (IOC %02x)", IOC);
    CHECK(IOC & 0x08, "PC3 (INT0's source pin) left alone");
    lcd_write(LCD_DATA, 0x3C);
    CHECK(nbus == 2 && bus[1].a0 == 1 && bus[1].b == 0x3C && !bad_strobe, "a data byte: A0 high");
    lcd_write(7, 0x00);
    CHECK(nbus == 3 && bus[2].a0 == 1, "any non-zero type is data, as stock's jz");
}

static void test_cmd08(void)
{
    static const uint8_t page[] = {0x08, 0x00, 0x03, 0xB2, 0x10, 0x04};
    uint8_t data[3 + 32];
    boot();
    CHECK(splash_state == SPLASH_INIT, "the splash starts with the init");
    lcd_cmd_08 = lcd_host_bytes = 0;

    ep1_idle();
    command(page, sizeof page);
    bus_reset();
    CHECK(ep1_poll() == 1, "08 handled");
    CHECK(bus_is(0, page + 3, 3), "08 00 03: three command bytes on the bus");
    if (!bus_is(0, page + 3, 3))
        hexbus("bus");
    CHECK(EP1INBC == 1 && EP1INBUF[0] == 0x08 && zero_tail(1), "reply: the echo alone, length 1 (EP1INBC %u)", EP1INBC);
    CHECK(EP1OUTBC == 0, "OUT re-armed");
    CHECK(splash_state == SPLASH_HOST, "the first 08 ends the splash");
    CHECK(lcd_cmd_08 == 1 && lcd_host_bytes == 3 && lcd_last_type == 0 && lcd_last_n == 3, "counters 08 %u bytes %u",
          lcd_cmd_08, lcd_host_bytes);

    data[0] = 0x08;
    data[1] = 0x01;
    data[2] = 32;
    for (int i = 0; i < 32; i++)
        data[3 + i] = (uint8_t)(i * 7 + 1);
    ep1_idle();
    command(data, sizeof data);
    bus_reset();
    ep1_poll();
    CHECK(bus_is(1, data + 3, 32), "08 01 20: 32 data bytes on the bus");
    CHECK(ram[2][4] == data[3] && ram[2][35] == data[34], "the model put them at page 2, columns 4..35");

    static const uint8_t none[] = {0x08, 0x00, 0x00};
    ep1_idle();
    command(none, sizeof none);
    bus_reset();
    ep1_poll();
    CHECK(nbus == 0 && EP1INBC == 1, "08 00 00: nothing on the bus, still the echo");

    static const uint8_t big[] = {0x08, 0x01, 0xC8};
    ep1_idle();
    command(big, sizeof big); /* the rest of the packet is 0x77 */
    bus_reset();
    ep1_poll();
    CHECK(nbus == 61 && bus[60].b == 0x77, "n = 200 stops at the packet's end: %d bytes (stock reads on)", nbus);
    CHECK(lcd_last_n == 0xC8, "the n received is kept: %02x", lcd_last_n);

    /* the splash stays stopped */
    bus_reset();
    for (int i = 0; i < 50; i++) {
        tick();
        splash_tick();
    }
    CHECK(nbus == 0, "after the host's 08 the splash writes nothing: %d bytes", nbus);
}

static void test_splash_init(void)
{
    static const uint8_t init1[] = {0xE2, 0xA1, 0xC8, 0xA2, 0x2C}, init2[] = {0x2E};
    static const uint8_t init3[] = {0x2F, 0x27, 0x81, SPLASH_CONTRAST, 0xA6, 0x88, 0xEF};
    boot();
    bus_reset();
    splash_tick();
    CHECK(bus_is(0, init1, sizeof init1), "init, part 1: E2 A1 C8 A2 2C");
    if (!bus_is(0, init1, sizeof init1))
        hexbus("bus");
    /* 100 ms (NI's wait) is 4 ticks of 32.8 ms; nothing before */
    bus_reset();
    for (int i = 0; i < 3; i++) {
        tick();
        splash_tick();
        splash_tick();
    }
    CHECK(nbus == 0, "nothing for 3 ticks: %d bytes", nbus);
    tick();
    splash_tick();
    CHECK(bus_is(0, init2, 1), "after the 4th tick: 2E");
    bus_reset();
    for (int i = 0; i < 3; i++) {
        tick();
        splash_tick();
    }
    CHECK(nbus == 0, "nothing for 3 more ticks");
    tick();
    splash_tick();
    CHECK(bus_is(0, init3, sizeof init3), "then 2F 27 81 <contrast %d> A6 88 EF", SPLASH_CONTRAST);
    if (!bus_is(0, init3, sizeof init3))
        hexbus("bus");
    memset(ram, 0x5A, sizeof ram);
    for (int p = 0; p < 8; p++) {
        bus_reset();
        splash_tick();
        int ok = nbus == (p == 7 ? 136 : 135) && bus[0].a0 == 0 && bus[0].b == (0xB0 | p) && bus[1].b == 0x10 &&
                 bus[2].b == 0x00;
        for (int i = 3; i < 135 && ok; i++)
            ok = bus[i].a0 == 1 && bus[i].b == 0;
        CHECK(ok, "clear pass %d: B%d 10 00 then 132 zeros", p, p);
    }
    CHECK(nbus == 136 && bus[135].a0 == 0 && bus[135].b == 0xAF, "display on (AF) after the RAM is clear");
    int clean = 1;
    for (int p = 0; p < 8; p++)
        for (int c = 0; c < 132; c++)
            clean &= ram[p][c] == 0;
    CHECK(clean, "the whole controller RAM, 132 columns, is zero");
    CHECK(splash_state == SPLASH_IDLE, "then idle");
}

static void test_splash_frames(void)
{
    static uint8_t drawn[1024];
    boot();
    for (int i = 0; i < 200 && splash_state != SPLASH_IDLE; i++) {
        tick();
        splash_tick();
    }
    CHECK(splash_state == SPLASH_IDLE, "init done");
    /* the first frame is drawn on the next pass, without a tick */
    bus_reset();
    splash_tick();
    CHECK(splash_state == SPLASH_SEND && nbus == 0, "the draw pass puts nothing on the bus");
    memcpy(drawn, gfx_fb, sizeof drawn);
    CHECK(fb_count(drawn) > 300, "scene 0 draws something: %d pixels", fb_count(drawn));
    int worst = 0, ok = 1;
    for (int p = 0; p < 8; p++) {
        bus_reset();
        splash_tick();
        if (nbus > worst)
            worst = nbus;
        ok &= nbus == 131 && bus[0].b == (0xB0 | p) && bus[1].b == 0x10 && bus[2].b == 0x04 && !bus[0].a0;
    }
    CHECK(ok, "each page: B<p> 10 04 (column 4, NI's offset) and 128 data bytes, one page a pass");
    CHECK(worst <= 136, "no pass puts more than 136 bytes on the bus: %d", worst);
    int same = 1;
    for (int p = 0; p < 8; p++)
        same &= !memcmp(&ram[p][4], drawn + p * 128, 128);
    CHECK(same, "the controller's columns 4..131 now hold the frame drawn");
    int edge = 1;
    for (int p = 0; p < 8; p++)
        edge &= ram[p][0] == 0 && ram[p][1] == 0 && ram[p][2] == 0 && ram[p][3] == 0;
    CHECK(edge, "columns 0..3 stay clear");
    CHECK(fb_count(gfx_fb) == 0, "the buffer is clear again for the next frame");
    CHECK(splash_frames == 1 && splash_state == SPLASH_IDLE, "frame counted");

    /* pacing: the next frame waits for SPLASH_FRAME_TICKS ticks */
    bus_reset();
    for (int i = 0; i < 10; i++)
        splash_tick();
    CHECK(nbus == 0 && splash_state == SPLASH_IDLE, "no tick, no frame");
    tick();
    splash_tick();
    CHECK(splash_state == SPLASH_IDLE, "one tick is not enough (%d per frame)", SPLASH_FRAME_TICKS);
    tick();
    splash_tick();
    CHECK(splash_state == SPLASH_SEND, "two ticks: the next frame");

    /* scenes: 120 frames each, then the next, five in a loop */
    int changes = 0, last = splash_scene, frames_at_change[8] = {0};
    for (int f = 0; f < 5 * SPLASH_SCENE_FRAMES + 2; f++) {
        if (run_to_frame() < 0) {
            CHECK(0, "frame %d never finished", f);
            break;
        }
        if (splash_scene != last) {
            if (changes < 8)
                frames_at_change[changes] = splash_frames;
            changes++;
            last = splash_scene;
        }
    }
    CHECK(changes == 5 && last == 0, "five scene changes back to scene 0: %d, now %d", changes, last);
    CHECK(frames_at_change[0] == SPLASH_SCENE_FRAMES && frames_at_change[1] == 2 * SPLASH_SCENE_FRAMES,
          "a scene lasts %d frames: changes at %d, %d", SPLASH_SCENE_FRAMES, frames_at_change[0], frames_at_change[1]);

    /* every scene draws, and stays on the screen's 1024 bytes */
    for (int s = 0; s < SPLASH_SCENES; s++) {
        memset(gfx_fb, 0, sizeof drawn);
        memset(fx2_xdata + 0x3E00, 0xA5, 0x200);
        splash_frames = 37;
        splash_draw((uint8_t)s);
        CHECK(fb_count(gfx_fb) > 150, "scene %d at frame 37: %d pixels", s, fb_count(gfx_fb));
    }
}

/* Each scene drawn over passes, TH0 advancing one step per item: the same
 * frame as drawn at once, nothing on the bus meanwhile, and no pass past the
 * budget. The scroller moves 3 pixels a draw, so it is compared by size. */
static void test_splash_slices(void)
{
    static uint8_t ref[1024];
    boot();
    for (int i = 0; i < 200 && splash_state != SPLASH_IDLE; i++) {
        tick();
        splash_tick();
    }
    for (int s = 0; s < SPLASH_SCENES; s++) {
        splash_scene = (uint8_t)s;
        splash_frames = 37;
        memset(gfx_fb, 0, 1024);
        splash_draw((uint8_t)s);
        memcpy(ref, gfx_fb, 1024);
        memset(gfx_fb, 0, 1024);
        splash_test_item_steps = 1;
        splash_draw_max = 0;
        int passes = 0, quiet = 1;
        bus_reset();
        for (int i = 0; i < 500 && splash_state != SPLASH_SEND; i++) {
            if (splash_state == SPLASH_IDLE)
                tick(); /* until the frame's ticks have come */
            splash_tick();
            passes += splash_state != SPLASH_IDLE; /* a pass that drew */
            quiet &= nbus == 0;
        }
        splash_test_item_steps = 0;
        int same = s == 2 ? fb_count(gfx_fb) > 150 && abs(fb_count(gfx_fb) - fb_count(ref)) < 200
                          : !memcmp(ref, gfx_fb, 1024);
        CHECK(splash_state == SPLASH_SEND && passes >= 2 && quiet && same && splash_draw_max == SPLASH_PASS_STEPS,
              "scene %d over %d passes, %d steps each at most: %s, nothing on the bus", s, passes, splash_draw_max,
              same ? "the frame drawn at once" : "DIFFERS from the frame drawn at once");
        for (int p = 0; p < 8 && splash_state == SPLASH_SEND; p++)
            splash_tick();
        CHECK(splash_state == SPLASH_IDLE && splash_frames == 38, "then sent, and the frame counted");
    }
}

static void test_backlight(void)
{
    boot();
    CHECK(splash_backlight == 0xFF, "no backlight write before the animation ends");
    int n = 0, early = 0;
    while (!outputs_anim_done && n++ < 400) {
        ntx = 0;
        outputs_anim_tick();
        splash_tick();
        early |= !outputs_anim_done && ntx != 2;
    }
    CHECK(!early, "while the animation runs, only its two writes a pass");
    /* the pass that ends it: its last frame, then the backlight */
    CHECK(ntx == 3 && tx[2].addr8 == 0x4C && tx[2].n == 17, "then one write, to 0x26, 17 bytes (%d writes)", ntx);
    uint8_t want[17] = {0x20};
    want[1 + 14] = 0x3F; /* LED 30 = LED 16 + 14 */
    CHECK(ntx == 3 && !memcmp(tx[2].data, want, 17), "20, LED 16..31 all 0 but LED 30 (backlight) at 3f");
    CHECK(splash_backlight == 0, "its status kept: %02x", splash_backlight);
    ntx = 0;
    for (int i = 0; i < 20; i++)
        splash_tick();
    CHECK(ntx == 0, "only once");

    /* a host 0c before the end: the LEDs are the host's */
    boot();
    static uint8_t leds[33] = {0x0c};
    ep1_idle();
    command(leds, sizeof leds);
    ep1_poll();
    while (!outputs_anim_done)
        outputs_anim_tick();
    ntx = 0;
    splash_tick();
    CHECK(ntx == 0 && splash_backlight == 0xFE, "host 0c first: no backlight write, status fe");
}

static void test_gfx(void)
{
    memset(gfx_fb, 0, 1024);
    gfx_pset(0, 0);
    gfx_pset(127, 63);
    gfx_pset(-1, 5);
    gfx_pset(128, 5);
    gfx_pset(5, -1);
    gfx_pset(5, 64);
    gfx_pset(-300, 900);
    CHECK(fb_count(gfx_fb) == 2 && fb_pixel(gfx_fb, 0, 0) && fb_pixel(gfx_fb, 127, 63), "pset clips");
    CHECK(gfx_fb[0] == 0x01 && gfx_fb[7 * 128 + 127] == 0x80, "pixel (0,0) is bit 0 of byte 0; (127,63) bit 7 of the last");

    memset(gfx_fb, 0, 1024);
    gfx_line(3, 2, 40, 20);
    CHECK(fb_pixel(gfx_fb, 3, 2) && fb_pixel(gfx_fb, 40, 20) && fb_count(gfx_fb) == 38, "line: both ends, %d pixels",
          fb_count(gfx_fb));
    memset(gfx_fb, 0, 1024);
    gfx_line(40, 20, 3, 2);
    CHECK(fb_count(gfx_fb) == 38, "line drawn backwards: same count");
    memset(gfx_fb, 0, 1024);
    gfx_line(64, 32, 144, 32);
    CHECK(fb_count(gfx_fb) == 64, "line off the right edge: clipped, %d", fb_count(gfx_fb));

    memset(gfx_fb, 0, 1024);
    gfx_hline(130, -20, 9);
    CHECK(fb_count(gfx_fb) == 128 && gfx_fb[128 + 0] == 0x02, "hline clipped to the width, either order");

    memset(gfx_fb, 0, 1024);
    gfx_rect(10, 10, 20, 15);
    CHECK(fb_count(gfx_fb) == 2 * 11 + 2 * 4, "rect outline: %d pixels", fb_count(gfx_fb));
    gfx_clear(0, 0, 127, 63);
    CHECK(fb_count(gfx_fb) == 0, "clear everything");
    memset(gfx_fb, 0xFF, 1024);
    gfx_clear(10, 5, 19, 20);
    CHECK(fb_count(gfx_fb) == 128 * 64 - 10 * 16 && !fb_pixel(gfx_fb, 10, 5) && fb_pixel(gfx_fb, 9, 5) &&
              fb_pixel(gfx_fb, 10, 21) && !fb_pixel(gfx_fb, 19, 20),
          "clear clears exactly its box");
    gfx_clear(-10, -10, -1, 100);
    CHECK(fb_count(gfx_fb) == 128 * 64 - 10 * 16, "a box off the screen clears nothing");

    memset(gfx_fb, 0, 1024);
    gfx_circle(64, 32, 20);
    CHECK(fb_pixel(gfx_fb, 84, 32) && fb_pixel(gfx_fb, 44, 32) && fb_pixel(gfx_fb, 64, 12) && fb_pixel(gfx_fb, 64, 52),
          "circle: the four extremes");
    int sym = 1;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 128; x++)
            if (fb_pixel(gfx_fb, x, y) && (unsigned)(128 - x) < 128 && !fb_pixel(gfx_fb, 128 - x, y))
                sym = 0;
    CHECK(sym, "circle: mirror-symmetric about its centre");
    static uint8_t whole[1024];
    memcpy(whole, gfx_fb, 1024);
    memset(gfx_fb, 0, 1024);
    int calls = 0;
    gfx_arc_begin(64, 32, 20);
    while (gfx_arc_more(3) && calls < 100)
        calls++;
    CHECK(!memcmp(whole, gfx_fb, 1024) && calls == 4, "circle in slices of 3 steps: the same pixels, %d more calls",
          calls);
    memset(gfx_fb, 0, 1024);
    gfx_arc_begin(64, 32, 0);
    CHECK(!gfx_arc_more(1) && fb_count(gfx_fb) == 1, "radius 0: one point, done in one step");

    memset(gfx_fb, 0, 1024);
    gfx_rect(-5, 60, 3, 70);
    CHECK(fb_count(gfx_fb) == 4 + 3 && fb_pixel(gfx_fb, 0, 60) && fb_pixel(gfx_fb, 3, 63) && !fb_pixel(gfx_fb, 0, 61),
          "rect off the left and the bottom: the visible top and right side only (%d)", fb_count(gfx_fb));
    memset(gfx_fb, 0, 1024);
    gfx_rect(120, -3, 140, 2);
    CHECK(fb_count(gfx_fb) == 8 + 2 && fb_pixel(gfx_fb, 127, 2) && fb_pixel(gfx_fb, 120, 0) && fb_pixel(gfx_fb, 120, 1),
          "rect off the right and the top: the bottom and the left side (%d)", fb_count(gfx_fb));
    memset(gfx_fb, 0, 1024);
    gfx_rect(10, 7, 12, 7);
    CHECK(fb_count(gfx_fb) == 3, "rect one row high: one line (%d)", fb_count(gfx_fb));

    memset(gfx_fb, 0, 1024);
    gfx_text(0, 0, "A", 0);
    static const uint8_t A[5] = {0x7E, 0x11, 0x11, 0x11, 0x7E};
    CHECK(!memcmp(gfx_fb, A, 5) && gfx_fb[5] == 0, "'A' at (0,0): its five column bytes");
    memset(gfx_fb, 0, 1024);
    gfx_text(0, 3, "a", 0);
    CHECK(gfx_fb[0] == (uint8_t)(0x7E << 3) && gfx_fb[128] == (0x7E >> 5), "'a' prints as 'A'; at y = 3 it spans pages");
    memset(gfx_fb, 0, 1024);
    gfx_text(0, -2, "A", 0);
    CHECK(gfx_fb[0] == (0x7E >> 2) && gfx_fb[1] == (0x11 >> 2), "text above the top is clipped row by row");
    memset(gfx_fb, 0, 1024);
    gfx_text(10, 0, "I", GFX_BIG);
    CHECK(gfx_fb[10 + 4] == 0xFF && gfx_fb[10 + 5] == 0xFF && gfx_fb[128 + 14] == 0x3F && gfx_fb[10 + 2] == 0x03 &&
              gfx_fb[128 + 12] == 0x30,
          "big: every pixel doubled (I's stem 14 rows, its serifs 2x2)");
    memset(gfx_fb, 0, 1024);
    gfx_text(0, 0, "AB", GFX_ONE);
    CHECK(fb_count(gfx_fb) == 18, "GFX_ONE: only the first character (%d pixels)", fb_count(gfx_fb));
    memset(gfx_fb, 0, 1024);
    gfx_text(0, 0, "~", 0);
    static const uint8_t Q[5] = {0x02, 0x01, 0x51, 0x09, 0x06};
    CHECK(!memcmp(gfx_fb, Q, 5), "a character outside the font prints as '?'");
    memset(gfx_fb, 0, 1024);
    gfx_text(124, 60, "WW", GFX_BIG);
    CHECK(fb_count(gfx_fb) > 0 && gfx_fb[0] == 0, "text at the corner clips without wrapping");

    CHECK(gfx_sin(0) == 0 && gfx_sin(16) == 127 && gfx_sin(48) == -127 && gfx_cos(0) == 127 && gfx_sin(64) == 0,
          "sine: 64 steps a turn");
}

/* ---- rendering ---- */

static void write_pgm(const char *path, int scale)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    int w = 128 * scale + 2 * scale * 4, h = 64 * scale + 2 * scale * 4;
    fprintf(f, "P5\n%d %d\n255\n", w, h);
    for (int Y = 0; Y < h; Y++)
        for (int X = 0; X < w; X++) {
            int x = X / scale - 4, y = Y / scale - 4;
            int on = x >= 0 && x < 128 && y >= 0 && y < 64 && (ram[y >> 3][x + 4] >> (y & 7) & 1);
            fputc(on ? 30 : 196, f);
        }
    fclose(f);
}

static int render(const char *dir)
{
    static const int shots[] = {8, 40, 80};
    char path[512];
    boot();
    memset(ram, 0, sizeof ram);
    int frame_in_scene = 0, scene = 0, shot = 0, written = 0;
    for (int f = 0; f < SPLASH_SCENES * SPLASH_SCENE_FRAMES; f++) {
        if (run_to_frame() < 0)
            return 1;
        if (shot < 3 && frame_in_scene == shots[shot]) {
            snprintf(path, sizeof path, "%s/scene%d-%03d.pgm", dir, scene, frame_in_scene);
            write_pgm(path, 4);
            written++;
            shot++;
        }
        if (++frame_in_scene == SPLASH_SCENE_FRAMES) {
            frame_in_scene = 0;
            shot = 0;
            scene++;
        }
    }
    printf("wrote %d frames to %s\n", written, dir);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--render"))
        return render(argv[2]);
    test_bus();
    test_gfx();
    test_cmd08();
    test_splash_init();
    test_splash_frames();
    test_splash_slices();
    test_backlight();
    printf("test_lcd: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
