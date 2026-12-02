/* Knob (endless analog pot) decoding. Port of analysis/knob_model.py (tag research-2026-12), which was
 * reconstructed from NIHardwareService.exe (FIRMWARE_NOTES.md 5.3). Not
 * validated on hardware. */
#include "kore2.h"
#include <math.h>
#include <stdlib.h>

#define KH 268
#define KL (-7)
#define KR (KH - KL)           /* 275 */
#define KM ((KH + KL) / 2)     /* 130, C truncation as in the original */
#define BASE_THRESHOLD 9
#define TICK 10
#define RES 400                /* steps per turn */
#define MAX_STEPS 200

const uint8_t k2_knob_pair[K2_NUM_KNOBS][2] = {
    {7, 5}, {12, 14}, {15, 13}, {0, 2}, {3, 1}, {8, 10}, {11, 9}, {4, 6}};

void k2_knob_init(k2_knob *k) { *k = (k2_knob){0}; }

double k2_knob_decode(int a, int b)
{
    double wb = abs(KM - a) - (KR / 2.0 - 100.0) / 2.0;
    wb = wb < 0 ? 0 : wb > 100 ? 100 : wb;
    double wa = 100.0 - wb, pb, pa;
    if (a < KM) {
        pb = (b - KL) + 1.5 * KR;
        if (pb >= 2 * KR)
            pb -= 2 * KR;
    } else
        pb = (KH - b) + KR / 2.0;
    if (b > KM)
        pa = a - KL;
    else
        pa = (KH - a) + KR;
    return (pa * wa + pb * wb) / (100.0 * 2 * KR);
}

int k2_knob_filter(k2_knob *k, int a, int b)
{
    if (k->pa == 0 && k->pb == 0) {
        k->pa = k->aa = (uint8_t)a;
        k->pb = k->ab = (uint8_t)b;
        return 0;
    }
    k->count += TICK;
    int s = abs(a - k->aa) + abs(b - k->ab);
    if (s == 0)
        return 0;
    int t = BASE_THRESHOLD;
    if (k->count < 5000) t--;
    if (k->count < 1000) t--;
    if (k->count < 10000) {
        if ((a > k->aa && k->la == 1) || (a < k->aa && k->la == -1)) t--;
        if ((b > k->ab && k->lb == 1) || (b < k->ab && k->lb == -1)) t--;
    }
    int flag = -1;
    if (a < 110) {
        if (b > 150) flag = 1;
        else if (b < 110) flag = 0;
    } else if (a > 150) {
        if (b > 150) flag = 0;
        else if (b < 110) flag = 1;
    }
    if (flag >= 0) {
        int ua = a > k->aa, da = a < k->aa, ub = b > k->ab, db = b < k->ab;
        if ((ua && ub) || (da && db))
            t += flag == 0 ? 3 : -1;
        else if ((ua && db) || (da && ub))
            t += flag == 1 ? 3 : -1;
    }
    if (a == 0 || a == 0xFF) { k->da = 0; t--; }
    if (b == 0 || b == 0xFF) { k->db = 0; t--; }
    if (a > k->pa) { t -= k->da; k->da = 1; }
    else if (a < k->pa) { t += k->da; k->da = -1; }
    if (b > k->pb) { t -= k->db; k->db = 1; }
    else if (b < k->pb) { t += k->db; k->db = -1; }
    if (s >= t) {
        if (a > k->aa) k->la = 1; else if (a < k->aa) k->la = -1;
        if (b > k->ab) k->lb = 1; else if (b < k->ab) k->lb = -1;
        k->aa = k->pa = (uint8_t)a;
        k->ab = k->pb = (uint8_t)b;
        k->count = 0;
        return 1;
    }
    k->pa = (uint8_t)a;
    k->pb = (uint8_t)b;
    return 0;
}

int k2_knob_update(k2_knob *k, int a, int b)
{
    if (!k2_knob_filter(k, a, b)) {
        a = k->aa;
        b = k->ab;
    }
    double pos = k2_knob_decode(a, b);
    if (!k->have_pos) {
        k->have_pos = 1;
        k->last_pos = pos;
        k->ref = pos;
        return 0;
    }
    double d = pos - k->last_pos;
    if (d > 0.5) k->turns--;
    else if (d < -0.5) k->turns++;
    k->last_pos = pos;
    double value = k->turns + pos;
    /* [unverified] whether NI keeps the sub-step remainder; we do. */
    int steps = (int)lround((value - k->ref) * RES);
    if (steps == 0)
        return 0;
    if (steps > MAX_STEPS) steps = MAX_STEPS;
    if (steps < -MAX_STEPS) steps = -MAX_STEPS;
    k->ref += (double)steps / RES;
    return -steps;
}
