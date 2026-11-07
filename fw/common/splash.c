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

/* Each scene draws its frame as a list of parts (rings, a box, a text...),
 * each part a run of items, and draws one item per call, so that splash_tick
 * can stop between any two. Every item costs at most about 1 ms on the FX2
 * (measured in ucsim's cycle counts, which matched the unit's in 10.20): a
 * slice of a ring (ARC_STEPS steps of 8 points) or of a line (LINE_PIXELS),
 * one character of a text, one page of a cleared box, one box outline, one
 * vertex of the cube. Every item reads only splash_frames and what items
 * before it left, so a frame drawn in pieces is the same as one drawn at once.
 *
 * part and k say where the frame is: part p, its item k; again is 1 when the
 * item asked to be called again (SPLASH_ITEM_MORE). */
#define ARC_STEPS 3
#define LINE_PIXELS 24
static __xdata uint8_t part, k, again;

/* A text, one character per item (gfx_text's arguments in its block). */
#define TEXT_PART(x, y, str, flags) (gfx_x0 = (x), gfx_y0 = (y), gfx_s = (str), gfx_n = (flags), text_part())
static uint8_t text_part(void)
{
    uint16_t dx = ((uint16_t)k << 2) + ((uint16_t)k << 1); /* k * 6, no multiply */
    gfx_s += k;
    if (!*gfx_s)
        return SPLASH_ITEM_NEXT;
    if (gfx_n & GFX_BIG)
        dx <<= 1;
    gfx_x0 += dx;
    gfx_n |= GFX_ONE;
    gfx_text_();
    return SPLASH_ITEM_DONE;
}

/* A box cleared one page per item (gfx_clear's arguments in its block; y0 >= 0). */
#define CLEAR_PART(xa, ya, xb, yb) (gfx_x0 = (xa), gfx_y0 = (ya), gfx_x1 = (xb), gfx_y1 = (yb), clear_part())
static uint8_t clear_part(void)
{
    int16_t top = (gfx_y0 & ~7) + ((int16_t)k << 3);
    if (top > gfx_y1)
        return SPLASH_ITEM_NEXT;
    if (top > gfx_y0)
        gfx_y0 = top;
    if (gfx_y1 > top + 7)
        gfx_y1 = top + 7;
    gfx_clear_();
    return SPLASH_ITEM_DONE;
}

/* Draws one item and nothing else: a part of one item. */
#define ONCE(draw) (k ? SPLASH_ITEM_NEXT : ((draw), SPLASH_ITEM_DONE))

/* Ripples behind a framed title. */
static uint8_t scene_title(void)
{
    __xdata uint8_t r;
    switch (part) {
    case 0: /* four rings, each in slices */
        if (k == 4)
            return SPLASH_ITEM_NEXT;
        if (!again) {
            r = (uint8_t)(splash_frames * 2 + k * 16) & 63;
            if (r <= 3)
                return SPLASH_ITEM_DONE;
            gfx_arc_begin(64, 32, r);
        }
        return gfx_arc_more(ARC_STEPS) ? SPLASH_ITEM_MORE : SPLASH_ITEM_DONE;
    case 1:
        return CLEAR_PART(22, 17, 105, 46);
    case 2:
        return ONCE(gfx_rect(22, 17, 105, 46));
    case 3:
        return TEXT_PART(28, 20, "KORE 2", GFX_BIG);
    case 4:
        return TEXT_PART(25, 37, "OPEN FIRMWARE", 0);
    }
    return SPLASH_ITEM_NONE;
}

/* A spinning wireframe cube, and a hello from the 8051. This and the scroller
 * are __reentrant so that SDCC keeps their arithmetic's temporaries on the
 * stack (119 bytes free) instead of in the directly addressable bytes, which
 * are full. */
