#include "knob.h"

#define KH 268
#define KL (-7)
#define KM 130 /* (KH + KL) / 2 */
#define BASE_THRESHOLD 9
#define COUNT_TICK 10
#define COUNT_MAX 10000 /* the filter only asks whether the count is below 1000, 5000, 10000 */

struct knob {
    /* the filter's state: the first FILTER_BYTES bytes */
    uint8_t pa, pb, aa, ab; /* the last pair received, and the last accepted */
    uint16_t count;         /* 10 per sample since the last accepted pair */
    int8_t da, db;          /* each byte's trend against the last sample */
    int8_t la, lb;          /* each byte's direction in the last accepted move */
    /* the position's */
    uint8_t have_pos;
    uint8_t owing; /* the cap left more than half a step in acc */
    uint32_t last; /* the position of the accepted pair */
    int32_t acc;   /* movement not yet reported, in position units */
};

/* The 8051 has few bytes of directly addressed RAM and SDCC gives every
 * function that calls another its own, so the state is worked on in XDATA:
 * the knob in hand is copied to `w`, at a fixed address, and back. */
#define FILTER_BYTES 10
#ifdef FX2_HOST_TEST
#include <stddef.h>
_Static_assert(offsetof(struct knob, have_pos) == FILTER_BYTES, "the filter's state comes first (knob_update copies it alone)");
#endif

static __xdata struct knob knobs[KNOB_N];
static __xdata struct knob w;
static __xdata int32_t d; /* knob_update's 32-bit scratch */

const __code uint8_t knob_pair[KNOB_N][2] = {{7, 5}, {12, 14}, {15, 13}, {0, 2}, {3, 1}, {8, 10}, {11, 9}, {4, 6}};

void knob_init(void)
{
    uint8_t i;
    __xdata uint8_t *p = (__xdata uint8_t *)knobs;
    for (i = 0; i < sizeof knobs; i++)
        p[i] = 0;
}

uint32_t knob_pos(uint8_t a, uint8_t b)
{
    int16_t wb, pa, pb2;
    /* weight of b's reading, times 4: clamp(|KM - a| - 18.75, 0, 100) */
    wb = a > KM ? a - KM : KM - a;
    wb = wb * 4 - 75;
    if (wb < 0)
        wb = 0;
    else if (wb > 400)
        wb = 400;
    /* the position by b, times 2 (it has halves) */
    if (a < KM) {
        pb2 = 2 * (b - KL) + 825; /* + 1.5 * 275 */
        if (pb2 >= 1100)
            pb2 -= 1100;
    } else
        pb2 = 2 * (KH - b) + 275;
    /* the position by a */
    if (b > KM)
        pa = a - KL;
    else
        pa = (KH - a) + 275;
    /* 8 * (pa * wa + pb * wb) with wa = 100 - wb, as 800 * pa + wb4 * (pb2 - 2 * pa) */
    return (uint32_t)((int32_t)800 * pa + (int32_t)wb * (int16_t)(pb2 - 2 * pa));
}

/* NI's filter (libkore2's k2_knob_filter) on `w`. Returns 1 if the accepted
 * pair changed: the pair was accepted, or it was taken as a first sample.
 * sa and sb are the directions of a and b against the accepted pair. */
