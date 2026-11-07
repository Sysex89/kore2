/*
 * The splash (splash.h). The init bytes and the column offset are NI's
 * (FIRMWARE_NOTES 5.5): the same commands, in the same order, that NI's host
 * sends through 08, and visible column x is controller column x + 4. The one
 * reorder: display on (AF) comes after the RAM is cleared rather than before,
 * so whatever the RAM held never shows.
 *
 * The 8051's directly addressable RAM is nearly full from M4, so the splash
 * keeps its state and the scenes' working variables in XDATA, and avoids the
 * library's division and modulo (counters and tables instead).
 */
#include "splash.h"
#include "gfx.h"
#include "lcd.h"
#include "outputs.h"

#define COLUMN_OFFSET 4 /* visible column 0 is controller column 4 (NI's blit) */
#define LCD_RAM_COLUMNS 132

/* All set by splash_init, none initialised here: SDCC would copy initial
 * values at startup through P2 and MOVX @Ri, which on the FX2 write IOC and
 * page 0 instead of XDATA (fx2regs.h; found 2026-11-07, FIRMWARE_NOTES 10.19). */
__xdata uint8_t splash_state, splash_scene;
__xdata uint16_t splash_frames, splash_ticks;
__xdata uint8_t splash_backlight;
__xdata uint8_t splash_draw_max, splash_send_max;

static __xdata uint16_t mark; /* the tick a wait or a frame started at */
static __xdata uint8_t page, scene_frame;

#ifdef FX2_HOST_TEST
#define TIMER0_OVERFLOWED() (TCON & TCON_TF0)
#else
#define TIMER0_OVERFLOWED() TF0
#endif
#define TIMER0_ACK() TCON_CLR(TF0) /* a bit write (clr, or jbc with the test): leaves IE0/IE1 alone */

static const __code uint8_t init1[] = {0xE2, 0xA1, 0xC8, 0xA2, 0x2C};
static const __code uint8_t init3[] = {0x2F, 0x27, 0x81, SPLASH_CONTRAST, 0xA6, 0x88, 0xEF};

static void commands(const __code uint8_t *c, uint8_t n)
{
    while (n--)
        lcd_write(LCD_CMD, *c++);
}

/* ---- the scenes; f is splash_frames ---- */

static const __code int8_t cube_v[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
                                           {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1}};
