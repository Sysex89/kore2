#ifndef DRAW_H
#define DRAW_H

#include "source.h"
#include "ui.h"
#include <SDL3/SDL.h>

typedef struct {
    int show_ids;     /* print the raw IO bit / knob / analog index under each widget */
    src_state state;  /* from the source */
    const char *detail;
    const char *mode; /* "LIVE" or "REPLAY" */
} view_opts;

void draw_frame(SDL_Renderer *r, const ui_state *u, const view_opts *o);

#endif
