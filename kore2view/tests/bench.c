/*
 * kore2view's firmware bench (src/fw.c) run headless against the fake KORE 2
 * (fake_dev.h, fake_usb.c): the same worker, live view (src/source.c) and
 * event state (src/ui.c) as the app, with a scripted person in place of the
 * tester. The person answers from what the model shows, not blindly: PLAY for
 * the LED walk only if every LED the screen showed is the one lit, for the
 * splash only if the display is on, lit, and moving, for the host picture only
 * if the display holds it pixel for pixel. Then the controls, the replug, and
 * a button on stock.
 *
 *   bench_m<N> [--no-cable] [--stop] [--no-driver] [--fw-dir DIR] [--log FILE]
 *     --no-cable  no cable from MIDI OUT to MIDI IN (M6's loop is skipped)
 *     --stop      answer STOP to every question (those checks must fail)
 *     --no-driver fw-B only: the OS has no MIDI class driver (that check must fail)
 *     --cypress-ids SM only: the chip's own device shows 04b4:8613, not the EEPROM header's IDs
 *     --no-backup   SM only: no backup file to load from (the rescue checks are skipped)
 *     --fidget    B2 only: the person presses a button while asked to keep off (that check must fail,
 *                 as events with nobody at it)
 *     --fidget-early  the same, 100 ms into it, while the bench still waits for an echo of its note
 *                 (as a knob did on the unit, 2026-11-17): still not an echo
 *     --rescue      SM build only: no image; the KORE 2 starts with JP2's cap off as the bare chip, and the
 *                   bench's rescue entry loads v8 from the backup through it; the person puts the cap back at
 *                   the replug (notes 10.26)
 *     --bus-needs-cap  with --rescue: the cap carries the I2C pull-up, so the panel check must fail
 *     --autoload    fw-B build: the dropdown's loader entry (B5). The bench loads nothing; a thread runs
 *                   kore2-midi's core (midi/loader/autoload.c) with the same image against the fake, as the
 *                   installed loader would, and the person replugs when asked
 *     --no-loader   with --autoload: no loader runs, so "Loads by itself" must fail and the rest be skipped
 *     --stale-loader  with --autoload: the loader's image differs in one byte, so "RAM = the image" must fail
 *
 * Exit 0 if every check ends as expected: PASS, except the loop without the
 * cable (SKIP) and the questions with --stop (FAIL).
 *
 * Built with SAFEMODE (bench_sm) the image is fw/build/safemode.ihx. The
 * bench program writes the fake's U101 to a file first, as the EE image's
 * check would have saved it, and gives that to the worker as the backup; the
 * person presses a button when the firmware loaded from it runs, and replugs
 * at the end.
 *
 * Built with FWB (bench_b<N>) the image is fw-B's midi/build/b<N>.ihx: the
 * fake's class driver binds to the device, and at the end no reply of the
 * device may have gone to that driver instead of the bench. For B0 and B1
 * the person only replugs; for B2 the person keeps off the panel while asked
 * to, and then works the controls once the live view has the device, which
 * it reads as USB-MIDI.
 */
#include "../src/fw.h"
#include "../src/layout.h"
#include "../src/source.h"
#include "../src/ui.h"
#include "fake_dev.h"
#include "../../midi/loader/autoload.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IO_PLAY 14
#define IO_STOP 15
#define IO_ANY 2 /* a button that is neither, for the controls and stock's press */
#define IO_S1 19

#if defined(FWB) && FWB >= 4
extern const uint8_t screen_font[65][5]; /* midi/common/screen.c's, in the fake's clone */
/* 1 if the big text at column 0 of pages p and p + 1 of a frame (page
 * layout, 128 bytes a page) reads s, spaces included. */
static int big_text_is(const uint8_t *fb, int p, const char *s)
{
    for (int i = 0; s[i]; i++) {
        const uint8_t *g = screen_font[(s[i] < ' ' || s[i] > '`') ? '?' - ' ' : s[i] - ' '];
        for (int k = 0; k < 5; k++) {
            uint8_t top = 0, bot = 0;
            for (int b = 0; b < 4; b++) {
                top |= (uint8_t)(((g[k] >> b) & 1) * (3 << (2 * b)));
                bot |= (uint8_t)(((g[k] >> (b + 4)) & 1) * (3 << (2 * b)));
            }
            int x = 12 * i + 2 * k;
            if (fb[p * 128 + x] != top || fb[p * 128 + x + 1] != top || fb[(p + 1) * 128 + x] != bot ||
                fb[(p + 1) * 128 + x + 1] != bot)
                return 0;
        }
    }
    return 1;
}
#else
static int big_text_is(const uint8_t *fb, int p, const char *s)
{
    (void)fb, (void)p, (void)s;
    return 0;
}
#endif
#define RUN_MS (8 * 60 * 1000)

