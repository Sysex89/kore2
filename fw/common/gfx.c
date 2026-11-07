/*
 * The drawing kit (gfx.h), written for the 8051 under SDCC's small model:
 *
 *   - the arguments come in one shared block (gfx.h);
 *   - every drawing function is a leaf (it calls nothing, not even a library
 *     helper), so SDCC overlays their locals in one small area of the 128
 *     directly addressable bytes instead of giving each its own;
 *   - pixels are set by the PSET macro, inline, for the same reason;
 *   - text is written a column byte at a time, not a pixel at a time.
 */
#include "gfx.h"

__xdata uint8_t gfx_fb[GFX_PAGES * GFX_W];
__idata int16_t gfx_x0, gfx_y0, gfx_x1, gfx_y1;
__idata uint8_t gfx_n;
const __code char *__idata gfx_s;

static const __code uint8_t bit_of[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};

static const __code int8_t sine[64] = {
    0,    12,   25,   37,   49,   60,   71,   81,   90,   98,   106,  112,  117,  122,  125,  126,
    127,  126,  125,  122,  117,  112,  106,  98,   90,   81,   71,   60,   49,   37,   25,   12,
    0,    -12,  -25,  -37,  -49,  -60,  -71,  -81,  -90,  -98,  -106, -112, -117, -122, -125, -126,
    -127, -126, -125, -122, -117, -112, -106, -98,  -90,  -81,  -71,  -60,  -49,  -37,  -25,  -12,
};

/* ' ' to '`', five columns each, bit 0 the top row. */
static const __code uint8_t font[65][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* ! */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* " */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* # */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* $ */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* % */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* & */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* ' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* ( */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* ) */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* * */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* + */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* , */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* - */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* . */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* / */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 0 */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 1 */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* 2 */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 3 */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 4 */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* 5 */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 6 */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* 7 */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* 8 */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 9 */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* : */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* ; */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* < */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* = */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* > */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* ? */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* @ */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* A */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* B */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* C */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* D */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* E */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* F */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* G */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* H */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* I */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* J */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* K */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* L */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* M */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* N */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* O */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* P */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* Q */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* R */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* S */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* T */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* U */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* V */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* W */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* X */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* Y */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* Z */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* [ */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* \ */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* ] */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* ^ */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* _ */
    {0x0C, 0x1E, 0x3C, 0x1E, 0x0C}, /* ` drawn as a heart */
};

/* Each 4-bit value with every bit doubled, for the big font. */
static const __code uint8_t doubled[16] = {0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F,
                                           0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF};

/* x and y must be plain variables (evaluated more than once). */
#define PSET(x, y)                                                                                                     \
    do {                                                                                                               \
        if ((uint16_t)(x) < GFX_W && (uint16_t)(y) < GFX_H)                                                            \
            gfx_fb[(((uint8_t)(y) & 0x38) << 4) | (uint8_t)(x)] |= bit_of[(uint8_t)(y) & 7];                           \
    } while (0)

int8_t gfx_sin(uint8_t a) { return sine[a & 63]; }

void gfx_pset_(void) { PSET(gfx_x0, gfx_y0); }

void gfx_hline_(void)
{
    __xdata uint8_t *p;
    uint8_t m, n;
    int16_t x0 = gfx_x0, x1 = gfx_x1, t;
    if ((uint16_t)gfx_y0 >= GFX_H)
        return;
    if (x0 > x1) {
        t = x0;
        x0 = x1;
        x1 = t;
    }
    if (x1 < 0 || x0 >= GFX_W)
        return;
    if (x0 < 0)
        x0 = 0;
    if (x1 >= GFX_W)
        x1 = GFX_W - 1;
    p = gfx_fb + ((((uint8_t)gfx_y0 & 0x38) << 4) | (uint8_t)x0);
    m = bit_of[(uint8_t)gfx_y0 & 7];
    for (n = (uint8_t)(x1 - x0) + 1; n; n--)
        *p++ |= m;
}

/* The line's state between slices (gfx_line_more). */
static __xdata int16_t ln_x, ln_y, ln_x1, ln_y1, ln_dx, ln_dy, ln_err;
static __xdata int8_t ln_sx, ln_sy;

void gfx_line_begin_(void)
{
    ln_x = gfx_x0;
    ln_y = gfx_y0;
    ln_x1 = gfx_x1;
    ln_y1 = gfx_y1;
    ln_dx = gfx_x1 > gfx_x0 ? gfx_x1 - gfx_x0 : gfx_x0 - gfx_x1;
    ln_dy = gfx_y1 > gfx_y0 ? gfx_y0 - gfx_y1 : gfx_y1 - gfx_y0;
    ln_err = ln_dx + ln_dy;
    ln_sx = gfx_x0 < gfx_x1 ? 1 : -1;
    ln_sy = gfx_y0 < gfx_y1 ? 1 : -1;
}

