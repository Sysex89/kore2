/* Keeps a vanished input device from killing kore2view under X11.
 *
 * When snd-usb-caiaq binds to a KORE 2 it registers an input device, the X
 * server adds it, and SDL (3.2's X11 pen code, X11_MaybeAddPenByDeviceID)
 * asks for its details with XIQueryDevice. The bench detaches caiaq soon after
 * a device appears (the clone after a load, stock after a replug), and if the
 * device is already gone when SDL's query reaches the server, the server
 * answers BadDevice. SDL installs no lasting X error handler, so Xlib's default
 * one prints the error and exits. SDL itself copes with the failed query (it
 * gets NULL and skips the device), so this handler drops XInput's BadDevice and
 * passes every other error to the handler that was there before.
 *
 * libX11 is reached through SDL's loader: SDL loaded it already, so this
 * returns the same copy and kore2view needs no X11 headers or link flags. */
#include "x11guard.h"

#include <stdio.h>
#include <string.h>

/* Xlib's XErrorEvent, as laid out in <X11/Xlib.h>. */
typedef struct {
    int type;
    void *display;
    unsigned long resourceid;
    unsigned long serial;
    unsigned char error_code;
    unsigned char request_code;
    unsigned char minor_code;
} x_error;

typedef int (*x_handler)(void *display, x_error *e);
typedef x_handler (*x_set_handler)(x_handler);
typedef int (*x_query_ext)(void *display, const char *name, int *opcode, int *event, int *error);

static x_handler prev;
static int xi_opcode, xi_first_error;
static int dropped;

static int guard(void *display, x_error *e)
{
    /* XI_BadDevice is XInput's error 0 */
    if (e->request_code == xi_opcode && e->error_code == xi_first_error) {
        if (!dropped++)
            fprintf(stderr, "x11: ignored BadDevice from XInput request %u (an input device left while SDL "
                            "queried it)\n", e->minor_code);
        return 0;
    }
    return prev ? prev(display, e) : 0;
}

void x11_guard_install(SDL_Window *win)
{
    const char *drv = SDL_GetCurrentVideoDriver();
    if (!drv || strcmp(drv, "x11"))
        return;
    void *display = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
    SDL_SharedObject *x11 = SDL_LoadObject("libX11.so.6");
    if (!display || !x11)
        return;
    x_set_handler set = (x_set_handler)SDL_LoadFunction(x11, "XSetErrorHandler");
    x_query_ext query = (x_query_ext)SDL_LoadFunction(x11, "XQueryExtension");
    int ev;
    if (!set || !query || !query(display, "XInputExtension", &xi_opcode, &ev, &xi_first_error) || xi_opcode <= 0)
        return; /* no XInput, so no XInput errors; the library stays loaded either way */
    prev = set(guard);
}