/* ---- presses spread over frames, so the live view sees them down ---- */

typedef struct {
    Uint64 at;
    int kind, a, b; /* 0 button(a, b=down), 1 touch(a, b=on), 2 knob(a, b deg), 3 wheel(a), 4 replug */
} act;
static act queue[32];
static int queued;

static void later(Uint64 ms, int kind, int a, int b)
{
    if (queued < (int)(sizeof queue / sizeof queue[0]))
        queue[queued++] = (act){SDL_GetTicks() + ms, kind, a, b};
}

static void run_queue(void)
{
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < queued;) {
        if (queue[i].at > now) {
            i++;
            continue;
        }
        act a = queue[i];
        queue[i] = queue[--queued];
        switch (a.kind) {
        case 0: fdev_button(a.a, a.b); break;
        case 1: fdev_touch(a.a, a.b); break;
        case 2: fdev_knob_turn(a.a, a.b); break;
        case 3: fdev_wheel(a.a); break;
        case 4: fdev_replug(); break;
        }
    }
}

static void press(Uint64 after, int bit)
{
    later(after, 0, bit, 1);
    later(after + 250, 0, bit, 0); /* longer than libkore2's release debounce */
}

/* ---- the person ---- */

typedef struct {
    int stop;                 /* answer STOP to everything */
    int fidget;               /* B2: press a button while asked to keep hands off: 1 at 800 ms, 2 at 100 ms */
    char prompt[120];         /* the one being handled */
    Uint64 since;             /* when it appeared */
    int step;                 /* how far its handling got */
    int walk_seen, walk_bad;  /* LED walk: prompts compared, mismatches */
    uint8_t lcd_a[1024];      /* the splash, first look */
    int replugged;
    Uint64 stock_press_at;
    char said[8][120];        /* what the person decided, and why */
    int n_said;
} person;

static void say(person *p, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char b[120];
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    printf("person: %s\n", b);
    if (p->n_said < 8)
        SDL_strlcpy(p->said[p->n_said++], b, sizeof p->said[0]);
}

static int lit_pixels(const uint8_t *fb)
{
    int n = 0;
    for (int i = 0; i < 1024; i++)
        for (uint8_t b = fb[i]; b; b &= (uint8_t)(b - 1))
            n++;
    return n;
}

static int named(const fw_status *st, const char *name)
{
    for (int i = 0; i < st->n_check; i++)
        if (!strcmp(st->check[i].name, name))
            return i;
    return -1;
}

