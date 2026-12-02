/*
 * The firmware bench's loop and its text report (cli.h).
 */
#include "cli.h"
#include "ui.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define NOTE_EVERY_MS 1000 /* a running check's note is printed again at most this often */

/* ---- desktop notifications ---- */

/* One notification for the whole run, replaced in place: what the person is
 * asked to do now. persist: it stays until replaced; otherwise it expires. */
static void notify(const char *body, int persist, const char *image)
{
    static unsigned id;
    char rid[32], tmo[32], hint[700];
    const char *av[12];
    int a = 0;
    av[a++] = "notify-send";
    av[a++] = "--app-name=kore2bench";
    av[a++] = "--print-id";
    if (id) {
        snprintf(rid, sizeof rid, "--replace-id=%u", id);
        av[a++] = rid;
    }
    snprintf(tmo, sizeof tmo, "--expire-time=%d", persist ? 0 : 4000);
    av[a++] = tmo;
    if (image) {
        snprintf(hint, sizeof hint, "string:image-path:%s", image);
        av[a++] = "--hint";
        av[a++] = hint;
    }
    av[a++] = "KORE 2 bench";
    av[a++] = body;
    av[a] = NULL;
    int fd[2];
    if (pipe(fd))
        return;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) { /* only async-signal-safe calls between fork and exec */
        dup2(fd[1], 1);
        close(fd[0]);
        close(fd[1]);
        execvp(av[0], (char *const *)av);
        _exit(127);
    }
    close(fd[1]);
    if (pid > 0) {
        char b[32];
        ssize_t n = read(fd[0], b, sizeof b - 1);
        if (n > 0) {
            b[n] = 0;
            unsigned v = (unsigned)strtoul(b, NULL, 10);
            if (v)
                id = v;
        }
        waitpid(pid, NULL, 0);
    }
    close(fd[0]);
}

/* The picture as a BMP at 4x, for the notification to show. NULL if it
 * cannot be written. */
static const char *lcd_bmp(const uint8_t *fb)
{
    static char path[600];
    const char *dir = getenv("XDG_RUNTIME_DIR");
    snprintf(path, sizeof path, "%s/kore2bench-lcd.bmp", dir && dir[0] ? dir : "/tmp");
    SDL_Surface *s = SDL_CreateSurface(K2_LCD_W * 4, 64 * 4, SDL_PIXELFORMAT_XRGB8888);
    if (!s)
        return NULL;
    for (int y = 0; y < s->h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
        for (int x = 0; x < s->w; x++) {
            int px = x / 4, py = y / 4;
            row[x] = (fb[(py >> 3) * K2_LCD_W + px] >> (py & 7)) & 1 ? 0xFFFFFFu : 0x202830u;
        }
    }
    int ok = SDL_SaveBMP(s, path);
    SDL_DestroySurface(s);
    return ok ? path : NULL;
}

/* ---- the report ---- */

void cli_print_lcd(const uint8_t *fb)
{
    char edge[K2_LCD_W + 3];
    memset(edge, '-', sizeof edge - 1);
    edge[0] = edge[K2_LCD_W + 1] = '+';
    edge[K2_LCD_W + 2] = 0;
    printf("%s\n", edge);
    for (int r = 0; r < 32; r++) {
        char line[K2_LCD_W + 1];
        for (int x = 0; x < K2_LCD_W; x++) {
            int y = 2 * r, t = (fb[(y >> 3) * K2_LCD_W + x] >> (y & 7)) & 1,
                b = (fb[((y + 1) >> 3) * K2_LCD_W + x] >> ((y + 1) & 7)) & 1;
            line[x] = t && b ? ':' : t ? '\'' : b ? '.' : ' ';
        }
        line[K2_LCD_W] = 0;
        printf("|%s|\n", line);
    }
    printf("%s\n", edge);
}

static const char *const tag[] = {"[    ]", "[ .. ]", "[PASS]", "[FAIL]", "[skip]"};

int cli_print_checks(const fw_status *st)
{
    int bad = 0;
    printf("checks: %s\n", st->title);
    for (int i = 0; i < st->n_check; i++) {
        printf("  %s %-26s %s\n", tag[st->check[i].st], st->check[i].name, st->check[i].note);
        bad += st->check[i].st == CK_FAIL;
    }
    return bad;
}

typedef struct {
    char title[100];
    int n;
    int ck[FW_CHECKS]; /* ck_state, -1 before the first print */
    char note[FW_CHECKS][48];
    Uint64 note_at[FW_CHECKS];
    int lcd_show;
    uint8_t lcd[1024];
    int dev; /* dev_ram, -1 before the first print */
    char dev_image[64];
    char asked[200]; /* the request to the person now, "" if none */
} reporter;

/* A running check's note that asks the person to do something (a replug, a
 * press). */
static int note_asks(const char *note)
{
    static const char *const words[] = {"replug", "unplug", "press", "PLAY"};
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        if (strstr(note, words[i]))
            return 1;
    return 0;
}

