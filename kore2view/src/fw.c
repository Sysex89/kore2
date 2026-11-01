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
        e->test = k2_image_has(&im, M0_ID) ? FW_TEST_M0 : FW_TEST_NONE;
    }
    SDL_free(names);
    SDL_qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}

const char *fw_test_name(fw_test t) { return t == FW_TEST_M0 ? "M0 counter check" : "load + verify only"; }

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
    int m0_running;              /* the last good load was M0, so peeks decode its layout */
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
static k2_fx2 *open_dev(fw_worker *w)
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
    return f;
}

static uint32_t le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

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
        /* Rough: the window includes the USB latency of the hold. Still enough
         * to tell 12 from 24 or 48 MHz once one rate is known. */
        double rate = (double)(spin2 - spin1) * 1000.0 / (double)(t2 - t1 ? t2 - t1 : 1);
        set_check(w, C_SPIN2, CK_PASS, "+%lu (~%.0f/s)", (unsigned long)(spin2 - spin1), rate);
        wlog(w, "M0: counter %lu -> %lu in about %lu ms, roughly %.0f counts/s", (unsigned long)spin1,
             (unsigned long)spin2, (unsigned long)(t2 - t1), rate);
    } else
        set_check(w, C_SPIN2, CK_FAIL, "%lu -> %lu", (unsigned long)spin1, (unsigned long)spin2);
}

static void job_load(fw_worker *w)
{
    static k2_image im; /* one job at a time */
    const fw_entry *e = &w->entry;
    static const char *const m0[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Peek 1: magic K2M0",
                                     "Peek 1: boots = 1",      "Peek 1: counter > 0", "Peek 2: boots = 2",
                                     "Peek 2: counter grew",   "Replug: stock is back"};
    static const char *const plain[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Replug: stock is back"};
    int is_m0 = e->test == FW_TEST_M0, replug = is_m0 ? C_REPLUG_M0 : 2;
    char title[sizeof w->st.title];
    snprintf(title, sizeof title, "%s: %s", e->name, fw_test_name(e->test));
    if (is_m0)
        set_checks(w, title, m0, 8);
    else
        set_checks(w, title, plain, 3);

    wlog(w, "---- load %s", e->name);
    char err[200];
    if (k2_ihex_load(e->path, &im, err, sizeof err)) { /* re-read: the file may have been rebuilt since the scan */
        wlog(w, "%s", err);
        set_check(w, C_RAMTEST, CK_FAIL, "image did not parse");
        skip_from(w, 1);
        return;
    }
    k2_fx2 *f = open_dev(w);
    if (!f) {
        set_check(w, C_RAMTEST, CK_FAIL, "no device (see log)");
        skip_from(w, 1);
        return;
    }
    cb_ctx c = {w, C_RAMTEST, C_LOAD};
    k2_fx2_cb cb = {cb_log, cb_progress, &c};
    set_check(w, C_RAMTEST, CK_RUN, NULL);
    k2_fx2_result r = k2_fx2_load(f, &im, 1, &cb);
    switch (r) {
    case K2_FX2_OK:
        set_check(w, C_LOAD, CK_PASS, "%u B, 16 KB read back same", im.bytes);
        SDL_LockMutex(w->lock);
        w->st.dev = DEV_LOADED;
        SDL_strlcpy(w->st.dev_image, e->name, sizeof w->st.dev_image);
        w->m0_running = is_m0;
        SDL_UnlockMutex(w->lock);
        if (is_m0)
            m0_checks(w, f, &cb);
        arm_replug(w, replug);
        break;
    case K2_FX2_NOT_HELD:
        set_check(w, C_RAMTEST, CK_FAIL, "hold failed; nothing changed");
        skip_from(w, 1);
        break;
    case K2_FX2_FAILED:
        set_check(w, C_RAMTEST, CK_FAIL, "pattern failed; RAM restored");
        skip_from(w, 1);
        wlog(w, "the stock firmware was released again and keeps running");
        break;
    case K2_FX2_LEFT_HELD:
        set_check(w, get_check(w, C_RAMTEST) == CK_PASS ? C_LOAD : C_RAMTEST, CK_FAIL, "8051 LEFT IN RESET");
        skip_from(w, 1);
        SDL_LockMutex(w->lock);
        w->st.dev = DEV_HELD;
        w->held_known = 1;
        w->m0_running = 0;
        SDL_UnlockMutex(w->lock);
        arm_replug(w, replug);
        break;
    }
    k2_fx2_close(f);
}

static void job_peek(fw_worker *w)
{
    uint8_t b[PEEK_LEN];
    wlog(w, "---- peek 0x%04x %d (hold, read, release: restarts the running firmware)", M0_ADDR, PEEK_LEN);
    k2_fx2 *f = open_dev(w);
    if (!f)
        return;
    cb_ctx c = {w, -1, -1}; /* cb_log reads the worker from here */
    k2_fx2_cb cb = {cb_log, NULL, &c};
    if (k2_fx2_peek(f, M0_ADDR, b, PEEK_LEN, &cb) == K2_FX2_OK) {
        store_peek(w, b);
        SDL_LockMutex(w->lock);
        int m0 = w->m0_running;
        SDL_UnlockMutex(w->lock);
        if (m0 || !memcmp(b, "K2M0", 4))
            wlog(w, "M0 layout: magic %s, boots %u, counter %lu", memcmp(b, "K2M0", 4) ? "MISSING" : "K2M0", b[4],
                 (unsigned long)le32(b + 8));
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
            w->m0_running = 0;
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
