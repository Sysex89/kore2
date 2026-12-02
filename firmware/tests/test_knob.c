/*
 * Host test for firmware/common/knob.c, the 8051's fixed-point knob decode,
 * against libkore2's k2_knob_update (doubles; NI's host code as read, checked
 * on the tester's captures, FIRMWARE_NOTES 10.6).
 *
 *   1. knob_pos equals k2_knob_decode for all 65,536 raw pairs.
 *   2. Every encoder report of every capture (the .txt files in captures/),
 *      through both: the same steps for each knob at each report.
 *   3. Synthetic turns (two triangle waves a quarter period apart, with
 *      noise), slow, fast and reversing, likewise, and turns fast enough for
 *      the cap of 200 steps a report.
 *   4. A knob resting on a sum of exactly half a step sends nothing, however
 *      many reports come.
 *
 * "The same" has one exception, the tie (knob.h): when the movement owed is
 * exactly half a step, libkore2 rounds a double that is a hair above or below
 * it, and the firmware takes no step. The two then differ by one step until
 * the knob moves on. So the check is on the running totals: equal, or one
 * apart with the firmware's sum at exactly half a step on that side.
 *
 * Usage: test_knob CAPTURES_DIR
 */
#include "knob.h"
#include "kore2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            if (fails < 20) {                                                                                          \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                            \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

static k2_knob ref[KNOB_N];
static long total_ref[KNOB_N], total_fw[KNOB_N], samples, moved, ties;

static void start(void)
{
    knob_init();
    for (int k = 0; k < KNOB_N; k++) {
        k2_knob_init(&ref[k]);
        total_ref[k] = total_fw[k] = 0;
    }
}

/* One 16-byte encoder block through both decoders. */
static void block(const uint8_t *d, const char *what, long at)
{
    for (int k = 0; k < KNOB_N; k++) {
        int a = d[knob_pair[k][0]], b = d[knob_pair[k][1]];
        int want = k2_knob_update(&ref[k], a, b);
        int got = knob_update((uint8_t)k, (uint8_t)a, (uint8_t)b);
        total_ref[k] += want;
        total_fw[k] += got;
        /* both report the steps negated, so in steps the firmware is behind by total_fw - total_ref */
        long behind = total_fw[k] - total_ref[k];
        int32_t acc = knob_test_acc((uint8_t)k);
        CHECK(behind == 0 || (behind == 1 && acc == KNOB_STEP / 2) || (behind == -1 && acc == -(KNOB_STEP / 2)),
              "%s, report %ld, knob %d (a %d b %d): %d steps, libkore2 %d; totals %ld and %ld, owed %ld", what, at,
              k + 1, a, b, got, want, total_fw[k], total_ref[k], (long)acc);
        CHECK(acc <= KNOB_STEP / 2 && acc >= -(KNOB_STEP / 2) ? 1 : got == KNOB_MAX_STEPS || got == -KNOB_MAX_STEPS,
              "%s, report %ld, knob %d: %ld owed after %d steps", what, at, k + 1, (long)acc, got);
        ties += got != want;
        samples++;
        moved += want != 0;
    }
}

static int capture(const char *dir, const char *name)
{
    char path[600], line[1500];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    start();
    long n = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *end;
        strtol(p, &end, 10);
        if (end == p)
            continue;
        uint8_t b[64];
        int nb = 0;
        for (p = end; nb < 64; nb++) {
            unsigned long v = strtoul(p, &end, 16);
            if (end == p)
                break;
            b[nb] = (uint8_t)v;
            p = end;
        }
        if (nb >= 17 && b[0] == 0x02)
            block(b + 1, name, ++n);
    }
    fclose(f);
    printf("  %-12s %4ld encoder reports, steps per knob:", name, n);
    for (int k = 0; k < KNOB_N; k++)
        printf(" %ld", total_fw[k]);
    printf("\n");
    return n > 0;
}

/* The pot at `turn` (in decode turns): two triangle waves 0..254, a quarter
 * period apart, as the captures show them. */
static uint8_t tri(double x)
{
    x -= floor(x);
    double v = x < 0.5 ? x * 2 : 2 - x * 2;
    return (uint8_t)lround(v * 254);
}

static unsigned rnd_state = 12345;
static int rnd(int n)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return (int)((rnd_state >> 16) % (unsigned)n);
}

