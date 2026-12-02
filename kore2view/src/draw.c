#include "draw.h"
#include "layout.h"
#include "kore2.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static void color(SDL_Renderer *r, rgb c) { SDL_SetRenderDrawColor(r, c.r, c.g, c.b, 255); }

static void fill_rect(SDL_Renderer *r, float x, float y, float w, float h, rgb c)
{
    color(r, c);
    SDL_FRect f = {x, y, w, h};
    SDL_RenderFillRect(r, &f);
}

static void fill_circle(SDL_Renderer *r, float cx, float cy, float rad, rgb c)
{
    enum { N = 40 };
    SDL_Vertex v[N + 2];
    int idx[N * 3];
    SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f};
    v[0] = (SDL_Vertex){{cx, cy}, fc, {0, 0}};
    for (int i = 0; i <= N; i++) {
        float a = (float)i * 2.0f * (float)M_PI / N;
        v[i + 1] = (SDL_Vertex){{cx + cosf(a) * rad, cy + sinf(a) * rad}, fc, {0, 0}};
    }
    for (int i = 0; i < N; i++) {
        idx[i * 3] = 0;
        idx[i * 3 + 1] = i + 1;
        idx[i * 3 + 2] = i + 2;
    }
    SDL_RenderGeometry(r, NULL, v, N + 2, idx, N * 3);
}

static void ring(SDL_Renderer *r, float cx, float cy, float rad, float thick, rgb c, rgb inner)
{
    fill_circle(r, cx, cy, rad, c);
    fill_circle(r, cx, cy, rad - thick, inner);
}

static void text(SDL_Renderer *r, float x, float y, rgb c, const char *s)
{
    color(r, c);
    SDL_RenderDebugText(r, x, y, s);
}

void draw_fill(SDL_Renderer *r, float x, float y, float w, float h, rgb c) { fill_rect(r, x, y, w, h, c); }
void draw_text(SDL_Renderer *r, float x, float y, rgb c, const char *s) { text(r, x, y, c, s); }

static void text_c(SDL_Renderer *r, float cx, float y, rgb c, const char *s)
{
    text(r, cx - (float)strlen(s) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE / 2.0f, y, c, s);
}

static void tick_mark(SDL_Renderer *r, float x, float y)
{
    fill_circle(r, x, y, 3.0f, C_SEEN); /* "this control has fired at least once" */
}

/* ---- widgets ---- */

static void draw_button(SDL_Renderer *r, const ui_state *u, const widget *w, int ids)
{
    int lit = (u->down >> w->id) & 1, seen = (u->seen >> w->id) & 1;
    char id[16];
    snprintf(id, sizeof id, "b%d.%d", w->id / 8, w->id % 8);
    float bw = (float)strlen(w->label) * 8.0f + 12.0f, bh = ids ? 30.0f : 20.0f;
    if (ids && (float)strlen(id) * 8.0f + 12.0f > bw)
        bw = (float)strlen(id) * 8.0f + 12.0f;
    float x = w->x - bw / 2, y = w->y - bh / 2;
    if (lit)
        fill_rect(r, x - 3, y - 3, bw + 6, bh + 6, (rgb){30, 120, 60}); /* glow */
    fill_rect(r, x, y, bw, bh, lit ? C_LIT : C_OFF);
    text_c(r, w->x, y + 6, lit ? C_LIT_TXT : C_OFF_TXT, w->label);
    if (ids) /* raw IO bit as byte.bit, second line inside the button so neighbours never collide */
        text_c(r, w->x, y + 17, lit ? C_LIT_TXT : C_DIM, id);
    if (seen)
        tick_mark(r, x + bw - 1, y + 1);
}