static uint8_t filter(uint8_t a, uint8_t b)
{
    uint8_t s, x;
    int8_t t, sa, sb;
    if (w.pa == 0 && w.pb == 0) {
        w.pa = a;
        w.aa = a;
        w.pb = b;
        w.ab = b;
        return 1;
    }
    if (w.count < COUNT_MAX)
        w.count += COUNT_TICK;
    x = w.aa;
    sa = a > x ? 1 : a < x ? -1 : 0;
    s = a > x ? a - x : x - a;
    x = w.ab;
    sb = b > x ? 1 : b < x ? -1 : 0;
    x = b > x ? b - x : x - b;
    s = (uint8_t)(s + x) < s ? 0xFF : s + x; /* the threshold never passes 14 */
    if (s == 0)
        return 0;
    t = BASE_THRESHOLD;
    if (w.count < 5000)
        t--;
    if (w.count < 1000)
        t--;
    if (w.count < 10000) {
        if (sa && sa == w.la)
            t--;
        if (sb && sb == w.lb)
            t--;
    }
    /* the geometry: with both bytes outside 110..150, on the same side (x = 1)
     * or on opposite sides (x = 2), moving together or against each other */
    x = 0;
    if (a < 110) {
        if (b > 150)
            x = 2;
        else if (b < 110)
            x = 1;
    } else if (a > 150) {
        if (b > 150)
            x = 1;
        else if (b < 110)
            x = 2;
    }
    if (x && sa && sb) {
        if (sa == sb)
            t += x == 1 ? 3 : -1;
        else
            t += x == 2 ? 3 : -1;
    }
    if (a == 0 || a == 0xFF) {
        w.da = 0;
        t--;
    }
    if (b == 0 || b == 0xFF) {
        w.db = 0;
        t--;
    }
    x = w.pa;
    if (a > x) {
        t -= w.da;
        w.da = 1;
    } else if (a < x) {
        t += w.da;
        w.da = -1;
    }
    x = w.pb;
    if (b > x) {
        t -= w.db;
        w.db = 1;
    } else if (b < x) {
        t += w.db;
        w.db = -1;
    }
    w.pa = a;
    w.pb = b;
    if (t > 0 && s < (uint8_t)t)
        return 0;
    if (sa)
        w.la = sa;
    if (sb)
        w.lb = sb;
    w.aa = a;
    w.ab = b;
    w.count = 0;
    return 1;
}

int16_t knob_update(uint8_t i, uint8_t a, uint8_t b)
{
    __xdata struct knob *ks = &knobs[i]; /* once: the index costs a multiply */
    __xdata uint8_t *k = (__xdata uint8_t *)ks;
    __xdata uint8_t *q = (__xdata uint8_t *)&w;
    int16_t steps;
    uint8_t n, moved;
    /* A pair equal to the accepted one, which is most knobs in most blocks:
     * the filter would only count the sample, and nothing can be owed. */
    if (ks->aa == a && ks->ab == b && ks->have_pos && !ks->owing && (ks->pa | ks->pb)) {
        if (ks->count < COUNT_MAX)
            ks->count += COUNT_TICK;
        return 0;
    }
    for (n = 0; n < FILTER_BYTES; n++)
        q[n] = k[n];
    moved = filter(a, b);
    /* Jitter the filter turned down, which is the next most common: only its
     * own state changed. */
    if (!moved && ks->have_pos && !ks->owing) {
        for (n = 0; n < FILTER_BYTES; n++)
            k[n] = q[n];
        return 0;
    }
    for (n = FILTER_BYTES; n < sizeof w; n++)
        q[n] = k[n];
    if (moved || !w.have_pos) {
        d = (int32_t)knob_pos(w.aa, w.ab);
        if (!w.have_pos) {
            w.have_pos = 1;
            w.last = (uint32_t)d;
            w.acc = 0;
        } else {
            d -= (int32_t)w.last;
            w.last += (uint32_t)d;
            if (d > KNOB_TURN / 2) /* it went through zero: the short way round */
                d -= KNOB_TURN;
            else if (d < -(KNOB_TURN / 2))
                d += KNOB_TURN;
            w.acc += d;
        }
    }
    steps = 0;
    while (w.acc > KNOB_STEP / 2 && steps < KNOB_MAX_STEPS) {
        w.acc -= KNOB_STEP;
        steps++;
    }
    while (w.acc < -(KNOB_STEP / 2) && steps > -KNOB_MAX_STEPS) {
        w.acc += KNOB_STEP;
        steps--;
    }
    w.owing = w.acc > KNOB_STEP / 2 || w.acc < -(KNOB_STEP / 2);
    for (n = 0; n < sizeof w; n++)
        k[n] = q[n];
    return -steps;
}

#ifdef FX2_HOST_TEST
int32_t knob_test_acc(uint8_t i) { return knobs[i].acc; }
#endif