static void person_step(person *p, const fw_status *st, source *src)
{
    Uint64 now = SDL_GetTicks();
    if (strcmp(st->prompt, p->prompt)) {
        SDL_strlcpy(p->prompt, st->prompt, sizeof p->prompt);
        p->since = now;
        p->step = 0;
    }
    Uint64 age = now - p->since;
    uint8_t leds[32], lcd[1024];
    if (!strncmp(p->prompt, "LED walk", 8)) {
        if (p->step == 0 && age >= 150 && st->led_show) { /* the 0c has gone out by then */
            fdev_leds(leds);
            p->walk_seen++;
            if (memcmp(leds, st->led, sizeof leds)) {
                p->walk_bad++;
                printf("person: %s: the panel differs\n", p->prompt);
            }
            p->step = 1;
        }
    } else if (!strncmp(p->prompt, "Did every LED light", 19)) {
        if (p->step == 0 && age >= 400) {
            char why[80];
            snprintf(why, sizeof why, "%d of 33 walk steps compared, %d differed", p->walk_seen, p->walk_bad);
            say(p, "LEDs: %s (%s)", p->walk_seen == 33 && !p->walk_bad && !p->stop ? "PLAY" : "STOP", why);
            press(0, p->walk_seen == 33 && !p->walk_bad && !p->stop ? IO_PLAY : IO_STOP);
            p->step = 1;
        }
    } else if (!strncmp(p->prompt, "Does the display show moving", 28)) {
        if (p->step == 0 && age >= 300) {
            fdev_lcd(p->lcd_a);
            p->step = 1;
        } else if (p->step == 1 && age >= 1300) {
            int on = fdev_lcd(lcd);
            fdev_leds(leds);
            int moving = memcmp(lcd, p->lcd_a, sizeof lcd) != 0, px = lit_pixels(lcd);
            char why[100];
            snprintf(why, sizeof why, "display %s, backlight %u, %d pixels lit, %s", on ? "on" : "OFF", leds[30], px,
                     moving ? "moving" : "NOT moving");
            int yes = on && leds[30] && px > 50 && moving;
            say(p, "splash: %s (%s)", yes && !p->stop ? "PLAY" : "STOP", why);
            press(0, yes && !p->stop ? IO_PLAY : IO_STOP);
            p->step = 2;
        }
    } else if (!strncmp(p->prompt, "Does the display show the picture", 33)) {
        if (p->step == 0 && age >= 300 && st->lcd_show) {
            int on = fdev_lcd(lcd), diff = 0;
            for (int i = 0; i < 1024; i++)
                diff += lcd[i] != st->lcd[i];
            char why[100];
            snprintf(why, sizeof why, "display %s, %d of 1024 bytes differ from the screen's", on ? "on" : "OFF", diff);
            int yes = on && !diff;
            say(p, "picture: %s (%s)", yes && !p->stop ? "PLAY" : "STOP", why);
            press(0, yes && !p->stop ? IO_PLAY : IO_STOP);
            p->step = 1;
        }
    } else if (!strncmp(p->prompt, "Press S1 and let go", 19)) {
        /* B4: S1, then the display read back with the firmware's own font */
        if (p->step == 0 && age >= 300) {
            press(0, IO_S1);
            p->step = 1;
        } else if (p->step == 1 && age >= 1500) {
            int on = fdev_lcd(lcd), s1 = big_text_is(lcd, 0, "S1  ");
            say(p, "the view: %s (display %s, %s)", on && s1 && !p->stop ? "PLAY" : "STOP", on ? "on" : "OFF",
                s1 ? "S1 in big letters" : "no S1");
            press(0, on && s1 && !p->stop ? IO_PLAY : IO_STOP);
            p->step = 2;
        }
    } else if (!strncmp(p->prompt, "Hands off the KORE 2", 20)) {
        /* B2 listens to the Controls port; the live view is held, so nothing here shows the press */
        if (p->fidget && p->step == 0 && age >= (p->fidget == 2 ? 100 : 800)) {
            say(p, "asked to keep off, and pressing a button all the same");
            press(0, IO_ANY);
            p->step = 1;
        }
    } else if (!strncmp(p->prompt, "The backup's firmware runs from RAM", 35)) {
        /* SM: stock's firmware was loaded from the backup; press once the live view has it */
        if (source_bcd(src) != 0x0008)
            p->since = now;
        else if (age >= 400 + 2000 * (Uint64)p->step) {
            int play = strstr(p->prompt, "PLAY") != NULL; /* the rescue asks for PLAY alone */
            if (!p->step)
                say(p, play ? "the backup's firmware runs: PLAY" : "the backup's firmware runs: a button");
            press(0, play ? IO_PLAY : IO_ANY);
            p->step++;
        }
    } else if (!strncmp(p->prompt, "Unplug the KORE 2 and plug it in", 32)) {
        /* B5: the loader must do the rest */
        if (p->step == 0 && age >= 300) {
            say(p, "unplug the KORE 2 and plug it in");
            later(0, 4, 0, 0);
            p->step = 1;
        }
    } else if (!strncmp(p->prompt, "On the KORE 2: press a button", 29)) {
        /* In M3 this comes straight after the peek, which restarts the clone:
         * wait until the live view has it again, and try again every 3 s for
         * as long as the bench keeps asking, as a person would. */
        if ((source_bcd(src) >> 8) != 0xA0 && (source_bcd(src) >> 8) != 0xB0) /* fw-B from B2 on, over MIDI */
            p->since = now;
        else if (age >= 500 + 3000 * (Uint64)p->step) {
            if (!p->step)
                say(p, "controls: a button, a touch on knob 1, knob 1 a quarter turn, the wheel 3 clicks");
            press(0, IO_ANY);
            later(600, 1, 0, 1);
            later(900, 1, 0, 0);
            later(1200, 2, 0, 90);
            later(1700, 3, 3, 0);
            p->step++;
        }
    }
    /* the replug: once nothing but it is left to do */
    int r = named(st, "Replug: stock is back"), capon = 0;
    if (r < 0 && (r = named(st, "Cap on, replug: stock")) >= 0)
        capon = 1;
    if (r >= 0 && st->check[r].st == CK_RUN && !st->busy && !st->prompt[0] && !queued) {
        int open = 0;
        for (int i = 0; i < st->n_check; i++)
            open += i != r && (st->check[i].st == CK_WAIT || st->check[i].st == CK_RUN);
        if (!open && !p->replugged) {
            say(p, capon ? "unplug the KORE 2, put JP2's cap back on, plug it in" : "replug the KORE 2");
            if (capon)
                fdev_jumper(1); /* counts at the plug-in */
            later(200, 4, 0, 0);
            p->replugged = 1;
        } else if (p->replugged && source_bcd(src) == 0x0008 && now >= p->stock_press_at) {
            press(300, IO_ANY); /* again every 2 s, until the bench has seen it */
            p->stock_press_at = now + 2000;
        }
    }
}