static void draw_knob(SDL_Renderer *r, const ui_state *u, const widget *w, int ids)
{
    int k = w->id, touched = (u->touch >> k) & 1;
    float rad = 24.0f;
    rgb edge = touched ? C_TOUCH : (u->knob_flash[k] > 0 ? C_TURN : C_EDGE);
    ring(r, w->x, w->y, rad + 3, 4.0f, edge, C_PLATE);
    fill_circle(r, w->x, w->y, rad - 2, touched ? (rgb){30, 90, 110} : C_KNOB);
    float a = u->knob_angle[k], dx = sinf(a), dy = -cosf(a);
    color(r, u->knob_flash[k] > 0 ? C_TURN : C_OFF_TXT);
    for (int o = -1; o <= 1; o++) /* three offset lines make a 3 px pointer */
        SDL_RenderLine(r, w->x + o, w->y, w->x + dx * (rad - 4) + o, w->y + dy * (rad - 4));
    text_c(r, w->x, w->y + rad + 8, touched ? C_TOUCH : C_OFF_TXT, w->label);
    if ((u->seen_touch | u->seen_knob) >> k & 1)
        tick_mark(r, w->x + rad, w->y - rad);
    if (ids) {
        char b[16];
        snprintf(b, sizeof b, "k%d", k);
        text_c(r, w->x, w->y + rad + 18, C_DIM, b);
    }
}

static void draw_wheel(SDL_Renderer *r, const ui_state *u, const widget *w)
{
    float rad = 70.0f;
    int moving = u->wheel_flash > 0;
    ring(r, w->x, w->y, rad + 5, 5.0f, moving ? C_TURN : C_EDGE, C_PLATE);
    fill_circle(r, w->x, w->y, rad - 1, C_KNOB);
    float a = u->wheel_angle, dx = sinf(a), dy = -cosf(a);
    color(r, moving ? C_TURN : C_OFF_TXT);
    for (int o = -1; o <= 1; o++)
        SDL_RenderLine(r, w->x + dx * 34 + o, w->y + dy * 34, w->x + dx * (rad - 6) + o, w->y + dy * (rad - 6));
    text_c(r, w->x, w->y - 4, C_OFF_TXT, w->label);
    if (moving)
        text_c(r, w->x, w->y + 8, C_TURN, u->wheel_dir > 0 ? "right >>" : "<< left");
    if (u->seen_wheel)
        tick_mark(r, w->x + rad * 0.72f, w->y - rad * 0.72f);
}

/* lcd: 128x64 pixels in the LCD's page layout (bit 0 of byte p*128+x is row
 * 8p), drawn dark on a lit panel at 1.25x; NULL draws the idle panel. */
static void draw_lcd(SDL_Renderer *r, const widget *w, const uint8_t *lcd)
{
    float bw = 176, bh = 88;
    fill_rect(r, w->x - bw / 2 - 5, w->y - bh / 2 - 5, bw + 10, bh + 10, C_EDGE);
    if (!lcd) {
        fill_rect(r, w->x - bw / 2, w->y - bh / 2, bw, bh, (rgb){24, 40, 34});
        text_c(r, w->x, w->y - 8, (rgb){90, 150, 120}, w->label);
        text_c(r, w->x, w->y + 6, C_DIM, "not driven");
        return;
    }
    const float s = 1.25f, x0 = w->x - 64 * s, y0 = w->y - 32 * s;
    fill_rect(r, w->x - bw / 2, w->y - bh / 2, bw, bh, (rgb){150, 190, 120});
    color(r, (rgb){20, 30, 20});
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 128; x++)
            if (lcd[(y >> 3) * 128 + x] >> (y & 7) & 1) {
                SDL_FRect px = {x0 + x * s, y0 + y * s, s, s};
                SDL_RenderFillRect(r, &px);
            }
}