static void synthetic(const char *what, double per_report, int reports, int noise, int reverse_every)
{
    start();
    double turn = 0.123, dir = 1;
    for (int i = 0; i < reports; i++) {
        if (reverse_every && i % reverse_every == reverse_every - 1)
            dir = -dir;
        turn += dir * per_report;
        uint8_t d[16];
        for (int k = 0; k < KNOB_N; k++) {
            double t = turn * (k + 1) / 4.0 + k * 0.07; /* each knob at its own speed and phase */
            int a = tri(t) + (noise ? rnd(2 * noise + 1) - noise : 0);
            int b = tri(t + 0.25) + (noise ? rnd(2 * noise + 1) - noise : 0);
            d[knob_pair[k][0]] = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a);
            d[knob_pair[k][1]] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
        }
        block(d, what, i);
    }
    long sum = 0;
    for (int k = 0; k < KNOB_N; k++) {
        CHECK(total_fw[k] == total_ref[k], "%s: knob %d total %ld, libkore2 %ld", what, k + 1, total_fw[k], total_ref[k]);
        sum += labs(total_fw[k]);
    }
    CHECK(per_report == 0 || sum > 0, "%s: nothing moved", what);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "../captures";

    /* 1. the position, for every raw pair */
    double worst = 0;
    for (int a = 0; a < 256; a++)
        for (int b = 0; b < 256; b++) {
            uint32_t p = knob_pos((uint8_t)a, (uint8_t)b);
            double want = k2_knob_decode(a, b), got = (double)p / KNOB_TURN;
            CHECK(p < (uint32_t)KNOB_TURN, "knob_pos(%d, %d) = %lu, past a turn", a, b, (unsigned long)p);
            CHECK(fabs(got - want) < 1e-12, "knob_pos(%d, %d) = %.9f, libkore2 %.9f", a, b, got, want);
            if (fabs(got - want) > worst)
                worst = fabs(got - want);
        }
    printf("knob_pos against k2_knob_decode, 65536 pairs: worst difference %.3g of a turn\n", worst);

    /* 2. the captures */
    static const char *files[] = {"idle.txt", "buttons.txt", "touch.txt", "wheel.txt", "knob1.txt", "knob2.txt",
                                  "knob3.txt", "knob4.txt", "knob5.txt", "knob6.txt", "knob7.txt", "knob8.txt"};
    int found = 0;
    printf("captures in %s:\n", dir);
    for (size_t i = 0; i < sizeof files / sizeof *files; i++)
        found += capture(dir, files[i]);
    CHECK(found >= 9, "only %d captures with encoder reports in %s", found, dir);

    /* 3. synthetic turns */
    synthetic("slow turn", 0.002, 3000, 0, 0);
    synthetic("slow turn with jitter", 0.002, 3000, 2, 0);
    synthetic("fast turn", 0.05, 2000, 1, 0);
    synthetic("reversing", 0.01, 3000, 2, 37);
    synthetic("at rest with jitter", 0, 2000, 2, 0);
    synthetic("very fast (capped)", 0.3, 400, 0, 0);

    /* 4. at rest on a tie: find one, then repeat the pair */
    start();
    int tie = 0, sent = 0, lib_sent = 0;
    uint8_t d[16] = {0};
    for (int i = 0; i < 2000000 && !tie; i++) {
        double t = 0.3 + i * 0.0021;
        int a = tri(t) + rnd(5) - 2, b = tri(t + 0.25) + rnd(5) - 2;
        d[knob_pair[0][0]] = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a);
        d[knob_pair[0][1]] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
        k2_knob_update(&ref[0], d[knob_pair[0][0]], d[knob_pair[0][1]]);
        knob_update(0, d[knob_pair[0][0]], d[knob_pair[0][1]]);
        int32_t acc = knob_test_acc(0);
        tie = acc == KNOB_STEP / 2 || acc == -(KNOB_STEP / 2);
    }
    CHECK(tie, "no tie found to test");
    for (int i = 0; i < 100; i++) {
        sent += knob_update(0, d[knob_pair[0][0]], d[knob_pair[0][1]]) != 0;
        lib_sent += k2_knob_update(&ref[0], d[knob_pair[0][0]], d[knob_pair[0][1]]) != 0;
    }
    CHECK(sent == 0, "resting on a tie, the firmware reported steps %d times in 100 reports", sent);
    printf("resting on a tie for 100 reports: the firmware reported steps 0 times, libkore2 %d times\n", lib_sent);

    printf("test_knob: %d checks, %d failed (%ld samples, %ld with steps, %ld at a tie)\n", checks, fails, samples, moved,
           ties);
    return fails != 0;
}
