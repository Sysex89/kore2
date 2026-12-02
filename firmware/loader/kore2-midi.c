/*
 * kore2-midi: makes a KORE 2 a USB-MIDI device at every plug-in, by putting
 * fw-B into its RAM (B5, ../MILESTONES.md). The image is built in, so the
 * program is one file to install. Nothing here writes the boot EEPROM: with
 * the program gone, the next plug-in brings NI's firmware back.
 *
 *   kore2-midi once [--at BUS-DEV] [--no-wait]
 *       Load every KORE 2 that shows NI's firmware now (with --at, only the
 *       device at that bus and address, as udev names it), and wait until the
 *       image is back on the bus as 1209:0001 (not with --no-wait).
 *   kore2-midi watch
 *       Keep looking, once a second, and load each KORE 2 that is plugged in
 *       with NI's firmware. For macOS, where nothing like udev
 *       starts a program at the plug-in; it runs until stopped.
 *   kore2-midi status
 *       What is on the bus now; changes nothing.
 *   kore2-midi --version
 *       The program's version and the built-in image's name, size,
 *       bcdDevice and CRC-32.
 *
 * Exit codes of once: 0 the image runs (also when it already did), 1 usage
 * or a bad built-in image, 2 no KORE 2 on the bus, 3 a load failed and NI's
 * firmware runs on, 4 a load failed and the KORE 2 is held (unplug it),
 * 5 loaded but the image did not come back within 10 s. A KORE 2 running a
 * fw-A image or another fw-B image is left alone (0, with a line saying so).
 *
 * On Linux, linux/60-kore2-midi.rules has systemd start once --at for each
 * plug-in; install-linux.sh puts the files in place. Needs root, or rights
 * on the device node, as every libusb program does.
 */
#include "autoload.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#ifndef KORE2_MIDI_VERSION
#define KORE2_MIDI_VERSION "unknown"
#endif

extern const char kal_image_name[];
extern const unsigned char kal_image[];
extern const size_t kal_image_len;

static volatile sig_atomic_t stop;
static void on_signal(int s)
{
    (void)s;
    stop = 1;
}

static uint64_t now_ms(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
#endif
}

static void nap_ms(unsigned ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    usleep(ms * 1000u);
#endif
}

/* Every line with the wall-clock time, flushed: under systemd it lands in
 * the journal, under launchd in the plist's log file. */
static void log_line(void *user, const char *line)
{
    (void)user;
    char ts[32];
    time_t t = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
    printf("%s kore2-midi: %s\n", ts, line);
    fflush(stdout);
}

static int usage(const char *p)
{
    fprintf(stderr,
            "usage: %s once [--at BUS-DEV] [--no-wait]\n"
            "       %s watch\n"
            "       %s status\n"
            "       %s --version\n",
            p, p, p, p);
    return 1;
}

static const char *what(const k2_fx2_info *in, unsigned ours)
{
    if (kal_is_stock(in))
        return "NI's firmware";
    if ((in->bcd_device >> 8) == 0xA0)
        return "a fw-A image (tag research-2026-12)";
    if (in->bcd_device == ours)
        return "fw-B, the built-in image";
    return "another fw-B image (firmware/)";
}

static int status(const kal *k)
{
    k2_fx2_info list[8];
    int n = k2_fx2_list(list, 8);
    if (n < 0) {
        log_line(NULL, "cannot list the USB devices (libusb)");
        return 2;
    }
    if (!n)
        log_line(NULL, "no KORE 2 on the bus");
    for (int i = 0; i < n && i < 8; i++) {
        char b[200];
        snprintf(b, sizeof b, "%04x:%04x bcdDevice 0x%04x on bus %u, address %u: %s", list[i].vid, list[i].pid,
                 list[i].bcd_device, list[i].bus, list[i].address, what(&list[i], k->bcd));
        log_line(NULL, b);
    }
    return n ? 0 : 2;
}

static int once(kal *k, int wait)
{
    kal_result r = kal_poll(k, now_ms());
    if (r == KAL_IDLE) {
        /* nothing to load: say what is there */
        k2_fx2_info list[8];
        int n = k2_fx2_list(list, 8);
        if (n <= 0) {
            log_line(NULL, n < 0 ? "cannot list the USB devices (libusb)" : "no KORE 2 on the bus");
            return 2;
        }
        int found = 0;
        for (int i = 0; i < n && i < 8; i++) {
            if (k->only && (list[i].bus != k->only_bus || list[i].address != k->only_addr))
                continue;
            char b[200];
            snprintf(b, sizeof b, "bus %u address %u runs %s (bcdDevice 0x%04x): left as it is", list[i].bus,
                     list[i].address, what(&list[i], k->bcd), list[i].bcd_device);
            log_line(NULL, b);
            found = 1;
        }
        if (!found)
            log_line(NULL, "no KORE 2 at that bus and address (already loaded, or unplugged)");
        return found ? 0 : 2;
    }
    if (r == KAL_LOADED && !wait) {
        log_line(NULL, "loaded; not waiting for it to come back (--no-wait)");
        return 0;
    }
    int loaded = r == KAL_LOADED;
    while (r == KAL_LOADED && !stop) {
        nap_ms(200);
        r = kal_poll(k, now_ms());
    }
    if (r == KAL_RUNNING)
        return 0;
    if (r == KAL_HELD)
        return 4;
    return loaded ? 5 : 3; /* not back (or stopped while waiting), or a failed load with NI's firmware running */
}

static int watch(kal *k)
{
    log_line(NULL, "watching the bus for a KORE 2 with NI's firmware (stop with Ctrl-C)");
    while (!stop) {
        kal_result r = kal_poll(k, now_ms());
        nap_ms(r == KAL_LOADED ? 200 : 1000);
    }
    char b[120];
    snprintf(b, sizeof b, "stopped: %u loads, %u came back, %u failed", k->loads, k->running, k->failed);
    log_line(NULL, b);
    return 0;
}

int main(int argc, char **argv)
{
    static kal k; /* 32 KB of image */
    k.cb.log = log_line;
    char err[240];
    if (kal_init(&k, kal_image_name, (const char *)kal_image, kal_image_len, err, sizeof err)) {
        fprintf(stderr, "kore2-midi: the built-in image is bad: %s\n", err);
        return 1;
    }
    if (argc >= 2 && !strcmp(argv[1], "--version")) {
        printf("kore2-midi %s, built-in image %s: %u bytes, bcdDevice 0x%04x, CRC-32 %08x\n", KORE2_MIDI_VERSION,
               k.name, k.im.bytes, k.bcd, (unsigned)k.crc);
        return 0;
    }
    if (argc < 2)
        return usage(argv[0]);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    if (!strcmp(argv[1], "status") && argc == 2)
        return status(&k);
    if (!strcmp(argv[1], "watch") && argc == 2)
        return watch(&k);
    if (strcmp(argv[1], "once"))
        return usage(argv[0]);
    int wait = 1;
    for (int i = 2; i < argc; i++) {
        unsigned bus, dev;
        char extra;
        if (!strcmp(argv[i], "--no-wait"))
            wait = 0;
        else if (!strcmp(argv[i], "--at") && i + 1 < argc &&
                 sscanf(argv[++i], "%u-%u%c", &bus, &dev, &extra) == 2 && bus && bus < 256 && dev && dev < 128) {
            k.only = 1;
            k.only_bus = (uint8_t)bus;
            k.only_addr = (uint8_t)dev;
        } else
            return usage(argv[0]);
    }
    return once(&k, wait);
}
