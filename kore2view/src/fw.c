#include "fw.h"
#include "kore2_fx2.h"
#include <SDL3/SDL.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* fw/m0/m0.c keeps its results here (XDATA, little endian). */
#define M0_ID "KORE2-FW-A M0 test image"
#define M0_ADDR 0x3E00
#define PEEK_LEN 16
#define M0_WAIT_MS 1000
#define M1_ID "KORE2-FW-A M1 USB enumeration"
#define M1_DBG_LEN 0x92   /* fw/m1/m1.c: header, 16-entry SETUP trace, stalled mask */
#define M1_REENUM_MS 10000 /* M1 waits 1.5 s off the bus, then the host enumerates it */
#define JOURNAL_MAX (4u << 20) /* a whole session is a few KB; this only stops a runaway */

/* ---- catalog ---- */

static int by_name(const void *a, const void *b) { return strcmp(((const fw_entry *)a)->name, ((const fw_entry *)b)->name); }

int fw_scan(const char *dir, fw_entry *out, int max)
{
    static k2_image im; /* UI thread only */
    int count = 0, n = 0;
    char **names = SDL_GlobDirectory(dir, "*.ihx", 0, &count);
    if (!names)
        return 0;
    for (int i = 0; i < count && n < max; i++) {
        fw_entry *e = &out[n++];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->name, names[i], sizeof e->name);
        snprintf(e->path, sizeof e->path, "%s/%s", dir, names[i]);
        char err[200];
        if (k2_ihex_load(e->path, &im, err, sizeof err)) {
            /* the path is already on screen; keep only the reason */
            const char *why = strstr(err, ": ");
            SDL_strlcpy(e->err, why ? why + 2 : err, sizeof e->err);
            continue;
        }
        e->ok = 1;
        e->bytes = im.bytes;
        e->lo = im.lo;
        e->hi = im.hi;
        e->test = k2_image_has(&im, M0_ID) ? FW_TEST_M0 : k2_image_has(&im, M1_ID) ? FW_TEST_M1 : FW_TEST_NONE;
    }
    SDL_free(names);
    SDL_qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}

const char *fw_test_name(fw_test t)
{
    return t == FW_TEST_M0 ? "M0 counter check" : t == FW_TEST_M1 ? "M1 enumeration check" : "load + verify only";
}

/* ---- worker ---- */

enum { JOB_LOAD, JOB_PEEK };

struct fw_worker {
    SDL_Mutex *lock;
    SDL_Thread *th;
    SDL_AtomicInt quit;
    fw_status st; /* guarded by lock */
    /* job input, written before the thread starts */
    int job;
    fw_entry entry;
    /* device memory, guarded by lock */
    int held_known;
    uint8_t held_bus, held_addr; /* the device instance left held; a replug changes these */
    fw_test running;             /* the test of the image last loaded good, so peeks decode its layout */
    /* replug watch (UI thread via fw_observe_source, worker arms it), guarded by lock */
    int watch, saw_lost, replug_check;
    long base_events;
    /* every log line since start, timestamped, for fw_save_log; guarded by lock.
     * st.log keeps only the newest FW_LOG lines for the panel. */
    char *journal;
    size_t jlen, jcap;
    int jfull;
    Uint64 t0;
};