static void draw_jack(SDL_Renderer *r, const ui_state *u, const widget *w, int ids)
{
    int foot = w->kind == W_FOOT, pedal = w->kind == W_PEDAL;
    int lit = foot && ui_foot_on(u, w->id);
    float rad = 18.0f;
    if (w->kind == W_JACK) {
        fill_rect(r, w->x - 26, w->y - 16, 52, 32, C_EDGE);
        fill_rect(r, w->x - 22, w->y - 12, 44, 24, (rgb){24, 26, 32});
        text_c(r, w->x, w->y + 26, C_DIM, w->label);
        return;
    }
    ring(r, w->x, w->y, rad + 3, 4.0f, lit ? C_LIT : C_EDGE, C_PLATE);
    fill_circle(r, w->x, w->y, rad - 2, lit ? C_LIT : (rgb){24, 26, 32});
    text_c(r, w->x, w->y + rad + 10, lit ? C_LIT : C_OFF_TXT, w->label);
    if (pedal) {
        float frac = (u->have_analog >> w->id & 1) ? (float)u->analog[w->id] / 4095.0f : 0.0f;
        frac = SDL_clamp(frac, 0.0f, 1.0f);
        fill_rect(r, w->x - 25, w->y + rad + 24, 50, 8, C_OFF);
        fill_rect(r, w->x - 25, w->y + rad + 24, 50 * frac, 8, C_TURN);
    }
    if ((foot && (u->seen_foot >> w->id & 1)))
        tick_mark(r, w->x + rad, w->y - rad);
    if (ids || pedal || foot) {
        char b[24];
        if (u->have_analog >> w->id & 1)
            snprintf(b, sizeof b, "a%d=%d", w->id, u->analog[w->id]);
        else
            snprintf(b, sizeof b, "a%d=-", w->id);
        text_c(r, w->x, w->y + rad + (pedal ? 38 : 24), C_DIM, b);
    }
}

/* ---- LEDs the bench lit (the LED walk) ---- */

/* An amber mark per lit LED on the control libkore2's tables say it belongs
 * to (FIRMWARE_NOTES 4.3, 5.4): a ring round a knob or the wheel, a bar over a
 * button or softkey, a frame round the LCD for the backlight. Brightness
 * follows the value (0..63). */
static rgb led_color(int v)
{
    float f = SDL_clamp((float)v / K2_LED_MAX, 0.0f, 1.0f);
    return (rgb){(Uint8)(60 + 195 * f), (Uint8)(40 + 150 * f), (Uint8)(10 + 30 * f)};
}

static void led_bar(SDL_Renderer *r, const widget *w, rgb c)
{
    float bw = (float)strlen(w->label) * 8.0f + 18.0f;
    fill_rect(r, w->x - bw / 2, w->y - 22, bw, 6, c);
}

static void draw_leds(SDL_Renderer *r, const uint8_t *led)
{
    for (int i = 0; i < K2_NUM_LEDS; i++) {
        if (!led[i])
            continue;
        rgb c = led_color(led[i]);
        const widget *w = NULL;
        for (int k = 0; k < K2_NUM_KNOBS; k++) {
            if (k2_ring_led[k] == i && (w = layout_find(W_KNOB, k)))
                ring(r, w->x, w->y, 36, 6, c, C_PLATE);
            if (k2_softkey_led[k] == i)
                for (int b = 16; b < 24; b++) /* softkey IO bit 16+j has LED 4 0 12 8 11 15 3 7 (5.4) */
                    if ((const uint8_t[]){4, 0, 12, 8, 11, 15, 3, 7}[b - 16] == i && (w = layout_button(b)))
                        led_bar(r, w, c);
        }
        if (i == K2_LED_BACKLIGHT && (w = layout_find(W_LCD, 0))) {
            fill_rect(r, w->x - 96, w->y - 52, 192, 6, c);
            fill_rect(r, w->x - 96, w->y + 46, 192, 6, c);
        } else if (i == 25 && (w = layout_find(W_WHEEL, 0)))
            ring(r, w->x, w->y, 86, 7, c, C_PLATE);
        else
            for (int b = 0; b < 16; b++)
                if (k2_button_led[b] == i && (w = layout_button(b)))
                    led_bar(r, w, c);
    }
}