static void report(reporter *r, const cli_opts *o, const fw_status *st, Uint64 ms)
{
    double t = (double)ms / 1000.0;
    if (strcmp(r->title, st->title) || r->n != st->n_check) {
        SDL_strlcpy(r->title, st->title, sizeof r->title);
        r->n = st->n_check;
        for (int i = 0; i < FW_CHECKS; i++)
            r->ck[i] = -1;
        if (st->title[0])
            printf("%7.1f == %s\n", t, st->title);
    }
    for (int i = 0; i < st->n_check; i++) {
        const fw_check *c = &st->check[i];
        int changed = r->ck[i] != (int)c->st,
            renote = !changed && strcmp(r->note[i], c->note) && ms - r->note_at[i] >= NOTE_EVERY_MS;
        if (!changed && !renote)
            continue;
        if (r->ck[i] >= 0 || c->st != CK_WAIT) /* the list itself is printed at the end */
            printf("%7.1f %s %s%s%s\n", t, tag[c->st], c->name, c->note[0] ? ": " : "", c->note);
        r->ck[i] = (int)c->st;
        SDL_strlcpy(r->note[i], c->note, sizeof r->note[i]);
        r->note_at[i] = ms;
    }
    if ((int)st->dev != r->dev || strcmp(r->dev_image, st->dev_image)) {
        r->dev = (int)st->dev;
        SDL_strlcpy(r->dev_image, st->dev_image, sizeof r->dev_image);
        if (st->dev == DEV_LOADED)
            printf("%7.1f device: %s runs from RAM (a replug restores the EEPROM's firmware)\n", t, st->dev_image);
        else if (st->dev == DEV_HELD)
            printf("%7.1f device: 8051 HELD after a failed load: unplug and replug the KORE 2\n", t);
        else
            printf("%7.1f device: as plugged in (the EEPROM's firmware)\n", t);
    }
    if (st->lcd_show && (!r->lcd_show || memcmp(r->lcd, st->lcd, sizeof r->lcd))) {
        memcpy(r->lcd, st->lcd, sizeof r->lcd);
        printf("%7.1f the picture sent to the display, as the window would draw it:\n", t);
        cli_print_lcd(st->lcd);
    }
    int lcd_new = st->lcd_show && !r->lcd_show;
    r->lcd_show = st->lcd_show;
    /* What the person is asked to do now: the prompt; else, once the worker is
     * idle and only watches for the person (the replug), that check's note.
     * While a job runs, notes like "PLAY = yes" only echo its prompt. */
    char ask[200] = "";
    if (st->prompt[0])
        SDL_strlcpy(ask, st->prompt, sizeof ask);
    else if (!st->busy)
        for (int i = 0; i < st->n_check && !ask[0]; i++)
            if (st->check[i].st == CK_RUN && note_asks(st->check[i].note))
                snprintf(ask, sizeof ask, "%s: %s", st->check[i].name, st->check[i].note);
    if (strcmp(ask, r->asked) || lcd_new) {
        if (ask[0])
            printf("%7.1f >>> %s\n", t, ask);
        if (o->notify && (ask[0] || r->asked[0]))
            notify(ask[0] ? ask : "Nothing to do on the KORE 2 now", ask[0] != 0,
                   ask[0] && st->lcd_show ? lcd_bmp(st->lcd) : NULL);
        SDL_strlcpy(r->asked, ask, sizeof r->asked);
    }
    fflush(stdout);
}

int cli_loop(fw_worker *fw, source *src, const cli_opts *o, fw_status *st, cli_hook hook, void *ctx)
{
    static ui_state ui;
    static reporter r;
    ui_init(&ui);
    memset(&r, 0, sizeof r);
    r.dev = -1;
    Uint64 start = SDL_GetTicks(), last = start;
    int done = 0;
    while (!(o->stop && *o->stop)) {
        timed_event te[128];
        int k;
        while ((k = source_poll(src, te, 128)) > 0)
            for (int i = 0; i < k; i++)
                ui_apply(&ui, &te[i]);
        Uint64 now = SDL_GetTicks();
        ui_tick(&ui, (float)(now - last));
        last = now;
        char detail[160];
        fw_seen seen = {source_status(src, detail, sizeof detail) == SRC_LIVE, source_bcd(src), ui.n_events, {0},
                        ui.down};
        memcpy(seen.kind, ui.n_kind, sizeof seen.kind);
        fw_observe_source(fw, &seen);
        fw_get(fw, st);
        report(&r, o, st, now - start);
        int pending = hook ? hook(ctx, st, src) : 0;
        done = !st->busy && st->n_check > 0 && !pending;
        for (int i = 0; i < st->n_check && done; i++)
            done = st->check[i].st != CK_WAIT && st->check[i].st != CK_RUN;
        if (done || (o->timeout_ms && now - start >= o->timeout_ms))
            break;
        SDL_Delay(16);
    }
    if (o->notify) {
        int pass = 0, fail = 0;
        for (int i = 0; i < st->n_check; i++) {
            pass += st->check[i].st == CK_PASS;
            fail += st->check[i].st == CK_FAIL;
        }
        char b[160];
        snprintf(b, sizeof b, "%.100s: %d passed, %d failed%s", st->title[0] ? st->title : "bench", pass, fail,
                 done ? "" : ", stopped with checks open");
        notify(b, 0, NULL);
    }
    return done;
}