static uint8_t scene_cube(void) __reentrant
{
    static __xdata uint8_t a, b;
    static __xdata int8_t sa, ca, sb, cb;
    static __xdata int16_t x, y, z, x1, y1, z1, z2;
    switch (part) {
    case 0: /* vertex k */
        if (k == 8)
            return SPLASH_ITEM_NEXT;
        a = (uint8_t)(splash_frames * 2);
        b = (uint8_t)((splash_frames * 3) >> 1);
        sa = gfx_sin(a);
        ca = gfx_cos(a);
        sb = gfx_sin(b);
        cb = gfx_cos(b);
        x = cube_v[k][0] * 14;
        y = cube_v[k][1] * 14;
        z = cube_v[k][2] * 14;
        x1 = (x * ca - z * sa) >> 7;
        z1 = (x * sa + z * ca) >> 7;
        y1 = (y * cb - z1 * sb) >> 7;
        z2 = (y * sb + z1 * cb) >> 7;
        z2 = z2 < -32 ? 0 : z2 > 31 ? 63 : z2 + 32;
        cube_x[k] = 40 + ((x1 * persp[z2]) >> 7);
        cube_y[k] = 32 + ((y1 * persp[z2]) >> 7);
        return SPLASH_ITEM_DONE;
    case 1: /* edge k, in slices */
        if (k == 12)
            return SPLASH_ITEM_NEXT;
        if (!again)
            gfx_line_begin(cube_x[cube_e[k][0]], cube_y[cube_e[k][0]], cube_x[cube_e[k][1]], cube_y[cube_e[k][1]]);
        return gfx_line_more(LINE_PIXELS) ? SPLASH_ITEM_MORE : SPLASH_ITEM_DONE;
    case 2:
        return TEXT_PART(82, 6, "HELLO", 0);
    case 3:
        return TEXT_PART(80, 16, "FROM THE", 0);
    case 4:
        return TEXT_PART(80, 29, "8051", GFX_BIG);
    case 5:
        return TEXT_PART(95, 50, ":-)", 0);
    }
    return SPLASH_ITEM_NONE;
}

/* A sine scroller over a starfield, 3 pixels a frame. */
static uint8_t scene_scroll(void) __reentrant
{
    static __xdata uint8_t i, c;
    static __xdata int16_t x, y;
    uint8_t f = (uint8_t)splash_frames;
    switch (part) {
    case 0: /* the stars, 8 an item */
        if (k == 2)
            return SPLASH_ITEM_NEXT;
        for (i = k << 3; i < (k << 3) + 8; i++) {
            x = (uint8_t)(stars[i][0] - f * stars[i][2]) & 127;
            gfx_pset(x, stars[i][1]);
            if (stars[i][2] == 3)
                gfx_pset(x + 1, stars[i][1]);
        }
        return SPLASH_ITEM_DONE;
    case 1: /* the top line, then the bottom one */
        if (k == 2)
            return SPLASH_ITEM_NEXT;
        gfx_hline(0, 127, k ? 63 : 0);
        return SPLASH_ITEM_DONE;
    case 2: /* character k of the twelve on screen */
        if (k == 12)
            return SPLASH_ITEM_NEXT;
        c = scroll_first + k;
        if (c >= SCROLL_LEN)
            c -= SCROLL_LEN;
        x = (int16_t)(uint8_t)(k * 12) - scroll_off;
        y = 25 + ((gfx_sin((uint8_t)(f * 3 + (uint8_t)(x >> 1))) * 14) >> 7);
        gfx_text(x, y, scroll_msg + c, GFX_BIG | GFX_ONE);
        return SPLASH_ITEM_DONE;
    case 3: /* the frame's last item: move on 3 pixels for the next */
        if (k)
            return SPLASH_ITEM_NEXT;
        scroll_off += 3;
        if (scroll_off >= 12) {
            scroll_off -= 12;
            if (++scroll_first == SCROLL_LEN)
                scroll_first = 0;
        }
        return SPLASH_ITEM_DONE;
    }
    return SPLASH_ITEM_NONE;
}

/* A Lissajous figure that slowly turns: point liss_a of 64, at the frame's turn. */
static __xdata int16_t liss_x, liss_y;
static __xdata uint8_t liss_a;
static void liss_point(void)
{
    liss_x = 64 + ((gfx_sin((uint8_t)(liss_a * 3 + (uint8_t)splash_frames)) * 60) >> 7);
    liss_y = 28 + ((gfx_sin((uint8_t)(liss_a * 2)) * 26) >> 7);
}

