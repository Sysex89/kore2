/*
 * kore2view: an on-screen KORE 2 that lights up the control you operate, so the
 * IO-bit -> button mapping in libkore2 can be checked by eye.
 *
 *   kore2view [--detach]                    live device (17cc:4712)
 *   kore2view --replay FILE [--speed X]     a `kore2ctl record` file, no device needed
 *   --fw-dir DIR                            where the LOAD dropdown looks for *.ihx
 *                                           (default: tools/fx2/build and firmware/build of
 *                                           this checkout: the tool images, then fw-B)
 *   --backup FILE|DIR                       the backup of U101 the safe-mode test and the rescue load from,
 *                                           or a directory to take the newest u101-*.bin from
 *                                           (default: the newest next to the app)
 *   --screenshot OUT.bmp [--after SECONDS]  save one frame and exit (for testing)
 *
 * The firmware column (live mode) can write the device's RAM through 0xA0, and
 * only after LOAD is clicked twice; see fw.h. Everything else only reads.
 */
#include "draw.h"
#include "fw.h"
#include "fwpanel.h"
#include "layout.h"
#include "source.h"
#include "ui.h"
#include "x11guard.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *a0)
{
    fprintf(stderr,
            "usage: %s [--detach] [--ids]\n"
            "       %s --replay FILE [--speed X] [--ids]\n"
            "       add --screenshot OUT.bmp [--after SECONDS] to save one frame and exit\n"
            "  --detach  detach snd-usb-caiaq while the device is open (live mode)\n"
            "  --ids     start with raw bit/knob/analog ids shown under each widget\n"
            "  --fw-dir DIR  firmware images for the LOAD dropdown (default tools/fx2/build and firmware/build)\n"
            "  --backup FILE the U101 backup SM and RESCUE load NI's firmware from (default: newest u101-*.bin here)\n",
            a0, a0);
}

static int is_dir(const char *p)
{
    SDL_PathInfo i;
    return SDL_GetPathInfo(p, &i) && i.type == SDL_PATHTYPE_DIRECTORY;
}

/* <tree>/build ("tools/fx2" or "firmware") relative to the executable (kore2view/kore2view
 * in the checkout), then to the working directory. Falls back to the first
 * for display. */
static void default_fw_dir(char *out, size_t cap, const char *tree)
{
    const char *base = SDL_GetBasePath();
    char c[3][600];
    snprintf(c[0], sizeof c[0], "%s../%s/build", base ? base : "./", tree);
    snprintf(c[1], sizeof c[1], "%s/build", tree);
    snprintf(c[2], sizeof c[2], "../%s/build", tree);
    for (int i = 0; i < 3; i++)
        if (is_dir(c[i])) {
            SDL_strlcpy(out, c[i], cap);
            return;
        }
    SDL_strlcpy(out, c[0], cap);
}