/* Appends one line to the journal. Lock held. */
static void journal_add(fw_worker *w, const char *line)
{
    if (w->jfull)
        return;
    Uint64 ms = SDL_GetTicks() - w->t0;
    char head[32];
    int hn = snprintf(head, sizeof head, "%6lu.%03lu  ", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
    size_t ln = strlen(line), need = (size_t)hn + ln + 1;
    if (w->jlen + need > JOURNAL_MAX) {
        w->jfull = 1;
        return;
    }
    if (w->jlen + need > w->jcap) {
        size_t cap = w->jcap ? w->jcap * 2 : 16384;
        while (cap < w->jlen + need)
            cap *= 2;
        char *nb = realloc(w->journal, cap);
        if (!nb) {
            w->jfull = 1;
            return;
        }
        w->journal = nb;
        w->jcap = cap;
    }
    memcpy(w->journal + w->jlen, head, (size_t)hn);
    memcpy(w->journal + w->jlen + hn, line, ln);
    w->journal[w->jlen + need - 1] = '\n';
    w->jlen += need;
}

static void wlog(fw_worker *w, const char *fmt, ...)
{
    char b[FW_LOGW];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    printf("fw: %s\n", b); /* the terminal copy is what gets sent back after a test run */
    fflush(stdout);
    SDL_LockMutex(w->lock);
    if (w->st.log_n == FW_LOG) {
        memmove(w->st.log[0], w->st.log[1], sizeof w->st.log[0] * (FW_LOG - 1));
        w->st.log_n--;
    }
    SDL_strlcpy(w->st.log[w->st.log_n++], b, FW_LOGW);
    journal_add(w, b);
    SDL_UnlockMutex(w->lock);
}

static void set_check(fw_worker *w, int i, ck_state s, const char *fmt, ...)
{
    SDL_LockMutex(w->lock);
    if (i < w->st.n_check) {
        w->st.check[i].st = s;
        if (fmt) {
            va_list ap;
            va_start(ap, fmt);
            vsnprintf(w->st.check[i].note, sizeof w->st.check[i].note, fmt, ap);
            va_end(ap);
        }
    }
    SDL_UnlockMutex(w->lock);
}

static ck_state get_check(fw_worker *w, int i)
{
    SDL_LockMutex(w->lock);
    ck_state s = i < w->st.n_check ? w->st.check[i].st : CK_SKIP;
    SDL_UnlockMutex(w->lock);
    return s;
}

/* Marks every check from i on that has not finished as skipped. */
static void skip_from(fw_worker *w, int i)
{
    SDL_LockMutex(w->lock);
    for (; i < w->st.n_check; i++)
        if (w->st.check[i].st == CK_WAIT || w->st.check[i].st == CK_RUN)
            w->st.check[i].st = CK_SKIP;
    SDL_UnlockMutex(w->lock);
}

static void set_checks(fw_worker *w, const char *title, const char *const *names, int n)
{
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.title, title, sizeof w->st.title);
    w->st.n_check = n;
    for (int i = 0; i < n; i++) {
        memset(&w->st.check[i], 0, sizeof w->st.check[i]);
        SDL_strlcpy(w->st.check[i].name, names[i], sizeof w->st.check[i].name);
    }
    SDL_UnlockMutex(w->lock);
}

static int quitting(fw_worker *w) { return SDL_GetAtomicInt(&w->quit) != 0; }

static void nap(fw_worker *w, unsigned ms)
{
    for (unsigned t = 0; t < ms && !quitting(w); t += 50)
        SDL_Delay(50);
}

/* libkore2 callbacks */
typedef struct {
    fw_worker *w;
    int ramtest_check, load_check; /* indices, -1 if not tracked */
} cb_ctx;

static void cb_log(void *user, const char *line) { wlog(((cb_ctx *)user)->w, "%s", line); }

static void cb_progress(void *user, const char *stage, unsigned done, unsigned total)
{
    cb_ctx *c = user;
    fw_worker *w = c->w;
    /* kore2_fx2 only starts clearing RAM after the write test passed inside the hold */
    if (!strcmp(stage, "clearing RAM") && done == 0 && c->ramtest_check >= 0) {
        set_check(w, c->ramtest_check, CK_PASS, "pattern OK, original restored");
        set_check(w, c->load_check, CK_RUN, NULL);
    }
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.stage, stage, sizeof w->st.stage);
    w->st.done = done;
    w->st.total = total;
    SDL_UnlockMutex(w->lock);
}

/* Opens the device and refuses to touch one that is still held from a failed load. */
static k2_fx2 *open_dev(fw_worker *w, k2_fx2_info *out)
{
    const char *err;
    k2_fx2_info info;
    k2_fx2 *f = k2_fx2_open(&info, &err);
    if (!f) {
        wlog(w, "%s", err);
        return NULL;
    }
    wlog(w, "device 17cc:4712 bcdDevice 0x%04x, bus %u address %u", info.bcd_device, info.bus, info.address);
    SDL_LockMutex(w->lock);
    int refuse = 0;
    if (w->st.dev == DEV_HELD) {
        if (w->held_known && w->held_bus == info.bus && w->held_addr == info.address)
            refuse = 1;
        else {
            w->st.dev = DEV_AS_PLUGGED; /* a new USB address means it was replugged */
            w->held_known = 0;
        }
    }
    if (!refuse) {
        w->held_bus = info.bus;
        w->held_addr = info.address;
    }
    SDL_UnlockMutex(w->lock);
    if (refuse) {
        wlog(w, "refused: the 8051 is still held from a failed load. Unplug the KORE 2 and plug it back in.");
        k2_fx2_close(f);
        return NULL;
    }
    if (out)
        *out = info;
    return f;
}

static uint32_t le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static unsigned le16(const uint8_t *b) { return (unsigned)b[0] | (unsigned)b[1] << 8; }

