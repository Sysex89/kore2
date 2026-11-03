#ifndef X11GUARD_H
#define X11GUARD_H

#include <SDL3/SDL.h>

/* Under X11, ignore XInput's BadDevice (see x11guard.c); does nothing elsewhere. */
void x11_guard_install(SDL_Window *win);

#endif