/* ---- B5: kore2-midi's core, polled as the installed loader polls it ---- */

typedef struct {
    kal k;
    SDL_AtomicInt quit;
} loader;

static void loader_log(void *user, const char *line)
{
    (void)user;
    printf("loader: %s\n", line);
}

/* The image from the file, as midi/loader builds it in; stale changes one
 * byte of its code, as an older build of the loader would differ. */
static int loader_start(loader *ld, const char *path, int stale)
{
    static char text[200000];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f)
        fclose(f);
    char err[240];
    ld->k.cb.log = loader_log;
    const char *base = strrchr(path, '/');
    if (!n || kal_init(&ld->k, base ? base + 1 : path, text, n, err, sizeof err)) {
        fprintf(stderr, "loader: %s\n", n ? err : "cannot read the image");
        return -1;
    }
    if (stale)
        ld->k.im.data[ld->k.im.hi / 2] ^= 0x01;
    return 0;
}

static int loader_main(void *arg)
{
    loader *ld = arg;
    while (!SDL_GetAtomicInt(&ld->quit)) {
        kal_result r = kal_poll(&ld->k, SDL_GetTicks());
        SDL_Delay(r == KAL_LOADED ? 100 : 250);
    }
    return 0;
}

/* ---- main ---- */

static int expected(const char *name, int cable, int stop, int no_driver, int no_backup, int fidget, int rescue,
                    int bus_needs_cap, int autoload)
{
    if (autoload == 2) /* no loader: the plug-in is seen, nothing loads it */
        return !strcmp(name, "Unplug, plug in") ? CK_PASS : !strcmp(name, "Loads by itself") ? CK_FAIL : CK_SKIP;
    if (autoload == 3 && !strcmp(name, "RAM = the image"))
        return CK_FAIL;
    if (rescue && no_backup)
        return !strncmp(name, "Bare chip", 9) ? CK_PASS : CK_SKIP;
    if (rescue && bus_needs_cap && !strncmp(name, "Panel answers", 13))
        return CK_FAIL;
    if (fidget && !strcmp(name, "Controls port: at rest"))
        return CK_FAIL;
    if (no_backup && (!strncmp(name, "Backup file", 11) || !strcmp(name, "Load v8 from the backup") ||
                      !strncmp(name, "v8 runs", 7)))
        return CK_SKIP;
    if (no_driver && !strcmp(name, "OS MIDI driver bound"))
        return CK_FAIL;
    if (!cable && (!strcmp(name, "MIDI loop: OUT -> IN") || !strncmp(name, "Port 2 loop", 11)))
        return CK_SKIP;
    if (stop && (!strcmp(name, "LEDs: panel = screen") || !strcmp(name, "Display: splash") ||
                 !strcmp(name, "Display: host picture") || !strcmp(name, "Display: last control")))
        return CK_FAIL;
    return CK_PASS;
}