/* Logs bytes as hex, 32 per line. */
static void wlog_hex(fw_worker *w, const char *what, const uint8_t *b, int n)
{
    for (int off = 0; off < n; off += 32) {
        char line[3 * 32 + 1];
        int k = 0;
        for (int i = off; i < n && i < off + 32; i++)
            k += snprintf(line + k, sizeof line - (size_t)k, "%02x ", b[i]);
        if (k)
            line[k - 1] = 0;
        wlog(w, "%s %3d: %s", what, off, line);
    }
}

static void store_peek(fw_worker *w, const uint8_t *b)
{
    SDL_LockMutex(w->lock);
    memcpy(w->st.peek, b, PEEK_LEN);
    w->st.have_peek = 1;
    SDL_UnlockMutex(w->lock);
    wlog(w, "3e00: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x", b[0], b[1], b[2],
         b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

/* Arms the "replug restores stock" check (or just the device-state reset when idx < 0). */
static void arm_replug(fw_worker *w, int idx)
{
    SDL_LockMutex(w->lock);
    w->watch = 1;
    w->saw_lost = 0;
    w->replug_check = idx;
    SDL_UnlockMutex(w->lock);
    if (idx >= 0)
        set_check(w, idx, CK_RUN, "replug, then press a button");
}

/* ---- M0 ---- */

enum { C_RAMTEST, C_LOAD, C_MAGIC, C_BOOT1, C_SPIN1, C_BOOT2, C_SPIN2, C_REPLUG_M0 };

static void m0_checks(fw_worker *w, k2_fx2 *f, const k2_fx2_cb *cb)
{
    uint8_t b[PEEK_LEN];
    wlog(w, "M0: waiting %u ms, then peek 1", M0_WAIT_MS);
    nap(w, M0_WAIT_MS);
    if (quitting(w))
        return;
    set_check(w, C_MAGIC, CK_RUN, NULL);
    if (k2_fx2_peek(f, M0_ADDR, b, PEEK_LEN, cb) != K2_FX2_OK) {
        set_check(w, C_MAGIC, CK_FAIL, "peek 1 failed (see log)");
        skip_from(w, C_BOOT1);
        return;
    }
    Uint64 t1 = SDL_GetTicks();
    store_peek(w, b);
    uint32_t spin1 = le32(b + 8);
    int magic = !memcmp(b, "K2M0", 4);
    set_check(w, C_MAGIC, magic ? CK_PASS : CK_FAIL, "%02x %02x %02x %02x", b[0], b[1], b[2], b[3]);
    if (!magic) {
        wlog(w, "M0: no K2M0 magic, so the image did not run (or did not reach main)");
        skip_from(w, C_BOOT1);
        return;
    }
    set_check(w, C_BOOT1, b[4] == 1 ? CK_PASS : CK_FAIL, "boots = %u", b[4]);
    set_check(w, C_SPIN1, spin1 > 0 ? CK_PASS : CK_FAIL, "counter = %lu", (unsigned long)spin1);

    wlog(w, "M0: waiting %u ms, then peek 2 (peek 1's release restarted M0)", M0_WAIT_MS);
    nap(w, M0_WAIT_MS);
    if (quitting(w))
        return;
    Uint64 t2 = SDL_GetTicks();
    if (k2_fx2_peek(f, M0_ADDR, b, PEEK_LEN, cb) != K2_FX2_OK) {
        set_check(w, C_BOOT2, CK_FAIL, "peek 2 failed (see log)");
        skip_from(w, C_SPIN2);
        return;
    }
    store_peek(w, b);
    uint32_t spin2 = le32(b + 8);
    set_check(w, C_BOOT2, b[4] == 2 && !memcmp(b, "K2M0", 4) ? CK_PASS : CK_FAIL, "boots = %u", b[4]);
    if (spin2 > spin1) {
        /* M0's loop is 256 clocks per count (FIRMWARE_NOTES 10.8), so this is
         * the core clock to within the hold's USB latency. */
        double rate = (double)(spin2 - spin1) * 1000.0 / (double)(t2 - t1 ? t2 - t1 : 1);
        set_check(w, C_SPIN2, CK_PASS, "+%lu (~%.0f/s)", (unsigned long)(spin2 - spin1), rate);
        wlog(w, "M0: counter %lu -> %lu in about %lu ms, roughly %.0f counts/s (%.1f MHz at 256 clocks per count)",
             (unsigned long)spin1, (unsigned long)spin2, (unsigned long)(t2 - t1), rate, rate * 256 / 1e6);
    } else
        set_check(w, C_SPIN2, CK_FAIL, "%lu -> %lu", (unsigned long)spin1, (unsigned long)spin2);
}

/* ---- M1 ---- */

enum { C1_STOCK, C1_RAMTEST, C1_LOAD, C1_REENUM, C1_DEVICE, C1_CONFIG, C1_OTHER, C1_STRINGS, C1_PEEK, C1_REPLUG };

typedef struct {
    int dev_n, cfg_n, qual_n, other_n, str_n[6];
    uint8_t dev[64], cfg[255], qual[64], other[255], str[6][255];
} desc_set;

/* Reads what a host reads at enumeration. Never logs string 5 (the serial):
 * stock's is the unit's real one. */
static void read_descs(fw_worker *w, k2_fx2 *f, desc_set *d, const char *who)
{
    d->dev_n = k2_fx2_get_descriptor(f, 1, 0, 0, d->dev, sizeof d->dev);
    d->cfg_n = k2_fx2_get_descriptor(f, 2, 0, 0, d->cfg, sizeof d->cfg);
    d->qual_n = k2_fx2_get_descriptor(f, 6, 0, 0, d->qual, sizeof d->qual);
    d->other_n = k2_fx2_get_descriptor(f, 7, 0, 0, d->other, sizeof d->other);
    for (int i = 0; i < 6; i++)
        d->str_n[i] = k2_fx2_get_descriptor(f, 3, (uint8_t)i, i ? 0x0409 : 0, d->str[i], sizeof d->str[i]);
    wlog(w, "%s descriptors: device %d B, config %d B, qualifier %d B, other-speed %d B, strings %d %d %d %d %d %d B", who,
         d->dev_n, d->cfg_n, d->qual_n, d->other_n, d->str_n[0], d->str_n[1], d->str_n[2], d->str_n[3], d->str_n[4],
         d->str_n[5]);
}

/* -1 if a and b are the same length and equal outside skip[], else the first differing offset. */
static int first_diff(const uint8_t *a, int an, const uint8_t *b, int bn, const int *skip, int nskip)
{
    int n = an < bn ? an : bn;
    for (int i = 0; i < n; i++) {
        int skipped = 0;
        for (int k = 0; k < nskip; k++)
            skipped |= skip[k] == i;
        if (!skipped && a[i] != b[i])
            return i;
    }
    return an == bn ? -1 : n;
}

/* The bcdDevice the image will report: from its own device descriptor. */
static int image_bcd(const k2_image *im)
{
    static const uint8_t head[12] = {0x12, 0x01, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0xcc, 0x17, 0x12, 0x47};
    for (unsigned a = 0; a + 14 <= K2_RAM_SIZE; a++)
        if (!memcmp(im->data + a, head, sizeof head))
            return im->data[a + 12] | im->data[a + 13] << 8;
    return -1;
}

/* Waits for the device to come back on a new address with the clone's bcdDevice. */
static k2_fx2 *wait_clone(fw_worker *w, const k2_fx2_info *old, unsigned bcd, k2_fx2_info *now, unsigned *ms)
{
    Uint64 t0 = SDL_GetTicks();
    k2_fx2_info last = {0};
    int seen = 0;
    while (!quitting(w) && SDL_GetTicks() - t0 < M1_REENUM_MS) {
        k2_fx2_info in;
        k2_fx2 *f = k2_fx2_open(&in, NULL);
        if (f) {
            if (in.bcd_device == bcd && (in.bus != old->bus || in.address != old->address)) {
                *now = in;
                *ms = (unsigned)(SDL_GetTicks() - t0);
                return f;
            }
            last = in;
            seen = 1;
            k2_fx2_close(f);
        }
        SDL_Delay(200);
    }
    if (seen)
        wlog(w, "M1: last seen: bcdDevice 0x%04x, bus %u address %u", last.bcd_device, last.bus, last.address);
    else
        wlog(w, "M1: the device did not come back at all");
    return NULL;
}

static const char *req_name(const uint8_t *s)
{
    static const char *const std[] = {"GET_STATUS",        "CLEAR_FEATURE",  "?2",          "SET_FEATURE",
                                      "?4",                "SET_ADDRESS",    "GET_DESCRIPTOR", "SET_DESCRIPTOR",
                                      "GET_CONFIGURATION", "SET_CONFIGURATION", "GET_INTERFACE", "SET_INTERFACE",
                                      "SYNCH_FRAME"};
    if (s[0] & 0x60)
        return (s[0] & 0x60) == 0x40 ? "vendor" : "class";
    return s[1] < 13 ? std[s[1]] : "?";
}

/* Decodes M1's debug block (fw/m1/m1.c) into the log. */
static void log_m1_block(fw_worker *w, const uint8_t *d)
{
    wlog(w, "M1 layout: boots %u, flags %02x (%s, %s), config %u, alt %u, %u setups, %u stalled, %u bus resets", d[4],
         d[5], d[5] & 1 ? "high speed" : "full speed", d[5] & 2 ? "configured" : "not configured", d[6], d[7],
         le16(d + 8), le16(d + 10), d[12]);
    unsigned n = le16(d + 8) < 16 ? le16(d + 8) : 16, ring = d[13] & 15, mask = le16(d + 0x90);
    for (unsigned k = 0; k < n; k++) {
        unsigned slot = (ring + 16 - n + k) & 15;
        const uint8_t *s = d + 16 + slot * 8;
        wlog(w, "  setup %02x %02x %02x %02x %02x %02x %02x %02x  %s%s", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7],
             req_name(s), mask >> slot & 1 ? "  STALLED" : "");
    }
}

static void m1_checks(fw_worker *w, const k2_fx2_info *before, unsigned bcd, const desc_set *stock)
{
    static desc_set clone; /* one job at a time */
    set_check(w, C1_REENUM, CK_RUN, "waiting for it to come back");
    wlog(w, "M1: waiting up to %u ms for 17cc:4712 with bcdDevice 0x%04x on a new address", M1_REENUM_MS, bcd);
    k2_fx2_info now;
    unsigned ms = 0;
    k2_fx2 *f = wait_clone(w, before, bcd, &now, &ms);
    if (!f) {
        set_check(w, C1_REENUM, CK_FAIL, "not back as %x.%02x", bcd >> 8, bcd & 0xff);
        skip_from(w, C1_DEVICE);
        return;
    }
    set_check(w, C1_REENUM, CK_PASS, "%x.%02x after %u ms", bcd >> 8, bcd & 0xff, ms);
    wlog(w, "M1: back after %u ms as bcdDevice 0x%04x, bus %u address %u", ms, now.bcd_device, now.bus, now.address);
    read_descs(w, f, &clone, "clone");
    wlog_hex(w, "clone device", clone.dev, clone.dev_n);
    wlog_hex(w, "clone config", clone.cfg, clone.cfg_n);
    wlog_hex(w, "clone other-speed", clone.other, clone.other_n);

    /* device: stock apart from bcdDevice */
    static const int bcd_at[] = {12, 13};
    int at = clone.dev_n == 18 ? first_diff(stock->dev, stock->dev_n, clone.dev, clone.dev_n, bcd_at, 2) : 0;
    if (at < 0)
        set_check(w, C1_DEVICE, CK_PASS, "stock except bcdDevice");
    else
        set_check(w, C1_DEVICE, CK_FAIL, clone.dev_n < 0 ? "read failed (%d)" : "differs at byte %d", clone.dev_n < 0 ? clone.dev_n : at);

    /* config and qualifier: identical */
    int c = first_diff(stock->cfg, stock->cfg_n, clone.cfg, clone.cfg_n, NULL, 0);
    int q = first_diff(stock->qual, stock->qual_n, clone.qual, clone.qual_n, NULL, 0);
    if (clone.cfg_n > 0 && c < 0 && clone.qual_n > 0 && q < 0)
        set_check(w, C1_CONFIG, CK_PASS, "config + qualifier = stock");
    else
        set_check(w, C1_CONFIG, CK_FAIL, c >= 0 ? "config differs at byte %d" : "qualifier differs at byte %d", c >= 0 ? c : q);

    /* other-speed: stock's, except the bulk packet size (64 where v8 says 512) */
    static const int mps_at[] = {22, 23, 29, 30};
    int o = first_diff(stock->other, stock->other_n, clone.other, clone.other_n, mps_at, 4);
    int mps_ok = clone.other_n == 32 && le16(clone.other + 22) == 64 && le16(clone.other + 29) == 64;
    if (o < 0 && mps_ok)
        set_check(w, C1_OTHER, CK_PASS, "stock except 64 B packets");
    else
        set_check(w, C1_OTHER, CK_FAIL, o >= 0 ? "differs at byte %d" : "packet size not 64", o);

    /* strings 0..4 identical; 5 (serial) present, contents not compared in the log */
    int bad = -1;
    for (int i = 0; i < 5 && bad < 0; i++)
        if (clone.str_n[i] <= 0 || first_diff(stock->str[i], stock->str_n[i], clone.str[i], clone.str_n[i], NULL, 0) >= 0)
            bad = i;
    int serial_ok = clone.str_n[5] >= 2 && clone.str[5][1] == 3;
    int serial_same = serial_ok && first_diff(stock->str[5], stock->str_n[5], clone.str[5], clone.str_n[5], NULL, 0) < 0;
    if (bad >= 0)
        set_check(w, C1_STRINGS, CK_FAIL, "string %d differs", bad);
    else if (!serial_ok)
        set_check(w, C1_STRINGS, CK_FAIL, "serial string missing");
    else
        set_check(w, C1_STRINGS, CK_PASS, serial_same ? "1-4 stock, serial stock" : "1-4 stock, serial placeholder");

    /* 0xA0 still answers with the clone running, and the host configured it */
    nap(w, 500);
    set_check(w, C1_PEEK, CK_RUN, NULL);
    uint8_t d[M1_DBG_LEN];
    cb_ctx cc = {w, -1, -1};
    k2_fx2_cb cb = {cb_log, NULL, &cc};
    if (k2_fx2_peek(f, M0_ADDR, d, sizeof d, &cb) != K2_FX2_OK)
        set_check(w, C1_PEEK, CK_FAIL, "peek failed (see log)");
    else {
        store_peek(w, d);
        if (memcmp(d, "K2M1", 4))
            set_check(w, C1_PEEK, CK_FAIL, "no K2M1 magic");
        else {
            log_m1_block(w, d);
            if (d[5] & 2)
                set_check(w, C1_PEEK, CK_PASS, "cfg %u alt %u, %u setups", d[6], d[7], le16(d + 8));
            else
                set_check(w, C1_PEEK, CK_FAIL, "NOT configured, %u setups", le16(d + 8));
        }
        wlog(w, "M1: the peek restarted M1, so it renumerates once more");
    }
    k2_fx2_close(f);
}

/* ---- load ---- */

static void job_load(fw_worker *w)
{
    static k2_image im;     /* one job at a time */
    static desc_set stock;
    const fw_entry *e = &w->entry;
    static const char *const m0[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Peek 1: magic K2M0",
                                     "Peek 1: boots = 1",      "Peek 1: counter > 0", "Peek 2: boots = 2",
                                     "Peek 2: counter grew",   "Replug: stock is back"};
    static const char *const m1[] = {"Read stock descriptors", "RAM write test (256 B)", "Load + 16 KB verify",
                                     "Comes back as the clone", "Device descriptor",     "Config + qualifier",
                                     "Other-speed config",      "Strings",               "Peek: K2M1, configured",
                                     "Replug: stock is back"};
    static const char *const plain[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Replug: stock is back"};
    int ri = 0, li = 1, replug = 2; /* check indices of the RAM test, the load and the replug */
    char title[sizeof w->st.title];
    snprintf(title, sizeof title, "%s: %s", e->name, fw_test_name(e->test));
    if (e->test == FW_TEST_M0) {
        set_checks(w, title, m0, 8);
        replug = C_REPLUG_M0;
    } else if (e->test == FW_TEST_M1) {
        set_checks(w, title, m1, 10);
        ri = C1_RAMTEST;
        li = C1_LOAD;
        replug = C1_REPLUG;
    } else
        set_checks(w, title, plain, 3);

    wlog(w, "---- load %s", e->name);
    char err[200];
    if (k2_ihex_load(e->path, &im, err, sizeof err)) { /* re-read: the file may have been rebuilt since the scan */
        wlog(w, "%s", err);
        set_check(w, 0, CK_FAIL, "image did not parse");
        skip_from(w, 1);
        return;
    }
    int bcd = e->test == FW_TEST_M1 ? image_bcd(&im) : -1;
    if (e->test == FW_TEST_M1 && bcd < 0) {
        wlog(w, "M1: no KORE 2 device descriptor in the image");
        set_check(w, 0, CK_FAIL, "image has no descriptor");
        skip_from(w, 1);
        return;
    }
    k2_fx2_info before;
    k2_fx2 *f = open_dev(w, &before);
    if (!f) {
        set_check(w, 0, CK_FAIL, "no device (see log)");
        skip_from(w, 1);
        return;
    }
    if (e->test == FW_TEST_M1) {
        /* The reference must be stock: a clone still running would compare with itself. */
        set_check(w, C1_STOCK, CK_RUN, NULL);
        if (before.bcd_device == (unsigned)bcd) {
            wlog(w, "M1: the device already reports the clone's bcdDevice 0x%04x; replug it so stock runs", bcd);
            set_check(w, C1_STOCK, CK_FAIL, "clone running: replug first");
            skip_from(w, 1);
            k2_fx2_close(f);
            return;
        }
        read_descs(w, f, &stock, "stock");
        if (stock.dev_n != 18 || stock.cfg_n <= 0) {
            set_check(w, C1_STOCK, CK_FAIL, "read failed (see log)");
            skip_from(w, 1);
            k2_fx2_close(f);
            return;
        }
        set_check(w, C1_STOCK, CK_PASS, "bcdDevice %x.%02x, %d B config", before.bcd_device >> 8,
                  before.bcd_device & 0xff, stock.cfg_n);
    }
    cb_ctx c = {w, ri, li};
    k2_fx2_cb cb = {cb_log, cb_progress, &c};
    set_check(w, ri, CK_RUN, NULL);
    k2_fx2_result r = k2_fx2_load(f, &im, 1, &cb);
    switch (r) {
    case K2_FX2_OK:
        set_check(w, li, CK_PASS, "%u B, 16 KB read back same", im.bytes);
        SDL_LockMutex(w->lock);
        w->st.dev = DEV_LOADED;
        SDL_strlcpy(w->st.dev_image, e->name, sizeof w->st.dev_image);
        w->running = e->test;
        SDL_UnlockMutex(w->lock);
        if (e->test == FW_TEST_M0)
            m0_checks(w, f, &cb);
        else if (e->test == FW_TEST_M1) {
            k2_fx2_close(f); /* the device is about to drop off the bus */
            f = NULL;
            m1_checks(w, &before, (unsigned)bcd, &stock);
        }
        arm_replug(w, replug);
        break;
    case K2_FX2_NOT_HELD:
        set_check(w, ri, CK_FAIL, "hold failed; nothing changed");
        skip_from(w, ri + 1);
        break;
    case K2_FX2_FAILED:
        set_check(w, ri, CK_FAIL, "pattern failed; RAM restored");
        skip_from(w, ri + 1);
        wlog(w, "the stock firmware was released again and keeps running");
        break;
    case K2_FX2_LEFT_HELD:
        set_check(w, get_check(w, ri) == CK_PASS ? li : ri, CK_FAIL, "8051 LEFT IN RESET");
        skip_from(w, ri + 1);
        SDL_LockMutex(w->lock);
        w->st.dev = DEV_HELD;
        w->held_known = 1;
        w->running = FW_TEST_NONE;
        SDL_UnlockMutex(w->lock);
        arm_replug(w, replug);
        break;
    }
    k2_fx2_close(f);
}

static void job_peek(fw_worker *w)
{
    uint8_t b[M1_DBG_LEN];
    wlog(w, "---- peek 0x%04x %d (hold, read, release: restarts the running firmware)", M0_ADDR, (int)sizeof b);
    k2_fx2 *f = open_dev(w, NULL);
    if (!f)
        return;
    cb_ctx c = {w, -1, -1}; /* cb_log reads the worker from here */
    k2_fx2_cb cb = {cb_log, NULL, &c};
    if (k2_fx2_peek(f, M0_ADDR, b, sizeof b, &cb) == K2_FX2_OK) {
        store_peek(w, b);
        SDL_LockMutex(w->lock);
        fw_test running = w->running;
        SDL_UnlockMutex(w->lock);
        if (!memcmp(b, "K2M1", 4))
            log_m1_block(w, b);
        else if (running == FW_TEST_M0 || !memcmp(b, "K2M0", 4))
            wlog(w, "M0 layout: magic %s, boots %u, counter %lu", memcmp(b, "K2M0", 4) ? "MISSING" : "K2M0", b[4],
                 (unsigned long)le32(b + 8));
        if (running == FW_TEST_M1)
            wlog(w, "M1 restarts after the peek and renumerates");
    }
    k2_fx2_close(f);
}

static int worker_main(void *arg)
{
    fw_worker *w = arg;
    if (w->job == JOB_LOAD)
        job_load(w);
    else
        job_peek(w);
    SDL_LockMutex(w->lock);
    w->st.busy = 0;
    w->st.stage[0] = 0;
    SDL_UnlockMutex(w->lock);
    return 0;
}

fw_worker *fw_create(void)
{
    fw_worker *w = SDL_calloc(1, sizeof *w);
    if (!w)
        return NULL;
    w->lock = SDL_CreateMutex();
    w->st.dev = DEV_AS_PLUGGED;
    w->t0 = SDL_GetTicks();
    return w;
}

static int start(fw_worker *w, int job, const fw_entry *e)
{
    SDL_LockMutex(w->lock);
    int busy = w->st.busy;
    if (!busy)
        w->st.busy = 1;
    SDL_UnlockMutex(w->lock);
    if (busy)
        return -1;
    if (w->th) { /* the previous job has finished (busy was 0); collect it */
        SDL_WaitThread(w->th, NULL);
        w->th = NULL;
    }
    w->job = job;
    if (e)
        w->entry = *e;
    w->th = SDL_CreateThread(worker_main, "kore2-fw", w);
    if (!w->th) {
        SDL_LockMutex(w->lock);
        w->st.busy = 0;
        SDL_UnlockMutex(w->lock);
        return -1;
    }
    return 0;
}

int fw_start_load(fw_worker *w, const fw_entry *e) { return start(w, JOB_LOAD, e); }
int fw_start_peek(fw_worker *w) { return start(w, JOB_PEEK, NULL); }

void fw_get(fw_worker *w, fw_status *out)
{
    SDL_LockMutex(w->lock);
    *out = w->st;
    SDL_UnlockMutex(w->lock);
}

void fw_observe_source(fw_worker *w, int live, long n_events)
{
    int pass = -1;
    SDL_LockMutex(w->lock);
    if (w->watch) {
        if (!live && !w->saw_lost) {
            /* Nothing can report input while our image runs or the 8051 is held,
             * so an event after the source lost the device means stock is back. */
            w->saw_lost = 1;
            w->base_events = n_events;
        } else if (live && w->saw_lost && n_events > w->base_events) {
            w->watch = 0;
            w->st.dev = DEV_AS_PLUGGED;
            w->held_known = 0;
            w->running = FW_TEST_NONE;
            pass = w->replug_check;
        }
    }
    SDL_UnlockMutex(w->lock);
    if (pass >= 0) {
        set_check(w, pass, CK_PASS, "inputs arrive again");
        wlog(w, "replug: the device came back and reports input, so the stock firmware is running");
    }
}

void fw_destroy(fw_worker *w)
{
    if (!w)
        return;
    SDL_SetAtomicInt(&w->quit, 1); /* skips the M0 waits; a load in progress still finishes */
    if (w->th)
        SDL_WaitThread(w->th, NULL);
    SDL_DestroyMutex(w->lock);
    free(w->journal);
    SDL_free(w);
}

int fw_save_log(fw_worker *w, const char *path, char *err, size_t errlen)
{
    FILE *fp = fopen(path, "w");
    if (!fp) {
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        return -1;
    }
    SDL_Time now;
    SDL_DateTime dt;
    char when[40] = "unknown";
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
        snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute,
                 dt.second);

    SDL_LockMutex(w->lock); /* the worker may still be running; this is a consistent snapshot */
    const fw_status *s = &w->st;
    fprintf(fp, "kore2view firmware bench log, saved %s (local time)\n\n", when);
    static const char *const dev[] = {"firmware from EEPROM", "image in RAM", "8051 HELD (replug needed)"};
    fprintf(fp, "device: %s%s%s%s\n", dev[s->dev], s->dev == DEV_LOADED ? " (" : "",
            s->dev == DEV_LOADED ? s->dev_image : "", s->dev == DEV_LOADED ? ")" : "");
    if (s->busy)
        fprintf(fp, "a job was still running: %s\n", s->stage[0] ? s->stage : "working");
    if (s->n_check) {
        static const char *const tag[] = {"[    ]", "[ .. ]", "[PASS]", "[FAIL]", "[skip]"};
        fprintf(fp, "\nchecks: %s\n", s->title);
        for (int i = 0; i < s->n_check; i++)
            fprintf(fp, "  %s %-24s %s\n", tag[s->check[i].st], s->check[i].name, s->check[i].note);
    } else
        fprintf(fp, "\nchecks: none run yet\n");
    fprintf(fp, "\nlog (seconds since the app started):\n");
    if (w->jlen)
        fwrite(w->journal, 1, w->jlen, fp);
    if (w->jfull)
        fprintf(fp, "(log stopped here: it reached its size limit)\n");
    SDL_UnlockMutex(w->lock);

    int bad = ferror(fp);
    if (fclose(fp))
        bad = 1;
    if (bad) {
        snprintf(err, errlen, "%s: write failed", path);
        return -1;
    }
    return 0;
}