static uint8_t scene_lissajous(void)
{
    __xdata int16_t lx, ly;
    switch (part) {
    case 0: /* the segment from point k to point k + 1 (a few pixels each) */
        if (k == 64)
            return SPLASH_ITEM_NEXT;
        liss_a = k;
        liss_point();
        lx = liss_x;
        ly = liss_y;
        liss_a++;
        liss_point();
        gfx_line(lx, ly, liss_x, liss_y);
        return SPLASH_ITEM_DONE;
    case 1:
        return TEXT_PART(13, 57, "SINE OF THE TIMES", 0);
    }
    return SPLASH_ITEM_NONE;
}

/* A zooming tunnel with turning spokes. */
static uint8_t scene_tunnel(void)
{
    __xdata uint8_t s, a, f = (uint8_t)splash_frames;
    switch (part) {
    case 0: /* box k */
        if (k == 8)
            return SPLASH_ITEM_NEXT;
        s = (uint8_t)(f * 2 + k * 8) & 63;
        if (s > 1)
            gfx_rect(64 - s, 32 - (s >> 1), 64 + s, 32 + (s >> 1));
        return SPLASH_ITEM_DONE;
    case 1: /* spoke k, in slices */
        if (k == 4)
            return SPLASH_ITEM_NEXT;
        if (!again) {
            a = f + k * 16;
            gfx_line_begin(64, 32, 64 + ((gfx_cos(a) * 80) >> 7), 32 + ((gfx_sin(a) * 80) >> 7));
        }
        return gfx_line_more(LINE_PIXELS) ? SPLASH_ITEM_MORE : SPLASH_ITEM_DONE;
    case 2:
        return CLEAR_PART(28, 21, 99, 42);
    case 3:
        return ONCE(gfx_rect(28, 21, 99, 42));
    case 4:
        return TEXT_PART(34, 25, "FUNKY", GFX_BIG);
    }
    return SPLASH_ITEM_NONE;
}

uint8_t splash_item(void)
{
    switch (splash_scene) {
    case 0:
        return scene_title();
    case 1:
        return scene_cube();
    case 2:
        return scene_scroll();
    case 3:
        return scene_lissajous();
    default:
        return scene_tunnel();
    }
}

/* Moves on after splash_item returned r (not SPLASH_ITEM_NONE). */
static void item_drawn(uint8_t r)
{
    again = r == SPLASH_ITEM_MORE;
    if (r == SPLASH_ITEM_DONE)
        k++;
    else if (r == SPLASH_ITEM_NEXT) {
        part++;
        k = 0;
    }
}

static void frame_start(void)
{
    part = 0;
    k = 0;
    again = 0;
}

#ifdef FX2_HOST_TEST
uint8_t splash_test_item_steps;
#define ITEM_CLOCK() (TH0 += splash_test_item_steps)

void splash_draw(uint8_t s)
{
    uint8_t r, keep = splash_scene;
    splash_scene = s;
    frame_start();
    while ((r = splash_item()) != SPLASH_ITEM_NONE)
        item_drawn(r);
    splash_scene = keep;
}
#else
#define ITEM_CLOCK()
#endif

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
    uint8_t i, r, dt;
    __xdata uint8_t t0; /* lives across calls: XDATA, not one of the few direct bytes */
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
        if ((uint16_t)(splash_ticks - mark) < SPLASH_FRAME_TICKS)
            break;
        mark = splash_ticks;
        frame_start();
        splash_state = SPLASH_DRAW;
        /* the frame's first items in this pass */
        /* fall through */
    case SPLASH_DRAW:
        t0 = TH0;
        do {
            r = splash_item();
            if (r == SPLASH_ITEM_NONE) {
                page = 0;
                splash_state = SPLASH_SEND;
                break;
            }
            item_drawn(r);
            ITEM_CLOCK();
        } while ((uint8_t)(TH0 - t0) < SPLASH_PASS_STEPS);
        dt = TH0 - t0;
        if (dt > splash_draw_max)
            splash_draw_max = dt;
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