int main(int argc, char **argv)
{
#ifdef FWB
    const char *dir = "../midi/build", *log = NULL;
#else
    const char *dir = "../fw/build", *log = NULL;
#endif
    int cable = 1, no_driver = 0, no_backup = 0, cypress = 0, rescue = 0, bus_needs_cap = 0;
    int autoload = 0, no_loader = 0, stale = 0; /* autoload: 1 the loader runs, 2 none does, 3 a stale one */
    person p = {0};
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--no-cable"))
            cable = 0;
        else if (!strcmp(argv[i], "--stop"))
            p.stop = 1;
        else if (!strcmp(argv[i], "--no-driver"))
            no_driver = 1;
        else if (!strcmp(argv[i], "--no-backup"))
            no_backup = 1;
        else if (!strcmp(argv[i], "--fidget"))
            p.fidget = 1;
        else if (!strcmp(argv[i], "--fidget-early"))
            p.fidget = 2;
        else if (!strcmp(argv[i], "--cypress-ids"))
            cypress = 1;
        else if (!strcmp(argv[i], "--rescue"))
            rescue = 1;
        else if (!strcmp(argv[i], "--bus-needs-cap"))
            bus_needs_cap = 1;
        else if (!strcmp(argv[i], "--autoload"))
            autoload = 1;
        else if (!strcmp(argv[i], "--no-loader"))
            no_loader = 1;
        else if (!strcmp(argv[i], "--stale-loader"))
            stale = 1;
        else if (!strcmp(argv[i], "--fw-dir") && i + 1 < argc)
            dir = argv[++i];
        else if (!strcmp(argv[i], "--log") && i + 1 < argc)
            log = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--no-cable] [--stop] [--no-driver] [--cypress-ids] [--no-backup] [--rescue] "
                            "[--bus-needs-cap] [--fw-dir DIR] [--log FILE]\n",
                    argv[0]);
            return 2;
        }
    }
    char image[16], logpath[600];
#ifdef EEDUMP
    snprintf(image, sizeof image, "eedump.ihx");
#elif defined(SAFEMODE)
    snprintf(image, sizeof image, "safemode.ihx");
#elif defined(FWB)
    snprintf(image, sizeof image, "b%d.ihx", FWB);
#else
    snprintf(image, sizeof image, "m%d.ihx", MILESTONE);
#endif
    snprintf(logpath, sizeof logpath, "%s", log ? log : "build/bench.log");
    static fw_entry list[64];
    int n = fw_scan(dir, list, 63), e = -1; /* one left for the loader entry */
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].name, image))
            e = i;
#ifdef SAFEMODE
    if (rescue) { /* the dropdown's rescue entry, which loads no image */
        fw_rescue_entry(&list[0]);
        e = 0;
        snprintf(image, sizeof image, "rescue");
    }
#else
    if (rescue) {
        fprintf(stderr, "--rescue needs the SM build (bench_sm)\n");
        return 2;
    }
#endif
#ifdef FWB
    if (autoload && e >= 0 && list[e].ok) { /* the dropdown's loader entry, for this image */
        fw_autoload_entry(&list[n], &list[e]);
        e = n;
        autoload = no_loader ? 2 : stale ? 3 : 1;
    }
#else
    if (autoload) {
        fprintf(stderr, "--autoload needs a fw-B build (bench_b4)\n");
        return 2;
    }
#endif
    if (e < 0 || !list[e].ok) {
        fprintf(stderr, "no usable %s in %s (make -C fw, or make -C midi, first)\n", image, dir);
        return 2;
    }
    printf("bench: %s (%s) against the fake KORE 2, %s\n", image, fw_test_name(list[e].test),
           cable ? "MIDI cable OUT -> IN" : "no MIDI cable");

    if (no_driver)
        fdev_no_class_driver();
    if (cypress)
        fdev_core_cypress_ids();
    if (rescue) {
        fdev_jumper(0); /* plugged in with JP2's cap off */
        if (bus_needs_cap)
            fdev_bus_needs_cap();
    }
    fdev_start(cable);
    layout_init();
    static ui_state ui;
    ui_init(&ui);
    source *src = source_start_live(1);
    fw_worker *fw = fw_create();
    fw_set_source(fw, src);
#ifdef SAFEMODE
    {
        /* The backups the rescue chooses from, in a directory of this run's
         * own: the fake's U101 as the EE image's check saves it, under the
         * newest name, and an older file that is no boot image, which a wrong
         * choice would trip over. With --no-backup the directory is empty. */
        static uint8_t u101[0x2000];
        char dir[700], path[800];
        snprintf(dir, sizeof dir, "%s.backups", logpath);
        SDL_CreateDirectory(dir);
        static const char *const name[2] = {"u101-20261108-230550.bin", "u101-20261101-120000.bin"};
        fdev_u101(u101);
        for (int i = 0; i < 2; i++) {
            snprintf(path, sizeof path, "%s/%s", dir, name[i]);
            SDL_RemovePath(path);
            FILE *bf = no_backup ? NULL : fopen(path, "wb");
            if (bf) {
                if (i == 0)
                    fwrite(u101, 1, sizeof u101, bf);
                else
                    fputs("not a boot image", bf);
                fclose(bf);
            }
        }
        fw_set_backup(fw, dir);
    }
