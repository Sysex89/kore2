/*
 * kore2ctl: small command-line front end for libkore2.
 *   kore2ctl [--detach] info                  GET_DEVICE_INFO
 *   kore2ctl [--detach] events                enable reports, print decoded events
 *   kore2ctl [--detach] led <0..31> <0..63>   set one LED (the rest off)
 *   kore2ctl [--detach] backlight <0..63>
 *   kore2ctl [--detach] record <file> [seconds]  log raw reports: "<ms> <hex bytes>" per line
 *   kore2ctl replay <file>                    decode a recorded file; needs no device
 * UNTESTED on hardware. LEDs and AUTO_MSG are what NI's own driver sends; no
 * firmware upload, no EEPROM or raw-I2C access exists in this tool.
 */
#include "kore2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *evname[] = {"KNOB", "BUTTON", "TOUCH", "WHEEL", "ANALOG"};

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static int replay(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return 2; }
    k2_state s;
    k2_event ev[64];
    char line[1500];
    long cur = 0;
    k2_state_init(&s);
    while (fgets(line, sizeof line, f)) {
        uint8_t buf[512];
        size_t n = 0;
        char *p = line, *end;
        long ms = strtol(p, &end, 10);
        if (end == p) continue; /* comment or blank */
        for (p = end; n < sizeof buf; n++) {
            unsigned long v = strtoul(p, &end, 16);
            if (end == p) break;
            buf[n] = (uint8_t)v;
            p = end;
        }
        int w, ne;
        while ((w = k2_state_wait_ms(&s, cur)) >= 0 && cur + w <= ms) { /* releases that fell due between reports */
            cur += w;
            ne = k2_state_poll(&s, cur, ev, 64);
            for (int i = 0; i < ne; i++)
                printf("%8ld %-6s idx %d value %d\n", cur, evname[ev[i].type], ev[i].index, ev[i].value);
        }
        cur = ms;
        ne = k2_state_feed_at(&s, ms, buf, n, ev, 64);
        for (int i = 0; i < ne; i++)
            printf("%8ld %-6s idx %d value %d\n", ms, evname[ev[i].type], ev[i].index, ev[i].value);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    int a = 1, detach = 0;
    if (argc == 3 && !strcmp(argv[1], "replay"))
        return replay(argv[2]);
    if (a < argc && !strcmp(argv[a], "--detach")) { detach = 1; a++; }
    if (a >= argc) {
        fprintf(stderr, "usage: %s [--detach] info | events | led <i> <v> | backlight <v> |\n       record <file> [seconds] | replay <file>\n", argv[0]);
        return 1;
    }
    const char *err;
    k2_dev *d = k2_open(detach, &err);
    if (!d) { fprintf(stderr, "open: %s\n", err); return 2; }
    int rc = 0;
    uint8_t pkt[64];
    if (!strcmp(argv[a], "info")) {
        k2_info i;
        if (k2_get_info(d, &i) < 0) { fprintf(stderr, "no info reply\n"); rc = 3; }
        else printf("fw %u, subtype %u, erp %u, analog %u, digital_in %u, midi %u/%u\n", i.fw_version,
                    i.hw_subtype, i.num_erp, i.num_analog_in, i.num_digital_in, i.num_midi_out, i.num_midi_in);
    } else if (!strcmp(argv[a], "events")) {
        k2_state s;
        k2_event ev[64];
        k2_state_init(&s);
        k2_send(d, pkt, k2_cmd_auto_msg(pkt, 0xff, 2, 5));
        uint8_t buf[512];
        for (;;) {
            /* wake up in time for a debounced button release even if no report arrives */
            int w = k2_state_wait_ms(&s, now_ms());
            int n = k2_recv(d, buf, sizeof buf, w >= 0 && w < 1000 ? (unsigned)w + 1 : 1000);
            if (n < 0) { fprintf(stderr, "recv error %d\n", n); rc = 3; break; }
            int ne = n == 0 ? k2_state_poll(&s, now_ms(), ev, 64)
                            : k2_state_feed_at(&s, now_ms(), buf, (size_t)n, ev, 64);
            for (int i = 0; i < ne; i++)
                printf("%-6s idx %d value %d\n", evname[ev[i].type], ev[i].index, ev[i].value);
            fflush(stdout);
        }
    } else if (!strcmp(argv[a], "record") && a + 1 < argc) {
        FILE *f = fopen(argv[a + 1], "w");
        if (!f) { perror(argv[a + 1]); k2_close(d); return 2; }
        long secs = a + 2 < argc ? atol(argv[a + 2]) : 0, t0 = now_ms();
        fprintf(f, "# kore2ctl record; ms since start, then the raw EP1 IN packet (hex)\n");
        k2_send(d, pkt, k2_cmd_auto_msg(pkt, 0xff, 2, 5));
        fprintf(stderr, "recording to %s%s; Ctrl-C to stop\n", argv[a + 1], secs ? " (timed)" : "");
        uint8_t buf[512];
        while (!secs || now_ms() - t0 < secs * 1000) {
            int n = k2_recv(d, buf, sizeof buf, 200);
            if (n < 0) { fprintf(stderr, "recv error %d\n", n); rc = 3; break; }
            if (n == 0) continue;
            fprintf(f, "%ld", now_ms() - t0);
            for (int i = 0; i < n; i++) fprintf(f, " %02x", buf[i]);
            fputc('\n', f);
            fflush(f);
        }
        fclose(f);
    } else if ((!strcmp(argv[a], "led") && a + 2 < argc) || (!strcmp(argv[a], "backlight") && a + 1 < argc)) {
        k2_leds l;
        k2_leds_clear(&l);
        if (!strcmp(argv[a], "led")) k2_leds_set(&l, atoi(argv[a + 1]), atoi(argv[a + 2]));
        else k2_leds_set_backlight(&l, atoi(argv[a + 1]));
        k2_send(d, pkt, k2_cmd_leds(pkt, l.v));
    } else {
        fprintf(stderr, "unknown command\n");
        rc = 1;
    }
    k2_close(d);
    return rc;
}