uint8_t gfx_line_more_(void)
{
    int16_t x = ln_x, y = ln_y, x1 = ln_x1, y1 = ln_y1, dx = ln_dx, dy = ln_dy, err = ln_err, e2;
    int8_t sx = ln_sx, sy = ln_sy;
    uint8_t n = gfx_n, more = 1;
    while (n--) {
        PSET(x, y);
        if (x == x1 && y == y1) {
            more = 0;
            break;
        }
        e2 = err + err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
    ln_x = x;
    ln_y = y;
    ln_err = err;
    return more;
}

void gfx_rect_(void)
{
    __xdata uint8_t *p;
    uint8_t m, n, y, e, side;
    int16_t x0, x1, a, b, xs;
    /* the sides, rows y0 + 1 .. y1 - 1: one byte per page, its rows masked in */
    a = gfx_y0 + 1;
    b = gfx_y1 - 1;
    if (a < 0)
        a = 0;
    if (b >= GFX_H)
        b = GFX_H - 1;
    if (a <= b)
        for (side = 0; side < 2; side++) {
            xs = side ? gfx_x1 : gfx_x0;
            if ((uint16_t)xs >= GFX_W)
                continue;
            for (y = (uint8_t)a;; y = e + 1) {
                e = y | 7;
                if (e > (uint8_t)b)
                    e = (uint8_t)b;
                m = (uint8_t)(0xFF << (y & 7)) & (uint8_t)(0xFF >> (7 - (e & 7)));
                gfx_fb[((y & 0x38) << 4) | (uint8_t)xs] |= m;
                if (e == (uint8_t)b)
                    break;
            }
        }
    /* top and bottom, a byte a column (gfx_hline's loop, inline so this stays a leaf) */
    x0 = gfx_x0 < 0 ? 0 : gfx_x0;
    x1 = gfx_x1 >= GFX_W ? GFX_W - 1 : gfx_x1;
    if (x0 > x1)
        return;
    for (a = gfx_y0;; a = gfx_y1) {
        if ((uint16_t)a < GFX_H) {
            p = gfx_fb + ((((uint8_t)a & 0x38) << 4) | (uint8_t)x0);
            m = bit_of[(uint8_t)a & 7];
            for (n = (uint8_t)(x1 - x0) + 1; n; n--)
                *p++ |= m;
        }
        if (a == gfx_y1)
            break;
    }
}

void gfx_clear_(void)
{
    uint8_t page, row, keep, x, y, x0, y0, x1, y1;
    if (gfx_x1 < 0 || gfx_y1 < 0 || gfx_x0 >= GFX_W || gfx_y0 >= GFX_H || gfx_x0 > gfx_x1 || gfx_y0 > gfx_y1)
        return;
    x0 = gfx_x0 < 0 ? 0 : (uint8_t)gfx_x0;
    y0 = gfx_y0 < 0 ? 0 : (uint8_t)gfx_y0;
    x1 = gfx_x1 >= GFX_W ? GFX_W - 1 : (uint8_t)gfx_x1;
    y1 = gfx_y1 >= GFX_H ? GFX_H - 1 : (uint8_t)gfx_y1;
    for (page = y0 >> 3; page <= y1 >> 3; page++) {
        keep = 0;
        for (row = 0; row < 8; row++) {
            y = (page << 3) | row;
            if (y < y0 || y > y1)
                keep |= bit_of[row];
        }
        for (x = x0; x <= x1; x++)
            gfx_fb[(page << 7) | x] &= keep;
    }
}

/* The circle's state between slices (gfx_arc_more). */
static __xdata int16_t arc_cx, arc_cy, arc_x, arc_y, arc_err;

void gfx_arc_begin_(void)
{
    arc_cx = gfx_x0;
    arc_cy = gfx_y0;
    arc_x = gfx_n;
    arc_y = 0;
    arc_err = 1 - (int16_t)gfx_n;
}

uint8_t gfx_arc_more_(void)
{
    int16_t x = arc_x, y = arc_y, err = arc_err, cx = arc_cx, cy = arc_cy, px, py;
    uint8_t k, n = gfx_n;
    while (n-- && x >= y) {
        for (k = 0; k < 8; k++) { /* the eight octants */
            px = k & 4 ? y : x;
            py = k & 4 ? x : y;
            px = k & 1 ? cx - px : cx + px;
            py = k & 2 ? cy - py : cy + py;
            PSET(px, py);
        }
        y++;
        if (err < 0)
            err += y + y + 1;
        else {
            x--;
            err += (y - x) + (y - x) + 1;
        }
    }
    arc_x = x;
    arc_y = y;
    arc_err = err;
    return x >= y;
}

void gfx_text_(void)
{
    uint8_t i, g, c, sh, page, half, b, big = gfx_n & GFX_BIG;
    uint16_t w;
    int16_t cx, top;
    const __code uint8_t *glyph;
    if (gfx_y0 >= GFX_H || gfx_y0 <= -16)
        return;
    while ((c = (uint8_t)*gfx_s++) != 0) {
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        if (c < ' ' || c > '`')
            c = '?';
        c -= ' ';
        glyph = &font[0][0] + ((uint16_t)c << 2) + c; /* c * 5, without the library's multiply */
        for (i = 0; i < (big ? 10 : 5); i++) {
            cx = gfx_x0 + i;
            if ((uint16_t)cx >= GFX_W)
                continue;
            g = glyph[big ? i >> 1 : i];
            /* the column as one byte (two when big), bit 0 at row y */
            for (half = 0; half < (big ? 2 : 1); half++) {
                b = big ? doubled[half ? g >> 4 : g & 15] : g;
                top = gfx_y0 + (half ? 8 : 0);
                if (top < 0) { /* this byte starts above the screen */
                    sh = (uint8_t)-top;
                    if (sh < 8)
                        gfx_fb[(uint8_t)cx] |= b >> sh;
                    continue;
                }
                page = (uint8_t)top >> 3;
                sh = (uint8_t)top & 7;
                w = (uint16_t)b << sh;
                if (page < GFX_PAGES)
                    gfx_fb[(page << 7) | (uint8_t)cx] |= (uint8_t)w;
                if (page + 1 < GFX_PAGES)
                    gfx_fb[((page + 1) << 7) | (uint8_t)cx] |= (uint8_t)(w >> 8);
            }
        }
        gfx_x0 += big ? 12 : 6;
        if (gfx_n & GFX_ONE)
            break;
    }
}
