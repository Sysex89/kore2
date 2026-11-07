/*
 * A 1-bit drawing kit for the 128x64 LCD (M5's splash, fw/common/splash.c).
 * The frame buffer has the LCD's own layout (FIRMWARE_NOTES 5.5): 8 pages of
 * 128 bytes, one byte per column, bit 0 the page's top row. So a page goes to
 * the LCD as it is.
 *
 * Coordinates are signed and clipped per pixel: x 0..127 left to right,
 * y 0..63 top to bottom. Everything ORs pixels in, except gfx_clear.
 *
 * The calls are macros that fill one shared argument block, then call the
 * function. Under SDCC's small model every function's parameters would
 * otherwise take their own bytes of the 128 directly addressable ones, which
 * M4 has nearly used up. Arguments are evaluated in order, before the call.
 */
#ifndef FWA_GFX_H
#define FWA_GFX_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata, __data and __code in the host build */

#define GFX_W 128
#define GFX_H 64
#define GFX_PAGES 8

#define GFX_BIG 0x01 /* gfx_text: every pixel doubled, 12 columns a character, 14 rows */
#define GFX_ONE 0x02 /* gfx_text: only the first character */

extern __xdata uint8_t gfx_fb[GFX_PAGES * GFX_W];

/* The shared argument block. */
extern __idata int16_t gfx_x0, gfx_y0, gfx_x1, gfx_y1;
extern __idata uint8_t gfx_n; /* a radius, or text flags */
extern const __code char *__idata gfx_s;

void gfx_pset_(void);
void gfx_hline_(void);
void gfx_line_begin_(void);
uint8_t gfx_line_more_(void);
void gfx_rect_(void);
void gfx_clear_(void);
void gfx_arc_begin_(void);
uint8_t gfx_arc_more_(void);
void gfx_text_(void);

#define gfx_pset(x, y) (gfx_x0 = (x), gfx_y0 = (y), gfx_pset_())
#define gfx_hline(xa, xb, y) (gfx_x0 = (xa), gfx_x1 = (xb), gfx_y0 = (y), gfx_hline_())
/* A line in slices, as a circle below: gfx_line_begin, then gfx_line_more
 * until it returns 0, each call setting up to `pixels` pixels. gfx_line is
 * both in one go (up to 255 pixels). One line at a time. */
#define gfx_line_begin(xa, ya, xb, yb) (gfx_x0 = (xa), gfx_y0 = (ya), gfx_x1 = (xb), gfx_y1 = (yb), gfx_line_begin_())
#define gfx_line_more(pixels) (gfx_n = (pixels), gfx_line_more_())
#define gfx_line(xa, ya, xb, yb) (gfx_line_begin(xa, ya, xb, yb), gfx_line_more(255))
/* outline, corners included; top and bottom a byte a column, the sides a byte a page */
#define gfx_rect(xa, ya, xb, yb) (gfx_x0 = (xa), gfx_y0 = (ya), gfx_x1 = (xb), gfx_y1 = (yb), gfx_rect_())
/* clears the filled box */
#define gfx_clear(xa, ya, xb, yb) (gfx_x0 = (xa), gfx_y0 = (ya), gfx_x1 = (xb), gfx_y1 = (yb), gfx_clear_())
/* A circle in slices, so that a big one need not be drawn in one go: gfx_arc_begin,
 * then gfx_arc_more until it returns 0. Each call sets the points of up to
 * `steps` steps, 8 points a step; a radius r takes about r * 0.71 + 1 steps.
 * One circle at a time: the slices' state is the kit's own. */
#define gfx_arc_begin(cx, cy, r) (gfx_x0 = (cx), gfx_y0 = (cy), gfx_n = (r), gfx_arc_begin_())
#define gfx_arc_more(steps) (gfx_n = (steps), gfx_arc_more_())
#define gfx_circle(cx, cy, r) (gfx_arc_begin(cx, cy, r), gfx_arc_more(255))
/* 5x7 font, 6 columns a character. Lower case prints as upper case; '`' is a
 * heart; anything outside ' '..'`' prints as '?'. s is in code memory. */
#define gfx_text(x, y, str, flags) (gfx_x0 = (x), gfx_y0 = (y), gfx_s = (str), gfx_n = (flags), gfx_text_())

/* Sine with 64 steps per turn, -127..127. */
int8_t gfx_sin(uint8_t a);
#define gfx_cos(a) gfx_sin((uint8_t)((a) + 16))

#endif