/* ---- panels ---- */

static void draw_log(SDL_Renderer *r, const ui_state *u)
{
    float x = 1046, y = 44, w = 214, h = 536;
    fill_rect(r, x, y, w, h, C_PLATE);
    text(r, x + 8, y + 8, C_OFF_TXT, "EVENT LOG");
    text(r, x + 8, y + 20, C_DIM, "(raw IO bit -> widget)");
    for (int i = 0; i < u->log_n; i++) {
        rgb c = C_DIM;
        switch (u->log[i].kind) {
        case LOG_PRESS: c = C_LIT; break;
        case LOG_RELEASE: c = C_DIM; break;
        case LOG_INFO: c = C_TURN; break;
        case LOG_UNMAPPED: c = C_RED; break;
        }
        text(r, x + 8, y + 40 + (float)i * 11, c, u->log[i].text);
    }
}

static void draw_header(SDL_Renderer *r, const ui_state *u, const view_opts *o)
{
    char b[200];
    rgb sc = o->state == SRC_LIVE ? C_LIT : (o->state == SRC_ERROR ? C_RED : C_TURN);
    if (o->header_warn)
        sc = o->header_warn == 2 ? C_RED : C_TURN;
    snprintf(b, sizeof b, "KORE 2 VIEW  [%s]  %s", o->mode, o->detail);
    text(r, 20, 12, sc, b);
    snprintf(b, sizeof b, "seen: buttons %d/%d   touch %d/8   knobs %d/8   wheel %s   |   events %ld   unmapped %ld",
             ui_seen_count_buttons(u), layout_count(W_BUTTON), ui_seen_count_touch(u), ui_seen_count_knobs(u),
             u->seen_wheel ? "yes" : "no", u->n_events, u->n_unmapped);
    text(r, 20, 26, C_OFF_TXT, b);
}

static void panel(SDL_Renderer *r, plate_rect p, const char *title)
{
    fill_rect(r, p.x - 2, p.y - 2, p.w + 4, p.h + 4, C_EDGE);
    fill_rect(r, p.x, p.y, p.w, p.h, C_PLATE);
    text(r, p.x + 8, p.y + 6, C_DIM, title);
}

void draw_frame(SDL_Renderer *r, const ui_state *u, const view_opts *o)
{
    color(r, C_BG);
    SDL_RenderClear(r);
    draw_header(r, u, o);

    panel(r, layout_front_plate(), "FRONT PLATE (after front.jpg)");
    panel(r, layout_back_plate(), "REAR PLATE (after back.jpg; USB and MIDI are not observed by this tool)");

    int n;
    const widget *w = layout_widgets(&n);
    for (int i = 0; i < n; i++) {
        switch (w[i].kind) {
        case W_BUTTON:
        case W_SOFTKEY: draw_button(r, u, &w[i], o->show_ids); break;
        case W_KNOB: draw_knob(r, u, &w[i], o->show_ids); break;
        case W_WHEEL: draw_wheel(r, u, &w[i]); break;
        case W_LCD: draw_lcd(r, &w[i], o->lcd); break;
        case W_FOOT:
        case W_PEDAL:
        case W_JACK: draw_jack(r, u, &w[i], o->show_ids); break;
        }
    }
    if (o->leds) { /* drawn first under the widgets would hide them; redraw the knobs and wheel on top */
        draw_leds(r, o->leds);
        for (int i = 0; i < n; i++)
            if (w[i].kind == W_KNOB)
                draw_knob(r, u, &w[i], o->show_ids);
            else if (w[i].kind == W_WHEEL)
                draw_wheel(r, u, &w[i]);
    }
    draw_log(r, u);
    text(r, 20, CANVAS_H - 20, C_DIM, "Esc/Q quit   R reset 'seen' ticks   I toggle raw ids   green = down, cyan ring = touched, amber = turning, dot = seen   |   firmware: click LOAD twice");
}
