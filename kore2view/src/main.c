/*
 * kore2view: an on-screen KORE 2 that lights up the control you operate, so the
 * IO-bit -> button mapping in libkore2 can be checked by eye.
 *
 *   kore2view [--detach]                    live device (17cc:4712)
 *   kore2view --replay FILE [--speed X]     a `kore2ctl record` file, no device needed
 *   --screenshot OUT.bmp [--after SECONDS]  save one frame and exit (for testing)
 */
#include "draw.h"
#include "layout.h"
#include "source.h"
#include "ui.h"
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
            "  --ids     start with raw bit/knob/analog ids shown under each widget\n",
            a0, a0);
}

int main(int argc, char **argv)
{
    const char *replay = NULL, *shot = NULL;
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
        else { usage(argv[0]); return 1; }
    }
    if (speed <= 0) { usage(argv[0]); return 1; }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_Window *win = NULL;
    SDL_Renderer *ren = NULL;
    if (!SDL_CreateWindowAndRenderer("KORE 2 view", 1280, 780, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &win, &ren)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }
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

    int rc = 0, running = 1;
    Uint64 start = SDL_GetTicks(), last = start;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT)
                running = 0;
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

        char detail[128];
        opts.state = source_status(src, detail, sizeof detail);
        opts.detail = detail;
        draw_frame(ren, &ui, &opts);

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
    source_stop(src);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
