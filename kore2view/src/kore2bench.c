/*
 * kore2bench: kore2view's firmware bench in a terminal. The same worker
 * (fw.c), live view (source.c) and checks as the app's FIRMWARE column, with
 * no window: the checklist, the requests to the person and the log go to
 * stdout, and with --notify each request also shows as a desktop notification.
 * The person answers on the KORE 2 itself (PLAY/STOP, replug, controls), as
 * with the app.
 *
 *   kore2bench --list
 *   kore2bench [--notify] [--backup FILE|DIR] [--fw-dir DIR] [--log FILE] [--timeout MIN] [--no-detach] IMAGE
 *
 * Naming the image is the confirmation the app asks for with its second LOAD
 * click. What a job writes is in fw.h: FX2 RAM through 0xA0, never the EEPROM;
 * a replug restores the EEPROM's firmware.
 */
#include "cli.h"
#include "fw.h"
#include "layout.h"
#include "source.h"
#include <SDL3/SDL.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define LIVE_WAIT_MS 5000

static volatile sig_atomic_t stop_flag;

static void on_signal(int sig)
{
    (void)sig;
    stop_flag = 1;
}

static void usage(const char *a0)
{
    fprintf(stderr,
            "usage: %s --list\n"
            "       %s [options] IMAGE\n"
            "Loads IMAGE into the KORE 2's RAM and runs its checks, as kore2view's FIRMWARE column does.\n"
            "IMAGE is a name --list prints (b4.ihx or b4, eedump, safemode), or loader, or rescue.\n"
            "  --notify          also show each request to the person as a desktop notification\n"
            "  --backup FILE|DIR the U101 backup SM and RESCUE load NI's firmware from\n"
            "                    (default: the newest u101-*.bin next to this program, then here)\n"
            "  --fw-dir DIR      take the images from DIR (default: tools/fx2/build, then firmware/build, of this checkout)\n"
            "  --log FILE        save the session log there (default: kore2view-log-<date>-<time>.txt next to\n"
            "                    this program, as the app's SAVE LOG)\n"
            "  --timeout MIN     stop after MIN minutes with checks still open (default 20)\n"
            "  --no-detach       leave snd-usb-caiaq bound (the live view then cannot open the device)\n"
            "Exit: 0 every check passed or was skipped, 1 a check failed, 3 stopped with checks open, 2 setup error.\n",
            a0, a0);
}

static int is_dir(const char *p)
{
    SDL_PathInfo i;
    return SDL_GetPathInfo(p, &i) && i.type == SDL_PATHTYPE_DIRECTORY;
}

/* <tree>/build relative to the executable (kore2view/ in the checkout), then
 * to the working directory; as kore2view's main.c finds them. */
static void default_dir(char *out, size_t cap, const char *tree)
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

/* The entry named s: the file name, the file name without ".ihx", or
 * "loader" / "rescue" for the two entries that load no file of their own. */
static int find_entry(const fw_entry *list, int n, const char *s)
{
    for (int i = 0; i < n; i++) {
        const char *name = list[i].name;
        size_t len = strlen(s);
        if (!strcasecmp(name, s) || (!strncasecmp(name, s, len) && !strcasecmp(name + len, ".ihx")))
            return i;
        if (list[i].test == FW_TEST_AUTOLOAD && !strcasecmp(s, "loader"))
            return i;
        if (list[i].test == FW_TEST_RESCUE && !strcasecmp(s, "rescue"))
            return i;
    }
    return -1;
}