static const __code uint8_t cube_e[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                             {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
/* Perspective: 128 * 130 / (100 + z) for z = -32..31, capped at 255. */
static const __code uint8_t persp[64] = {
    245, 241, 238, 234, 231, 228, 225, 222, 219, 216, 213, 211, 208, 205, 203, 200, 198, 196, 193, 191, 189, 187,
    185, 183, 181, 179, 177, 175, 173, 172, 170, 168, 166, 165, 163, 162, 160, 158, 157, 156, 154, 153, 151, 150,
    149, 147, 146, 145, 143, 142, 141, 140, 139, 138, 136, 135, 134, 133, 132, 131, 130, 129, 128, 127};
static __xdata int16_t cube_x[8], cube_y[8];

static const __code char scroll_msg[] =
    "HELLO WORLD! THIS KORE 2 IS RUNNING OPEN FIRMWARE STRAIGHT FROM RAM  *  NO DRIVERS WERE HARMED  *  "
    "24 MHZ OF PURE FUNK  *  TURN IT UP  *  ";
#define SCROLL_LEN (sizeof scroll_msg - 1)
static __xdata uint8_t scroll_first, scroll_off; /* the first character shown, and its pixels scrolled off */

/* 16 stars: start column, row, speed */
static const __code uint8_t stars[16][3] = {
    {5, 3, 1},   {90, 7, 2},  {40, 12, 3}, {120, 17, 1}, {70, 22, 2}, {15, 27, 3}, {100, 31, 1}, {55, 36, 2},
    {30, 41, 3}, {80, 45, 1}, {10, 50, 2}, {110, 54, 3}, {60, 58, 1}, {35, 61, 2}, {95, 9, 3},   {20, 47, 1},
};

/* Ripples behind a framed title. */
static void scene_title(void)
{
    __xdata uint8_t k, r;
    for (k = 0; k < 4; k++) {
        r = (uint8_t)(splash_frames * 2 + k * 16) & 63;
        if (r > 3)
            gfx_circle(64, 32, r);
    }
    gfx_clear(22, 17, 105, 46);
    gfx_rect(22, 17, 105, 46);
    gfx_text(28, 20, "KORE 2", GFX_BIG);
    gfx_text(25, 37, "OPEN FIRMWARE", 0);
}

/* A spinning wireframe cube, and a hello from the 8051. */
static void scene_cube(void)
{
    __xdata uint8_t i, a = (uint8_t)(splash_frames * 2), b = (uint8_t)((splash_frames * 3) >> 1);
    __xdata int8_t sa, ca, sb, cb;
    __xdata int16_t x, y, z, x1, y1, z1, z2;
    sa = gfx_sin(a);
    ca = gfx_cos(a);
    sb = gfx_sin(b);
    cb = gfx_cos(b);
    for (i = 0; i < 8; i++) {
        x = cube_v[i][0] * 14;
        y = cube_v[i][1] * 14;
        z = cube_v[i][2] * 14;
        x1 = (x * ca - z * sa) >> 7;
        z1 = (x * sa + z * ca) >> 7;
        y1 = (y * cb - z1 * sb) >> 7;
        z2 = (y * sb + z1 * cb) >> 7;
        z2 = z2 < -32 ? 0 : z2 > 31 ? 63 : z2 + 32;
        cube_x[i] = 40 + ((x1 * persp[z2]) >> 7);
        cube_y[i] = 32 + ((y1 * persp[z2]) >> 7);
    }
    for (i = 0; i < 12; i++)
        gfx_line(cube_x[cube_e[i][0]], cube_y[cube_e[i][0]], cube_x[cube_e[i][1]], cube_y[cube_e[i][1]]);
    gfx_text(82, 6, "HELLO", 0);
    gfx_text(80, 16, "FROM THE", 0);
    gfx_text(80, 29, "8051", GFX_BIG);
    gfx_text(95, 50, ":-)", 0);
}

/* A sine scroller over a starfield, 3 pixels a frame. */
static void scene_scroll(void)
{
    __xdata uint8_t i, c;
    __xdata int16_t x, y;
    uint8_t f = (uint8_t)splash_frames;
    for (i = 0; i < 16; i++) {
        x = (uint8_t)(stars[i][0] - f * stars[i][2]) & 127;
        gfx_pset(x, stars[i][1]);
        if (stars[i][2] == 3)
            gfx_pset(x + 1, stars[i][1]);
    }
    gfx_hline(0, 127, 0);
    gfx_hline(0, 127, 63);
    c = scroll_first;
    for (i = 0; i < 12; i++) {
        x = (int16_t)(uint8_t)(i * 12) - scroll_off;
        y = 25 + ((gfx_sin((uint8_t)(f * 3 + (uint8_t)(x >> 1))) * 14) >> 7);
        gfx_text(x, y, scroll_msg + c, GFX_BIG | GFX_ONE);
        if (++c == SCROLL_LEN)
            c = 0;
    }
    scroll_off += 3;
    if (scroll_off >= 12) {
        scroll_off -= 12;
        if (++scroll_first == SCROLL_LEN)
            scroll_first = 0;
    }
}

/* A Lissajous figure that slowly turns. */
static void scene_lissajous(void)
{
    __xdata uint8_t a, f = (uint8_t)splash_frames;
    __xdata int16_t x, y, lx = 0, ly = 0;
    for (a = 0; a <= 64; a++) {
        x = 64 + ((gfx_sin((uint8_t)(a * 3 + f)) * 60) >> 7);
        y = 28 + ((gfx_sin((uint8_t)(a * 2)) * 26) >> 7);
        if (a)
            gfx_line(lx, ly, x, y);
        lx = x;
        ly = y;
    }
    gfx_text(13, 57, "SINE OF THE TIMES", 0);
}

/* A zooming tunnel with turning spokes. */
static void scene_tunnel(void)
{
    __xdata uint8_t k, s, a, f = (uint8_t)splash_frames;
    for (k = 0; k < 8; k++) {
        s = (uint8_t)(f * 2 + k * 8) & 63;
        if (s > 1)
            gfx_rect(64 - s, 32 - (s >> 1), 64 + s, 32 + (s >> 1));
    }
    for (k = 0; k < 4; k++) {
        a = f + k * 16;
        gfx_line(64, 32, 64 + ((gfx_cos(a) * 80) >> 7), 32 + ((gfx_sin(a) * 80) >> 7));
    }
    gfx_clear(28, 21, 99, 42);
    gfx_rect(28, 21, 99, 42);
    gfx_text(34, 25, "FUNKY", GFX_BIG);
}

void splash_draw(uint8_t s)
{
    switch (s) {
    case 0:
        scene_title();
        break;
    case 1:
        scene_cube();
        break;
    case 2:
        scene_scroll();
        break;
    case 3:
        scene_lissajous();
        break;
    default:
        scene_tunnel();
        break;
    }
}

/* ---- the state machine ---- */

void splash_init(void)
{
    TMOD = (TMOD & 0xF0) | TMOD_T0_16BIT;
    TL0 = 0;
    TH0 = 0;
    TIMER0_ACK();
    TCON_SET(TR0);
    splash_ticks = 0;
    splash_frames = 0;
    splash_scene = 0;
    scene_frame = 0;
    scroll_first = 0;
    scroll_off = 0;
    splash_draw_max = 0;
    splash_send_max = 0;
    splash_backlight = 0xFF;
    splash_state = SPLASH_INIT;
}

void splash_stop(void) { splash_state = SPLASH_HOST; }

static void backlight(void)
{
    if (splash_backlight != 0xFF || !outputs_anim_done)
        return;
    splash_backlight = outputs_cmd_0c ? 0xFE : outputs_backlight();
}

void splash_tick(void)
{
    uint8_t i, t0, dt;
    __xdata uint8_t *p;
    if (TIMER0_OVERFLOWED()) {
        TIMER0_ACK();
        splash_ticks++;
    }
    backlight();
    switch (splash_state) {
    case SPLASH_INIT:
        commands(init1, sizeof init1);
        mark = splash_ticks;
        splash_state = SPLASH_WAIT1;
        break;
    case SPLASH_WAIT1:
        if ((uint16_t)(splash_ticks - mark) >= 4) {
            lcd_write(LCD_CMD, 0x2E);
            mark = splash_ticks;
            splash_state = SPLASH_WAIT2;
        }
        break;
    case SPLASH_WAIT2:
        if ((uint16_t)(splash_ticks - mark) >= 4) {
            commands(init3, sizeof init3);
            page = 0;
            splash_state = SPLASH_CLEAR;
        }
        break;
    case SPLASH_CLEAR:
        lcd_write(LCD_CMD, 0xB0 | page);
        lcd_write(LCD_CMD, 0x10);
        lcd_write(LCD_CMD, 0x00);
        for (i = 0; i < LCD_RAM_COLUMNS; i++)
            lcd_write(LCD_DATA, 0);
        if (++page == GFX_PAGES) {
            for (p = gfx_fb; p != gfx_fb + sizeof gfx_fb; p++)
                *p = 0;
            lcd_write(LCD_CMD, 0xAF);
            mark = splash_ticks - SPLASH_FRAME_TICKS; /* the first frame now */
            splash_state = SPLASH_IDLE;
        }
        break;
    case SPLASH_IDLE:
        if ((uint16_t)(splash_ticks - mark) >= SPLASH_FRAME_TICKS) {
            mark = splash_ticks;
            t0 = TH0;
            splash_draw(splash_scene);
            dt = TH0 - t0;
            if (dt > splash_draw_max)
                splash_draw_max = dt;
            page = 0;
            splash_state = SPLASH_SEND;
        }
        break;
    case SPLASH_SEND:
        t0 = TH0;
        lcd_write(LCD_CMD, 0xB0 | page);
        lcd_write(LCD_CMD, 0x10 | (COLUMN_OFFSET >> 4));
        lcd_write(LCD_CMD, COLUMN_OFFSET & 0x0F);
        p = gfx_fb + ((uint16_t)page << 7);
        for (i = 0; i < GFX_W; i++) {
            lcd_write(LCD_DATA, *p);
            *p++ = 0; /* cleared for the next frame */
        }
        dt = TH0 - t0;
        if (dt > splash_send_max)
            splash_send_max = dt;
        if (++page == GFX_PAGES) {
            splash_frames++;
            if (++scene_frame == SPLASH_SCENE_FRAMES) {
                scene_frame = 0;
                if (++splash_scene == SPLASH_SCENES)
                    splash_scene = 0;
            }
            splash_state = SPLASH_IDLE;
        }
        break;
    default: /* SPLASH_HOST */
        break;
    }
}
