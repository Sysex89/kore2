#ifndef DRAW_H
#define DRAW_H

#include "source.h"
#include "ui.h"
#include <SDL3/SDL.h>

typedef struct {
    Uint8 r, g, b;
} rgb;

/* Palette shared by every panel. */
static const rgb C_BG = {16, 18, 22}, C_PLATE = {32, 36, 44}, C_EDGE = {58, 64, 76};
static const rgb C_OFF = {58, 62, 72}, C_OFF_TXT = {175, 180, 190}, C_DIM = {110, 116, 128};
static const rgb C_LIT = {60, 255, 120}, C_LIT_TXT = {8, 20, 12}, C_SEEN = {70, 160, 100};
static const rgb C_TOUCH = {0, 200, 255}, C_TURN = {255, 190, 40}, C_RED = {255, 90, 90};
static const rgb C_KNOB = {78, 82, 94};

void draw_fill(SDL_Renderer *r, float x, float y, float w, float h, rgb c);
void draw_text(SDL_Renderer *r, float x, float y, rgb c, const char *s); /* 8 px debug font */

typedef struct {
    int show_ids;     /* print the raw IO bit / knob / analog index under each widget */
    src_state state;  /* from the source */
    const char *detail;
    const char *mode; /* "LIVE" or "REPLAY" */
    int header_warn;  /* detail overridden by the firmware panel: 1 amber, 2 red */
    const uint8_t *leds; /* 32 LED values the bench has just sent (the LED walk), drawn on their controls; or NULL */
    const uint8_t *lcd;  /* 1024 bytes the bench has just sent to the LCD (the test card), drawn in its place; or NULL */
} view_opts;

/* Draws everything except the firmware panel (fwpanel_draw, called after this). */
void draw_frame(SDL_Renderer *r, const ui_state *u, const view_opts *o);

#endif