#endif
    for (int i = 0; i < 100 && !rescue && source_bcd(src) != 0x0008; i++) /* stock's start takes 1.5 s off the bus */
        SDL_Delay(50);
    if (!rescue && source_bcd(src) != 0x0008) {
        fprintf(stderr, "the live view never saw stock: %s\n", fdev_trouble());
        return 1;
    }
    loader ld = {0};
    SDL_Thread *ld_th = NULL;
    if (autoload && autoload != 2) {
        /* installed with the KORE 2 plugged in: it loads it at once, so the job starts with fw-B running */
        if (loader_start(&ld, list[e].path, autoload == 3))
            return 2;
        ld_th = SDL_CreateThread(loader_main, "loader", &ld);
        for (int i = 0; i < 200 && (source_bcd(src) >> 8) != 0xB0; i++)
            SDL_Delay(50);
        if ((source_bcd(src) >> 8) != 0xB0) {
            fprintf(stderr, "the loader never brought fw-B up: %s\n", fdev_trouble());
            return 1;
        }
    }
    fw_start_load(fw, &list[e]);

    static fw_status st;
    Uint64 start = SDL_GetTicks(), last = start;
    int done = 0;
    char last_line[FW_LOGW] = "";
    while (!done && SDL_GetTicks() - start < RUN_MS) {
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
        fw_get(fw, &st);
        if (st.log_n && strcmp(st.log[st.log_n - 1], last_line)) { /* the newest line (SAVE LOG keeps them all) */
            SDL_strlcpy(last_line, st.log[st.log_n - 1], sizeof last_line);
            printf("  | %s\n", last_line);
        }
        person_step(&p, &st, src);
        run_queue();
        done = !st.busy && st.n_check > 0 && !queued;
        for (int i = 0; i < st.n_check && done; i++)
            done = st.check[i].st != CK_WAIT && st.check[i].st != CK_RUN;
        SDL_Delay(16);
    }

    int bad = 0;
    printf("\nchecks: %s\n", st.title);
    static const char *const tag[] = {"[    ]", "[ .. ]", "[PASS]", "[FAIL]", "[skip]"};
    for (int i = 0; i < st.n_check; i++) {
        int want = expected(st.check[i].name, cable, p.stop, no_driver, no_backup, p.fidget, rescue, bus_needs_cap,
                            autoload),
            ok = (int)st.check[i].st == want;
        if (p.fidget && !strcmp(st.check[i].name, "Controls port: at rest") && !strstr(st.check[i].note, "nobody at it"))
            ok = 0; /* a press is no echo */
        bad += !ok;
        printf("  %s %-26s %-48s%s\n", tag[st.check[i].st], st.check[i].name, st.check[i].note,
               ok ? "" : want == CK_PASS ? "  <- expected PASS" : want == CK_SKIP ? "  <- expected skip" : "  <- expected FAIL");
    }
    if (!done)
        printf("  (stopped after %d s with checks still open)\n", RUN_MS / 1000);
    if (fdev_trouble()[0]) {
        printf("fake device: %s\n", fdev_trouble());
        bad += rescue; /* the rescue must never start the bare chip's 8051 on RAM with no firmware in it */
    }
    if (fdev_kdriver_took()) { /* the bench talked while the OS's driver still held the MIDI interface */
        printf("fake device: the class driver read %u of the device's packets, which the bench then missed\n",
               fdev_kdriver_took());
        bad++;
    }
    char err[200];
    if (fw_save_log(fw, logpath, err, sizeof err))
        fprintf(stderr, "log: %s\n", err);
    else
        printf("log: %s\n", logpath);
    fw_destroy(fw);
    if (ld_th) {
        SDL_SetAtomicInt(&ld.quit, 1);
        SDL_WaitThread(ld_th, NULL);
        printf("loader: %u loads, %u came back, %u failed\n", ld.k.loads, ld.k.running, ld.k.failed);
        if (ld.k.failed)
            bad++;
    }
    source_stop(src);
    fdev_stop();
    int ok = done && !bad;
    printf("%s: %s\n", image, ok ? "every check as expected" : "NOT as expected");
    return ok ? 0 : 1;
}