int main(int argc, char **argv)
{
    const char *replay = NULL, *shot = NULL, *fw_dir = NULL, *backup = NULL;
    double speed = 1.0, after = 3.0;
    int detach = 0;
    view_opts opts = {0};
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--detach")) detach = 1;
        else if (!strcmp(argv[i], "--ids")) opts.show_ids = 1;
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--speed") && i + 1 < argc) speed = atof(argv[++i]);
        else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--after") && i + 1 < argc) after = atof(argv[++i]);
        else if (!strcmp(argv[i], "--fw-dir") && i + 1 < argc) fw_dir = argv[++i];
        else if (!strcmp(argv[i], "--backup") && i + 1 < argc) backup = argv[++i];
        else { usage(argv[0]); return 1; }
    }
    if (speed <= 0) { usage(argv[0]); return 1; }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_Window *win = NULL;
    SDL_Renderer *ren = NULL;
    if (!SDL_CreateWindowAndRenderer("KORE 2 view", CANVAS_W, CANVAS_H, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &win, &ren)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }
    x11_guard_install(win); /* the bench makes input devices come and go */
    SDL_SetRenderLogicalPresentation(ren, CANVAS_W, CANVAS_H, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    int vsync = SDL_SetRenderVSync(ren, 1);

    layout_init();
    ui_state ui;
    ui_init(&ui);
    source *src = replay ? source_start_replay(replay, speed) : source_start_live(detach);
    if (!src) {
        fprintf(stderr, "cannot start the input thread\n");
        SDL_Quit();
        return 2;
    }
    opts.mode = replay ? "REPLAY" : "LIVE";

    char dir[600], dir2[600] = "";
    if (fw_dir)
        SDL_strlcpy(dir, fw_dir, sizeof dir);
    else {
        default_fw_dir(dir, sizeof dir, "tools/fx2");
        default_fw_dir(dir2, sizeof dir2, "firmware");
    }
    fw_worker *fw = fw_create();
    fw_set_source(fw, src);
    if (fw && backup)
        fw_set_backup(fw, backup);
    static fwpanel fwp;
    static fw_status fws;
    fwpanel_init(&fwp, dir, dir2, !replay && fw);

    int rc = 0, running = 1;
    Uint64 start = SDL_GetTicks(), last = start;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT)
                running = 0;
            else if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                SDL_ConvertEventToRenderCoordinates(ren, &e); /* window pixels -> letterboxed canvas */
                if (fw)
                    fwpanel_event(&fwp, fw, &e);
            }
            else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (e.key.key == SDLK_ESCAPE || e.key.key == SDLK_Q) running = 0;
                else if (e.key.key == SDLK_R) ui_reset_seen(&ui);
                else if (e.key.key == SDLK_I) opts.show_ids = !opts.show_ids;
            }
        }
        timed_event te[128];
        int n;
        while ((n = source_poll(src, te, 128)) > 0)
            for (int i = 0; i < n; i++)
                ui_apply(&ui, &te[i]);

        Uint64 now = SDL_GetTicks();
        ui_tick(&ui, (float)(now - last));
        last = now;

        char detail[160];
        opts.state = source_status(src, detail, sizeof detail);
        opts.detail = detail;
        opts.header_warn = 0;
        if (fw) {
            fw_seen seen = {opts.state == SRC_LIVE, source_bcd(src), ui.n_events, {0}, ui.down};
            memcpy(seen.kind, ui.n_kind, sizeof seen.kind);
            fw_observe_source(fw, &seen);
            fw_get(fw, &fws);
            /* the source still says "connected" while our image runs: say what is really going on */
            if (fws.dev == DEV_LOADED && fws.inputs) {
                snprintf(detail, sizeof detail, "%s runs from RAM and reports input; replug for stock", fws.dev_image);
                opts.header_warn = 1;
            } else if (fws.dev == DEV_LOADED) {
                snprintf(detail, sizeof detail, "%s runs from RAM: no input expected; replug for stock", fws.dev_image);
                opts.header_warn = 1;
            } else if (fws.dev == DEV_HELD) {
                snprintf(detail, sizeof detail, "8051 held after a failed load: unplug and replug the KORE 2");
                opts.header_warn = 2;
            }
            if (fws.prompt[0]) { /* the bench asks the person to do something */
                snprintf(detail, sizeof detail, "%s", fws.prompt);
                opts.header_warn = 1;
            }
            opts.leds = fws.led_show ? fws.led : NULL;
            opts.lcd = fws.lcd_show ? fws.lcd : NULL;
        }
        draw_frame(ren, &ui, &opts);
        fwpanel_draw(ren, &fwp, &fws);

        if (shot && (double)(now - start) / 1000.0 >= after) {
            SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
            if (s && SDL_SaveBMP(s, shot))
                fprintf(stderr, "saved %s\n", shot);
            else {
                fprintf(stderr, "screenshot failed: %s\n", SDL_GetError());
                rc = 3;
            }
            SDL_DestroySurface(s);
            running = 0;
        }
        SDL_RenderPresent(ren);
        if (!vsync)
            SDL_Delay(16);
    }
    fw_destroy(fw); /* waits for a load in progress: never leave one half done */
    source_stop(src);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
