/*
 * The firmware column on the right of the window: a dropdown of RAM images,
 * LOAD (two clicks: the second within 4 s confirms) and PEEK buttons, the
 * running image's checklist, the last peek, the loader's log and SAVE LOG,
 * which writes the whole session to kore2view-log-<date>-<time>.txt next to
 * the app.
 */
#ifndef FWPANEL_H
#define FWPANEL_H

#include "fw.h"
#include <SDL3/SDL.h>

typedef struct {
    char dir[600], dir2[600]; /* fw-A's images, and fw-B's ("" if none) */
    int enabled; /* live mode only */
    fw_entry list[FW_MAX];
    int n, sel;
    int open;              /* dropdown list showing */
    Uint64 confirm_until;  /* LOAD armed until this tick */
    float mx, my;          /* mouse, canvas coordinates */
    char saved[240];       /* result of the last SAVE LOG */
    int saved_err;
    Uint64 saved_until;    /* shown until this tick */
} fwpanel;

void fwpanel_init(fwpanel *p, const char *dir, const char *dir2, int enabled);
/* Mouse events already converted to canvas coordinates. Returns 1 if used. */
int fwpanel_event(fwpanel *p, fw_worker *w, const SDL_Event *e);
void fwpanel_draw(SDL_Renderer *r, const fwpanel *p, const fw_status *s);

#endif