static int on_path(const char *prog)
{
    const char *path = getenv("PATH");
    char b[1024];
    while (path && *path) {
        const char *end = strchr(path, ':');
        size_t len = end ? (size_t)(end - path) : strlen(path);
        snprintf(b, sizeof b, "%.*s/%s", (int)len, path, prog);
        if (!access(b, X_OK))
            return 1;
        path = end ? end + 1 : NULL;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *image = NULL, *backup = NULL, *fw_dir = NULL, *log = NULL;
    int list_only = 0, notify = 0, detach = 1;
    double timeout_min = 20;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list"))
            list_only = 1;
        else if (!strcmp(argv[i], "--notify"))
            notify = 1;
        else if (!strcmp(argv[i], "--no-detach"))
            detach = 0;
        else if (!strcmp(argv[i], "--backup") && i + 1 < argc)
            backup = argv[++i];
        else if (!strcmp(argv[i], "--fw-dir") && i + 1 < argc)
            fw_dir = argv[++i];
        else if (!strcmp(argv[i], "--log") && i + 1 < argc)
            log = argv[++i];
        else if (!strcmp(argv[i], "--timeout") && i + 1 < argc)
            timeout_min = atof(argv[++i]);
        else if (argv[i][0] != '-' && !image)
            image = argv[i];
        else {
            usage(argv[0]);
            return 2;
        }
    }
    if ((!image && !list_only) || timeout_min < 0) {
        usage(argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0); /* whole lines, also into a file */

    char dir[600], dir2[600] = "";
    if (fw_dir)
        SDL_strlcpy(dir, fw_dir, sizeof dir);
    else {
        default_dir(dir, sizeof dir, "tools/fx2");
        default_dir(dir2, sizeof dir2, "firmware");
    }
    static fw_entry list[FW_MAX];
    int n = fw_scan2(dir, dir2[0] ? dir2 : NULL, list, FW_MAX - 2);
    int fwb = fw_newest_fwb(list, n);
    if (fwb >= 0)
        fw_autoload_entry(&list[n++], &list[fwb]);
    fw_rescue_entry(&list[n++]);

    if (list_only) {
        printf("images in %s%s%s:\n", dir, dir2[0] ? " and " : "", dir2);
        for (int i = 0; i < n; i++) {
            const char *alias = list[i].test == FW_TEST_AUTOLOAD ? "  (name it: loader)"
                                : list[i].test == FW_TEST_RESCUE ? "  (name it: rescue)"
                                                                 : "";
            if (list[i].ok)
                printf(alias[0] ? "  %-24s %-34s%s\n" : "  %-24s %s%s\n", list[i].name, fw_test_name(list[i].test),
                       alias);
            else
                printf("  %-24s unusable: %s\n", list[i].name, list[i].err);
        }
        return 0;
    }
    int e = find_entry(list, n, image);
    if (e < 0) {
        fprintf(stderr, "no image named %s in %s%s%s (kore2bench --list)\n", image, dir, dir2[0] ? " or " : "", dir2);
        return 2;
    }
    if (!list[e].ok) {
        fprintf(stderr, "%s is unusable: %s\n", list[e].name, list[e].err);
        return 2;
    }
    if (notify && !on_path("notify-send")) {
        fprintf(stderr, "--notify needs notify-send (libnotify) on PATH\n");
        return 2;
    }

    layout_init(); /* fw.c names the LEDs by the layout's controls */
    source *src = source_start_live(detach);
    fw_worker *fw = fw_create();
    if (!src || !fw) {
        fprintf(stderr, "cannot start the live view or the worker\n");
        return 2;
    }
    fw_set_source(fw, src);
    if (backup)
        fw_set_backup(fw, backup);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    printf("kore2bench: %s (%s)\n", list[e].name, fw_test_name(list[e].test));
    printf("RAM only: unplug and plug in the KORE 2 to get its own firmware back. Ctrl-C stops.\n");
    char detail[160] = "";
    src_state ss = SRC_WAITING;
    for (Uint64 t0 = SDL_GetTicks(); list[e].test != FW_TEST_RESCUE && SDL_GetTicks() - t0 < LIVE_WAIT_MS && !stop_flag;
         SDL_Delay(50))
        if ((ss = source_status(src, detail, sizeof detail)) == SRC_LIVE)
            break;
    if (list[e].test != FW_TEST_RESCUE)
        printf("live view: %s\n", ss == SRC_LIVE ? detail : detail[0] ? detail : "no KORE 2 open yet");

    fw_start_load(fw, &list[e]);
    static fw_status st;
    cli_opts o = {notify, (unsigned)(timeout_min * 60000.0), &stop_flag};
    int done = cli_loop(fw, src, &o, &st, NULL, NULL);
    printf("\n");
    int bad = cli_print_checks(&st);
    if (!done)
        printf("  (stopped with checks still open)\n");

    char path[700], err[200], name[64] = "kore2view-log.txt";
    if (log)
        SDL_strlcpy(path, log, sizeof path);
    else {
        SDL_Time now;
        SDL_DateTime dt;
        if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
            snprintf(name, sizeof name, "kore2view-log-%04d%02d%02d-%02d%02d%02d.txt", dt.year, dt.month, dt.day,
                     dt.hour, dt.minute, dt.second);
        const char *base = SDL_GetBasePath();
        snprintf(path, sizeof path, "%s%s", base ? base : "", name);
    }
    int r = fw_save_log(fw, path, err, sizeof err);
    if (r && !log) {
        SDL_strlcpy(path, name, sizeof path);
        r = fw_save_log(fw, path, err, sizeof err);
    }
    if (r)
        fprintf(stderr, "log not saved: %s\n", err);
    else
        printf("log: %s\n", path);
    fw_destroy(fw); /* waits for a job still running: a load is never left half done */
    source_stop(src);
    return !done ? 3 : bad ? 1 : 0;
}
