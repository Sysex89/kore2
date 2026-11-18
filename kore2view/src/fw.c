#include "fw.h"
#include "kore2.h"
#include "kore2_fx2.h"
#include "kore2_midi.h"
#include "layout.h"
#include <SDL3/SDL.h>
#include <errno.h>
#include <math.h>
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
#define M2_ID "KORE2-FW-A M2 EP1 core"
#define M3_ID "KORE2-FW-A M3 inputs"
#define M4_ID "KORE2-FW-A M4 outputs"
#define M5_ID "KORE2-FW-A M5 lcd"
#define M6_ID "KORE2-FW-A M6 midi"
/* EE, fw/eedump/eedump.h: the image reads U101 into RAM; the bench peeks
 * the buffer and the status block in one hold. */
#define EE_ID "KORE2-FW-A EEDUMP U101 read" /* eedump.c's fw_id, whole */
#define EE_STATUS 0x3E00
#define EE_STATUS_LEN 0x38
#define EE_BUF 0x1800
#define EE_BUF_LEN 0x2000
#define EE_PEEK_LEN (EE_STATUS + EE_STATUS_LEN - EE_BUF)
#define EE_WAIT_MS 3000 /* the dump takes about a second at 100 kHz */
enum { EE_ST_START, EE_ST_PROBE, EE_ST_DUMP, EE_ST_DONE, EE_ST_NOCHIP, EE_ST_FAILED };
/* fw-B (midi/): the fw_id strings of b0.c and b1.c, and the debug block of
 * midi/common/debug.h (layout 2) */
#define SM_ID "KORE2-FW-A SM safe-mode test" /* safemode.c's fw_id, whole */
#define B0_ID "KORE2-FW-B B0 usb-midi loopback"
#define B1_ID "KORE2-FW-B B1 usb-midi din"
#define B2_ID "KORE2-FW-B B2 usb-midi controls"
#define B3_ID "KORE2-FW-B B3 usb-midi leds"
#define B4_ID "KORE2-FW-B B4 usb-midi display"
#define FWB_DBG_LEN 0x120  /* layout 5 (B4): the display's part ends there (midi/common/screen.h); layout 4 (B3) at 0x100, 3 (B2) at 0xD0, B0 and B1 at 0x80 */
#define FWB_REST_MS 3000   /* B2: how long the Controls port must stay silent with nobody at the panel */
#define FWB_DRIVER_MS 3000 /* how long the OS's class driver gets to bind after an enumeration */
#define FWB_QUIET_MS 500   /* an echo is back within a millisecond, a looped byte after 320 us on the wire */
#define FWB_LONG 2003      /* the long SysEx: F0 7D, 2000 bytes, F7; 0.64 s on the wire at 31,250 baud */
#define FWB_LONG_MS 8000
#define FWB_SETTLE_MS 1000 /* between giving the device back to the OS's driver and the peek's hold (notes 10.22: A11) */
/* Debug block of the clones: M1's is 0x92 bytes (fw/m1/m1.c), fw/common/debug.h
 * (M2 on) adds EP1 up to 0xBA. Reading the longer one is harmless for M1. */
#define DBG_LEN 0x134 /* fw/common/debug.h with FWA_MIDI (M6); the earlier blocks are shorter */
#define REENUM_MS 10000  /* a clone waits 1.5 s off the bus, then the host enumerates it */
#define EP1_QUIET_MS 150 /* a reply comes within microseconds; this much silence means none */
#define EP1_BURST 20
#define EP1_MAXREP 4
/* M5: the longest splash drawing pass allowed, in TH0 steps of 128 us: 4.0 ms,
 * about one 33-byte I2C read at 100 kHz, which stock's main loop also does */
#define M5_DRAW_PASS_MAX 31
#define LISTEN_MS 5000 /* M3: reports at rest; stock sends 04 about every 1.0 s and 03 every 1.18 s (notes 10.6) */
#define WALK_MS 600    /* M4: each LED alone this long */
#define WALK_ALL_MS 2000
#define ANIM_WAIT_MS 1500 /* M4: the clone's startup animation (about 0.5 s) must be over before the walk */
#define ASK_MS 180000  /* M5: how long a PLAY/STOP question waits */
#define LCD_CONTRAST 45 /* M5: the host picture's contrast, the splash's too (fw/common/splash.h) */
#define IO_PLAY 14     /* IO byte 1 bit 6, byte 1 bit 7 (FIRMWARE_NOTES 4.3) */
#define IO_STOP 15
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
        e->test = k2_image_has(&im, M0_ID)   ? FW_TEST_M0
                  : k2_image_has(&im, M1_ID) ? FW_TEST_M1
                  : k2_image_has(&im, M2_ID) ? FW_TEST_M2
                  : k2_image_has(&im, M3_ID) ? FW_TEST_M3
                  : k2_image_has(&im, M4_ID) ? FW_TEST_M4
                  : k2_image_has(&im, M5_ID) ? FW_TEST_M5
                  : k2_image_has(&im, M6_ID) ? FW_TEST_M6
                  : k2_image_has(&im, EE_ID) ? FW_TEST_EEDUMP
                  : k2_image_has(&im, SM_ID) ? FW_TEST_SAFEMODE
                  : k2_image_has(&im, B0_ID) ? FW_TEST_B0
                  : k2_image_has(&im, B1_ID) ? FW_TEST_B1
                  : k2_image_has(&im, B2_ID) ? FW_TEST_B2
                  : k2_image_has(&im, B3_ID) ? FW_TEST_B3
                  : k2_image_has(&im, B4_ID) ? FW_TEST_B4
                                             : FW_TEST_NONE;
    }
    SDL_free(names);
    SDL_qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}

int fw_scan2(const char *dir, const char *dir2, fw_entry *out, int max)
{
    int n = fw_scan(dir, out, max);
    if (dir2 && dir2[0] && n < max)
        n += fw_scan(dir2, out + n, max - n);
    return n;
}

const char *fw_test_name(fw_test t)
{
    return t == FW_TEST_M0   ? "M0 counter check"
           : t == FW_TEST_M1 ? "M1 enumeration check"
           : t == FW_TEST_M2 ? "M2 EP1 check"
           : t == FW_TEST_M3 ? "M3 input check"
           : t == FW_TEST_M4 ? "M4 output check"
           : t == FW_TEST_M5 ? "M5 LCD check"
           : t == FW_TEST_M6 ? "M6 MIDI check"
           : t == FW_TEST_EEDUMP ? "EE U101 EEPROM dump"
           : t == FW_TEST_SAFEMODE ? "SM safe-mode test"
           : t == FW_TEST_B0 ? "B0 USB-MIDI echo check"
           : t == FW_TEST_B1 ? "B1 MIDI DIN check"
           : t == FW_TEST_B2 ? "B2 controls check"
           : t == FW_TEST_B3 ? "B3 LED check"
           : t == FW_TEST_B4 ? "B4 display check"
           : t == FW_TEST_RESCUE ? "rescue through the bare chip"
           : t == FW_TEST_AUTOLOAD ? "B5 loader check (kore2-midi)"
                             : "load + verify only";
}

void fw_autoload_entry(fw_entry *e, const fw_entry *image)
{
    *e = *image;
    snprintf(e->name, sizeof e->name, "LOADER (%.40s)", image->name);
    e->test = FW_TEST_AUTOLOAD;
}

int fw_newest_fwb(const fw_entry *list, int n)
{
    int best = -1;
    for (int i = 0; i < n; i++)
        if (list[i].ok && list[i].test >= FW_TEST_B0 && list[i].test <= FW_TEST_B4 &&
            (best < 0 || list[i].test > list[best].test))
            best = i;
    return best;
}

void fw_rescue_entry(fw_entry *e)
{
    memset(e, 0, sizeof *e);
    SDL_strlcpy(e->name, "RESCUE (JP2 cap off)", sizeof e->name);
    e->ok = 1;
    e->test = FW_TEST_RESCUE;
}

/* ---- worker ---- */

enum { JOB_LOAD, JOB_PEEK };

struct fw_worker {
    SDL_Mutex *lock;
    SDL_Thread *th;
    SDL_AtomicInt quit;
    source *src;  /* the live view, held off the device while the bench uses EP1; set before any job */
    fw_status st; /* guarded by lock */
    /* job input, written before the thread starts */
    int job;
    fw_entry entry;
    /* device memory, guarded by lock */
    int held_known;
    uint8_t held_bus, held_addr; /* the device instance left held; a replug changes these */
    fw_test running;             /* the test of the image last loaded good, so peeks decode its layout */
    /* replug watch (UI thread via fw_observe_source, worker arms it), guarded by lock.
     * watch_rescue: the same watch, armed by SM for stock's firmware started
     * from RAM out of the backup, with no replug: it passes its check and
     * leaves the device state as it is. rescue_play: the rescue through the
     * bare chip wants more than input: PLAY down alone, then up (play_down
     * marks the half seen), since stock sends a report whatever its I2C read
     * returned, so a cut-off panel still gives input of stale bytes. */
    int watch, saw_lost, replug_check, watch_rescue, rescue_play, play_down;
    char backup[600]; /* the backup of U101 to load from (--backup), "" = the newest next to the app; guarded by lock */
    long base_events;
    /* M3's controls watch: input of each kind from the clone, guarded by lock */
    int ctl_watch, ctl_check, ctl_based, ctl_missing;
    long ctl_base[5];
    /* M4's answer watch: Play or Stop pressed on the clone after the LED walk,
     * then the controls check (ans_next), guarded by lock */
    int ans_watch, ans_check, ans_next, ans_based;
    uint32_t ans_down;
    /* M5 asks from the worker and waits (ask): the answer lands in ans_result */
    int ans_sync;
    ck_state ans_result;
    uint32_t seen_down; /* the clone's buttons held, as the live view last saw them */
    int m5_replug;      /* m5_display armed the replug watch itself (worker only) */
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

/* The journal and the terminal get the whole line; the panel's copy is cut
 * at FW_LOGW (a line of the peek was cut there on 2026-11-17). */
#define FW_JLINE 640
static void wlog(fw_worker *w, const char *fmt, ...)
{
    char b[FW_JLINE];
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
    if (n > FW_CHECKS) /* SET_CHECKS stops this at compile time; check[] is followed by n_check */
        n = FW_CHECKS;
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.title, title, sizeof w->st.title);
    w->st.n_check = n;
    for (int i = 0; i < n; i++) {
        memset(&w->st.check[i], 0, sizeof w->st.check[i]);
        SDL_strlcpy(w->st.check[i].name, names[i], sizeof w->st.check[i].name);
    }
    SDL_UnlockMutex(w->lock);
}

/* A check list's length from the array itself, bounded by check[]'s size. */
#define SET_CHECKS(w, title, names)                                                                     \
    do {                                                                                                \
        _Static_assert(SDL_arraysize(names) <= FW_CHECKS, "more checks than fw_status.check[] holds"); \
        set_checks(w, title, names, (int)SDL_arraysize(names));                                         \
    } while (0)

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
    wlog(w, "device %04x:%04x bcdDevice 0x%04x, bus %u address %u", info.vid, info.pid, info.bcd_device, info.bus,
         info.address);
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
    w->watch_rescue = 0;
    w->rescue_play = 0;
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

/* ---- EE: the U101 dump (fw/eedump) ---- */

enum { CE_RAMTEST, CE_LOAD, CE_DONE, CE_CHIP, CE_SUM, CE_HEADER, CE_AGAIN, CE_FILE, CE_REPLUG };

static const char *ee_state_name(unsigned s)
{
    static const char *const n[] = {"starting", "probing", "dumping", "done", "no chip answered", "failed"};
    return s < SDL_arraysize(n) ? n[s] : "?";
}

static void ee_log_status(fw_worker *w, const uint8_t *s)
{
    wlog(w, "EE status: %.4s v%u boots %u, state %u (%s), chip 0x%02x (ack map %02x, %u address bytes), done %u, "
            "errors %u (last %u, most tries %u), wrap %u, sum %04x, I2CTL %02x, buffer 0x%04x+0x%04x",
         (const char *)s, s[4], s[5], s[6], ee_state_name(s[6]), s[7], s[8], s[9], le16(s + 0x0A), le16(s + 0x0C),
         s[0x0E], s[0x13], s[0x0F], le16(s + 0x10), s[0x12], le16(s + 0x34), le16(s + 0x36));
}

/* The FX2's boot formats (TRM): byte 0 is C0 (VID, PID, DID and a config
 * byte follow; the core enumerates by itself) or C2 (the same header, then
 * records of a 16-bit length, MSB first, with bit 15 marking the last one, a
 * 16-bit address, MSB first, and the data; the last record writes 0 to
 * CPUCS). Logs the header and the records and looks for the serial string,
 * whose offset is logged but never its content. Returns 1 for a C0 header
 * with the KORE 2's IDs or a C2 image that walks cleanly to its CPUCS
 * record. */
static int ee_decode(fw_worker *w, const uint8_t *d, unsigned n, char *note, size_t cap)
{
    if (d[0] != 0xC0 && d[0] != 0xC2) {
        snprintf(note, cap, "no C0/C2: %02x %02x %02x %02x", d[0], d[1], d[2], d[3]);
        wlog(w, "EE: the dump does not start with an FX2 boot header (C0 or C2): %02x %02x %02x %02x %02x %02x %02x %02x",
             d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        return 0;
    }
    unsigned vid = le16(d + 1), pid = le16(d + 3), did = le16(d + 5), cfg = d[7];
    wlog(w, "EE header: %02X, VID %04x PID %04x bcdDevice %04x, config %02x (I2C %s%s)", d[0], vid, pid, did, cfg,
         cfg & 0x01 ? "400 kHz" : "100 kHz", cfg & 0x40 ? ", DISCON set" : "");
    /* A C0 part enumerates with the header's IDs, so they must be the KORE
     * 2's. A C2 load sets RENUM, so the firmware's own descriptors answer the
     * host and the header's IDs are unused unless the firmware clears RENUM,
     * which v8 does not: the tester's unit has 0000:0000 there (notes 10.24). */
    int ids = vid == 0x17cc && pid == 0x4712;
    if (!ids)
        wlog(w, d[0] == 0xC0 ? "EE: the header's VID/PID are not the KORE 2's 17cc:4712"
                             : "EE: the header's VID/PID are not 17cc:4712; a C2 load does not use them (the firmware "
                               "enumerates with its own descriptors)");
    if (d[0] == 0xC0) {
        snprintf(note, cap, "C0 %04x:%04x, no firmware", vid, pid);
        return ids;
    }
    unsigned off = 8, recs = 0, bytes = 0, lo = 0xFFFF, hi = 0;
    int ended = 0, cpucs = 0;
    while (off + 4 <= n) {
        unsigned len = (unsigned)(d[off] & 0x7f) << 8 | d[off + 1], addr = (unsigned)d[off + 2] << 8 | d[off + 3];
        int last = d[off] & 0x80;
        if (off + 4 + len > n) {
            wlog(w, "EE: record %u at dump offset 0x%04x (%u B to 0x%04x) runs past the dump", recs + 1, off, len, addr);
            break;
        }
        recs++;
        if (recs <= 16)
            wlog(w, "EE record %u: %u B to 0x%04x%s", recs, len, addr, last ? " (last)" : "");
        if (last) {
            ended = 1;
            cpucs = len == 1 && addr == 0xE600 && d[off + 4] == 0x00;
            off += 4 + len;
            break;
        }
        bytes += len;
        if (addr < lo)
            lo = addr;
        if (addr + len > hi)
            hi = addr + len;
        off += 4 + len;
    }
    unsigned ff = 0;
    for (unsigned i = off; i < n; i++)
        ff += d[i] == 0xFF;
    wlog(w, "EE: %u records, %u firmware bytes in 0x%04x..0x%04x; the image ends at dump offset 0x%04x%s; %u of the %u bytes "
            "after it are FF",
         recs, bytes, lo, hi ? hi - 1 : 0, off, ended ? (cpucs ? ", last record CPUCS = 00" : ", last record is NOT CPUCS = 00")
                                                  : " with no last record", ff, n - off);
    /* the serial string, as v8 keeps it: a UTF-16 string descriptor "SN-..." */
    for (unsigned i = 8; i + 6 <= off; i++)
        if (d[i] == 'S' && d[i + 1] == 0 && d[i + 2] == 'N' && d[i + 3] == 0 && d[i + 4] == '-' && d[i + 5] == 0) {
            unsigned len = i >= 2 && d[i - 1] == 3 ? d[i - 2] : 0;
            wlog(w, "EE: the unit's serial string sits at dump offset 0x%04x (%u-byte descriptor); not shown", i - 2, len);
            break;
        }
    snprintf(note, cap, "C2 %04x:%04x %u recs %u B", vid, pid, recs, bytes);
    return ended && cpucs;
}

/* Writes the 8 KB next to the app (or in the current directory). */
static int ee_save(fw_worker *w, const uint8_t *buf, char *name, size_t cap)
{
    SDL_Time now;
    SDL_DateTime dt;
    SDL_strlcpy(name, "u101.bin", cap);
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
        snprintf(name, cap, "u101-%04d%02d%02d-%02d%02d%02d.bin", dt.year, dt.month, dt.day, dt.hour, dt.minute,
                 dt.second);
    const char *base = SDL_GetBasePath();
    char path[700];
    for (int where = 0; where < 2; where++) {
        snprintf(path, sizeof path, "%s%s", where == 0 && base ? base : "", name);
        FILE *fp = fopen(path, "wb");
        if (!fp) {
            wlog(w, "EE: cannot write %s: %s", path, strerror(errno));
            continue;
        }
        int ok = fwrite(buf, 1, EE_BUF_LEN, fp) == EE_BUF_LEN && !fclose(fp);
        if (ok) {
            wlog(w, "EE: saved the dump to %s (%u bytes). It holds this unit's serial number: send it to the project "
                    "owner only, not anywhere public.",
                 path, EE_BUF_LEN);
            return 0;
        }
        wlog(w, "EE: writing %s failed", path);
    }
    return -1;
}

static void ee_checks(fw_worker *w, k2_fx2 *f, const k2_fx2_cb *cb)
{
    static uint8_t p1[EE_PEEK_LEN], p2[EE_PEEK_LEN]; /* one job at a time */
    const uint8_t *st = p1 + (EE_STATUS - EE_BUF), *st2 = p2 + (EE_STATUS - EE_BUF);
    wlog(w, "EE: waiting %u ms for the dump, then one peek of 0x%04x..0x%04x (the buffer and the status block)",
         EE_WAIT_MS, EE_BUF, EE_BUF + EE_PEEK_LEN - 1);
    nap(w, EE_WAIT_MS);
    for (int attempt = 1;; attempt++) {
        if (quitting(w))
            return;
        set_check(w, CE_DONE, CK_RUN, NULL);
        if (k2_fx2_peek(f, EE_BUF, p1, EE_PEEK_LEN, cb) != K2_FX2_OK) {
            set_check(w, CE_DONE, CK_FAIL, "peek failed (see log)");
            skip_from(w, CE_CHIP);
            return;
        }
        store_peek(w, st);
        if (memcmp(st, "K2EE", 4)) {
            set_check(w, CE_DONE, CK_FAIL, "no K2EE magic: %02x %02x %02x %02x", st[0], st[1], st[2], st[3]);
            wlog(w, "EE: no K2EE magic, so the image did not run (or did not reach main)");
            skip_from(w, CE_CHIP);
            return;
        }
        ee_log_status(w, st);
        if (st[6] == EE_ST_DONE)
            break;
        if (st[6] == EE_ST_NOCHIP || st[6] == EE_ST_FAILED) {
            set_check(w, CE_DONE, CK_FAIL, "%s: %u B, %u errors", ee_state_name(st[6]), le16(st + 0x0A),
                      le16(st + 0x0C));
            if (st[7])
                set_check(w, CE_CHIP, CK_PASS, "0x%02x, %u-byte address, ack %02x", st[7], st[9], st[8]);
            else
                set_check(w, CE_CHIP, CK_FAIL, "no 0x50..0x57 answered");
            skip_from(w, CE_SUM);
            return;
        }
        if (attempt == 2) {
            set_check(w, CE_DONE, CK_FAIL, "still %s after 2 peeks", ee_state_name(st[6]));
            skip_from(w, CE_CHIP);
            return;
        }
        wlog(w, "EE: still %s with %u bytes; the peek restarted the image, waiting %u ms more", ee_state_name(st[6]),
             le16(st + 0x0A), EE_WAIT_MS + 2000);
        nap(w, EE_WAIT_MS + 2000);
    }
    set_check(w, CE_DONE, CK_PASS, "boots %u, %u errors, tries %u", st[5], le16(st + 0x0C), st[0x13]);

    static const char *const wrap[] = {"size unknown", "8 KB part", "larger part", "size read failed"};
    set_check(w, CE_CHIP, CK_PASS, "0x%02x %u-byte addr, %s", st[7], st[9], wrap[st[0x0F] & 3]);
    if (st[8] != (1u << (st[7] - 0x50)))
        wlog(w, "EE: more than one 0x5x address acknowledged (map %02x); the dump came from 0x%02x", st[8], st[7]);
    if (st[7] != 0x51)
        wlog(w, "EE: the chip is not at 0x51, where the FX2 expects a two-byte-address boot EEPROM");

    unsigned sum = 0;
    for (unsigned i = 0; i < EE_BUF_LEN; i++)
        sum += p1[i];
    sum &= 0xFFFF;
    set_check(w, CE_SUM, sum == le16(st + 0x10) ? CK_PASS : CK_FAIL, "host %04x, image %04x", sum, le16(st + 0x10));

    char note[48];
    int ok = ee_decode(w, p1, EE_BUF_LEN, note, sizeof note);
    set_check(w, CE_HEADER, ok ? CK_PASS : CK_FAIL, "%s", note);

    wlog(w, "EE: peek 1's release restarted the image; waiting %u ms, then peek 2 to compare", EE_WAIT_MS);
    nap(w, EE_WAIT_MS);
    if (quitting(w))
        return;
    set_check(w, CE_AGAIN, CK_RUN, NULL);
    if (k2_fx2_peek(f, EE_BUF, p2, EE_PEEK_LEN, cb) != K2_FX2_OK) {
        set_check(w, CE_AGAIN, CK_FAIL, "peek 2 failed (see log)");
    } else {
        ee_log_status(w, st2);
        unsigned diff = 0;
        for (unsigned i = 0; i < EE_BUF_LEN; i++)
            if (p1[i] != p2[i]) {
                if (!diff)
                    wlog(w, "EE: the two dumps first differ at EEPROM offset 0x%04x (%02x vs %02x)", i, p1[i], p2[i]);
                diff++;
            }
        if (st2[6] != EE_ST_DONE)
            set_check(w, CE_AGAIN, CK_FAIL, "peek 2: %s", ee_state_name(st2[6]));
        else if (diff)
            set_check(w, CE_AGAIN, CK_FAIL, "%u bytes differ", diff);
        else if (st2[7] != st[7] || le16(st2 + 0x10) != le16(st + 0x10))
            set_check(w, CE_AGAIN, CK_FAIL, "chip/sum differ");
        else
            set_check(w, CE_AGAIN, CK_PASS, "8 KB identical, boots %u", st2[5]);
    }

    char name[64];
    if (ee_save(w, p1, name, sizeof name) == 0)
        set_check(w, CE_FILE, CK_PASS, "%s", name);
    else
        set_check(w, CE_FILE, CK_FAIL, "could not write the file");
}

/* ---- M1 and M2: the clone renumerates ---- */

enum { C1_STOCK, C1_RAMTEST, C1_LOAD, C1_REENUM, C1_DEVICE, C1_CONFIG, C1_OTHER, C1_STRINGS, C1_PEEK, C1_REPLUG };
enum { C2_STOCK, C2_STOCK_EP1, C2_RAMTEST, C2_LOAD, C2_REENUM, C2_DESCS, C2_EP1, C2_BURST, C2_PEEK, C2_REPLUG };
enum { C3_STOCK, C3_STOCK_EP1, C3_RAMTEST, C3_LOAD, C3_REENUM, C3_DESCS, C3_EP1, C3_READS, C3_REST, C3_PEEK,
       C3_CONTROLS, C3_REPLUG };
enum { C4_STOCK, C4_STOCK_EP1, C4_RAMTEST, C4_LOAD, C4_REENUM, C4_DESCS, C4_EP1, C4_READS, C4_REST, C4_OUT, C4_PEEK,
       C4_LEDS, C4_CONTROLS, C4_REPLUG };
/* M5 is M4's list up to the LEDs (same indices), then the two LCD questions */
enum { C5_LEDS = C4_LEDS, C5_SPLASH, C5_PICTURE, C5_CONTROLS, C5_REPLUG };
/* M6 is M5's list, then the MIDI loop (decided by the clone's EP1 session) */
enum { C6_LOOP = C5_REPLUG + 1 };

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

/* Every fw-A image reports 0xA0nn (fw/common/desc.h); stock reports 0x0008 or 0x000A. */
static int is_clone_bcd(unsigned bcd) { return (bcd >> 8) == 0xA0; }
static int is_fwb_bcd(unsigned bcd) { return (bcd >> 8) == 0xB0; }
/* NI's firmware as the FX2 booted it from U101: what midi/loader loads (kal_is_stock) */
static int kal_stock(const k2_fx2_info *in) { return in->vid == K2_VID && in->pid == K2_PID && in->bcd_device < 0x0100; }

/* Waits for the device to come back on a new address with the clone's
 * bcdDevice, polling every 200 ms. Every change on the bus meanwhile is
 * logged with its time since the release (the device going, a device
 * appearing, an address changing), so a clone that never comes back leaves a
 * timeline: the old firmware disconnects within milliseconds of the release,
 * and an attempt the host gives up on never shows up at all. */
static k2_fx2 *wait_clone(fw_worker *w, const k2_fx2_info *old, unsigned bcd, k2_fx2_info *now, unsigned *ms)
{
    Uint64 t0 = SDL_GetTicks();
    k2_fx2_info last = *old; /* what the bus showed when last logged */
    int present = 1;         /* the old device was there when the loader released it */
    while (!quitting(w) && SDL_GetTicks() - t0 < REENUM_MS) {
        k2_fx2_info in;
        k2_fx2 *f = k2_fx2_open(&in, NULL);
        unsigned t = (unsigned)(SDL_GetTicks() - t0);
        if (f) {
            if (in.bcd_device == bcd && (in.bus != old->bus || in.address != old->address)) {
                *now = in;
                *ms = t;
                return f;
            }
            if (!present || in.bcd_device != last.bcd_device || in.bus != last.bus || in.address != last.address)
                wlog(w, "clone: +%u ms: %04x:%04x on the bus as bcdDevice 0x%04x, bus %u address %u", t, in.vid,
                     in.pid, in.bcd_device, in.bus, in.address);
            present = 1;
            last = in;
            k2_fx2_close(f);
        } else if (present) {
            wlog(w, "clone: +%u ms: no KORE 2 on the bus (was bcdDevice 0x%04x, bus %u address %u)", t,
                 last.bcd_device, last.bus, last.address);
            present = 0;
        }
        SDL_Delay(200);
    }
    if (present)
        wlog(w, "clone: not back within %u ms; the bus still shows bcdDevice 0x%04x, bus %u address %u", REENUM_MS,
             last.bcd_device, last.bus, last.address);
    else
        wlog(w, "clone: not back within %u ms; no KORE 2 on the bus", REENUM_MS);
    return NULL;
}

/* Runs check idx while waiting for the clone. NULL (and the rest skipped) if it
 * did not come back. info (may be NULL) gets the clone's bus and address. */
static k2_fx2 *clone_back(fw_worker *w, const k2_fx2_info *before, unsigned bcd, int idx, k2_fx2_info *info)
{
    set_check(w, idx, CK_RUN, "waiting for it to come back");
    wlog(w, "clone: waiting up to %u ms for %s with bcdDevice 0x%04x on a new address", REENUM_MS,
         (bcd >> 8) == 0xB0 ? "1209:0001" : "17cc:4712", bcd);
    k2_fx2_info now;
    unsigned ms = 0;
    k2_fx2 *f = wait_clone(w, before, bcd, &now, &ms);
    if (!f) {
        set_check(w, idx, CK_FAIL, "not back as %x.%02x", bcd >> 8, bcd & 0xff);
        skip_from(w, idx + 1);
        return NULL;
    }
    set_check(w, idx, CK_PASS, "%x.%02x after %u ms", bcd >> 8, bcd & 0xff, ms);
    if (info)
        *info = now;
    wlog(w, "clone: back after %u ms as %04x:%04x bcdDevice 0x%04x, bus %u address %u", ms, now.vid, now.pid,
         now.bcd_device, now.bus, now.address);
    return f;
}

typedef struct {
    int ok;
    char note[48];
} part;

/* Compares the clone's descriptors with stock's, in four parts: device (apart
 * from bcdDevice), config + qualifier, other-speed (apart from the 64-byte
 * packets, fw/MILESTONES.md M1), strings 1-4 with a serial present. */
static void compare_descs(fw_worker *w, k2_fx2 *f, const desc_set *stock, part p[4])
{
    static desc_set clone; /* one job at a time */
    read_descs(w, f, &clone, "clone");
    wlog_hex(w, "clone device", clone.dev, clone.dev_n);
    wlog_hex(w, "clone config", clone.cfg, clone.cfg_n);
    wlog_hex(w, "clone other-speed", clone.other, clone.other_n);

    static const int bcd_at[] = {12, 13};
    int at = clone.dev_n == 18 ? first_diff(stock->dev, stock->dev_n, clone.dev, clone.dev_n, bcd_at, 2) : 0;
    p[0].ok = at < 0;
    if (p[0].ok)
        snprintf(p[0].note, sizeof p[0].note, "stock except bcdDevice");
    else if (clone.dev_n < 0)
        snprintf(p[0].note, sizeof p[0].note, "device read failed (%d)", clone.dev_n);
    else
        snprintf(p[0].note, sizeof p[0].note, "device differs at byte %d", at);

    int c = first_diff(stock->cfg, stock->cfg_n, clone.cfg, clone.cfg_n, NULL, 0);
    int q = first_diff(stock->qual, stock->qual_n, clone.qual, clone.qual_n, NULL, 0);
    p[1].ok = clone.cfg_n > 0 && c < 0 && clone.qual_n > 0 && q < 0;
    snprintf(p[1].note, sizeof p[1].note, p[1].ok ? "config + qualifier = stock"
                                          : c >= 0 ? "config differs at byte %d"
                                                   : "qualifier differs at byte %d",
             c >= 0 ? c : q);

    static const int mps_at[] = {22, 23, 29, 30};
    int o = first_diff(stock->other, stock->other_n, clone.other, clone.other_n, mps_at, 4);
    int mps_ok = clone.other_n == 32 && le16(clone.other + 22) == 64 && le16(clone.other + 29) == 64;
    p[2].ok = o < 0 && mps_ok;
    snprintf(p[2].note, sizeof p[2].note, p[2].ok ? "stock except 64 B packets"
                                          : o >= 0 ? "other-speed differs at byte %d"
                                                   : "other-speed packets not 64",
             o);

    int bad = -1;
    for (int i = 0; i < 5 && bad < 0; i++)
        if (clone.str_n[i] <= 0 || first_diff(stock->str[i], stock->str_n[i], clone.str[i], clone.str_n[i], NULL, 0) >= 0)
            bad = i;
    int serial_ok = clone.str_n[5] >= 2 && clone.str[5][1] == 3;
    int serial_same = serial_ok && first_diff(stock->str[5], stock->str_n[5], clone.str[5], clone.str_n[5], NULL, 0) < 0;
    p[3].ok = bad < 0 && serial_ok;
    if (bad >= 0)
        snprintf(p[3].note, sizeof p[3].note, "string %d differs", bad);
    else if (!serial_ok)
        snprintf(p[3].note, sizeof p[3].note, "serial string missing");
    else
        snprintf(p[3].note, sizeof p[3].note, serial_same ? "1-4 stock, serial stock" : "1-4 stock, serial placeholder");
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

/* Decodes a clone's debug block into the log: M1's (fw/m1/m1.c) or, from M2
 * on, fw/common/debug.h, which keeps M1's first 0x92 bytes and adds EP1. */
static void log_dbg_block(fw_worker *w, const uint8_t *d)
{
    char tag[5] = {(char)d[0], (char)d[1], (char)d[2], (char)d[3], 0};
    wlog(w, "%s layout: boots %u, flags %02x (%s, %s), config %u, alt %u, %u setups, %u stalled, %u bus resets", tag,
         d[4], d[5], d[5] & 1 ? "high speed" : "full speed", d[5] & 2 ? "configured" : "not configured", d[6], d[7],
         le16(d + 8), le16(d + 10), d[12]);
    unsigned n = le16(d + 8) < 16 ? le16(d + 8) : 16, ring = d[13] & 15, mask = le16(d + 0x90);
    for (unsigned k = 0; k < n; k++) {
        unsigned slot = (ring + 16 - n + k) & 15;
        const uint8_t *s = d + 16 + slot * 8;
        wlog(w, "  setup %02x %02x %02x %02x %02x %02x %02x %02x  %s%s", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7],
             req_name(s), mask >> slot & 1 ? "  STALLED" : "");
    }
    if (memcmp(d, "K2M", 3) || d[3] < '2' || d[3] > '9')
        return;
    unsigned cmds = le16(d + 0x92);
    wlog(w, "%s EP1: %u commands, %u replies, AUTO_MSG io %02x analog %02x erp %02x", tag, cmds, le16(d + 0x94),
         d[0x96], d[0x97], d[0x98]);
    n = cmds < 8 ? cmds : 8;
    ring = d[0x0E] & 7;
    for (unsigned k = 0; k < n; k++) {
        const uint8_t *e = d + 0x9A + ((ring + 8 - n + k) & 7) * 4;
        wlog(w, "  ep1 cmd %02x, %u B: %02x %02x %02x", e[1], e[0], e[1], e[2], e[3]);
    }
    if (d[0x0F] < 3)
        return;
    wlog(w, "%s inputs: reports IO %u, analog %u, encoders %u; interrupts INT0 IO %u, INT0 analog %u, INT1 %u", tag,
         le16(d + 0xBA), le16(d + 0xBC), le16(d + 0xBE), le16(d + 0xC0), le16(d + 0xC2), le16(d + 0xC4));
    wlog(w, "%s inputs: I2C errors %u (last status %u); pins at boot %02x, now %02x (b0 PA0, b1 PA1, b3 PC3); "
            "pending %02x; I2CTL %02x; IOE %02x; last report %02x",
         tag, d[0xC6], d[0xC7], d[0xC8], d[0xC9], d[0xCA], d[0xCB], d[0xCC], d[0xCD]);
    wlog(w, "%s inputs: IO block at boot %02x %02x %02x %02x %02x %02x %02x", tag, d[0xD0], d[0xD1], d[0xD2], d[0xD3],
         d[0xD4], d[0xD5], d[0xD6]);
    if (d[0x0F] < 4)
        return;
    wlog(w, "%s outputs: power-up config status %u; animation %u passes, phase %u, step %u, %s", tag, d[0xDE],
         le16(d + 0xD8), le16(d + 0xDA), d[0xDC], d[0xDD] ? "ended" : "STILL RUNNING");
    wlog(w, "%s outputs: I2C writes %u, failed %u (last status %u, last failed address %02x); 0c x%u, 0f x%u", tag,
         le16(d + 0xE0), d[0xDF], d[0xE2], d[0xE3], le16(d + 0xE4), le16(d + 0xE6));
    char hex[3 * 32 + 1];
    for (int i = 0; i < 32; i++)
        snprintf(hex + 3 * i, 4, " %02x", d[0xE8 + i]);
    wlog(w, "%s outputs: last 0c LEDs%s", tag, hex);
    for (int i = 0; i < 11; i++)
        snprintf(hex + 3 * i, 4, " %02x", d[0x108 + i]);
    wlog(w, "%s outputs: last 0f config%s", tag, hex);
    if (d[0x0F] < 5)
        return;
    static const char *const states[] = {"init",    "init wait 1", "init wait 2", "clearing",
                                         "idle",    "sending",     "the host's",  "drawing"};
    char bl[24];
    if (d[0x120] == 0xFF)
        snprintf(bl, sizeof bl, "not yet");
    else if (d[0x120] == 0xFE)
        snprintf(bl, sizeof bl, "skipped (host 0c first)");
    else
        snprintf(bl, sizeof bl, "status %u", d[0x120]);
    wlog(w, "%s lcd: 08 x%u, %u bytes on the bus, last 08 type %02x n %u", tag, le16(d + 0x114), le16(d + 0x116),
         d[0x118], d[0x119]);
    wlog(w, "%s lcd: splash %s, scene %u, %u frames, %u ticks; backlight %s; contrast %u; longest drawing pass %.1f ms, "
            "page send %.1f ms",
         tag, d[0x11A] < 8 ? states[d[0x11A]] : "?", d[0x11B], le16(d + 0x11C), le16(d + 0x11E), bl, d[0x121],
         d[0x122] * 0.128, d[0x123] * 0.128);
    if (d[0x0F] < 6)
        return;
    wlog(w, "%s midi: %u bytes in, %u out, %u reports 06; %u dropped (ring full), %u sends gave up; ring %u/%u", tag,
         le16(d + 0x124), le16(d + 0x126), le16(d + 0x128), d[0x12A], d[0x12B], d[0x12C], d[0x12D]);
    wlog(w, "%s midi: SCON0 %02x T2CON %02x RCAP2 %02x%02x IE %02x IP %02x (stock: 50 34 ffe8, ES0 EA, PS0)", tag,
         d[0x12E], d[0x12F], d[0x130], d[0x131], d[0x132], d[0x133]);
}

/* Peeks the debug block while the clone runs, into check idx: 0xA0 still
 * answers, and the block says what the host did. 1 if the block is there and
 * the host configured the device (the caller sets PASS). The release restarts
 * the clone, which renumerates. */
static int peek_clone(fw_worker *w, k2_fx2 *f, int idx, const char *magic, uint8_t d[DBG_LEN])
{
    set_check(w, idx, CK_RUN, NULL);
    cb_ctx cc = {w, -1, -1};
    k2_fx2_cb cb = {cb_log, NULL, &cc};
    if (k2_fx2_peek(f, M0_ADDR, d, DBG_LEN, &cb) != K2_FX2_OK) {
        set_check(w, idx, CK_FAIL, "peek failed (see log)");
        return 0;
    }
    store_peek(w, d);
    wlog(w, "clone: the peek restarted it, so it renumerates once more");
    if (memcmp(d, magic, 4)) {
        set_check(w, idx, CK_FAIL, "no %s magic", magic);
        return 0;
    }
    log_dbg_block(w, d);
    if (!(d[5] & 2)) {
        set_check(w, idx, CK_FAIL, "NOT configured, %u setups", le16(d + 8));
        return 0;
    }
    return 1;
}

static void m1_checks(fw_worker *w, const k2_fx2_info *before, unsigned bcd, const desc_set *stock)
{
    k2_fx2 *f = clone_back(w, before, bcd, C1_REENUM, NULL);
    if (!f)
        return;
    part p[4];
    compare_descs(w, f, stock, p);
    for (int i = 0; i < 4; i++)
        set_check(w, C1_DEVICE + i, p[i].ok ? CK_PASS : CK_FAIL, "%s", p[i].note);
    nap(w, 500);
    uint8_t d[DBG_LEN];
    if (peek_clone(w, f, C1_PEEK, "K2M1", d))
        set_check(w, C1_PEEK, CK_PASS, "cfg %u alt %u, %u setups", d[6], d[7], le16(d + 8));
    k2_fx2_close(f);
}

/* ---- M2: EP1, compared with stock ---- */

/* Commands whose stock reply is fixed and which change nothing on stock v8
 * (handlers read at 0x07FD..0x09EF, FIRMWARE_NOTES 4.2): 05 and 09 only set a
 * reply length, 0a/0d/0e and everything from 0x10 take the default path. Step
 * STEP_INFO is the reference for the back-to-back run. */
typedef struct {
    const char *what;
    uint8_t a[4];
    int an;
    uint8_t b[4]; /* bn > 0: sent right after a, before reading, so two commands queue */
    int bn;
} ep1_step;

static const ep1_step ep1_script[] = {
    {"0b 00 00 00 AUTO_MSG off", {0x0b, 0, 0, 0}, 4, {0}, 0},
    {"01 GET_DEVICE_INFO", {0x01}, 1, {0}, 0},
    {"05 WRITE_IO", {0x05}, 1, {0}, 0},
    {"09 AUDIO_PARAMS", {0x09}, 1, {0}, 0},
    {"0a unused", {0x0a}, 1, {0}, 0},
    {"0d unused", {0x0d}, 1, {0}, 0},
    {"0e unused", {0x0e}, 1, {0}, 0},
    {"10 past the table", {0x10}, 1, {0}, 0},
    {"ff past the table", {0xff}, 1, {0}, 0},
    {"01 + 05 queued", {0x01}, 1, {0x05}, 1},
};
#define EP1_STEPS ((int)(sizeof ep1_script / sizeof ep1_script[0]))
#define STEP_INFO 1

typedef struct {
    int err; /* libusb error during the step, 0 if none */
    int n;   /* reply packets (only the first EP1_MAXREP are kept) */
    int len[EP1_MAXREP];
    uint8_t b[EP1_MAXREP][64];
} ep1_rec;

typedef struct {
    ep1_rec step[EP1_STEPS];
    int drained;  /* packets read after the first AUTO_MSG off */
    int stray;    /* unsolicited reports set aside during the steps */
    int burst_ok; /* back-to-back 01 replies equal to step STEP_INFO's */
    unsigned burst_ms;
    int sent; /* commands sent, for the debug block's count */
    /* M3 only (with_inputs): commands 04, 03, 02 with AUTO_MSG off, then the
     * reports heard in LISTEN_MS with AUTO_MSG 01 0a 05 (snd-usb-caiaq's) */
    int with_inputs;
    ep1_rec rd[3];
    int heard[3], heard_badlen;
    unsigned listen_ms;
    /* M4 on (with_outputs 4, 5 or 6): the replies to 0c all off and to NI's
     * default 0f; M5 (5) also to 08 00 00, an LCD command with no bytes; M6 (6)
     * also to 06 00 and to 07 with MIDI_SYSEX, and the MIDI that came back
     * meanwhile (a cable from MIDI OUT to MIDI IN) */
    int with_outputs;
    ep1_rec out[5];
    uint8_t loop[64];
    int loop_n;
} ep1_run;

/* M3's three blocks, in the order of the reads: report code, length, block bytes. */
static const struct {
    uint8_t code;
    int len, block;
    const char *what;
} kinds[3] = {{0x04, 9, 7, "IO"}, {0x03, 33, 9, "analog"}, {0x02, 33, 16, "encoders"}};

static int kind_of(uint8_t code)
{
    for (int k = 0; k < 3; k++)
        if (kinds[k].code == code)
            return k;
    return -1;
}

/* Unsolicited reports (FIRMWARE_NOTES 4.2): never a reply to the script's commands. */
static int is_report(uint8_t c) { return c == 0x02 || c == 0x03 || c == 0x04 || c == 0x06; }

static int same_rec(const ep1_rec *a, const ep1_rec *b)
{
    if (a->err || b->err || a->n != b->n || a->n > EP1_MAXREP)
        return 0;
    for (int i = 0; i < a->n; i++)
        if (a->len[i] != b->len[i] || memcmp(a->b[i], b->b[i], (size_t)a->len[i]))
            return 0;
    return 1;
}

static void describe(const ep1_rec *e, char *out, size_t cap)
{
    size_t k = 0;
    out[0] = 0;
    if (e->err) {
        snprintf(out, cap, "libusb error %d", e->err);
        return;
    }
    if (!e->n) {
        snprintf(out, cap, "no reply");
        return;
    }
    for (int i = 0; i < e->n && i < EP1_MAXREP && k + 8 < cap; i++) {
        k += (size_t)snprintf(out + k, cap - k, "%s%d B:", i ? " | " : "", e->len[i]);
        for (int j = 0; j < e->len[i] && k + 4 < cap; j++)
            k += (size_t)snprintf(out + k, cap - k, " %02x", e->b[i][j]);
    }
    if (e->n > EP1_MAXREP && k + 16 < cap)
        snprintf(out + k, cap - k, " (+%d more)", e->n - EP1_MAXREP);
}

/* Plays ep1_script, then EP1_BURST back-to-back 01s, at the device through
 * libkore2 (interface claimed; the live view must be held off it). Returns 0,
 * or -1 if the device could not be opened. */
static void inputs_session(fw_worker *w, const char *who, k2_dev *d, ep1_run *r);
static void outputs_session(fw_worker *w, const char *who, k2_dev *d, ep1_run *r);

static int ep1_session(fw_worker *w, const char *who, ep1_run *r, int with_inputs, int with_outputs)
{
    memset(r, 0, sizeof *r);
    r->with_inputs = with_inputs;
    r->with_outputs = with_outputs;
    const char *err = NULL;
    k2_dev *d = k2_open(1, &err);
    if (!d) {
        wlog(w, "%s EP1: %s", who, err ? err : "open failed");
        return -1;
    }
    uint8_t buf[512];
    /* stop the report stream first (the live view turned it on), and drain it */
    static const uint8_t off[4] = {0x0b, 0, 0, 0};
    k2_send(d, off, sizeof off);
    r->sent++;
    while (r->drained < 2000 && k2_recv(d, buf, sizeof buf, EP1_QUIET_MS) > 0)
        r->drained++;
    wlog(w, "%s EP1: AUTO_MSG off, then %d packets drained", who, r->drained);

    for (int i = 0; i < EP1_STEPS && !quitting(w); i++) {
        const ep1_step *s = &ep1_script[i];
        ep1_rec *e = &r->step[i];
        int rc = k2_send(d, s->a, (size_t)s->an);
        r->sent++;
        if (rc >= 0 && s->bn) {
            rc = k2_send(d, s->b, (size_t)s->bn);
            r->sent++;
        }
        if (rc < 0)
            e->err = rc;
        while (e->n < 8) { /* every packet until EP1_QUIET_MS of silence */
            int n = k2_recv(d, buf, sizeof buf, EP1_QUIET_MS);
            if (n < 0)
                e->err = n;
            if (n <= 0)
                break;
            if (is_report(buf[0])) {
                r->stray++;
                continue;
            }
            if (e->n < EP1_MAXREP) {
                e->len[e->n] = n > 64 ? 64 : n;
                memcpy(e->b[e->n], buf, (size_t)e->len[e->n]);
            }
            e->n++;
        }
        char line[FW_LOGW - 60];
        describe(e, line, sizeof line);
        wlog(w, "%s EP1 %-24s -> %s", who, s->what, line);
    }

    /* back to back: each 01 needs OUT re-armed and IN taken before the next */
    const ep1_rec *ref = &r->step[STEP_INFO];
    Uint64 t0 = SDL_GetTicks();
    for (int i = 0; i < EP1_BURST && !quitting(w); i++) {
        static const uint8_t info[1] = {0x01};
        if (k2_send(d, info, 1) < 0)
            break;
        r->sent++;
        int n;
        do
            n = k2_recv(d, buf, sizeof buf, 1000);
        while (n > 0 && is_report(buf[0]));
        if (ref->n == 1 && n == ref->len[0] && !memcmp(buf, ref->b[0], (size_t)n))
            r->burst_ok++;
    }
    r->burst_ms = (unsigned)(SDL_GetTicks() - t0);
    wlog(w, "%s EP1: %d of %d back-to-back 01 replies match, %u ms", who, r->burst_ok, EP1_BURST, r->burst_ms);
    if (r->stray)
        wlog(w, "%s EP1: %d unsolicited reports set aside", who, r->stray);
    if (with_inputs)
        inputs_session(w, who, d, r);
    if (with_outputs)
        outputs_session(w, who, d, r);
    k2_close(d);
    return 0;
}

/* Sends pkt and keeps every packet until EP1_QUIET_MS of silence, setting
 * reports aside (M2's step loop, for one command). */
static void one_command(fw_worker *w, k2_dev *d, ep1_run *r, const uint8_t *pkt, size_t n, ep1_rec *e)
{
    uint8_t buf[512];
    (void)w;
    memset(e, 0, sizeof *e);
    int rc = k2_send(d, pkt, n);
    r->sent++;
    if (rc < 0)
        e->err = rc;
    while (e->n < 8) {
        int k = k2_recv(d, buf, sizeof buf, EP1_QUIET_MS);
        if (k < 0)
            e->err = k;
        if (k <= 0)
            break;
        if (is_report(buf[0])) {
            r->stray++;
            continue;
        }
        if (e->n < EP1_MAXREP) {
            e->len[e->n] = k > 64 ? 64 : k;
            memcpy(e->b[e->n], buf, (size_t)e->len[e->n]);
        }
        e->n++;
    }
}

/* M6: a SysEx for nobody (manufacturer 7d, non-commercial: every receiver
 * ignores it), so stock and the clone can send it on MIDI OUT whatever is
 * plugged in there. */
static const uint8_t MIDI_SYSEX[5] = {0xF0, 0x7D, 0x4B, 0x32, 0xF7};

/* Sends pkt and keeps every packet until EP1_QUIET_MS of silence. Packets
 * starting with `reply` are the reply; reports 06 (MIDI in) have their bytes
 * appended to r->loop; other reports are set aside. */
static void midi_command(k2_dev *d, ep1_run *r, const uint8_t *pkt, size_t n, uint8_t reply, ep1_rec *e)
{
    uint8_t buf[512];
    memset(e, 0, sizeof *e);
    int rc = k2_send(d, pkt, n);
    r->sent++;
    if (rc < 0)
        e->err = rc;
    while (e->n < 8) {
        int k = k2_recv(d, buf, sizeof buf, EP1_QUIET_MS);
        if (k < 0)
            e->err = k;
        if (k <= 0)
            break;
        if (buf[0] == reply && !(reply == 0x06 && e->n)) { /* a 06 reply comes once; any later 06 is MIDI in */
            if (e->n < EP1_MAXREP) {
                e->len[e->n] = k > 64 ? 64 : k;
                memcpy(e->b[e->n], buf, (size_t)e->len[e->n]);
            }
            e->n++;
        } else if (buf[0] == 0x06 && k >= 3) {
            for (int i = 0; i < buf[2] && 3 + i < k && r->loop_n < (int)sizeof r->loop; i++)
                r->loop[r->loop_n++] = buf[3 + i];
        } else
            r->stray++;
    }
}

/* M6: 06 00 first, with nothing received (so its reply is 06 00 00 on both),
 * then 07 with the SysEx on port 0. With a cable from MIDI OUT to MIDI IN the
 * SysEx comes straight back as reports 06, collected in r->loop. */
static void midi_session(fw_worker *w, const char *who, k2_dev *d, ep1_run *r)
{
    char line[FW_LOGW - 60];
    static const uint8_t rd[2] = {0x06, 0x00};
    uint8_t wr[3 + sizeof MIDI_SYSEX] = {0x07, 0x00, sizeof MIDI_SYSEX};
    memcpy(wr + 3, MIDI_SYSEX, sizeof MIDI_SYSEX);
    r->loop_n = 0;
    midi_command(d, r, rd, sizeof rd, 0x06, &r->out[3]);
    describe(&r->out[3], line, sizeof line);
    wlog(w, "%s EP1 06 00 MIDI read          -> %s", who, line);
    if (r->loop_n) /* MIDI in before anything was sent: something else is plugged into MIDI IN */
        wlog(w, "%s MIDI in before the 07: %d bytes; MIDI IN is not quiet", who, r->loop_n);
    r->loop_n = 0;
    midi_command(d, r, wr, sizeof wr, 0x07, &r->out[4]);
    describe(&r->out[4], line, sizeof line);
    wlog(w, "%s EP1 07 00 05 SysEx 7d to OUT  -> %s", who, line);
    if (r->loop_n) {
        char hex[3 * 64 + 1] = "";
        for (int i = 0; i < r->loop_n; i++)
            snprintf(hex + 3 * i, 4, " %02x", r->loop[i]);
        wlog(w, "%s MIDI in during the 07, as reports 06: %d bytes:%s", who, r->loop_n, hex);
    } else
        wlog(w, "%s MIDI in during the 07: nothing (no cable from MIDI OUT to MIDI IN)", who);
}

/* M4's commands, as NI's host sends them on connect: 0c with every LED off,
 * then 0f with the default touch sensitivity (libkore2 k2_cmd_config). The
 * last 0c and 0f a clone received are in its debug block. */
static const uint8_t leds_off[K2_NUM_LEDS] = {0};

static void outputs_session(fw_worker *w, const char *who, k2_dev *d, ep1_run *r)
{
    uint8_t pkt[64];
    char line[FW_LOGW - 60];
    size_t n = k2_cmd_leds(pkt, leds_off);
    one_command(w, d, r, pkt, n, &r->out[0]);
    describe(&r->out[0], line, sizeof line);
    wlog(w, "%s EP1 0c LEDs all off           -> %s", who, line);
    n = k2_cmd_config(pkt, (const uint8_t[K2_NUM_KNOBS]){0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e});
    one_command(w, d, r, pkt, n, &r->out[1]);
    describe(&r->out[1], line, sizeof line);
    wlog(w, "%s EP1 0f NI's default config    -> %s", who, line);
    if (r->with_outputs >= 5) { /* puts nothing on the LCD bus, on stock as on the clone */
        static const uint8_t none[3] = {0x08, 0x00, 0x00};
        one_command(w, d, r, none, sizeof none, &r->out[2]);
        describe(&r->out[2], line, sizeof line);
        wlog(w, "%s EP1 08 00 00 LCD, no bytes    -> %s", who, line);
    }
    if (r->with_outputs >= 6)
        midi_session(w, who, d, r);
}

/* M3: the three block reads as commands (AUTO_MSG is still off), then the
 * reports at rest. Stock and the clone get the same, so they compare. */
static void inputs_session(fw_worker *w, const char *who, k2_dev *d, ep1_run *r)
{
    uint8_t buf[512];
    for (int k = 0; k < 3 && !quitting(w); k++) {
        ep1_rec *e = &r->rd[k];
        uint8_t c = kinds[k].code;
        int rc = k2_send(d, &c, 1);
        r->sent++;
        if (rc < 0)
            e->err = rc;
        while (e->n < 8) {
            int n = k2_recv(d, buf, sizeof buf, EP1_QUIET_MS);
            if (n < 0)
                e->err = n;
            if (n <= 0)
                break;
            if (buf[0] != c) {
                r->stray++;
                continue;
            }
            if (e->n < EP1_MAXREP) {
                e->len[e->n] = n > 64 ? 64 : n;
                memcpy(e->b[e->n], buf, (size_t)e->len[e->n]);
            }
            e->n++;
        }
        char line[FW_LOGW - 60];
        describe(e, line, sizeof line);
        wlog(w, "%s EP1 %02x read %-15s -> %s", who, c, kinds[k].what, line);
    }
    static const uint8_t on[4] = {0x0b, 0x01, 0x0a, 0x05}, off[4] = {0x0b, 0, 0, 0};
    k2_send(d, on, sizeof on);
    r->sent++;
    Uint64 t0 = SDL_GetTicks(), t_end = t0 + LISTEN_MS;
    for (Uint64 now = t0; now < t_end && !quitting(w); now = SDL_GetTicks()) {
        int n = k2_recv(d, buf, sizeof buf, (unsigned)(t_end - now));
        if (n <= 0)
            break;
        int k = kind_of(buf[0]);
        if (k < 0)
            continue; /* the 0b acknowledgement */
        r->heard[k]++;
        if (n != kinds[k].len)
            r->heard_badlen++;
    }
    r->listen_ms = (unsigned)(SDL_GetTicks() - t0);
    k2_send(d, off, sizeof off);
    r->sent++;
    while (k2_recv(d, buf, sizeof buf, EP1_QUIET_MS) > 0)
        ;
    wlog(w, "%s at rest, AUTO_MSG 01 0a 05 for %u ms: 04 x%d, 03 x%d, 02 x%d%s", who, r->listen_ms, r->heard[0],
         r->heard[1], r->heard[2], r->heard_badlen ? ", SOME WITH THE WRONG LENGTH" : "");
}

/* Closes the live view's handle so the bench can claim the interface. */
static int hold_source(fw_worker *w)
{
    if (!w->src)
        return 1;
    source_hold(w->src, 1);
    for (int i = 0; i < 150 && !source_held(w->src); i++)
        SDL_Delay(20);
    int ok = source_held(w->src);
    wlog(w, ok ? "live view paused while the bench uses the device" : "the live view did not let go of the device within 3 s");
    return ok;
}

static void release_source(fw_worker *w)
{
    if (w->src)
        source_hold(w->src, 0);
}

static void m2_checks(fw_worker *w, const k2_fx2_info *before, unsigned bcd, const desc_set *stock, const ep1_run *ref)
{
    static ep1_run clone; /* one job at a time */
    k2_fx2 *f = clone_back(w, before, bcd, C2_REENUM, NULL);
    if (!f)
        return;
    part p[4];
    compare_descs(w, f, stock, p);
    int bad = -1;
    for (int i = 0; i < 4 && bad < 0; i++)
        if (!p[i].ok)
            bad = i;
    if (bad < 0)
        set_check(w, C2_DESCS, CK_PASS, "stock + the agreed bytes");
    else
        set_check(w, C2_DESCS, CK_FAIL, "%s", p[bad].note);

    set_check(w, C2_EP1, CK_RUN, NULL);
    if (ep1_session(w, "clone", &clone, 0, 0)) {
        set_check(w, C2_EP1, CK_FAIL, "open failed (see log)");
        set_check(w, C2_BURST, CK_SKIP, NULL);
    } else {
        int diff = -1;
        for (int i = 0; i < EP1_STEPS && diff < 0; i++)
            if (!same_rec(&ref->step[i], &clone.step[i]))
                diff = i;
        if (diff < 0)
            set_check(w, C2_EP1, CK_PASS, "all %d steps = stock", EP1_STEPS);
        else {
            char a[FW_LOGW - 60], b[FW_LOGW - 60];
            describe(&ref->step[diff], a, sizeof a);
            describe(&clone.step[diff], b, sizeof b);
            wlog(w, "M2: step \"%s\" differs: stock %s; clone %s", ep1_script[diff].what, a, b);
            set_check(w, C2_EP1, CK_FAIL, "differs: %.30s", ep1_script[diff].what);
        }
        set_check(w, C2_BURST, clone.burst_ok == EP1_BURST ? CK_PASS : CK_FAIL, "%d of %d in %u ms", clone.burst_ok,
                  EP1_BURST, clone.burst_ms);
    }

    nap(w, 300);
    uint8_t d[DBG_LEN];
    if (peek_clone(w, f, C2_PEEK, "K2M2", d)) {
        unsigned cmds = le16(d + 0x92);
        set_check(w, C2_PEEK, cmds >= (unsigned)clone.sent ? CK_PASS : CK_FAIL, "%u cmds, %u replies", cmds,
                  le16(d + 0x94));
        if (cmds < (unsigned)clone.sent)
            wlog(w, "M2: the bench sent %d commands, the clone counted %u", clone.sent, cmds);
    }
    k2_fx2_close(f);
}

/* ---- M3: inputs, compared with stock ---- */

/* The kinds the controls check waits for, as k2_event_type, with a short
 * name for the panel (a note shows 29 characters) and a long one for the log. */
static const struct {
    int type;
    const char *name, *longname;
} ctl_kinds[4] = {{K2_EV_BUTTON, "btn", "button"}, {K2_EV_TOUCH, "touch", "touch"}, {K2_EV_KNOB, "knob", "knob"},
                  {K2_EV_WHEEL, "wheel", "wheel"}};

/* prefix, then the kinds in mask: short names for a note, long ones for the log */
static void missing_note(const char *prefix, int mask, int longnames, char *out, size_t cap)
{
    size_t k = (size_t)snprintf(out, cap, "%s", prefix);
    for (int i = 0; i < 4 && k < cap; i++)
        if (mask >> i & 1)
            k += (size_t)snprintf(out + k, cap - k, " %s", longnames ? ctl_kinds[i].longname : ctl_kinds[i].name);
}

/* Arms the controls check: input of every kind in ctl_kinds from the clone. */
static void arm_controls(fw_worker *w, int idx)
{
    SDL_LockMutex(w->lock);
    w->ctl_watch = 1;
    w->ctl_check = idx;
    w->ctl_based = 0;
    w->ctl_missing = 0xF;
    SDL_strlcpy(w->st.prompt, "On the KORE 2: press a button, touch a knob, turn it, and turn the wheel",
                sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    char note[48];
    missing_note("do:", 0xF, 0, note, sizeof note);
    set_check(w, idx, CK_RUN, "%s", note);
    wlog(w, "controls: once the live view shows the firmware in RAM, press a button, touch a knob, turn it, and turn the "
            "wheel");
}

/* 1 if reply rec a (stock) and b (clone) to a block read have the same
 * length and both have a zero tail after the block (the dispatcher zeroes the
 * buffer); *same says whether the block bytes are equal too. */
static int same_shape(const ep1_rec *a, const ep1_rec *b, int k, int *same)
{
    *same = 0;
    if (a->err || b->err || a->n != 1 || b->n != 1 || a->len[0] != kinds[k].len || b->len[0] != kinds[k].len)
        return 0;
    for (int i = 1 + kinds[k].block; i < kinds[k].len; i++)
        if (a->b[0][i] || b->b[0][i])
            return 0;
    *same = !memcmp(a->b[0], b->b[0], (size_t)kinds[k].len);
    return 1;
}

/* Heartbeat counts agree if the clone heard some and within a quarter (and one) of stock's. */
static int near(int clone, int stock) { return clone > 0 && abs(clone - stock) <= 1 + stock / 4; }

/* ---- M4: the LED walk ---- */

/* What LED i lights, from libkore2's tables (FIRMWARE_NOTES 4.3, 5.4). */
static void led_name(int i, char *out, size_t cap)
{
    for (int k = 0; k < K2_NUM_KNOBS; k++) {
        if (k2_ring_led[k] == i) {
            snprintf(out, cap, "ring of knob %d", k + 1);
            return;
        }
        if (k2_softkey_led[k] == i) {
            snprintf(out, cap, "softkey of knob %d", k + 1);
            return;
        }
    }
    if (i == K2_LED_BACKLIGHT) {
        snprintf(out, cap, "LCD backlight");
        return;
    }
    if (i == 25) {
        snprintf(out, cap, "wheel ring");
        return;
    }
    for (int b = 0; b < 16; b++)
        if (k2_button_led[b] == i) {
            const widget *wd = layout_button(b);
            snprintf(out, cap, "button %s", wd ? wd->label : "?");
            return;
        }
    snprintf(out, cap, "not in the tables");
}

static void show_leds(fw_worker *w, const uint8_t *led, const char *prompt)
{
    SDL_LockMutex(w->lock);
    w->st.led_show = led != NULL;
    if (led)
        memcpy(w->st.led, led, sizeof w->st.led);
    SDL_strlcpy(w->st.prompt, prompt ? prompt : "", sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
}

/* Sends one 0c and waits until ms have passed, throwing away its echo. */
static int leds_for(fw_worker *w, k2_dev *d, const uint8_t *led, unsigned ms)
{
    uint8_t pkt[64], buf[512];
    size_t n = k2_cmd_leds(pkt, led);
    if (k2_send(d, pkt, n) < 0)
        return -1;
    Uint64 t_end = SDL_GetTicks() + ms;
    for (Uint64 now = SDL_GetTicks(); now < t_end && !quitting(w); now = SDL_GetTicks())
        k2_recv(d, buf, sizeof buf, (unsigned)(t_end - now));
    return 0;
}

/* The peek restarted the clone: waits for it, lets its startup animation
 * finish, then lights each LED alone, then all of them, while the screen shows
 * the control each should light. 0 if it ran. */
static int led_walk(fw_worker *w, const k2_fx2_info *last, unsigned bcd)
{
    k2_fx2_info now;
    unsigned ms = 0;
    k2_fx2 *f = wait_clone(w, last, bcd, &now, &ms);
    if (!f)
        return -1;
    k2_fx2_close(f);
    wlog(w, "M4: the clone is back after %u ms; its startup animation runs again, waiting %u ms", ms, ANIM_WAIT_MS);
    nap(w, ANIM_WAIT_MS);
    const char *err = NULL;
    k2_dev *d = k2_open(1, &err);
    if (!d) {
        wlog(w, "M4 walk: %s", err ? err : "open failed");
        return -1;
    }
    uint8_t buf[512];
    static const uint8_t off[4] = {0x0b, 0, 0, 0};
    k2_send(d, off, sizeof off);
    while (k2_recv(d, buf, sizeof buf, EP1_QUIET_MS) > 0)
        ;
    wlog(w, "M4 walk: each LED alone at 63 for %u ms, index 0..31, then all at 63 for %u ms", WALK_MS, WALK_ALL_MS);
    uint8_t led[K2_NUM_LEDS];
    int rc = 0;
    for (int i = 0; i < K2_NUM_LEDS && !rc && !quitting(w); i++) {
        char name[40], prompt[120];
        led_name(i, name, sizeof name);
        snprintf(prompt, sizeof prompt, "LED walk %d/32: LED %d = %s. Does the panel match the screen?", i + 1, i, name);
        memset(led, 0, sizeof led);
        led[i] = K2_LED_MAX;
        show_leds(w, led, prompt);
        rc = leds_for(w, d, led, WALK_MS);
    }
    if (!rc) {
        memset(led, K2_LED_MAX, sizeof led);
        show_leds(w, led, "LED walk: all 32 LEDs at 63");
        rc = leds_for(w, d, led, WALK_ALL_MS);
    }
    leds_for(w, d, leds_off, 50);
    show_leds(w, NULL, NULL);
    k2_close(d);
    wlog(w, rc ? "M4 walk: a send failed" : "M4 walk: done, all LEDs off");
    return rc;
}

/* Arms the LED walk's question (M4, B3): Play on the image for "every LED
 * matched", Stop for "not", then the controls check (next). */
static void arm_answer(fw_worker *w, int idx, int next)
{
    SDL_LockMutex(w->lock);
    w->ans_watch = 1;
    w->ans_check = idx;
    w->ans_next = next;
    w->ans_based = 0;
    SDL_strlcpy(w->st.prompt, "Did every LED light as the screen showed? Press PLAY for yes, STOP for no",
                sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    set_check(w, idx, CK_RUN, "PLAY = all matched, STOP = not");
    wlog(w, "LED walk: did every LED light as the screen showed? Press PLAY for yes, STOP for no (on the KORE 2)");
}

/* ---- M5: the display ---- */

/* Asks a PLAY/STOP question on the clone and waits for the answer, with the
 * live view running (the answer comes in through it). CK_PASS for PLAY,
 * CK_FAIL for STOP, CK_SKIP if stock came back, the app quit or ASK_MS
 * passed. */
static ck_state ask(fw_worker *w, int idx, const char *prompt)
{
    /* the bench has just let go of the device: wait until the live view reads
     * the clone again, so a press made as soon as the question shows counts */
    for (int i = 0; i < 100 && !quitting(w) &&
                    !(w->src && (is_clone_bcd(source_bcd(w->src)) || is_fwb_bcd(source_bcd(w->src))));
         i++)
        SDL_Delay(50);
    SDL_LockMutex(w->lock);
    w->ans_watch = 1;
    w->ans_sync = 1;
    w->ans_result = CK_RUN;
    w->ans_based = 0;
    w->ans_check = idx;
    w->ans_next = -1;
    SDL_strlcpy(w->st.prompt, prompt, sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    set_check(w, idx, CK_RUN, "PLAY = yes, STOP = no");
    wlog(w, "%s (on the KORE 2)", prompt);
    ck_state r = CK_RUN;
    Uint64 end = SDL_GetTicks() + ASK_MS;
    while (r == CK_RUN && !quitting(w) && SDL_GetTicks() < end) {
        SDL_Delay(50);
        SDL_LockMutex(w->lock);
        r = w->ans_result;
        SDL_UnlockMutex(w->lock);
    }
    SDL_LockMutex(w->lock);
    w->ans_watch = 0;
    w->ans_sync = 0;
    w->st.prompt[0] = 0;
    SDL_UnlockMutex(w->lock);
    if (r == CK_RUN)
        wlog(w, "no answer within %u s", ASK_MS / 1000);
    /* Let PLAY/STOP come up before the bench takes the device: a release the
     * live view misses would leave the button down for it, and the next
     * question would never see a new press. */
    for (int i = 0; i < 40 && !quitting(w); i++) {
        SDL_LockMutex(w->lock);
        uint32_t down = w->seen_down;
        SDL_UnlockMutex(w->lock);
        if (!(down & (1u << IO_PLAY | 1u << IO_STOP)))
            break;
        SDL_Delay(50);
    }
    return r == CK_RUN ? CK_SKIP : r;
}

static void card_pixel(uint8_t *fb, int x, int y)
{
    if (x >= 0 && x < K2_LCD_W && y >= 0 && y < 8 * K2_LCD_PAGES)
        fb[(y >> 3) * K2_LCD_W + x] |= (uint8_t)(1u << (y & 7));
}

static void card_block(uint8_t *fb, int x, int y, int size)
{
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++)
            card_pixel(fb, x + i, y + j);
}

/* The host picture: a frame on the outermost pixels, a solid square in each
 * corner, each a different size (8, 6, 4, 2 from top left, clockwise) so a
 * mirrored or shifted picture shows, both diagonals, a circle in the middle
 * and an arrow at the top. A column offset loses part of the frame on one
 * side (D4). */
static void test_card(uint8_t *fb)
{
    memset(fb, 0, K2_LCD_BYTES);
    for (int x = 0; x < 128; x++) {
        card_pixel(fb, x, 0);
        card_pixel(fb, x, 63);
    }
    for (int y = 0; y < 64; y++) {
        card_pixel(fb, 0, y);
        card_pixel(fb, 127, y);
    }
    card_block(fb, 2, 2, 8);     /* top left */
    card_block(fb, 120, 2, 6);   /* top right */
    card_block(fb, 122, 58, 4);  /* bottom right */
    card_block(fb, 2, 60, 2);    /* bottom left */
    for (int i = 0; i <= 88; i++) { /* diagonals from (20,12) to (108,52) */
        int y = 12 + i * 40 / 88;
        card_pixel(fb, 20 + i, y);
        card_pixel(fb, 20 + i, 64 - y);
    }
    for (int a = 0; a < 360; a += 2) {
        double t = a * 3.14159265358979 / 180;
        card_pixel(fb, 64 + (int)lround(14 * cos(t)), 32 + (int)lround(14 * sin(t)));
    }
    for (int i = 0; i < 6; i++) /* an arrow pointing up, under the top edge */
        for (int x = 64 - i; x <= 64 + i; x++)
            card_pixel(fb, x, 3 + i);
}

static void show_lcd(fw_worker *w, const uint8_t *fb)
{
    SDL_LockMutex(w->lock);
    w->st.lcd_show = fb != NULL;
    if (fb)
        memcpy(w->st.lcd, fb, sizeof w->st.lcd);
    SDL_UnlockMutex(w->lock);
}

/* After M5's LED walk: the walk's answer, then the backlight on and the
 * splash judged, then NI's init and the test card sent through 08 (the
 * first 08 ends the splash) and judged against the screen, then the
 * controls. The live view runs while the person answers; the bench holds it
 * off the device while it sends. */
static void m5_display(fw_worker *w)
{
    static k2_lcd lcd; /* one job at a time */
    static uint8_t card[K2_LCD_BYTES];
    /* The questions wait here in the worker, so the replug watch is armed now:
     * a replug instead of an answer must still be seen (load_and_check would
     * arm it only after the questions). */
    arm_replug(w, C5_REPLUG);
    set_check(w, C5_REPLUG, CK_RUN, "after the controls: replug");
    w->m5_replug = 1;
    release_source(w);
    ck_state a = ask(w, C5_LEDS, "Did every LED light as the screen showed? Press PLAY for yes, STOP for no");
    if (a == CK_SKIP) {
        set_check(w, C5_LEDS, CK_FAIL, "no answer");
        set_check(w, C5_SPLASH, CK_SKIP, NULL);
        set_check(w, C5_PICTURE, CK_SKIP, NULL);
        set_check(w, C5_CONTROLS, CK_SKIP, "no answer to the LEDs");
        return;
    }
    set_check(w, C5_LEDS, a, a == CK_PASS ? "PLAY: every LED matched" : "STOP: say which LED was wrong");
    wlog(w, a == CK_PASS ? "M5: the person pressed PLAY: every LED lit as the screen showed"
                         : "M5: the person pressed STOP: some LED did not light as the screen showed");

    /* the splash has been running since the peek's restart; light the display */
    uint8_t led[K2_NUM_LEDS] = {0};
    led[K2_LED_BACKLIGHT] = K2_LED_MAX;
    hold_source(w);
    const char *err = NULL;
    k2_dev *d = k2_open(1, &err);
    if (d) {
        leds_for(w, d, led, 100);
        k2_close(d);
        wlog(w, "M5: the backlight (LED 30) on; the splash should be on the display");
    } else
        wlog(w, "M5: %s", err ? err : "open failed");
    release_source(w);
    a = ask(w, C5_SPLASH, "Does the display show moving shapes and messages (the splash)? PLAY for yes, STOP for no");
    if (a == CK_SKIP) {
        set_check(w, C5_SPLASH, CK_FAIL, "no answer");
        set_check(w, C5_PICTURE, CK_SKIP, NULL);
        set_check(w, C5_CONTROLS, CK_SKIP, "no answer to the splash");
        return;
    }
    set_check(w, C5_SPLASH, a, a == CK_PASS ? "PLAY: the splash shows" : "STOP: say what the display shows");
    wlog(w, a == CK_PASS ? "M5: the person pressed PLAY: the splash is on the display"
                         : "M5: the person pressed STOP: the splash is not on the display as described");

    /* the host's picture, as NI's service would send it (libkore2) */
    test_card(card);
    hold_source(w);
    int rc = -1;
    d = k2_open(1, &err);
    if (d) {
        uint8_t buf[512];
        static const uint8_t off[4] = {0x0b, 0, 0, 0}; /* reports would only get in the way of the echoes */
        k2_send(d, off, sizeof off);
        while (k2_recv(d, buf, sizeof buf, EP1_QUIET_MS) > 0)
            ;
        k2_lcd_setup(&lcd, k2_lcd_send_usb, k2_lcd_delay_usb, d);
        rc = k2_lcd_init(&lcd, LCD_CONTRAST, 0);
        if (rc >= 0)
            rc = k2_lcd_blit(&lcd, card);
        k2_close(d);
        wlog(w, rc < 0 ? "M5: sending the picture failed (libusb %d)" : "M5: NI's LCD init (contrast %d) and the test "
                                                                         "picture sent through 08",
             rc < 0 ? rc : LCD_CONTRAST);
    } else
        wlog(w, "M5: %s", err ? err : "open failed");
    release_source(w);
    if (rc < 0) {
        set_check(w, C5_PICTURE, CK_FAIL, "send failed (see log)");
        arm_controls(w, C5_CONTROLS);
        return;
    }
    show_lcd(w, card);
    a = ask(w, C5_PICTURE,
            "Does the display show the picture on the screen: whole frame, 4 corner squares? PLAY for yes, STOP for no");
    show_lcd(w, NULL);
    if (a == CK_SKIP) {
        set_check(w, C5_PICTURE, CK_FAIL, "no answer");
        set_check(w, C5_CONTROLS, CK_SKIP, "no answer to the picture");
        return;
    }
    set_check(w, C5_PICTURE, a, a == CK_PASS ? "PLAY: same picture" : "STOP: say what differs");
    wlog(w, a == CK_PASS ? "M5: the person pressed PLAY: the display shows the picture as the screen does"
                         : "M5: the person pressed STOP: the display's picture differs from the screen's");
    arm_controls(w, C5_CONTROLS);
}

/* ---- M3 and M4 ---- */

/* level 3, 4 or 5: the milestone whose checks run (M4 and M5 add to M3's). */
static void m3_checks(fw_worker *w, const k2_fx2_info *before, unsigned bcd, const desc_set *stock, const ep1_run *ref,
                      int level)
{
    static ep1_run clone; /* one job at a time */
    int m4 = level >= 4;
    int c_peek = m4 ? C4_PEEK : C3_PEEK, c_controls = level >= 5 ? C5_CONTROLS : m4 ? C4_CONTROLS : C3_CONTROLS;
    const char *tag = level == 6 ? "M6" : level == 5 ? "M5" : m4 ? "M4" : "M3";
    k2_fx2_info at;
    k2_fx2 *f = clone_back(w, before, bcd, C3_REENUM, &at);
    if (!f)
        return;
    part p[4];
    compare_descs(w, f, stock, p);
    int bad = -1;
    for (int i = 0; i < 4 && bad < 0; i++)
        if (!p[i].ok)
            bad = i;
    if (bad < 0)
        set_check(w, C3_DESCS, CK_PASS, "stock + the agreed bytes");
    else
        set_check(w, C3_DESCS, CK_FAIL, "%s", p[bad].note);

    set_check(w, C3_EP1, CK_RUN, NULL);
    if (ep1_session(w, "clone", &clone, 1, m4 ? level : 0)) {
        set_check(w, C3_EP1, CK_FAIL, "open failed (see log)");
        set_check(w, C3_READS, CK_SKIP, NULL);
        set_check(w, C3_REST, CK_SKIP, NULL);
        if (m4)
            set_check(w, C4_OUT, CK_SKIP, NULL);
        if (level >= 6)
            set_check(w, C6_LOOP, CK_SKIP, NULL);
    } else {
        int diff = -1;
        for (int i = 0; i < EP1_STEPS && diff < 0; i++)
            if (!same_rec(&ref->step[i], &clone.step[i]))
                diff = i;
        if (diff >= 0) {
            char a[FW_LOGW - 60], b[FW_LOGW - 60];
            describe(&ref->step[diff], a, sizeof a);
            describe(&clone.step[diff], b, sizeof b);
            wlog(w, "%s: step \"%s\" differs: stock %s; clone %s", tag, ep1_script[diff].what, a, b);
            set_check(w, C3_EP1, CK_FAIL, "differs: %.30s", ep1_script[diff].what);
        } else if (clone.burst_ok != EP1_BURST)
            set_check(w, C3_EP1, CK_FAIL, "%d of %d back-to-back 01s", clone.burst_ok, EP1_BURST);
        else
            set_check(w, C3_EP1, CK_PASS, "%d steps = stock, %d/%d 01s", EP1_STEPS, clone.burst_ok, EP1_BURST);

        /* 04 must equal stock's: at rest the IO block is fixed (the wheel keeps its
         * count). 03 and 02 must have stock's shape; the encoder bytes drift, and
         * the analog ones do with a pedal plugged in. */
        int shape_ok = 1, io_same = 0, same[3];
        for (int k = 0; k < 3; k++) {
            if (!same_shape(&ref->rd[k], &clone.rd[k], k, &same[k])) {
                shape_ok = 0;
                wlog(w, "%s: read %02x: not the shape stock has (%d B, a zero tail after %d bytes)", tag, kinds[k].code,
                     kinds[k].len, 1 + kinds[k].block);
            }
            if (!same[k] && k > 0)
                wlog(w, "%s: read %02x: data differs from stock's (expected for %s)", tag, kinds[k].code,
                     k == 2 ? "the encoders" : "analog only with a pedal plugged in");
        }
        io_same = same[0];
        if (!shape_ok)
            set_check(w, C3_READS, CK_FAIL, "lengths or tails differ (log)");
        else if (!io_same)
            set_check(w, C3_READS, CK_FAIL, "04 differs: controls touched?");
        else
            set_check(w, C3_READS, CK_PASS, "04 = stock; 03, 02 shape ok");

        int rest_ok = !clone.heard_badlen && near(clone.heard[0], ref->heard[0]) && near(clone.heard[1], ref->heard[1]);
        set_check(w, C3_REST, rest_ok ? CK_PASS : CK_FAIL, "04 x%d (%d) 03 x%d (%d)%s", clone.heard[0], ref->heard[0],
                  clone.heard[1], ref->heard[1], clone.heard_badlen ? " len!" : "");
        if (!rest_ok)
            wlog(w, "%s: at rest the clone sent 04 x%d, 03 x%d, 02 x%d; stock 04 x%d, 03 x%d, 02 x%d", tag,
                 clone.heard[0], clone.heard[1], clone.heard[2], ref->heard[0], ref->heard[1], ref->heard[2]);

        if (m4) { /* each a 1-byte echo on stock; the clone must give the same */
            int ok0 = same_rec(&ref->out[0], &clone.out[0]), ok1 = same_rec(&ref->out[1], &clone.out[1]);
            int echo = ref->out[0].n == 1 && ref->out[0].len[0] == 1 && ref->out[1].n == 1 && ref->out[1].len[0] == 1;
            if (level >= 6) { /* and 06 00 (06 00 00), 07 (07 00 05) */
                int ok2 = same_rec(&ref->out[2], &clone.out[2]), ok3 = same_rec(&ref->out[3], &clone.out[3]),
                    ok4 = same_rec(&ref->out[4], &clone.out[4]);
                echo = echo && ref->out[2].n == 1 && ref->out[2].len[0] == 1 && ref->out[3].n == 1 &&
                       ref->out[3].len[0] == 3 && ref->out[4].n == 1 && ref->out[4].len[0] == 3;
                set_check(w, C4_OUT, ok0 && ok1 && ok2 && ok3 && ok4 && echo ? CK_PASS : CK_FAIL,
                          "0c 0f 08 %s, 06 %s, 07 %s%s", ok0 && ok1 && ok2 ? "ok" : "DIFF", ok3 ? "ok" : "DIFF",
                          ok4 ? "ok" : "DIFF", echo ? "" : " (stock?)");
                /* the loop: what came back during the 07 */
                int sent_back = clone.loop_n == (int)sizeof MIDI_SYSEX && !memcmp(clone.loop, MIDI_SYSEX, sizeof MIDI_SYSEX);
                int stock_back = ref->loop_n == (int)sizeof MIDI_SYSEX && !memcmp(ref->loop, MIDI_SYSEX, sizeof MIDI_SYSEX);
                if (sent_back)
                    set_check(w, C6_LOOP, CK_PASS, "SysEx back as 06%s", stock_back ? ", as on stock" : "");
                else if (!clone.loop_n && !ref->loop_n)
                    set_check(w, C6_LOOP, CK_SKIP, "no cable OUT -> IN");
                else
                    set_check(w, C6_LOOP, CK_FAIL, "back: clone %d B, stock %d B", clone.loop_n, ref->loop_n);
            } else if (level == 5) {
                int ok2 = same_rec(&ref->out[2], &clone.out[2]);
                echo = echo && ref->out[2].n == 1 && ref->out[2].len[0] == 1;
                set_check(w, C4_OUT, ok0 && ok1 && ok2 && echo ? CK_PASS : CK_FAIL, "0c %s, 0f %s, 08 %s%s",
                          ok0 ? "ok" : "DIFF", ok1 ? "ok" : "DIFF", ok2 ? "ok" : "DIFF", echo ? "" : " (no echo)");
            } else
                set_check(w, C4_OUT, ok0 && ok1 && echo ? CK_PASS : CK_FAIL, "0c %s, 0f %s%s",
                          ok0 ? "= stock" : "DIFFERS", ok1 ? "= stock" : "DIFFERS", echo ? "" : " (no echo)");
        }
    }

    nap(w, 300);
    uint8_t d[DBG_LEN];
    if (peek_clone(w, f, c_peek, level == 6 ? "K2M6" : level == 5 ? "K2M5" : m4 ? "K2M4" : "K2M3", d)) {
        unsigned irq = le16(d + 0xC0) + le16(d + 0xC2) + le16(d + 0xC4);
        unsigned reps = le16(d + 0xBA) + le16(d + 0xBC) + le16(d + 0xBE);
        int ok = d[0x0F] >= 3 && d[0xC6] == 0 && le16(d + 0xC0) > 0;
        if (!m4)
            set_check(w, c_peek, ok ? CK_PASS : CK_FAIL, "irq %u rep %u I2C err %u", irq, reps, d[0xC6]);
        else {
            uint8_t cfg[64];
            k2_cmd_config(cfg, (const uint8_t[K2_NUM_KNOBS]){0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e, 0x6e});
            int got_leds = !memcmp(d + 0xE8, leds_off, 32), got_cfg = !memcmp(d + 0x108, cfg + 1, 11);
            int wr_ok = d[0x0F] >= 4 && d[0xDE] == 0 && d[0xDD] == 1 && d[0xDF] == 0;
            if (!ok)
                wlog(w, "M4: inputs in the debug block: %u interrupts, I2C read errors %u", irq, d[0xC6]);
            if (!got_leds || !got_cfg)
                wlog(w, "M4: the clone's last 0c %s the bench's, its last 0f %s", got_leds ? "matches" : "DIFFERS from",
                     got_cfg ? "matches" : "DIFFERS from");
            if (level < 5)
                set_check(w, c_peek, ok && wr_ok && got_leds && got_cfg ? CK_PASS : CK_FAIL,
                          "anim %u wr %u err %u cfg %u", le16(d + 0xD8), le16(d + 0xE0), d[0xDF], d[0xDE]);
            else {
                /* the bench's 08 00 00 was the clone's only 08: it ended the splash, which had drawn
                 * frames by then, and the backlight went on when the animation ended */
                int lcd_ok = d[0x0F] >= 5 && le16(d + 0x114) == 1 && le16(d + 0x116) == 0 && d[0x11A] == 6 &&
                             le16(d + 0x11C) > 0 && d[0x120] == 0;
                /* and no drawing pass held up the main loop for long (the first M5 drew
                 * a whole frame in one pass, up to 26.9 ms; FIRMWARE_NOTES 10.20) */
                int pass_ok = d[0x122] <= M5_DRAW_PASS_MAX;
                if (!lcd_ok)
                    wlog(w, "M5: the debug block's LCD part is not what the bench expects (see the lcd lines above)");
                if (!pass_ok)
                    wlog(w, "M5: a drawing pass took %.1f ms, more than %.1f ms", d[0x122] * 0.128,
                         M5_DRAW_PASS_MAX * 0.128);
                /* M6: the clone sent the SysEx and nothing else, received what came back, lost
                 * nothing, and its UART is set up as stock's. SCON0's low three bits are the
                 * hardware's: RI, TI, and RB8, which in mode 1 holds the last stop bit (1). */
                int midi_ok = 1;
                if (level >= 6) {
                    midi_ok = d[0x0F] >= 6 && le16(d + 0x126) == sizeof MIDI_SYSEX && le16(d + 0x124) == (unsigned)clone.loop_n &&
                              d[0x12A] == 0 && d[0x12B] == 0 && (d[0x12E] & 0xF8) == 0x50 && d[0x12F] == 0x34 &&
                              d[0x130] == 0xFF && d[0x131] == 0xE8 && (d[0x132] & 0x90) == 0x90 && (d[0x133] & 0x10);
                    if (!midi_ok)
                        wlog(w, "M6: the debug block's MIDI part is not what the bench expects (see the midi lines above)");
                }
                ck_state st = ok && wr_ok && got_leds && got_cfg && lcd_ok && pass_ok && midi_ok ? CK_PASS : CK_FAIL;
                if (level >= 6)
                    set_check(w, c_peek, st, "wr %u err %u; draw %.1f ms; MIDI %s", le16(d + 0xE0), d[0xDF],
                              d[0x122] * 0.128, midi_ok ? "ok" : "BAD");
                else
                    set_check(w, c_peek, st, "wr %u err %u; frames %u; draw %.1f ms", le16(d + 0xE0), d[0xDF],
                              le16(d + 0x11C), d[0x122] * 0.128);
            }
        }
    }
    k2_fx2_close(f);
    if (!m4) {
        arm_controls(w, c_controls);
        return;
    }
    set_check(w, C4_LEDS, CK_RUN, "watch the panel and the screen");
    if (led_walk(w, &at, bcd)) {
        set_check(w, C4_LEDS, CK_FAIL, "walk failed (see log)");
        if (level >= 5) {
            set_check(w, C5_SPLASH, CK_SKIP, NULL);
            set_check(w, C5_PICTURE, CK_SKIP, NULL);
        }
        arm_controls(w, c_controls);
        return;
    }
    if (level >= 5)
        m5_display(w);
    else
        arm_answer(w, C4_LEDS, c_controls);
}

/* ---- fw-B (midi/): a USB-MIDI class device ---- */

/* B0's list; B1's has the long SysEx before the peek. */
enum { CB_RAMTEST, CB_LOAD, CB_REENUM, CB_DESCS, CB_DRIVER, CB_PORT1, CB_PORT2, CB0_PEEK, CB0_AGAIN, CB0_REPLUG };
enum { CB1_LONG = CB_PORT2 + 1, CB1_PEEK, CB1_AGAIN, CB1_REPLUG };
/* B2's is B1's with the controls before the replug; its CB_PORT1 is the Controls port at rest. */
enum { CB2_CONTROLS = CB1_AGAIN + 1, CB2_REPLUG };
/* B3's is B2's with the LED walk's question before the controls. */
enum { CB3_LEDS = CB1_AGAIN + 1, CB3_CONTROLS, CB3_REPLUG };
/* B4's is B3's with the display's two questions after the LEDs'. */
enum { CB4_LEDS = CB1_AGAIN + 1, CB4_PICTURE, CB4_VIEW, CB4_CONTROLS, CB4_REPLUG };

/* The bcdDevice a fw-B image will report, from its own device descriptor
 * (class 0, 1209:0001; midi/common/desc.c), or -1. */
static const uint8_t fwb_dev_head[12] = {0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x09, 0x12, 0x01, 0x00};

static int fwb_image_bcd(const k2_image *im)
{
    for (unsigned a = 0; a + 18 <= K2_RAM_SIZE; a++)
        if (!memcmp(im->data + a, fwb_dev_head, sizeof fwb_dev_head))
            return im->data[a + 12] | im->data[a + 13] << 8;
    return -1;
}


/* Notes a string index a descriptor names (0 = none), once. */
static void fwb_use(uint8_t *used, int *n, uint8_t ix)
{
    for (int i = 0; i < *n; i++)
        if (used[i] == ix)
            return;
    if (ix && *n < 16)
        used[(*n)++] = ix;
}

/* What the device answers a host's descriptor requests with, against the
 * bytes in the image it was loaded from. fw-B has no stock to compare with,
 * and what a class driver makes of the descriptors is midi/tests/test_usb.c's
 * job; this says the device serves them whole, at the speed it runs at. */
static void fwb_descs(fw_worker *w, k2_fx2 *f, const k2_image *im, int idx)
{
    set_check(w, idx, CK_RUN, NULL);
    const uint8_t *idev = NULL, *icfg[2] = {NULL, NULL};
    static const uint8_t cfg_head[4] = {0x09, 0x02, 0x85, 0x00}; /* CONFIGURATION, wTotalLength 133 */
    int ncfg = 0;
    for (unsigned a = 0; a + 133 <= K2_RAM_SIZE; a++) {
        if (!idev && !memcmp(im->data + a, fwb_dev_head, sizeof fwb_dev_head))
            idev = im->data + a;
        if (ncfg < 2 && !memcmp(im->data + a, cfg_head, sizeof cfg_head) && im->data[a + 4] == 2)
            icfg[ncfg++] = im->data + a;
    }
    if (!idev || ncfg != 2) {
        wlog(w, "fw-B: the image holds %s device descriptor and %d configuration descriptors of 133 bytes (expected 2)",
             idev ? "a" : "no", ncfg);
        set_check(w, idx, CK_FAIL, "image: descriptors not found");
        return;
    }
    uint8_t dev[64], cfg[255], other[255], qual[64], str[255];
    int dev_n = k2_fx2_get_descriptor(f, 1, 0, 0, dev, sizeof dev);
    int cfg_n = k2_fx2_get_descriptor(f, 2, 0, 0, cfg, sizeof cfg);
    int qual_n = k2_fx2_get_descriptor(f, 6, 0, 0, qual, sizeof qual);
    int other_n = k2_fx2_get_descriptor(f, 7, 0, 0, other, sizeof other);
    wlog(w, "fw-B descriptors: device %d B, config %d B, qualifier %d B, other-speed %d B", dev_n, cfg_n, qual_n, other_n);
    if (dev_n > 0)
        wlog_hex(w, "fw-B device", dev, dev_n);
    if (cfg_n > 0)
        wlog_hex(w, "fw-B config", cfg, cfg_n);
    if (dev_n != 18 || memcmp(dev, idev, 18)) {
        set_check(w, idx, CK_FAIL, "device descriptor: %d B, differs", dev_n);
        return;
    }
    int which = cfg_n != 133 ? -1 : !memcmp(cfg, icfg[0], 133) ? 0 : !memcmp(cfg, icfg[1], 133) ? 1 : -1;
    if (which < 0) {
        set_check(w, idx, CK_FAIL, "config: %d B, not the image's", cfg_n);
        return;
    }
    if (qual_n != 10 || qual[1] != 6) {
        set_check(w, idx, CK_FAIL, "qualifier: %d B", qual_n);
        return;
    }
    if (other_n != 133 || other[0] != 9 || other[1] != 7 || memcmp(other + 2, icfg[1 - which] + 2, 131)) {
        if (other_n > 0)
            wlog_hex(w, "fw-B other-speed", other, other_n);
        set_check(w, idx, CK_FAIL, "other-speed config: %d B, differs", other_n);
        return;
    }
    /* Strings: each one the device names must be in the image, as the ASCII
     * the firmware widens. Index 0 is the language list. */
    int n0 = k2_fx2_get_descriptor(f, 3, 0, 0, str, sizeof str), strings = 0;
    if (n0 != 4 || str[1] != 3) {
        set_check(w, idx, CK_FAIL, "string 0: %d B", n0);
        return;
    }
    uint8_t used[16];
    int n_used = 0;
    unsigned packet = 0; /* the first endpoint's wMaxPacketSize: 512 at high speed, 64 at full speed */
    fwb_use(used, &n_used, dev[14]); /* iManufacturer, iProduct, iSerialNumber */
    fwb_use(used, &n_used, dev[15]);
    fwb_use(used, &n_used, dev[16]);
    for (int o = 0; o + 2 <= cfg_n && cfg[o] >= 2 && o + cfg[o] <= cfg_n; o += cfg[o]) {
        const uint8_t *q = cfg + o;
        if (q[1] == 2 && q[0] >= 9)
            fwb_use(used, &n_used, q[6]); /* iConfiguration */
        else if (q[1] == 4 && q[0] >= 9)
            fwb_use(used, &n_used, q[8]); /* iInterface */
        else if (q[1] == 0x24 && q[0] >= 6 && (q[2] == 2 || q[2] == 3))
            fwb_use(used, &n_used, q[q[0] - 1]); /* a MIDI IN or OUT jack's iJack, its last byte */
        else if (q[1] == 5 && q[0] >= 7 && !packet)
            packet = le16(q + 4);
    }
    for (int i = 0; i < n_used; i++) {
        char text[64];
        int n = k2_fx2_get_descriptor(f, 3, used[i], 0x0409, str, sizeof str), k = 0;
        for (int b = 2; b + 1 < n && k < (int)sizeof text - 1; b += 2)
            text[k++] = str[b + 1] ? '?' : (char)str[b];
        text[k] = 0;
        int ok = n >= 4 && str[1] == 3 && str[0] == n && k > 0 && k2_image_has(im, text);
        wlog(w, "fw-B string %u: %d B, \"%s\"%s", used[i], n, n > 0 ? text : "", ok ? "" : "  NOT in the image");
        if (!ok) {
            set_check(w, idx, CK_FAIL, "string %u: %d B, not the image's", used[i], n);
            return;
        }
        strings++;
    }
    set_check(w, idx, CK_PASS, "18+133 B, %u B packets, %d strings", packet, strings);
}

/* Whether the OS's MIDI class driver bound: it gets FWB_DRIVER_MS from now.
 * On Linux snd-usb-audio binds the AudioControl interface (0) and holds the
 * MIDIStreaming one (1) through it once it has made its MIDI ports. Returns
 * 1 bound, 0 not, -1 the OS does not say. */
static int fwb_driver(fw_worker *w, k2_fx2 *f, int idx, const char *when)
{
    if (idx >= 0)
        set_check(w, idx, CK_RUN, "waiting for the OS's driver");
    Uint64 t0 = SDL_GetTicks();
    int d0, d1;
    unsigned ms;
    for (;;) {
        d0 = k2_fx2_driver_active(f, 0);
        d1 = k2_fx2_driver_active(f, 1);
        ms = (unsigned)(SDL_GetTicks() - t0);
        if (d0 < 0 || (d0 == 1 && d1 == 1) || ms >= FWB_DRIVER_MS || quitting(w))
            break;
        SDL_Delay(100);
    }
    static const char *const say[] = {"cannot tell", "no driver", "a driver"};
    wlog(w, "fw-B: the OS's driver %s, %u ms on: interface 0 (AudioControl) %s, interface 1 (MIDIStreaming) %s", when, ms,
         say[d0 + 1], say[d1 + 1]);
    if (d0 < 0) {
        if (idx >= 0)
            set_check(w, idx, CK_SKIP, "this OS does not say");
        return -1;
    }
    int ok = d0 == 1 && d1 == 1;
    if (idx >= 0) {
        if (ok)
            set_check(w, idx, CK_PASS, "both interfaces, within %u ms", ms);
        else if (d0 == 1)
            set_check(w, idx, CK_FAIL, "interface 0 only: no MIDI port?");
        else
            set_check(w, idx, CK_FAIL, "no driver after %u ms", ms);
    }
    return ok;
}

/* One session on the MIDI interface: what went each way, by cable. */
typedef struct {
    k2m_dev *d;
    unsigned sent_ev[2], sent_b[2]; /* events and MIDI bytes the device took, cable 0 and 1 */
    unsigned got_ev[2], got_b[2];   /* and what it sent */
    unsigned got_other;             /* events on a cable that is no port */
    int failed;                     /* a transfer failed: the rest of the session is skipped */
    unsigned led_cc;                /* B3: the CCs of the LED walk, of sent_ev[0] */
    int walked;                     /* B3: the walk ran to its end */
} fwb_run;

#define FWB_EV_MAX 700 /* the long SysEx is 668 events */

/* The reading half of an exchange: a thread of its own, because the device
 * must be read while the sender waits for it. fw-B holds events for the DIN
 * port back while its 128-byte send ring drains (a send can block for a
 * tenth of a second), and what comes round the cable meanwhile fills EP6 and
 * then the 256-byte receive ring, which drops bytes when full. A MIDI driver
 * reads all the time; so does this. */
typedef struct {
    fwb_run *r;
    int cable, n;       /* the port under test, and how many bytes are expected back on it */
    uint8_t *back;
    Uint64 t0;
    SDL_AtomicInt stop; /* set by the sender when it has seen enough */
    SDL_AtomicInt got;  /* bytes back on the cable so far */
    SDL_AtomicInt last; /* ms since t0 when anything last moved, either way */
    SDL_AtomicInt err;  /* a negative libusb error */
    uint8_t *evs;       /* if set, the events on the cable as they came (4 bytes each), at most ev_max */
    int ev_max, ev_n;   /* ev_n is read only after the thread has ended */
} fwb_reader;

static int fwb_read_main(void *arg)
{
    fwb_reader *x = arg;
    fwb_run *r = x->r;
    int got = 0;
    while (!SDL_GetAtomicInt(&x->stop)) {
        uint8_t in[4 * K2M_PACKET_EVENTS];
        int m = k2m_recv(r->d, in, K2M_PACKET_EVENTS, 20);
        if (m < 0) {
            SDL_SetAtomicInt(&x->err, m);
            break;
        }
        for (int i = 0; i < m; i++) {
            uint8_t b[3];
            int c = K2M_CABLE(in + 4 * i), nb = k2m_unpack(in + 4 * i, b);
            if (c > 1) {
                r->got_other++;
                continue;
            }
            r->got_ev[c]++;
            r->got_b[c] += (unsigned)nb;
            if (c != x->cable)
                continue;
            if (x->evs && x->ev_n < x->ev_max)
                memcpy(x->evs + 4 * x->ev_n++, in + 4 * i, 4);
            for (int j = 0; j < nb; j++, got++)
                if (got < x->n)
                    x->back[got] = b[j];
        }
        if (m > 0) {
            SDL_SetAtomicInt(&x->got, got);
            SDL_SetAtomicInt(&x->last, (int)(SDL_GetTicks() - x->t0));
        }
    }
    return 0;
}

/* Sends MIDI bytes to a port and gathers what the device sends back on the
 * same cable into back[] (n bytes at most), until all n are back or nothing
 * has moved for FWB_QUIET_MS. The events go out as fast as the device takes
 * them, in packets of up to 512 bytes as a class driver sends them. Returns
 * the bytes back on that cable, or -1 if a transfer failed. The reader's
 * counts in r are read only after it has ended. */
static int fwb_exchange_ev(fw_worker *w, fwb_run *r, int cable, const uint8_t *midi, int n, uint8_t *back,
                           unsigned max_ms, uint8_t *evs, int ev_max, int *ev_n)
{
    static uint8_t ev[4 * FWB_EV_MAX]; /* one job at a time */
    int k = k2m_pack(cable, midi, (size_t)n, ev, FWB_EV_MAX);
    if (k < 0) {
        wlog(w, "fw-B: internal: the test bytes do not pack into events (%d)", k);
        r->failed = 1;
        return -1;
    }
    fwb_reader x = {.r = r, .cable = cable, .n = n, .back = back, .t0 = SDL_GetTicks(), .evs = evs, .ev_max = ev_max};
    SDL_Thread *th = SDL_CreateThread(fwb_read_main, "kore2-midi-in", &x);
    if (!th) {
        wlog(w, "fw-B: cannot start the reading thread");
        r->failed = 1;
        return -1;
    }
    int sent = k2m_send(r->d, ev, (size_t)k, max_ms);
    if (sent > 0)
        SDL_SetAtomicInt(&x.last, (int)(SDL_GetTicks() - x.t0));
    for (;;) {
        int now = (int)(SDL_GetTicks() - x.t0);
        if (sent < k || SDL_GetAtomicInt(&x.err) || SDL_GetAtomicInt(&x.got) >= n || quitting(w) ||
            now - SDL_GetAtomicInt(&x.last) >= FWB_QUIET_MS || now >= (int)max_ms)
            break;
        SDL_Delay(2);
    }
    SDL_SetAtomicInt(&x.stop, 1);
    SDL_WaitThread(th, NULL);
    if (ev_n)
        *ev_n = x.ev_n;
    for (int i = 0; i < (sent > 0 ? sent : 0); i++) {
        uint8_t b[3];
        r->sent_b[cable] += (unsigned)k2m_unpack(ev + 4 * i, b);
    }
    r->sent_ev[cable] += (unsigned)(sent > 0 ? sent : 0);
    int err = SDL_GetAtomicInt(&x.err);
    if (sent < k || err) {
        if (sent < k)
            wlog(w, "fw-B: port %d took %d of %d events%s (libusb error %d)", cable + 1, sent > 0 ? sent : 0, k,
                 sent < 0 ? "" : " and then no more", sent < 0 ? sent : 0);
        if (err)
            wlog(w, "fw-B: reading from the device failed (libusb error %d)", err);
        r->failed = 1;
        return -1;
    }
    return SDL_GetAtomicInt(&x.got);
}

static int fwb_exchange(fw_worker *w, fwb_run *r, int cable, const uint8_t *midi, int n, uint8_t *back, unsigned max_ms)
{
    return fwb_exchange_ev(w, r, cable, midi, n, back, max_ms, NULL, 0, NULL);
}

/* Names the control a Controls event stands for, by libkore2's map, for
 * whoever reads the log. Returns 1 if it is a control's message. */
static int fwb_describe(const uint8_t e[4], char *what, size_t sz)
{
    k2_event ke;
    if (!k2m_map_event(e, &ke)) {
        snprintf(what, sz, "not a control's message");
        return 0;
    }
    if (ke.type == K2_EV_BUTTON)
        snprintf(what, sz, "%s %s", k2m_button_name[ke.index], ke.value ? "pressed" : "released");
    else if (ke.type == K2_EV_TOUCH)
        snprintf(what, sz, "knob %d %s", ke.index + 1, ke.value ? "touched" : "let go");
    else if (ke.type == K2_EV_KNOB)
        snprintf(what, sz, "knob %d, %+d steps", ke.index + 1, ke.value);
    else if (ke.type == K2_EV_WHEEL)
        snprintf(what, sz, "the wheel, %+d", ke.value);
    else
        snprintf(what, sz, "rear jack %d at %d of 127", ke.index + 1, e[3]);
    return 1;
}

/* A note on and its note off, so that a synth on MIDI OUT (if the cable to
 * MIDI IN is not there) is not left sounding; and a SysEx with the ID for
 * development, which no instrument acts on. */
static const uint8_t FWB_NOTE[6] = {0x90, 0x3C, 0x7F, 0x80, 0x3C, 0x40};
static const uint8_t FWB_SYSEX[8] = {0xF0, 0x7D, 0x01, 0x02, 0x03, 0x04, 0x05, 0xF7};

/* The note and the short SysEx to one port, each expected back unchanged.
 * Returns 1 if both came back the same, 0 if not, -1 if nothing at all came
 * back to the first (for B1's port 2: no cable). */
static int fwb_port(fw_worker *w, fwb_run *r, int cable, int idx, const char *how)
{
    static const struct {
        const char *name;
        const uint8_t *b;
        int n;
    } msg[2] = {{"note on + off", FWB_NOTE, sizeof FWB_NOTE}, {"SysEx", FWB_SYSEX, sizeof FWB_SYSEX}};
    set_check(w, idx, CK_RUN, NULL);
    for (int i = 0; i < 2; i++) {
        uint8_t back[16];
        int got = fwb_exchange(w, r, cable, msg[i].b, msg[i].n, back, 2000);
        if (got < 0) {
            set_check(w, idx, CK_FAIL, "transfer failed (see log)");
            return 0;
        }
        int same = got == msg[i].n && !memcmp(back, msg[i].b, (size_t)got);
        wlog(w, "fw-B port %d: %s, %d bytes sent, %d back%s", cable + 1, msg[i].name, msg[i].n, got,
             same ? ", the same" : got ? ", NOT the same" : "");
        if (!same && got)
            wlog_hex(w, "fw-B   back", back, got > msg[i].n ? msg[i].n : got);
        if (!got && i == 0)
            return -1;
        if (!same) {
            set_check(w, idx, CK_FAIL, "%s: %d of %d B back%s", msg[i].name, got > msg[i].n ? msg[i].n : got, msg[i].n,
                      got >= msg[i].n ? ", differs" : "");
            return 0;
        }
    }
    set_check(w, idx, CK_PASS, "6 + 8 bytes %s, unchanged", how);
    return 1;
}

/* B1: 2,003 bytes of SysEx out of MIDI OUT and back in through the cable. */
static void fwb_long(fw_worker *w, fwb_run *r, int idx)
{
    static uint8_t sx[FWB_LONG], back[FWB_LONG];
    set_check(w, idx, CK_RUN, "about a second");
    sx[0] = 0xF0;
    sx[1] = 0x7D;
    for (int i = 0; i < FWB_LONG - 3; i++)
        sx[2 + i] = (uint8_t)(i & 0x7F);
    sx[FWB_LONG - 1] = 0xF7;
    Uint64 t0 = SDL_GetTicks();
    int got = fwb_exchange(w, r, K2M_CABLE_DIN, sx, FWB_LONG, back, FWB_LONG_MS);
    unsigned ms = (unsigned)(SDL_GetTicks() - t0);
    if (got < 0) {
        set_check(w, idx, CK_FAIL, "transfer failed (see log)");
        return;
    }
    int n = got < FWB_LONG ? got : FWB_LONG, diff = -1;
    for (int i = 0; i < n && diff < 0; i++)
        if (back[i] != sx[i])
            diff = i;
    wlog(w, "fw-B port 2: SysEx of %d bytes sent, %d back in %u ms%s", FWB_LONG, got, ms,
         got == FWB_LONG && diff < 0 ? ", the same" : "");
    if (diff >= 0) {
        wlog(w, "fw-B port 2: the first difference is at byte %d: sent %02x, back %02x", diff, sx[diff], back[diff]);
        set_check(w, idx, CK_FAIL, "differs at byte %d of %d back", diff, got);
    } else if (got != FWB_LONG)
        set_check(w, idx, CK_FAIL, "%d of %d bytes back", got, FWB_LONG);
    else
        set_check(w, idx, CK_PASS, "%d bytes back unchanged, %u ms", FWB_LONG, ms);
}

/* Decodes fw-B's debug block (midi/common/debug.h, layout 2) into the log. */
static void fwb_log_block(fw_worker *w, const uint8_t *d)
{
    char tag[5] = {(char)d[0], (char)d[1], (char)d[2], (char)d[3], 0};
    wlog(w, "%s layout %u: boots %u, flags %02x (%s, %s), %u bus resets, %u setups, %u stalled, %u endpoint resets", tag,
         d[4], d[5], d[6], d[6] & 1 ? "high speed" : "full speed", d[6] & 2 ? "configured" : "not configured", d[7],
         le16(d + 8), le16(d + 0x0A), d[0x0C]);
    unsigned n = le16(d + 8) < 8 ? le16(d + 8) : 8, ring = d[0x0D] & 7;
    for (unsigned k = 0; k < n; k++) {
        const uint8_t *s = d + 0x20 + ((ring + 8 - n + k) & 7) * 8;
        wlog(w, "  setup %02x %02x %02x %02x %02x %02x %02x %02x  %s", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7],
             req_name(s));
    }
    if (le16(d + 0x0A)) {
        const uint8_t *s = d + 0x18;
        wlog(w, "  the last stalled: %02x %02x %02x %02x %02x %02x %02x %02x  %s", s[0], s[1], s[2], s[3], s[4], s[5],
             s[6], s[7], req_name(s));
    }
    wlog(w, "%s stream: from the host %u packets, %u events; to the host %u packets, %u events; %u reserved-CIN events "
            "skipped; %u for a cable with no port",
         tag, le16(d + 0x0E), le16(d + 0x10), le16(d + 0x12), le16(d + 0x14), le16(d + 0x16), d[0x6F]);
    if (d[4] < 2 || d[3] < '1')
        return;
    wlog(w, "%s DIN in: %u bytes, %u events to the host; dropped %u (ring full), stray %u, SysEx cut %u, framing errors "
            "%u; the receive ring's peak %u of 255",
         tag, le16(d + 0x60), le16(d + 0x62), d[0x6A], d[0x6B], d[0x6C], d[0x6D], d[0x6E]);
    wlog(w, "%s DIN out: %u bytes, %u events from the host; an event waited for room %u times", tag, le16(d + 0x64),
         le16(d + 0x66), le16(d + 0x68));
    /* the last 8 bytes each way, oldest first: the slot after the newest is count & 7 */
    char in[3 * 8 + 1], out[3 * 8 + 1];
    for (int dir = 0; dir < 2; dir++) {
        unsigned count = le16(d + (dir ? 0x64 : 0x60)), have = count < 8 ? count : 8;
        char *line = dir ? out : in;
        int k = 0;
        line[0] = 0;
        for (unsigned i = 0; i < have; i++)
            k += snprintf(line + k, 3 * 8 + 1 - (size_t)k, "%02x ", d[(dir ? 0x78 : 0x70) + ((count - have + i) & 7)]);
        if (k)
            line[k - 1] = 0;
    }
    wlog(w, "%s DIN last bytes in: %s; out: %s", tag, in[0] ? in : "none", out[0] ? out : "none");
    if (d[4] < 3 || d[3] < '2')
        return;
    /* layout 3 (B2 on): the panel, midi/common/panel.h */
    wlog(w, "%s panel: interrupts IO %u, analog %u, encoders %u; blocks read IO %u, analog %u, encoders %u; %u waiting "
            "(flags %02x)",
         tag, le16(d + 0x80), le16(d + 0x82), le16(d + 0x84), le16(d + 0x86), le16(d + 0x88), le16(d + 0x8A),
         !!(d[0xA7] & 1) + !!(d[0xA7] & 2) + !!(d[0xA7] & 4), d[0xA7]);
    /* 0xCB..0xCD were reserved (zero) before the encoder poll (notes 10.28) */
    wlog(w, "%s encoders: %u reads not from INT1 (the one at the start, then the 100 ms poll), %u of them with news (an INT1 "
            "missed)",
         tag, le16(d + 0xCB), d[0xCD]);
    wlog(w, "%s I2C: %u reads failed (%u of them timed out), the last read's status %u, %u waits for STOP ran out; I2CTL %02x "
            "(%s)",
         tag, d[0x8C], d[0x8E], d[0x8D], d[0xC0], d[0x9C], d[0x9C] & 1 ? "400 kHz" : "100 kHz");
    wlog(w, "%s events to the host: %u buttons, %u touches, %u knob, %u wheel, %u jacks; %u changes of a bit with no button; "
            "%u bounces merged; movement cut %u times; %u events from the host on Controls",
         tag, le16(d + 0x90), le16(d + 0x92), le16(d + 0x94), le16(d + 0x96), le16(d + 0x98), d[0x9A], d[0xC2], d[0xC1],
         le16(d + 0x9E));
    wlog(w, "%s pins at the start %02x, now %02x (b0 PA0, b1 PA1, b3 PC3); IOE %02x; baselines %02x (b0 IO, b1 analog)", tag,
         d[0x8F], d[0x9B], d[0x9D], d[0xC3]);
    wlog_hex(w, "  IO block at the start", d + 0xC4, 7);
    wlog_hex(w, "  last IO block", d + 0xA0, 7);
    wlog_hex(w, "  last encoder block", d + 0xA8, 16);
    wlog_hex(w, "  last analog block", d + 0xB8, 8);
    if (d[4] < 4 || d[3] < '3')
        return;
    /* layout 4 (B3 on): the LEDs, midi/common/leds.h */
    wlog(w, "%s LEDs: %u I2C writes, %u failed (the last's status %u, the last failed address %02x); touch config status %u; "
            "sweep %u passes, flags %02x (b0 over, b1 half speed)",
         tag, le16(d + 0xD0), d[0xD2], d[0xD3], d[0xD4], d[0xD5], le16(d + 0xD6), d[0xD8]);
    wlog(w, "%s LEDs: %u CCs from the host set an LED, %u events on Controls set none; set by the host %02x %02x %02x %02x",
         tag, le16(d + 0xDA), d[0xD9], d[0xDC], d[0xDD], d[0xDE], d[0xDF]);
    wlog_hex(w, "  LEDs as last written", d + 0xE0, 32);
    if (d[4] < 5 || d[3] < '4')
        return;
    /* layout 5 (B4 on): the display, midi/common/screen.h */
    const uint8_t *s = d + 0x100;
    wlog(w, "%s display: %s, %s; init %u overflows of timer 0 (32.8 ms each); %u data bytes on the bus, %u pages of the "
            "firmware's view, the longest %.1f ms; contrast %u; the view shows CC %u at %u",
         tag, s[7] & 1 ? "ready" : "NOT ready", s[7] & 2 ? "the host's" : "the firmware's view", s[0x16], le16(s + 8),
         le16(s + 0x0A), s[0x15] * 0.128, s[0x12], s[0x13], s[0x14]);
    wlog(w, "%s display SysEx: %u of fw-B's, %u bytes; per command 01..06: %u %u %u %u %u %u; %u foreign, %u bad, %u cut", tag,
         le16(s), le16(s + 2), s[0x0C], s[0x0D], s[0x0E], s[0x0F], s[0x10], s[0x11], s[4], s[5], s[6]);
}

/* B2: the Controls port with nobody at the panel. The PSoCs' heartbeats and
 * the encoders' jitter reach the firmware all the time (notes 10.6, 10.14);
 * none of it may become MIDI. And what the host sends to the port must not
 * come back: B2 no longer echoes. */
static void fwb_rest(fw_worker *w, fwb_run *r, int idx)
{
    set_check(w, idx, CK_RUN, "hands off: %d s", FWB_REST_MS / 1000);
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.prompt, "Hands off the KORE 2 for a few seconds", sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    uint8_t back[16], evs[4 * 32];
    unsigned before = r->got_ev[0];
    int ev_n = 0, echoed = 0, controls = 0;
    /* What comes back while the bench waits for an echo is not all echo: a
     * control can speak in that half second too (on the unit, 2026-11-17, a
     * knob did, and was taken for 3 bytes of echo). Each event is named, and
     * only those that are no control's message count as echoed. */
    int got = fwb_exchange_ev(w, r, K2M_CABLE_CONTROLS, FWB_NOTE, sizeof FWB_NOTE, back, 2000, evs,
                              (int)(sizeof evs / 4), &ev_n);
    for (int i = 0; i < ev_n; i++) {
        const uint8_t *e = evs + 4 * i;
        char what[48];
        uint8_t b[3];
        if (fwb_describe(e, what, sizeof what))
            controls++;
        else
            echoed += k2m_unpack(e, b);
        wlog(w, "fw-B at rest: event %02x %02x %02x %02x (%s), within the echo's wait", e[0], e[1], e[2], e[3], what);
    }
    if (got > 0 && ev_n == (int)(sizeof evs / 4))
        wlog(w, "fw-B at rest: more than %d events within the echo's wait; only the first were named", ev_n);
    if (got >= 0) {
        Uint64 t0 = SDL_GetTicks();
        while (SDL_GetTicks() - t0 < FWB_REST_MS && !quitting(w)) {
            uint8_t in[4 * K2M_PACKET_EVENTS];
            int m = k2m_recv(r->d, in, K2M_PACKET_EVENTS, 100);
            if (m < 0) {
                wlog(w, "fw-B: reading from the device failed (libusb error %d)", m);
                r->failed = 1;
                break;
            }
            for (int i = 0; i < m; i++) {
                const uint8_t *e = in + 4 * i;
                int c = K2M_CABLE(e);
                if (c > 1)
                    r->got_other++;
                else {
                    uint8_t b[3];
                    r->got_ev[c]++;
                    r->got_b[c] += (unsigned)k2m_unpack(e, b);
                }
                char what[48];
                if (fwb_describe(e, what, sizeof what))
                    controls++;
                wlog(w, "fw-B at rest: event %02x %02x %02x %02x (%s)", e[0], e[1], e[2], e[3], what);
            }
        }
    }
    SDL_LockMutex(w->lock);
    w->st.prompt[0] = 0;
    SDL_UnlockMutex(w->lock);
    unsigned n = r->got_ev[0] - before;
    wlog(w, "fw-B port 1 (Controls): a note on and off sent to it, %d bytes echoed; %u events from it in %d s at rest, "
            "%d of them a control's",
         echoed, n, FWB_REST_MS / 1000, controls);
    if (got < 0 || r->failed)
        set_check(w, idx, CK_FAIL, "transfer failed (see log)");
    else if (echoed)
        set_check(w, idx, CK_FAIL, "it echoed %d bytes", echoed);
    else if (n)
        set_check(w, idx, CK_FAIL, "%u events with nobody at it", n);
    else
        set_check(w, idx, CK_PASS, "no echo, silent for %d s", FWB_REST_MS / 1000);
}

/* Reads the device for ms, counting what comes (fw-B sends nothing unless a
 * control moves; the peek holds the counts against the device's). */
static void fwb_drain(fw_worker *w, fwb_run *r, unsigned ms)
{
    Uint64 t_end = SDL_GetTicks() + ms;
    while (!quitting(w) && !r->failed && SDL_GetTicks() < t_end) {
        uint8_t in[4 * K2M_PACKET_EVENTS];
        int m = k2m_recv(r->d, in, K2M_PACKET_EVENTS, 50);
        if (m < 0) {
            wlog(w, "fw-B: reading from the device failed (libusb error %d)", m);
            r->failed = 1;
            break;
        }
        for (int i = 0; i < m; i++) {
            const uint8_t *e = in + 4 * i;
            int c = K2M_CABLE(e);
            if (c > 1)
                r->got_other++;
            else {
                uint8_t b[3];
                r->got_ev[c]++;
                r->got_b[c] += (unsigned)k2m_unpack(e, b);
            }
            wlog(w, "fw-B during the walk: event %02x %02x %02x %02x", e[0], e[1], e[2], e[3]);
        }
    }
}

/* B3: the LEDs, as CCs on the Controls port (kore2_midi.h, k2m_led_make):
 * n LEDs from led[], each to value. 0 if the device took them. */
static int fwb_leds(fw_worker *w, fwb_run *r, const int *led, int n, int value)
{
    uint8_t ev[4 * K2_NUM_LEDS];
    for (int i = 0; i < n; i++)
        k2m_led_make(led[i], value, ev + 4 * i);
    int took = k2m_send(r->d, ev, (size_t)n, 2000);
    if (took > 0) {
        r->sent_ev[0] += (unsigned)took;
        r->sent_b[0] += 3u * (unsigned)took;
        r->led_cc += (unsigned)took;
    }
    if (took != n) {
        wlog(w, "fw-B walk: the device took %d of %d LED events", took, n);
        r->failed = 1;
        return -1;
    }
    return 0;
}

/* B3: M4's walk with fw-B's MIDI: every LED is taken from the panel and set
 * dark, then each alone at 63 for WALK_MS, then all at 63, then all dark,
 * while the screen marks the control each should light. The firmware takes
 * the LEDs from the panel for good once the host sets them, so this runs
 * before the peek: its restart gives the panel's LEDs back for the controls
 * check. 0 if it ran. */
static int fwb_walk(fw_worker *w, fwb_run *r, int idx)
{
    int all[K2_NUM_LEDS];
    for (int i = 0; i < K2_NUM_LEDS; i++)
        all[i] = i;
    set_check(w, idx, CK_RUN, "watch the panel and the screen");
    wlog(w, "B3 walk: every LED dark, then each alone at 63 for %u ms, index 0..31, then all at 63 for %u ms, as CCs on "
            "the Controls port",
         WALK_MS, WALK_ALL_MS);
    if (fwb_leds(w, r, all, K2_NUM_LEDS, 0))
        return -1;
    fwb_drain(w, r, 200);
    uint8_t led[K2_NUM_LEDS];
    for (int i = 0; i < K2_NUM_LEDS && !r->failed && !quitting(w); i++) {
        char name[40], prompt[120];
        led_name(i, name, sizeof name);
        snprintf(prompt, sizeof prompt, "LED walk %d/32: LED %d = %s. Does the panel match the screen?", i + 1, i, name);
        memset(led, 0, sizeof led);
        led[i] = K2_LED_MAX;
        int pair[2] = {i ? i - 1 : 0, i};
        if (i && fwb_leds(w, r, pair, 1, 0))
            break;
        if (fwb_leds(w, r, pair + 1, 1, K2_LED_MAX))
            break;
        show_leds(w, led, prompt);
        fwb_drain(w, r, WALK_MS);
    }
    if (!r->failed && !quitting(w)) {
        memset(led, K2_LED_MAX, sizeof led);
        if (!fwb_leds(w, r, all, K2_NUM_LEDS, K2_LED_MAX)) {
            show_leds(w, led, "LED walk: all 32 LEDs at 63");
            fwb_drain(w, r, WALK_ALL_MS);
        }
    }
    if (!r->failed)
        fwb_leds(w, r, all, K2_NUM_LEDS, 0);
    show_leds(w, NULL, NULL);
    r->walked = !r->failed && !quitting(w);
    wlog(w, r->walked ? "B3 walk: done, %u CCs sent, all LEDs dark until the firmware restarts" : "B3 walk: stopped after %u CCs",
         r->led_cc);
    if (!r->walked)
        set_check(w, idx, CK_FAIL, "walk failed (see log)");
    return r->walked ? 0 : -1;
}

/* The peek, and its counters against what this session sent and got back. */
static void fwb_peek(fw_worker *w, k2_fx2 *f, int idx, const fwb_run *r, int level, int session)
{
    uint8_t d[FWB_DBG_LEN];
    char magic[5] = {'K', '2', 'B', (char)('0' + level), 0};
    int b1 = level >= 1, layout = level >= 4 ? 5 : level >= 3 ? 4 : level >= 2 ? 3 : 2;
    set_check(w, idx, CK_RUN, NULL);
    cb_ctx cc = {w, -1, -1};
    k2_fx2_cb cb = {cb_log, NULL, &cc};
    if (k2_fx2_peek(f, M0_ADDR, d, sizeof d, &cb) != K2_FX2_OK) {
        set_check(w, idx, CK_FAIL, "peek failed (see log)");
        return;
    }
    store_peek(w, d);
    wlog(w, "fw-B: the peek restarted it, so it renumerates once more");
    if (memcmp(d, magic, 4)) {
        set_check(w, idx, CK_FAIL, "no %s magic", magic);
        return;
    }
    fwb_log_block(w, d);
    if (d[4] != layout) {
        set_check(w, idx, CK_FAIL, "layout %u, the bench reads %d", d[4], layout);
        return;
    }
    if (d[5] != 1 || !(d[6] & 2)) {
        set_check(w, idx, CK_FAIL, "boots %u, %s", d[5], d[6] & 2 ? "configured" : "NOT configured");
        return;
    }
    if (!session) { /* the MIDI interface could not be opened: nothing to compare */
        set_check(w, idx, CK_PASS, "%s, %u setups; no MIDI session", d[6] & 1 ? "high speed" : "full speed", le16(d + 8));
        return;
    }
    unsigned out_ev = le16(d + 0x10), in_ev = le16(d + 0x14);
    unsigned sent = r->sent_ev[0] + r->sent_ev[1], got = r->got_ev[0] + r->got_ev[1] + r->got_other;
    wlog(w, "fw-B: the bench sent %u events (%u + %u) and read %u (%u + %u); the device counted %u from the host and %u to "
            "it",
         sent, r->sent_ev[0], r->sent_ev[1], got, r->got_ev[0], r->got_ev[1], out_ev, in_ev);
    if (out_ev != sent || in_ev != got) {
        set_check(w, idx, CK_FAIL, "events %u/%u, device %u/%u", sent, got, out_ev, in_ev);
        return;
    }
    if (le16(d + 0x16) || d[0x6F]) {
        set_check(w, idx, CK_FAIL, "%u skipped, %u for no port", le16(d + 0x16), d[0x6F]);
        return;
    }
    if (!b1) {
        set_check(w, idx, CK_PASS, "%u events each way, %u stalls", out_ev, le16(d + 0x0A));
        return;
    }
    unsigned rx_b = le16(d + 0x60), rx_ev = le16(d + 0x62), tx_b = le16(d + 0x64), tx_ev = le16(d + 0x66);
    unsigned errors = d[0x6A] + d[0x6B] + d[0x6C] + d[0x6D];
    wlog(w, "fw-B: port 2 took %u events, %u bytes, from the bench and gave %u events, %u bytes, back; the device counted "
            "%u events, %u bytes out of MIDI OUT and %u bytes, %u events in at MIDI IN",
         r->sent_ev[1], r->sent_b[1], r->got_ev[1], r->got_b[1], tx_ev, tx_b, rx_b, rx_ev);
    if (tx_ev != r->sent_ev[1] || tx_b != r->sent_b[1])
        set_check(w, idx, CK_FAIL, "DIN out %u B, the bench sent %u", tx_b, r->sent_b[1]);
    else if (rx_ev != r->got_ev[1] || rx_b != r->got_b[1])
        set_check(w, idx, CK_FAIL, "DIN in %u B, the bench got %u", rx_b, r->got_b[1]);
    else if (errors)
        set_check(w, idx, CK_FAIL, "drop %u stray %u cut %u framing %u", d[0x6A], d[0x6B], d[0x6C], d[0x6D]);
    else if (level < 2)
        set_check(w, idx, CK_PASS, "out %u B, in %u B, 0 errors, peak %u", tx_b, rx_b, d[0x6E]);
    if (level < 2 || get_check(w, idx) == CK_FAIL)
        return;
    /* B2: the panel. The session ran for seconds with nobody at it, so the
     * PSoCs' heartbeats (IO about every 1.0 s, analog every 1.18 s) must have
     * been read, with no I2C error, and none of it may have become an event. */
    unsigned r_io = le16(d + 0x86), r_an = le16(d + 0x88), r_erp = le16(d + 0x8A);
    unsigned ev = le16(d + 0x90) + le16(d + 0x92) + le16(d + 0x94) + le16(d + 0x96) + le16(d + 0x98);
    wlog(w, "fw-B: the panel was read %u times (IO %u, analog %u, encoders %u) and gave %u events; the bench read %u on port 1 "
            "and sent %u to it, the device counted %u",
         r_io + r_an + r_erp, r_io, r_an, r_erp, ev, r->got_ev[0], r->sent_ev[0], le16(d + 0x9E));
    if (d[0x8C] || d[0xC0])
        set_check(w, idx, CK_FAIL, "I2C: %u failed, %u timeouts, %u STOP", d[0x8C], d[0x8E], d[0xC0]);
    else if (r_io < 2 || r_an < 1)
        set_check(w, idx, CK_FAIL, "IO read %u times, analog %u: no beat?", r_io, r_an);
    else if (r_erp < 2) /* the read at the start and at least one poll: B3 and B4 read none (notes 10.28) */
        set_check(w, idx, CK_FAIL, "encoders read %u times: knobs deaf", r_erp);
    else if (ev != r->got_ev[0])
        set_check(w, idx, CK_FAIL, "%u events counted, %u read", ev, r->got_ev[0]);
    else if (le16(d + 0x9E) != r->sent_ev[0])
        set_check(w, idx, CK_FAIL, "%u from the host, %u sent", le16(d + 0x9E), r->sent_ev[0]);
    else if (d[0x9A] || d[0xC1])
        set_check(w, idx, CK_FAIL, "%u unmapped changes, %u cut", d[0x9A], d[0xC1]);
    else if (level < 3)
        set_check(w, idx, CK_PASS, "IO %u, enc %u, analog %u reads; I2C ok", r_io, r_erp, r_an);
    if (level < 3 || get_check(w, idx) == CK_FAIL)
        return;
    /* B3: the LEDs. The touch config and every write acknowledged; the sweep
     * as long as M4's on the unit (137 passes, twice that with S5 held); the
     * walk's CCs all taken as LEDs, and the rest test's note on and off as
     * events that set none. */
    unsigned writes = le16(d + 0xD0), sweep = le16(d + 0xD6), set = le16(d + 0xDA);
    unsigned want_sweep = d[0xD8] & 2 ? 273 : 137, notes = r->sent_ev[0] - r->led_cc;
    int owned_all = d[0xDC] == 0xFF && d[0xDD] == 0xFF && d[0xDE] == 0xFF && d[0xDF] == 0xFF;
    wlog(w, "fw-B: the bench sent %u LED CCs and %u other events to Controls; the device took %u as LEDs and dropped %u",
         r->led_cc, notes, set, d[0xD9]);
    if (d[0xD2] || d[0xD5])
        set_check(w, idx, CK_FAIL, "LED writes: %u failed, config %u", d[0xD2], d[0xD5]);
    else if (!(d[0xD8] & 1) || sweep != want_sweep)
        set_check(w, idx, CK_FAIL, "sweep %u passes, %s", sweep, d[0xD8] & 1 ? "over" : "NOT over");
    else if (set != r->led_cc || d[0xD9] != notes)
        set_check(w, idx, CK_FAIL, "LED CCs %u of %u, dropped %u", set, r->led_cc, d[0xD9]);
    else if (r->walked && !owned_all)
        set_check(w, idx, CK_FAIL, "LEDs set: %02x%02x%02x%02x", d[0xDC], d[0xDD], d[0xDE], d[0xDF]);
    else if (level < 4)
        set_check(w, idx, CK_PASS, "%u LED writes ok, sweep %u, %u CCs", writes, sweep, set);
    if (level < 4 || get_check(w, idx) == CK_FAIL)
        return;
    /* B4: the display. Its init done (two waits of about 100 ms: 7 to 12
     * overflows of timer 0), the RAM cleared and the view drawn; the bench
     * sent no SysEx in this session, so none counted, none foreign, bad or cut. */
    const uint8_t *s = d + 0x100;
    unsigned lcd = le16(s + 8), pages = le16(s + 0x0A);
    if (!(s[7] & 1) || s[0x16] < 7 || s[0x16] > 12)
        set_check(w, idx, CK_FAIL, "display init: %s, %u overflows", s[7] & 1 ? "done" : "NOT done", s[0x16]);
    else if (lcd < 8 * 132 || !pages)
        set_check(w, idx, CK_FAIL, "display: %u bytes, %u pages drawn", lcd, pages);
    else if (le16(s) || le16(s + 2) || s[4] || s[5] || s[6] || (s[7] & 2))
        set_check(w, idx, CK_FAIL, "SysEx %u, %u B, odd %u/%u/%u", le16(s), le16(s + 2), s[4], s[5], s[6]);
    else
        set_check(w, idx, CK_PASS, "LEDs ok; display up, %u pages, %u B", pages, lcd);
}

/* B4: fw-B's SysEx to the Controls port, through a session of its own (the
 * live view is held off meanwhile). n messages of lens[i] bytes each, one
 * after the other in msgs. 0 if the device took them all. */
static int fwb_sysex(fw_worker *w, const uint8_t *msgs, const int *lens, int n)
{
    hold_source(w);
    k2m_info mi;
    const char *err = NULL;
    k2m_dev *d = k2m_open(&mi, &err);
    int rc = 0;
    if (!d) {
        wlog(w, "B4: %s", err ? err : "cannot open the MIDI interface");
        rc = -1;
    }
    for (int i = 0; d && i < n && !rc; i++) {
        uint8_t ev[4 * 128];
        int ne = k2m_pack(K2M_CABLE_CONTROLS, msgs, (size_t)lens[i], ev, 128);
        if (ne <= 0 || k2m_send(d, ev, (size_t)ne, 2000) != ne) {
            wlog(w, "B4: SysEx %d of %d not taken (%d events)", i + 1, n, ne);
            rc = -1;
        }
        msgs += lens[i];
    }
    if (d)
        k2m_close(d);
    release_source(w);
    return rc;
}

/* After B4's restart: the LED walk's answer, then a test card sent as fw-B's
 * SysEx and judged against the screen, then the display given back to the
 * firmware's own view and judged with S1, then the controls. The questions
 * wait here in the worker, as M5's do, with the replug watch armed first. */
static void b4_display(fw_worker *w, int walked)
{
    static uint8_t card[K2_LCD_BYTES], msgs[8 * K2M_LCD_PAGE_SYSEX];
    int lens[8];
    arm_replug(w, CB4_REPLUG);
    set_check(w, CB4_REPLUG, CK_RUN, "after the controls: replug");
    w->m5_replug = 1;
    release_source(w);
    ck_state a;
    if (walked) {
        a = ask(w, CB4_LEDS, "Did every LED light as the screen showed? Press PLAY for yes, STOP for no");
        if (a == CK_SKIP) {
            set_check(w, CB4_LEDS, CK_FAIL, "no answer");
            for (int i = CB4_PICTURE; i <= CB4_CONTROLS; i++)
                set_check(w, i, CK_SKIP, "no answer to the LEDs");
            return;
        }
        set_check(w, CB4_LEDS, a, a == CK_PASS ? "PLAY: every LED matched" : "STOP: say which LED was wrong");
        wlog(w, a == CK_PASS ? "LED walk: the person pressed PLAY: every LED lit as the screen showed"
                             : "LED walk: the person pressed STOP: some LED did not light as the screen showed");
    }
    /* the test card, a page per message (kore2_midi.h, k2m_lcd_pixels) */
    test_card(card);
    int at = 0;
    for (int p = 0; p < 8; p++) {
        lens[p] = k2m_lcd_pixels(p, 0, card + 128 * p, 128, msgs + at, sizeof msgs - (size_t)at);
        at += lens[p];
    }
    if (fwb_sysex(w, msgs, lens, 8)) {
        set_check(w, CB4_PICTURE, CK_FAIL, "send failed (see log)");
        set_check(w, CB4_VIEW, CK_SKIP, NULL);
        arm_controls(w, CB4_CONTROLS);
        return;
    }
    wlog(w, "B4: the test picture sent as 8 SysEx messages of %d bytes (F0 7D 4B 32 01 <page> 00 <147 packed>)", lens[0]);
    show_lcd(w, card);
    a = ask(w, CB4_PICTURE,
            "Does the display show the picture on the screen: whole frame, 4 corner squares? PLAY for yes, STOP for no");
    show_lcd(w, NULL);
    if (a == CK_SKIP) {
        set_check(w, CB4_PICTURE, CK_FAIL, "no answer");
        set_check(w, CB4_VIEW, CK_SKIP, NULL);
        set_check(w, CB4_CONTROLS, CK_SKIP, "no answer to the picture");
        return;
    }
    set_check(w, CB4_PICTURE, a, a == CK_PASS ? "PLAY: same picture" : "STOP: say what differs");
    wlog(w, a == CK_PASS ? "B4: the person pressed PLAY: the display shows the picture as the screen does"
                         : "B4: the person pressed STOP: the display's picture differs from the screen's");
    /* the display back to the firmware: it shows the last control sent */
    lens[0] = k2m_lcd_cmd(K2M_LCD_LOCAL, 0, msgs, sizeof msgs);
    if (fwb_sysex(w, msgs, lens, 1)) {
        set_check(w, CB4_VIEW, CK_FAIL, "send failed (see log)");
        arm_controls(w, CB4_CONTROLS);
        return;
    }
    wlog(w, "B4: the display given back to the firmware's own view (F0 7D 4B 32 05 F7)");
    a = ask(w, CB4_VIEW, "Press S1 and let go. Does the display now show S1 in big letters? PLAY for yes, STOP for no");
    if (a == CK_SKIP) {
        set_check(w, CB4_VIEW, CK_FAIL, "no answer");
        set_check(w, CB4_CONTROLS, CK_SKIP, "no answer to the view");
        return;
    }
    set_check(w, CB4_VIEW, a, a == CK_PASS ? "PLAY: it shows S1" : "STOP: say what it shows");
    wlog(w, a == CK_PASS ? "B4: the person pressed PLAY: the firmware's view showed S1"
                         : "B4: the person pressed STOP: the firmware's view did not show S1");
    arm_controls(w, CB4_CONTROLS);
}

static void fwb_checks(fw_worker *w, const k2_fx2_info *before, unsigned bcd, const k2_image *im, int level)
{
    int b1 = level >= 1;
    int i_peek = b1 ? CB1_PEEK : CB0_PEEK, i_again = i_peek + 1;
    k2_fx2_info at;
    k2_fx2 *f = clone_back(w, before, bcd, CB_REENUM, &at);
    if (!f)
        return;
    fwb_descs(w, f, im, CB_DESCS);
    int driver = fwb_driver(w, f, CB_DRIVER, "after the load");

    /* The MIDI interface, taken from the OS's driver for the session. */
    fwb_run r = {0};
    k2m_info mi;
    const char *err = NULL;
    set_check(w, CB_PORT1, CK_RUN, NULL);
    r.d = k2m_open(&mi, &err);
    if (!r.d) {
        wlog(w, "fw-B: %s", err ? err : "cannot open the MIDI interface");
        set_check(w, CB_PORT1, CK_FAIL, "open failed (see log)");
        set_check(w, CB_PORT2, CK_SKIP, NULL);
        if (b1)
            set_check(w, CB1_LONG, CK_SKIP, NULL);
        if (level >= 3)
            set_check(w, CB3_LEDS, CK_SKIP, NULL);
    } else {
        wlog(w, "fw-B: the bench holds the MIDI interface (EP2 OUT, EP6 IN); the OS's driver is detached meanwhile");
        uint8_t stale[4 * K2M_PACKET_EVENTS];
        int old = k2m_recv(r.d, stale, K2M_PACKET_EVENTS, 50); /* nothing should be waiting */
        if (old > 0) {
            wlog(w, "fw-B: %d events were waiting in the device before the bench sent anything", old);
            r.got_other += (unsigned)old;
        }
        if (level >= 2)
            fwb_rest(w, &r, CB_PORT1);
        else
            fwb_port(w, &r, K2M_CABLE_CONTROLS, CB_PORT1, "echoed");
        if (r.failed) {
            set_check(w, CB_PORT2, CK_SKIP, NULL);
            if (b1)
                set_check(w, CB1_LONG, CK_SKIP, NULL);
        } else if (!b1) {
            if (fwb_port(w, &r, K2M_CABLE_DIN, CB_PORT2, "echoed") < 0)
                set_check(w, CB_PORT2, CK_FAIL, "nothing came back");
        } else {
            int loop = fwb_port(w, &r, K2M_CABLE_DIN, CB_PORT2, "round the cable");
            if (loop < 0) {
                wlog(w, "fw-B port 2: nothing came back: no cable from MIDI OUT to MIDI IN? The loop checks are skipped");
                set_check(w, CB_PORT2, CK_SKIP, "nothing back: no cable?");
                set_check(w, CB1_LONG, CK_SKIP, "no cable");
            } else if (loop == 0 || r.failed)
                set_check(w, CB1_LONG, CK_SKIP, NULL);
            else
                fwb_long(w, &r, CB1_LONG);
        }
        if (level >= 3) { /* CB3_LEDS is CB4_LEDS too */
            if (r.failed)
                set_check(w, CB3_LEDS, CK_SKIP, NULL);
            else
                fwb_walk(w, &r, CB3_LEDS);
        }
        k2m_close(r.d);
        wlog(w, "fw-B: MIDI interface released; the OS's driver was asked to bind again");
    }
    int session = r.d != NULL;
    r.d = NULL;
    /* The hold below stops the firmware under whatever the OS's driver is
     * doing with it; give its probe time to finish first. */
    nap(w, FWB_SETTLE_MS);
    fwb_peek(w, f, i_peek, &r, level, session);
    k2_fx2_close(f);

    /* The peek's release restarted the image: it must enumerate again. */
    k2_fx2_info again;
    f = clone_back(w, &at, bcd, i_again, &again);
    if (!f) {
        if (level >= 3 && get_check(w, CB3_LEDS) == CK_RUN)
            set_check(w, CB3_LEDS, CK_SKIP, NULL);
        if (level >= 4) {
            set_check(w, CB4_PICTURE, CK_SKIP, NULL);
            set_check(w, CB4_VIEW, CK_SKIP, NULL);
        }
        if (level >= 2)
            set_check(w, level >= 4 ? CB4_CONTROLS : level >= 3 ? CB3_CONTROLS : CB2_CONTROLS, CK_SKIP, NULL);
        return;
    }
    int driver2 = fwb_driver(w, f, -1, "after the restart");
    if (driver == 1 && driver2 == 0)
        set_check(w, i_again, CK_FAIL, "back, but no OS driver this time");
    k2_fx2_close(f);
    /* B2: the controls, through the live view, which takes the device once
     * this job lets it (source.c reads fw-B's MIDI from B2 on). */
    if (level >= 4) {
        if (!r.walked && get_check(w, CB4_LEDS) == CK_RUN)
            set_check(w, CB4_LEDS, CK_SKIP, NULL);
        b4_display(w, r.walked); /* the walk's answer and the display's two questions, then the controls */
    } else if (level >= 3 && r.walked)
        arm_answer(w, CB3_LEDS, CB3_CONTROLS); /* PLAY/STOP for the walk, then the controls */
    else if (level >= 3)
        arm_controls(w, CB3_CONTROLS);
    else if (level >= 2)
        arm_controls(w, CB2_CONTROLS);
}

/* ---- SM: the safe-mode test (fw/safemode) and a rescue from the backup ---- */

/* Decodes the SM image's status block (fw/safemode/safemode.h) into the log. */
static void sm_log_block(fw_worker *w, const uint8_t *d)
{
    static const char *const state[] = {"started", "off the bus", "handed back"};
    wlog(w, "K2SM v%u: boots %u, state %u (%s), chip revision %02x, CPUCS found %02x, idle counter %lu", d[4], d[5], d[6],
         d[6] < 3 ? state[d[6]] : "?", d[7], d[8], (unsigned long)le32(d + 0x10));
    wlog(w, "K2SM USBCS (b7 high speed, b3 DISCON, b1 RENUM): found %02x, off the bus %02x, reconnected %02x, at the "
            "peek %02x",
         d[9], d[0x0A], d[0x0B], d[0x0C]);
}

enum { CS_RAMTEST, CS_LOAD, CS_OWN, CS_PEEK, CS_AGAIN, CS_BACKUP, CS_LOADV8, CS_RUNS, CS_REPLUG };

/* Waits for a device on the KORE 2's USB port at another address than old's:
 * any vendor-class device (want_bcd < 0), or 17cc:4712 with that bcdDevice.
 * The port is what says it is the KORE 2, since the FX2 core's own device has
 * IDs that are not ours. Every change on the port is logged with its time,
 * as wait_clone does for a clone. */
static k2_fx2 *wait_port(fw_worker *w, const char *who, const k2_fx2_info *port, const k2_fx2_info *old, int want_bcd,
                         k2_fx2_info *now, unsigned *ms)
{
    Uint64 t0 = SDL_GetTicks();
    k2_fx2_info last = *old;
    int present = 1;
    const char *said = NULL;
    while (!quitting(w) && SDL_GetTicks() - t0 < REENUM_MS) {
        k2_fx2_info in;
        const char *err = NULL;
        k2_fx2 *f = k2_fx2_open_port(port, &in, &err);
        unsigned t = (unsigned)(SDL_GetTicks() - t0);
        if (f) {
            int right = want_bcd < 0 || (in.vid == K2_VID && in.pid == K2_PID && in.bcd_device == (unsigned)want_bcd);
            if (in.address != old->address && right) {
                *now = in;
                *ms = t;
                return f;
            }
            if (!present || in.vid != last.vid || in.pid != last.pid || in.bcd_device != last.bcd_device ||
                in.address != last.address)
                wlog(w, "%s: +%u ms: %04x:%04x bcdDevice 0x%04x on the port, address %u", who, t, in.vid, in.pid,
                     in.bcd_device, in.address);
            present = 1;
            last = in;
            k2_fx2_close(f);
        } else {
            if (present || err != said)
                wlog(w, "%s: +%u ms: %s", who, t, err ? err : "nothing on the port");
            present = 0;
            said = err;
        }
        SDL_Delay(200);
    }
    if (present)
        wlog(w, "%s: nothing new within %u ms; the port still shows %04x:%04x bcdDevice 0x%04x, address %u", who, REENUM_MS,
             last.vid, last.pid, last.bcd_device, last.address);
    else
        wlog(w, "%s: nothing on the port within %u ms", who, REENUM_MS);
    return NULL;
}

/* The newest u101-<date>-<time>.bin (the EE image's dump) in dir, by name. 1 if found. */
static int newest_backup(const char *dir, char *path, size_t cap)
{
    int count = 0, best = -1;
    char **names = SDL_GlobDirectory(dir, "u101-*.bin", 0, &count);
    if (!names)
        return 0;
    for (int i = 0; i < count; i++)
        if (best < 0 || strcmp(names[i], names[best]) > 0)
            best = i;
    if (best >= 0)
        snprintf(path, cap, "%s%s%s", dir, dir[0] && dir[strlen(dir) - 1] != '/' ? "/" : "", names[best]);
    SDL_free(names);
    return best >= 0;
}

/* Reads the backup of U101 (the file given with --backup, or the newest
 * u101-*.bin in the directory given, or else next to the app, then in the
 * current directory) into a RAM image. The file holds the unit's serial number: nothing of its content is
 * logged but the record count, the sizes and the header. Returns the
 * firmware's bcdDevice, or -1 with check idx failed or skipped. */
static int sm_backup(fw_worker *w, int idx, k2_image *im)
{
    static uint8_t ee[0x10000];
    char path[700] = "", err[200];
    set_check(w, idx, CK_RUN, NULL);
    SDL_LockMutex(w->lock);
    SDL_strlcpy(path, w->backup, sizeof path);
    SDL_UnlockMutex(w->lock);
    SDL_PathInfo pi;
    char dir[600] = "";
    if (path[0] && SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY)
        SDL_strlcpy(dir, path, sizeof dir); /* --backup named a directory: the newest in it */
    if (!path[0] || dir[0]) {
        const char *base = SDL_GetBasePath();
        int found = dir[0] ? newest_backup(dir, path, sizeof path)
                           : (base && newest_backup(base, path, sizeof path)) || newest_backup(".", path, sizeof path);
        if (!found) {
            wlog(w, "rescue: no u101-*.bin %s%s. Run eedump.ihx first (it saves one), or start kore2view with --backup "
                    "FILE",
                 dir[0] ? "in " : "next to the app or in the current directory", dir);
            set_check(w, idx, CK_SKIP, "none found: run eedump.ihx first");
            return -1;
        }
    }
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(ee, 1, sizeof ee, fp) : 0;
    if (fp)
        fclose(fp);
    const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    if (!fp) {
        wlog(w, "rescue: cannot read %s: %s", path, strerror(errno));
        set_check(w, idx, CK_FAIL, "cannot read the file");
        return -1;
    }
    k2_c2_info info;
    if (k2_c2_parse(ee, n, im, &info, err, sizeof err)) {
        wlog(w, "rescue: %s (%zu bytes) is not a boot image this can load: %s", path, n, err);
        set_check(w, idx, CK_FAIL, "not a C2 boot image (see log)");
        return -1;
    }
    int bcd = image_bcd(im);
    wlog(w, "rescue: backup %s, %zu bytes: C2, header %04x:%04x, config %02x, %u records, %u firmware bytes in "
            "0x%04x..0x%04x; its device descriptor: %s",
         path, n, info.vid, info.pid, info.config, info.records, im->bytes, im->lo, im->hi - 1,
         bcd < 0 ? "NONE for 17cc:4712" : "17cc:4712");
    if (bcd < 0) {
        set_check(w, idx, CK_FAIL, "no KORE 2 firmware in it");
        return -1;
    }
    wlog(w, "rescue: the firmware in it reports bcdDevice 0x%04x", bcd);
    set_check(w, idx, CK_PASS, "%.20s: %u rec, %u B", name, info.records, im->bytes);
    return bcd;
}

static void sm_checks(fw_worker *w, const k2_fx2_info *before, const k2_fx2_cb *cb)
{
    static k2_image v8; /* one job at a time */
    k2_fx2_info own, again, stock;
    unsigned ms = 0;
    uint8_t d[64], buf[255];

    /* 1. the image leaves the bus, clears RENUM and reconnects: what comes back? */
    set_check(w, CS_OWN, CK_RUN, "waiting for it to come back");
    if (!before->port_n) {
        wlog(w, "SM: this OS gives no USB port path for the KORE 2, so the chip's own device cannot be told from others");
        set_check(w, CS_OWN, CK_FAIL, "no USB port path from this OS");
        skip_from(w, CS_OWN + 1);
        return;
    }
    char where[40];
    int k = 0;
    for (int i = 0; i < before->port_n && k < (int)sizeof where - 4; i++)
        k += snprintf(where + k, sizeof where - (size_t)k, "%s%u", i ? "." : "", before->port[i]);
    wlog(w, "SM: waiting up to %u ms for whatever the chip presents on the KORE 2's port (bus %u, port %s)", REENUM_MS,
         before->bus, where);
    k2_fx2 *f = wait_port(w, "SM", before, before, -1, &own, &ms);
    if (!f) {
        set_check(w, CS_OWN, CK_FAIL, "nothing came back on the port");
        skip_from(w, CS_OWN + 1);
        return;
    }
    const char *whose = own.vid == 0x04b4 && own.pid == 0x8613 ? "Cypress's own IDs"
                        : own.vid == K2_VID && own.pid == K2_PID ? "the KORE 2's IDs"
                        : !own.vid && !own.pid ? "all zero, as the header of the tester's U101 (notes 10.24)"
                        : "neither Cypress's nor the KORE 2's: the boot EEPROM header's, if they match its dump";
    wlog(w, "SM: back after %u ms as %04x:%04x bcdDevice 0x%04x, class %02x, address %u (%s)", ms, own.vid, own.pid,
         own.bcd_device, own.dev_class, own.address, whose);
    int n = k2_fx2_get_descriptor(f, 1, 0, 0, buf, sizeof buf);
    if (n > 0)
        wlog_hex(w, "SM device", buf, n);
    n = k2_fx2_get_descriptor(f, 2, 0, 0, buf, sizeof buf);
    wlog(w, "SM: its configuration descriptor: %d bytes", n);
    if (n > 0)
        wlog_hex(w, "SM config", buf, n);
    n = k2_fx2_get_descriptor(f, 3, 0, 0, buf, sizeof buf);
    wlog(w, "SM: its string 0: %d (%s)", n, n < 0 ? "none: a libusb error, -9 is a stall" : "bytes");
    set_check(w, CS_OWN, CK_PASS, "%04x:%04x %x.%02x after %u ms", own.vid, own.pid, own.bcd_device >> 8,
              own.bcd_device & 0xff, ms);

    /* 2. does it take 0xA0? A peek is a hold, a read and a release. */
    nap(w, 500);
    set_check(w, CS_PEEK, CK_RUN, NULL);
    if (k2_fx2_peek(f, M0_ADDR, d, sizeof d, cb) != K2_FX2_OK) {
        set_check(w, CS_PEEK, CK_FAIL, "peek failed (see log)");
        skip_from(w, CS_PEEK + 1);
        k2_fx2_close(f);
        return;
    }
    k2_fx2_close(f);
    store_peek(w, d);
    if (memcmp(d, "K2SM", 4)) {
        set_check(w, CS_PEEK, CK_FAIL, "no K2SM magic");
        skip_from(w, CS_PEEK + 1);
        return;
    }
    sm_log_block(w, d);
    /* state 2: it reconnected; b3 DISCON and b1 RENUM of what it read back */
    int handed = d[6] == 2 && (d[0x0A] & 0x0A) == 0x08 && !(d[0x0B] & 0x0A) && !(d[0x0C] & 0x0A);
    if (d[4] != 1 || d[5] != 1 || !handed)
        set_check(w, CS_PEEK, CK_FAIL, "boots %u state %u USBCS %02x %02x %02x", d[5], d[6], d[0x0A], d[0x0B], d[0x0C]);
    else
        set_check(w, CS_PEEK, CK_PASS, "0xA0 works; RENUM 0, %s speed", d[0x0C] & 0x80 ? "high" : "full");

    /* 3. the peek restarted the image, so it hands back once more */
    set_check(w, CS_AGAIN, CK_RUN, "waiting for it to come back");
    f = wait_port(w, "SM", before, &own, -1, &again, &ms);
    if (!f) {
        set_check(w, CS_AGAIN, CK_FAIL, "nothing came back on the port");
        skip_from(w, CS_AGAIN + 1);
        return;
    }
    wlog(w, "SM: back again after %u ms as %04x:%04x bcdDevice 0x%04x, address %u", ms, again.vid, again.pid,
         again.bcd_device, again.address);
    if (again.vid != own.vid || again.pid != own.pid || again.bcd_device != own.bcd_device)
        set_check(w, CS_AGAIN, CK_FAIL, "other IDs: %04x:%04x %x.%02x", again.vid, again.pid, again.bcd_device >> 8,
                  again.bcd_device & 0xff);
    else
        set_check(w, CS_AGAIN, CK_PASS, "the same, after %u ms", ms);

    /* 4. the rescue: NI's firmware from the backup of U101, into RAM, through that device */
    int bcd = sm_backup(w, CS_BACKUP, &v8);
    if (bcd < 0) {
        set_check(w, CS_LOADV8, CK_SKIP, NULL);
        set_check(w, CS_RUNS, CK_SKIP, NULL);
        k2_fx2_close(f);
        return;
    }
    nap(w, 500);
    /* The live view has no device now (the chip's device is not 17cc:4712).
     * Armed here, the watch sees that, and then the firmware's input. */
    SDL_LockMutex(w->lock);
    w->watch = 1;
    w->watch_rescue = 1;
    w->saw_lost = 0;
    w->replug_check = CS_RUNS;
    SDL_UnlockMutex(w->lock);
    set_check(w, CS_LOADV8, CK_RUN, NULL);
    wlog(w, "rescue: loading the backup's firmware into RAM through the chip's own device");
    cb_ctx c2 = {w, -1, -1};
    k2_fx2_cb cb2 = {cb_log, cb_progress, &c2};
    k2_fx2_result r = k2_fx2_load(f, &v8, 1, &cb2);
    k2_fx2_close(f);
    if (r != K2_FX2_OK) {
        SDL_LockMutex(w->lock);
        w->watch = 0;
        w->watch_rescue = 0;
        if (r == K2_FX2_LEFT_HELD) {
            w->st.dev = DEV_HELD;
            w->held_known = 1;
            w->held_bus = again.bus;
            w->held_addr = again.address;
            w->running = FW_TEST_NONE;
        }
        SDL_UnlockMutex(w->lock);
        set_check(w, CS_LOADV8, CK_FAIL, r == K2_FX2_LEFT_HELD ? "8051 LEFT IN RESET" : r == K2_FX2_FAILED
                                                                                         ? "pattern failed; RAM restored"
                                                                                         : "hold failed; nothing changed");
        set_check(w, CS_RUNS, CK_SKIP, NULL);
        return;
    }
    set_check(w, CS_LOADV8, CK_PASS, "%u B, 16 KB read back same", v8.bytes);
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.dev_image, "v8 from the backup", sizeof w->st.dev_image);
    w->st.inputs = 1;
    w->running = FW_TEST_NONE;
    SDL_UnlockMutex(w->lock);

    /* 5. it must start as it does from U101: on the bus as 17cc:4712, the panel alive */
    set_check(w, CS_RUNS, CK_RUN, "waiting for 17cc:4712");
    f = wait_port(w, "rescue", before, &again, bcd, &stock, &ms);
    if (!f) {
        SDL_LockMutex(w->lock);
        w->watch = 0;
        w->watch_rescue = 0;
        SDL_UnlockMutex(w->lock);
        set_check(w, CS_RUNS, CK_FAIL, "not back as 17cc:4712 %x.%02x", (unsigned)bcd >> 8, (unsigned)bcd & 0xff);
        return;
    }
    k2_fx2_close(f);
    wlog(w, "rescue: the backup's firmware is on the bus after %u ms as 17cc:4712 bcdDevice 0x%04x, address %u. Press a "
            "button on the KORE 2",
         ms, stock.bcd_device, stock.address);
    SDL_LockMutex(w->lock);
    if (w->watch_rescue) /* not yet seen by the live view */
        SDL_strlcpy(w->st.prompt, "The backup's firmware runs from RAM: press a button on the KORE 2", sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    if (get_check(w, CS_RUNS) == CK_RUN)
        set_check(w, CS_RUNS, CK_RUN, "on the bus: press a button");
    Uint64 end = SDL_GetTicks() + ASK_MS;
    while (get_check(w, CS_RUNS) == CK_RUN && !quitting(w) && SDL_GetTicks() < end)
        SDL_Delay(50);
    SDL_LockMutex(w->lock);
    int timed_out = w->watch_rescue;
    if (timed_out) {
        w->watch = 0;
        w->watch_rescue = 0;
    }
    w->st.prompt[0] = 0;
    SDL_UnlockMutex(w->lock);
    if (timed_out && !quitting(w)) {
        wlog(w, "rescue: no input from the backup's firmware within %u s", ASK_MS / 1000);
        set_check(w, CS_RUNS, CK_FAIL, "on the bus, but no input");
    }
}

/* ---- the rescue through the bare chip (JP2's cap off, notes 10.26) ---- */

enum { CR_BARE, CR_BACKUP, CR_RAMTEST, CR_LOAD, CR_ONBUS, CR_PANEL, CR_REPLUG };
#define RESCUE_ASK_MS 60000 /* a working panel answers a press at once; a dead one never does */

/* "1.2" for a port path, "?" if the OS gave none. */
static void port_text(const k2_fx2_info *in, char *out, size_t cap)
{
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < in->port_n && k + 5 < cap; i++)
        k += (size_t)snprintf(out + k, cap - k, "%s%u", i ? "." : "", in->port[i]);
    if (!in->port_n)
        SDL_strlcpy(out, "?", cap);
}

/* With the cap off the chip does not see U101 and is Cypress's bare device;
 * NI's firmware from the backup goes into RAM through it, as the chip's own
 * loader would put it there from U101. The panel's answer says whether the
 * cap only hides U101 (the panel works) or takes the I2C bus's pull-up with
 * it (the PSoCs are cut off too, and nothing on the panel answers). Nothing
 * here writes anything but RAM and CPUCS. */
static void rescue_checks(fw_worker *w)
{
    static k2_image v8; /* one job at a time */
    k2_fx2_info bare, stock;
    const char *err = NULL;
    unsigned ms = 0;
    uint8_t buf[255];
    char where[40];

    wlog(w, "---- rescue through the bare chip (JP2's cap off)");
    set_check(w, CR_BARE, CK_RUN, NULL);
    k2_fx2 *f = k2_fx2_open_bare(&bare, &err);
    if (!f) {
        wlog(w, "rescue: %s", err);
        k2_fx2_info k;
        k2_fx2 *g = k2_fx2_open(&k, NULL);
        if (g) {
            wlog(w, "rescue: the KORE 2 is on the bus as %04x:%04x bcdDevice 0x%04x, so it booted from U101 and JP2's "
                    "cap is on. Unplug it, pull the cap straight off JP2, plug it in, and LOAD again",
                 k.vid, k.pid, k.bcd_device);
            k2_fx2_close(g);
            set_check(w, CR_BARE, CK_FAIL, "KORE 2 booted: cap still on?");
        } else
            set_check(w, CR_BARE, CK_FAIL, "no 04b4:8613 (see log)");
        skip_from(w, CR_BARE + 1);
        return;
    }
    SDL_LockMutex(w->lock);
    int refuse = w->st.dev == DEV_HELD && w->held_known && w->held_bus == bare.bus && w->held_addr == bare.address;
    if (!refuse) {
        w->st.dev = DEV_AS_PLUGGED;
        w->held_known = 0;
    }
    SDL_UnlockMutex(w->lock);
    if (refuse) {
        wlog(w, "rescue: refused: this bare chip is still held from a failed load. Unplug it and plug it in again");
        set_check(w, CR_BARE, CK_FAIL, "held from a failed load: replug");
        skip_from(w, CR_BARE + 1);
        k2_fx2_close(f);
        return;
    }
    port_text(&bare, where, sizeof where);
    wlog(w, "rescue: bare chip %04x:%04x bcdDevice 0x%04x, class %02x, bus %u port %s address %u", bare.vid, bare.pid,
         bare.bcd_device, bare.dev_class, bare.bus, where, bare.address);
    int n = k2_fx2_get_descriptor(f, 1, 0, 0, buf, sizeof buf);
    if (n > 0)
        wlog_hex(w, "bare device", buf, n);
    n = k2_fx2_get_descriptor(f, 2, 0, 0, buf, sizeof buf);
    wlog(w, "rescue: its configuration descriptor: %d bytes", n);
    if (n > 0)
        wlog_hex(w, "bare config", buf, n);
    n = k2_fx2_get_descriptor(f, 3, 0, 0, buf, sizeof buf);
    wlog(w, "rescue: its string 0: %d (%s)", n, n < 0 ? "none: a libusb error, -9 is a stall" : "bytes");
    int drv = k2_fx2_driver_active(f, 0);
    wlog(w, "rescue: a driver of the OS on its interface 0: %s",
         drv == 1 ? "yes (on Linux, usbtest; the load needs no interface)" : drv == 0 ? "no" : "the OS does not say");
    /* first contact over 0xA0 is a read: the 8051 stays in reset (libkore2
     * releases a bare chip only after a verified load) */
    uint8_t ram[16];
    cb_ctx c0 = {w, -1, -1};
    k2_fx2_cb cb0 = {cb_log, cb_progress, &c0};
    if (k2_fx2_peek(f, 0x0000, ram, sizeof ram, &cb0) != K2_FX2_OK) {
        set_check(w, CR_BARE, CK_FAIL, "0xA0 read failed (see log)");
        skip_from(w, CR_BARE + 1);
        k2_fx2_close(f);
        return;
    }
    wlog_hex(w, "bare RAM 0000", ram, sizeof ram);
    set_check(w, CR_BARE, CK_PASS, "%x.%02x, port %s, 0xA0 read ok", bare.bcd_device >> 8, bare.bcd_device & 0xff,
              where);

    int bcd = sm_backup(w, CR_BACKUP, &v8);
    if (bcd < 0) {
        skip_from(w, CR_BACKUP + 1);
        k2_fx2_close(f);
        return;
    }

    /* Armed before the load, as SM's rescue: the live view has no device now
     * (04b4:8613 is not ours), so the watch's "lost" is already true, and the
     * firmware's first input passes the panel check. */
    SDL_LockMutex(w->lock);
    w->watch = 1;
    w->watch_rescue = 1;
    w->rescue_play = 1;
    w->play_down = 0;
    w->saw_lost = 0;
    w->replug_check = CR_PANEL;
    SDL_UnlockMutex(w->lock);
    wlog(w, "rescue: loading the backup's firmware into RAM through the bare chip");
    cb_ctx c = {w, CR_RAMTEST, CR_LOAD};
    k2_fx2_cb cb = {cb_log, cb_progress, &c};
    set_check(w, CR_RAMTEST, CK_RUN, NULL);
    k2_fx2_result r = k2_fx2_load(f, &v8, 1, &cb);
    k2_fx2_close(f);
    if (r != K2_FX2_OK) {
        SDL_LockMutex(w->lock);
        w->watch = 0;
        w->watch_rescue = 0;
        w->rescue_play = 0;
        if (r == K2_FX2_LEFT_HELD) {
            w->st.dev = DEV_HELD;
            w->held_known = 1;
            w->held_bus = bare.bus;
            w->held_addr = bare.address;
            w->running = FW_TEST_NONE;
        }
        SDL_UnlockMutex(w->lock);
        int at = get_check(w, CR_RAMTEST) == CK_PASS ? CR_LOAD : CR_RAMTEST;
        set_check(w, at, CK_FAIL, r == K2_FX2_LEFT_HELD ? "8051 LEFT IN RESET: replug" : r == K2_FX2_FAILED
                                                                                        ? "pattern failed; nothing loaded"
                                                                                        : "hold failed; nothing changed");
        wlog(w, "rescue: nothing runs on the bare chip now (its 8051 stays in reset). Unplug it, put JP2's cap back, "
                "and plug it in: it boots from U101 as before");
        skip_from(w, at + 1);
        return;
    }
    set_check(w, CR_LOAD, CK_PASS, "%u B, 16 KB read back same", v8.bytes);
    SDL_LockMutex(w->lock);
    w->st.dev = DEV_LOADED;
    SDL_strlcpy(w->st.dev_image, "v8 from the backup", sizeof w->st.dev_image);
    w->st.inputs = 1;
    w->running = FW_TEST_NONE;
    SDL_UnlockMutex(w->lock);

    /* it must start as it does from U101: off the bus, back as 17cc:4712 */
    set_check(w, CR_ONBUS, CK_RUN, "waiting for 17cc:4712");
    f = wait_port(w, "rescue", &bare, &bare, bcd, &stock, &ms);
    if (!f) {
        SDL_LockMutex(w->lock);
        w->watch = 0;
        w->watch_rescue = 0;
        w->rescue_play = 0;
        SDL_UnlockMutex(w->lock);
        set_check(w, CR_ONBUS, CK_FAIL, "not back as 17cc:4712 %x.%02x", (unsigned)bcd >> 8, (unsigned)bcd & 0xff);
        skip_from(w, CR_ONBUS + 1);
        return;
    }
    k2_fx2_close(f);
    wlog(w, "rescue: the backup's firmware is on the bus after %u ms as 17cc:4712 bcdDevice 0x%04x, address %u", ms,
         stock.bcd_device, stock.address);
    set_check(w, CR_ONBUS, CK_PASS, "%x.%02x after %u ms", stock.bcd_device >> 8, stock.bcd_device & 0xff, ms);

    /* the panel: a press shows the PSoCs answer over I2C with the cap off */
    if (get_check(w, CR_PANEL) == CK_WAIT) /* a press may have come already */
        set_check(w, CR_PANEL, CK_RUN, "press PLAY, alone");
    SDL_LockMutex(w->lock);
    if (w->watch_rescue) /* not yet seen by the live view */
        SDL_strlcpy(w->st.prompt, "The backup's firmware runs from RAM: press PLAY on the KORE 2, and let go",
                    sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    wlog(w, "rescue: press PLAY on the KORE 2 (alone) and let go. If the panel stays dark and PLAY does nothing, wait: "
            "this check fails after %u s",
         RESCUE_ASK_MS / 1000);
    Uint64 end = SDL_GetTicks() + RESCUE_ASK_MS;
    while (get_check(w, CR_PANEL) == CK_RUN && !quitting(w) && SDL_GetTicks() < end)
        SDL_Delay(50);
    SDL_LockMutex(w->lock);
    int timed_out = w->watch_rescue;
    if (timed_out) {
        w->watch = 0;
        w->watch_rescue = 0;
        w->rescue_play = 0;
    }
    w->st.prompt[0] = 0;
    SDL_UnlockMutex(w->lock);
    if (timed_out && !quitting(w)) {
        wlog(w, "rescue: no press of PLAY within %u s. The firmware is on the bus, so the load worked; the panel's chips did "
                "not answer it. That fits JP2's cap carrying the I2C bus's pull-up (notes 10.26)",
             RESCUE_ASK_MS / 1000);
        set_check(w, CR_PANEL, CK_FAIL, "no PLAY: panel cut off too?");
    } else if (!quitting(w))
        wlog(w, "rescue: so with the cap off the panel's chips still answer: the cap hides U101 alone");

    /* back to normal: the cap on, and U101 boots stock again */
    arm_replug(w, CR_REPLUG);
    set_check(w, CR_REPLUG, CK_RUN, "unplug, cap on, plug in, press");
    wlog(w, "rescue: now unplug the KORE 2, push JP2's cap back on, plug it in, and press a button");
}

/* ---- B5: kore2-midi loads fw-B at the plug-in (midi/loader) ---- */

enum { CA_PLUG, CA_LOADS, CA_DRIVER, CA_RAM, CA_AGAIN, CA_PLUG2, CA_CONTROLS };
#define AU_PLUG_MS 120000 /* how long the person gets to unplug and plug in */
#define AU_LOAD_MS 15000  /* from the plug-in: v8 starts (~1.5 s), the loader's 0.4 s, fw-B's 2 s off the bus */

static int au_list(k2_fx2_info *first)
{
    k2_fx2_info l[4];
    int n = k2_fx2_list(l, 4);
    if (n > 0 && first)
        *first = l[0];
    return n;
}

/* The person unplugs the KORE 2 and plugs it in; 1 once a KORE 2 is on the
 * bus again, with *at what was there first and *t0 the time it was seen. */
static int au_replug(fw_worker *w, int idx, const char *who, k2_fx2_info *at, Uint64 *t0)
{
    set_check(w, idx, CK_RUN, "unplug it, plug it in");
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->st.prompt, "Unplug the KORE 2 and plug it in again (the loader should do the rest)",
                sizeof w->st.prompt);
    SDL_UnlockMutex(w->lock);
    wlog(w, "%s: unplug the KORE 2 and plug it in again. The bench sends it nothing; the loader must find it", who);
    Uint64 start = SDL_GetTicks(), gone_at = 0;
    int ok = 0;
    while (!quitting(w) && SDL_GetTicks() - start < AU_PLUG_MS) {
        int n = au_list(at);
        if (!gone_at && n == 0) {
            gone_at = SDL_GetTicks();
            wlog(w, "%s: +%u ms: no KORE 2 on the bus", who, (unsigned)(gone_at - start));
        } else if (gone_at && n > 0) {
            *t0 = SDL_GetTicks();
            wlog(w, "%s: +%u ms: back on the bus, %u ms after it left: %04x:%04x bcdDevice 0x%04x, bus %u address %u", who,
                 (unsigned)(*t0 - start), (unsigned)(*t0 - gone_at), at->vid, at->pid, at->bcd_device, at->bus,
                 at->address);
            ok = 1;
            break;
        }
        SDL_Delay(50);
    }
    SDL_LockMutex(w->lock);
    w->st.prompt[0] = 0;
    SDL_UnlockMutex(w->lock);
    if (ok)
        set_check(w, idx, CK_PASS, "off %u ms, then back", (unsigned)(*t0 - gone_at));
    else if (!quitting(w))
        set_check(w, idx, CK_FAIL, gone_at ? "not back within %u s" : "never left the bus in %u s", AU_PLUG_MS / 1000);
    return ok;
}

/* After a plug-in at t0, waits for fw-B with bcdDevice bcd, which only the
 * loader can have put there. Every change on the bus is logged with its time
 * since the plug-in, so a failure says what ran instead. */
static k2_fx2 *au_loaded(fw_worker *w, int idx, const char *who, Uint64 t0, k2_fx2_info first, unsigned bcd,
                         k2_fx2_info *now)
{
    set_check(w, idx, CK_RUN, "waiting for fw-B");
    k2_fx2_info last = first;
    int present = 1, stock_seen = kal_stock(&first);
    while (!quitting(w) && SDL_GetTicks() - t0 < AU_LOAD_MS) {
        k2_fx2_info in;
        int n = au_list(&in);
        unsigned t = (unsigned)(SDL_GetTicks() - t0);
        if (n > 0 && in.vid == 0x1209 && in.bcd_device == bcd) {
            const char *err = NULL;
            k2_fx2 *f = k2_fx2_open_at(&in, now, &err);
            if (!f) {
                wlog(w, "%s: +%u ms: fw-B is there but: %s", who, t, err ? err : "?");
                SDL_Delay(100);
                continue;
            }
            wlog(w, "%s: +%u ms: 1209:0001 bcdDevice 0x%04x, bus %u address %u: the loader put it there%s", who, t,
                 in.bcd_device, in.bus, in.address, stock_seen ? "" : " (NI's firmware was not seen first: a quick loader)");
            if (stock_seen)
                set_check(w, idx, CK_PASS, "%x.%02x, %u ms after the plug-in", bcd >> 8, bcd & 0xff, t);
            else
                set_check(w, idx, CK_PASS, "%x.%02x at once (stock not seen)", bcd >> 8, bcd & 0xff);
            return f;
        }
        if (n > 0 && (!present || in.bcd_device != last.bcd_device || in.address != last.address)) {
            wlog(w, "%s: +%u ms: %04x:%04x bcdDevice 0x%04x, bus %u address %u", who, t, in.vid, in.pid, in.bcd_device,
                 in.bus, in.address);
            stock_seen |= kal_stock(&in);
        } else if (n <= 0 && present)
            wlog(w, "%s: +%u ms: no KORE 2 on the bus", who, t);
        present = n > 0;
        if (n > 0)
            last = in;
        SDL_Delay(100);
    }
    if (quitting(w))
        return NULL;
    if (present && kal_stock(&last)) {
        wlog(w, "%s: NI's firmware still runs %u s after the plug-in: no loader is installed, or it is not running (on "
                "Linux: journalctl -t kore2-midi)",
             who, AU_LOAD_MS / 1000);
        set_check(w, idx, CK_FAIL, "NI's firmware stayed: no loader?");
    } else if (present && (last.bcd_device >> 8) == 0xB0) {
        wlog(w, "%s: fw-B bcdDevice 0x%04x runs, not 0x%04x: the installed loader holds another image. Rebuild and "
                "reinstall it (midi/loader)",
             who, last.bcd_device, bcd);
        set_check(w, idx, CK_FAIL, "%x.%02x runs: another image", last.bcd_device >> 8, last.bcd_device & 0xff);
    } else if (present) {
        wlog(w, "%s: bcdDevice 0x%04x runs; neither NI's firmware nor fw-B", who, last.bcd_device);
        set_check(w, idx, CK_FAIL, "%x.%02x runs, not fw-B", last.bcd_device >> 8, last.bcd_device & 0xff);
    } else
        set_check(w, idx, CK_FAIL, "nothing on the bus");
    return NULL;
}

/* The loader (midi/loader, B5) puts fw-B into RAM at every plug-in; the
 * bench loads nothing and only watches, then checks that what runs is the
 * image it expects, byte for byte, through a peek. */
static void autoload_checks(fw_worker *w)
{
    static k2_image im;    /* one job at a time */
    static uint8_t back[K2_RAM_SIZE];
    const fw_entry *e = &w->entry;
    char err[200];
    wlog(w, "---- the loader: %s expected at every plug-in", e->path);
    if (k2_ihex_load(e->path, &im, err, sizeof err)) {
        wlog(w, "%s", err);
        set_check(w, CA_PLUG, CK_FAIL, "image did not parse");
        skip_from(w, CA_PLUG + 1);
        return;
    }
    int bcd = fwb_image_bcd(&im);
    if (bcd < 0) {
        set_check(w, CA_PLUG, CK_FAIL, "image has no fw-B descriptor");
        skip_from(w, CA_PLUG + 1);
        return;
    }
    wlog(w, "the image: %u bytes in 0x%04x..0x%04x, bcdDevice 0x%04x. The installed loader must hold the same: "
            "kore2-midi --version names its image",
         im.bytes, im.lo, im.hi - 1, bcd);

    k2_fx2_info first, at, again;
    Uint64 t0 = 0;
    if (!au_replug(w, CA_PLUG, "plug-in", &first, &t0)) {
        skip_from(w, CA_PLUG + 1);
        return;
    }
    k2_fx2 *f = au_loaded(w, CA_LOADS, "plug-in", t0, first, (unsigned)bcd, &at);
    if (!f) {
        skip_from(w, CA_LOADS + 1);
        return;
    }
    SDL_LockMutex(w->lock);
    w->st.dev = DEV_LOADED;
    SDL_strlcpy(w->st.dev_image, e->name, sizeof w->st.dev_image);
    w->running = k2_image_has(&im, B4_ID)   ? FW_TEST_B4 /* so a later PEEK decodes its layout */
                 : k2_image_has(&im, B3_ID) ? FW_TEST_B3
                 : k2_image_has(&im, B2_ID) ? FW_TEST_B2
                 : k2_image_has(&im, B1_ID) ? FW_TEST_B1
                                            : FW_TEST_B0;
    w->st.inputs = 1;
    SDL_UnlockMutex(w->lock);
    fwb_driver(w, f, CA_DRIVER, "after the loader's load");

    /* the code in RAM against the image: SDCC's code and constants are never
     * written at run time (variables start above them) */
    nap(w, FWB_SETTLE_MS);
    set_check(w, CA_RAM, CK_RUN, NULL);
    cb_ctx c = {w, -1, -1};
    k2_fx2_cb cb = {cb_log, NULL, &c};
    if (k2_fx2_peek(f, 0, back, im.hi, &cb) != K2_FX2_OK)
        set_check(w, CA_RAM, CK_FAIL, "peek failed (see log)");
    else {
        unsigned diff = 0, firstd = 0;
        for (unsigned a = 0; a < im.hi; a++)
            if (im.set[a] && back[a] != im.data[a] && !diff++)
                firstd = a;
        if (!diff) {
            wlog(w, "the loader's image: all %u bytes in RAM equal %s", im.bytes, e->name);
            set_check(w, CA_RAM, CK_PASS, "%u B the same", im.bytes);
        } else {
            wlog(w, "the loader's image: %u of %u bytes differ from %s, the first at 0x%04x (RAM %02x, file %02x). The "
                    "installed loader holds an older build: rebuild and reinstall it",
                 diff, im.bytes, e->name, firstd, back[firstd], im.data[firstd]);
            set_check(w, CA_RAM, CK_FAIL, "%u bytes differ: old loader?", diff);
        }
    }
    k2_fx2_close(f);
    /* the peek restarted it: fw-B again, and not NI's firmware (only a power cycle starts that) */
    f = clone_back(w, &at, (unsigned)bcd, CA_AGAIN, &again);
    if (!f)
        return;
    k2_fx2_close(f);

    /* a second plug-in: the loader tries each plug-in once, so this must load again */
    if (!au_replug(w, CA_PLUG2, "plug-in 2", &first, &t0)) {
        skip_from(w, CA_PLUG2 + 1);
        return;
    }
    f = au_loaded(w, CA_PLUG2, "plug-in 2", t0, first, (unsigned)bcd, &at);
    if (!f) {
        skip_from(w, CA_PLUG2 + 1);
        return;
    }
    /* as after every enumeration the bench handles: the live view takes the
     * MIDI interface from the OS's driver, so the driver must have bound first */
    fwb_driver(w, f, -1, "after plug-in 2");
    k2_fx2_close(f);
    wlog(w, "fw-B is running as the loader left it. To have NI's firmware back, remove the loader (midi/loader: "
            "install-linux.sh --uninstall) and replug");
    arm_controls(w, CA_CONTROLS); /* through the live view, once job_load lets it go */
}

/* ---- load ---- */

static void load_and_check(fw_worker *w)
{
    static k2_image im; /* one job at a time */
    static desc_set stock;
    static ep1_run stock_ep1;
    const fw_entry *e = &w->entry;
    static const char *const m0[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Peek 1: magic K2M0",
                                     "Peek 1: boots = 1",      "Peek 1: counter > 0", "Peek 2: boots = 2",
                                     "Peek 2: counter grew",   "Replug: stock is back"};
    static const char *const m1[] = {"Read stock descriptors", "RAM write test (256 B)", "Load + 16 KB verify",
                                     "Comes back as the clone", "Device descriptor",     "Config + qualifier",
                                     "Other-speed config",      "Strings",               "Peek: K2M1, configured",
                                     "Replug: stock is back"};
    static const char *const m2[] = {"Read stock descriptors", "Stock EP1 replies",     "RAM write test (256 B)",
                                     "Load + 16 KB verify",    "Comes back as the clone", "Descriptors (as M1)",
                                     "EP1 replies = stock",    "20x 01 back to back",   "Peek: K2M2, commands",
                                     "Replug: stock is back"};
    static const char *const m3[] = {"Read stock descriptors",  "Stock EP1 + inputs",     "RAM write test (256 B)",
                                     "Load + 16 KB verify",     "Comes back as the clone", "Descriptors (as M1)",
                                     "EP1 replies = stock",     "Reads 04 03 02 = stock",  "Reports at rest = stock",
                                     "Peek: K2M3, inputs",      "Controls on the clone",   "Replug: stock is back"};
    static const char *const m4[] = {"Read stock descriptors", "Stock EP1, inputs, 0c 0f", "RAM write test (256 B)",
                                     "Load + 16 KB verify",    "Comes back as the clone",  "Descriptors (as M1)",
                                     "EP1 replies = stock",    "Reads 04 03 02 = stock",   "Reports at rest = stock",
                                     "0c 0f replies = stock",  "Peek: K2M4, writes",       "LEDs: panel = screen",
                                     "Controls on the clone",  "Replug: stock is back"};
    static const char *const m5[] = {"Read stock descriptors",  "Stock EP1, inputs, outputs", "RAM write test (256 B)",
                                     "Load + 16 KB verify",     "Comes back as the clone",    "Descriptors (as M1)",
                                     "EP1 replies = stock",     "Reads 04 03 02 = stock",     "Reports at rest = stock",
                                     "0c 0f 08 replies = stock", "Peek: K2M5, writes, LCD",   "LEDs: panel = screen",
                                     "Display: splash",         "Display: host picture",      "Controls on the clone",
                                     "Replug: stock is back"};
    static const char *const m6[] = {"Read stock descriptors",  "Stock EP1, inputs, outputs", "RAM write test (256 B)",
                                     "Load + 16 KB verify",     "Comes back as the clone",    "Descriptors (as M1)",
                                     "EP1 replies = stock",     "Reads 04 03 02 = stock",     "Reports at rest = stock",
                                     "0c 0f 08 06 07 = stock",  "Peek: K2M6, LCD, MIDI",      "LEDs: panel = screen",
                                     "Display: splash",         "Display: host picture",      "Controls on the clone",
                                     "Replug: stock is back",   "MIDI loop: OUT -> IN"};
    static const char *const ee[] = {"RAM write test (256 B)", "Load + 16 KB verify",  "Peek: K2EE done",
                                     "EEPROM chip found",      "Dump checksum",        "Boot header (C2)",
                                     "Peek 2 = peek 1",        "Saved to file",        "Replug: stock is back"};
    static const char *const b0[] = {"RAM write test (256 B)",   "Load + 16 KB verify",      "Comes back as USB-MIDI",
                                     "Descriptors = the image's", "OS MIDI driver bound",     "Port 1 echo: note, SysEx",
                                     "Port 2 echo: note, SysEx",  "Peek: K2B0, counters",     "Restarts after the peek",
                                     "Replug: stock is back"};
    static const char *const b1[] = {"RAM write test (256 B)",   "Load + 16 KB verify",      "Comes back as USB-MIDI",
                                     "Descriptors = the image's", "OS MIDI driver bound",     "Port 1 echo: note, SysEx",
                                     "Port 2 loop: note, SysEx",  "Port 2 loop: long SysEx",  "Peek: K2B1, DIN counters",
                                     "Restarts after the peek",   "Replug: stock is back"};
    static const char *const b2[] = {"RAM write test (256 B)",   "Load + 16 KB verify",      "Comes back as USB-MIDI",
                                     "Descriptors = the image's", "OS MIDI driver bound",     "Controls port: at rest",
                                     "Port 2 loop: note, SysEx",  "Port 2 loop: long SysEx",  "Peek: K2B2, panel reads",
                                     "Restarts after the peek",   "Controls send MIDI",       "Replug: stock is back"};
    static const char *const b3[] = {"RAM write test (256 B)",   "Load + 16 KB verify",      "Comes back as USB-MIDI",
                                     "Descriptors = the image's", "OS MIDI driver bound",     "Controls port: at rest",
                                     "Port 2 loop: note, SysEx",  "Port 2 loop: long SysEx",  "Peek: K2B3, LED writes",
                                     "Restarts after the peek",   "LEDs: panel = screen",     "Controls send MIDI",
                                     "Replug: stock is back"};
    static const char *const b4[] = {"RAM write test (256 B)",   "Load + 16 KB verify",      "Comes back as USB-MIDI",
                                     "Descriptors = the image's", "OS MIDI driver bound",     "Controls port: at rest",
                                     "Port 2 loop: note, SysEx",  "Port 2 loop: long SysEx",  "Peek: K2B4, LEDs, display",
                                     "Restarts after the peek",   "LEDs: panel = screen",     "Display: host picture",
                                     "Display: last control",     "Controls send MIDI",       "Replug: stock is back"};
    static const char *const sm[] = {"RAM write test (256 B)",  "Load + 16 KB verify",     "Chip's own USB device",
                                     "Peek through it: K2SM",   "Chip's device, again",    "Backup file (u101-*.bin)",
                                     "Load v8 from the backup", "v8 runs: press a button", "Replug: stock is back"};
    static const char *const rescue[] = {"Bare chip: 04b4:8613",     "Backup file (u101-*.bin)", "RAM write test (256 B)",
                                         "Load v8 from the backup",  "v8 on the bus: 17cc:4712", "Panel answers: PLAY",
                                         "Cap on, replug: stock"};
    static const char *const autoload[] = {"Unplug, plug in",         "Loads by itself",       "OS MIDI driver bound",
                                           "RAM = the image",          "Restarts after the peek", "Plug in again: loads",
                                           "Controls send MIDI"};
    static const char *const plain[] = {"RAM write test (256 B)", "Load + 16 KB verify", "Replug: stock is back"};
    int ri = 0, li = 1, replug = 2; /* check indices of the RAM test, the load and the replug */
    int inputs = e->test == FW_TEST_M3 || e->test == FW_TEST_M4 || e->test == FW_TEST_M5 ||
                 e->test == FW_TEST_M6; /* the image reports input */
    int level = e->test == FW_TEST_M6   ? 6
                : e->test == FW_TEST_M5 ? 5
                : e->test == FW_TEST_M4 ? 4
                                        : 3; /* for m3_checks */
    int clone = e->test == FW_TEST_M1 || e->test == FW_TEST_M2 || inputs;
    int fwb = e->test == FW_TEST_B0 || e->test == FW_TEST_B1 || e->test == FW_TEST_B2 || e->test == FW_TEST_B3 ||
              e->test == FW_TEST_B4; /* fw-B: no stock to compare with */
    int fwb_level = e->test == FW_TEST_B4   ? 4
                    : e->test == FW_TEST_B3 ? 3
                    : e->test == FW_TEST_B2 ? 2
                    : e->test == FW_TEST_B1 ? 1
                                            : 0;
    int reports = inputs || e->test == FW_TEST_B2 || e->test == FW_TEST_B3 ||
                  e->test == FW_TEST_B4; /* the live view shows the image's controls */
    int safe = e->test == FW_TEST_SAFEMODE;
    int ep1 = e->test == FW_TEST_M2 || inputs; /* compares EP1 with stock */
    char title[sizeof w->st.title];
    snprintf(title, sizeof title, "%s: %s", e->name, fw_test_name(e->test));
    if (e->test == FW_TEST_M0) {
        SET_CHECKS(w, title, m0);
        replug = C_REPLUG_M0;
    } else if (e->test == FW_TEST_EEDUMP) {
        SET_CHECKS(w, title, ee);
        replug = CE_REPLUG;
    } else if (e->test == FW_TEST_M1) {
        SET_CHECKS(w, title, m1);
        ri = C1_RAMTEST;
        li = C1_LOAD;
        replug = C1_REPLUG;
    } else if (e->test == FW_TEST_M2) {
        SET_CHECKS(w, title, m2);
        ri = C2_RAMTEST;
        li = C2_LOAD;
        replug = C2_REPLUG;
    } else if (e->test == FW_TEST_M3) {
        SET_CHECKS(w, title, m3);
        ri = C3_RAMTEST;
        li = C3_LOAD;
        replug = C3_REPLUG;
    } else if (e->test == FW_TEST_M4) {
        SET_CHECKS(w, title, m4);
        ri = C4_RAMTEST;
        li = C4_LOAD;
        replug = C4_REPLUG;
    } else if (e->test == FW_TEST_M5) {
        SET_CHECKS(w, title, m5);
        ri = C4_RAMTEST;
        li = C4_LOAD;
        replug = C5_REPLUG;
    } else if (e->test == FW_TEST_M6) {
        SET_CHECKS(w, title, m6);
        ri = C4_RAMTEST;
        li = C4_LOAD;
        replug = C5_REPLUG;
    } else if (safe) {
        SET_CHECKS(w, title, sm);
        replug = CS_REPLUG;
    } else if (e->test == FW_TEST_B0) {
        SET_CHECKS(w, title, b0);
        replug = CB0_REPLUG;
    } else if (e->test == FW_TEST_B1) {
        SET_CHECKS(w, title, b1);
        replug = CB1_REPLUG;
    } else if (e->test == FW_TEST_B2) {
        SET_CHECKS(w, title, b2);
        replug = CB2_REPLUG;
    } else if (e->test == FW_TEST_B3) {
        SET_CHECKS(w, title, b3);
        replug = CB3_REPLUG;
    } else if (e->test == FW_TEST_B4) {
        SET_CHECKS(w, title, b4);
        replug = CB4_REPLUG;
    } else if (e->test == FW_TEST_AUTOLOAD) {
        SET_CHECKS(w, title, autoload);
        w->m5_replug = 0;
        autoload_checks(w); /* loads nothing: the loader does */
        return;
    } else if (e->test == FW_TEST_RESCUE) {
        SET_CHECKS(w, title, rescue);
        w->m5_replug = 0;
        rescue_checks(w); /* loads no file of the list, and arms its own replug */
        return;
    } else
        SET_CHECKS(w, title, plain);

    w->m5_replug = 0;
    wlog(w, "---- load %s", e->name);
    char err[200];
    if (k2_ihex_load(e->path, &im, err, sizeof err)) { /* re-read: the file may have been rebuilt since the scan */
        wlog(w, "%s", err);
        set_check(w, 0, CK_FAIL, "image did not parse");
        skip_from(w, 1);
        return;
    }
    int bcd = clone ? image_bcd(&im) : fwb ? fwb_image_bcd(&im) : -1;
    if ((clone || fwb) && bcd < 0) {
        wlog(w, "no KORE 2 device descriptor in the image");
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
    if (clone || fwb || safe) {
        /* The reference must be stock: a clone still running would compare with
         * itself. fw-B and SM have no reference, but they are loaded through
         * stock too: that is the path that was tested, and the replug check
         * waits for stock to come back. */
        set_check(w, C1_STOCK, CK_RUN, NULL);
        if (is_clone_bcd(before.bcd_device) || is_fwb_bcd(before.bcd_device)) {
            wlog(w, "the device reports bcdDevice 0x%04x, a %s image; replug it so stock runs", before.bcd_device,
                 is_clone_bcd(before.bcd_device) ? "fw-A" : "fw-B (midi/)");
            set_check(w, C1_STOCK, CK_FAIL, "clone running: replug first");
            skip_from(w, 1);
            k2_fx2_close(f);
            return;
        }
    }
    if (clone) {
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
    if (ep1) {
        set_check(w, C2_STOCK_EP1, CK_RUN, NULL);
        const ep1_rec *info = &stock_ep1.step[STEP_INFO];
        if (ep1_session(w, "stock", &stock_ep1, inputs, level >= 4 && inputs ? level : 0) || info->err || info->n != 1 ||
            info->len[0] != 15 ||
            info->b[0][0] != 0x01) {
            set_check(w, C2_STOCK_EP1, CK_FAIL, "no 01 reply (see log)");
            skip_from(w, C2_STOCK_EP1 + 1);
            k2_fx2_close(f);
            return;
        }
        if (e->test == FW_TEST_M4 || e->test == FW_TEST_M5 || e->test == FW_TEST_M6) {
            /* the reference for C4_OUT: stock must echo each (M5: 08 00 00 too; M6: 06 00 gives
             * 06 00 00 and 07 gives 07 00 05) */
            int echo = stock_ep1.out[0].n == 1 && stock_ep1.out[0].len[0] == 1 && stock_ep1.out[0].b[0][0] == 0x0c &&
                       stock_ep1.out[1].n == 1 && stock_ep1.out[1].len[0] == 1 && stock_ep1.out[1].b[0][0] == 0x0f;
            if (level >= 5)
                echo = echo && stock_ep1.out[2].n == 1 && stock_ep1.out[2].len[0] == 1 &&
                       stock_ep1.out[2].b[0][0] == 0x08;
            if (level >= 6) {
                static const uint8_t r06[3] = {0x06, 0x00, 0x00}, r07[3] = {0x07, 0x00, sizeof MIDI_SYSEX};
                echo = echo && stock_ep1.out[3].n == 1 && stock_ep1.out[3].len[0] == 3 &&
                       !memcmp(stock_ep1.out[3].b[0], r06, 3) && stock_ep1.out[4].n == 1 &&
                       stock_ep1.out[4].len[0] == 3 && !memcmp(stock_ep1.out[4].b[0], r07, 3);
            }
            set_check(w, C4_STOCK_EP1, echo ? CK_PASS : CK_FAIL, "fw %u; 04 x%d 03 x%d; %s %s",
                      info->b[0][1] | info->b[0][2] << 8, stock_ep1.heard[0], stock_ep1.heard[1],
                      level >= 6 ? "0c 0f 08 06 07" : level == 5 ? "0c 0f 08" : "0c 0f", echo ? "ok" : "NO ECHO");
        } else if (e->test == FW_TEST_M3)
            set_check(w, C3_STOCK_EP1, CK_PASS, "fw %u; 04 x%d 03 x%d in %u s", info->b[0][1] | info->b[0][2] << 8,
                      stock_ep1.heard[0], stock_ep1.heard[1], stock_ep1.listen_ms / 1000);
        else
            set_check(w, C2_STOCK_EP1, CK_PASS, "01: fw %u, %d steps", info->b[0][1] | info->b[0][2] << 8, EP1_STEPS);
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
        w->st.inputs = reports;
        SDL_UnlockMutex(w->lock);
        if (e->test == FW_TEST_M0)
            m0_checks(w, f, &cb);
        else if (e->test == FW_TEST_EEDUMP)
            ee_checks(w, f, &cb);
        else if (clone) {
            k2_fx2_close(f); /* the device is about to drop off the bus */
            f = NULL;
            if (e->test == FW_TEST_M1)
                m1_checks(w, &before, (unsigned)bcd, &stock);
            else if (e->test == FW_TEST_M2)
                m2_checks(w, &before, (unsigned)bcd, &stock, &stock_ep1);
            else
                m3_checks(w, &before, (unsigned)bcd, &stock, &stock_ep1, level);
        } else if (fwb) {
            k2_fx2_close(f); /* it renumerates as 1209:0001 */
            f = NULL;
            fwb_checks(w, &before, (unsigned)bcd, &im, fwb_level);
        } else if (safe) {
            k2_fx2_close(f); /* it leaves the bus and comes back as the chip's own device */
            f = NULL;
            sm_checks(w, &before, &cb);
        }
        if (!w->m5_replug) {
            arm_replug(w, replug);
            if (reports)
                set_check(w, replug, CK_RUN, "after the controls: replug");
        }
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

/* M2's and M3's checks talk EP1, which needs the interface the live view holds. */
static void job_load(fw_worker *w)
{
    /* B2 too: from B2 on the live view reads fw-B's MIDI, and would take the
     * interface the bench's own session needs. */
    int hold = w->entry.test == FW_TEST_M2 || w->entry.test == FW_TEST_M3 || w->entry.test == FW_TEST_M4 ||
               w->entry.test == FW_TEST_M5 || w->entry.test == FW_TEST_M6 || w->entry.test == FW_TEST_B2 ||
               w->entry.test == FW_TEST_B3 || w->entry.test == FW_TEST_B4 || w->entry.test == FW_TEST_AUTOLOAD;
    if (hold)
        hold_source(w); /* if it fails, the EP1 session's claim fails and says so */
    load_and_check(w);
    if (hold) {
        release_source(w);
        wlog(w, "live view resumed");
    }
}

static void job_peek(fw_worker *w)
{
    uint8_t b[DBG_LEN];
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
        if (!memcmp(b, "K2M", 3) && b[3] >= '1' && b[3] <= '9')
            log_dbg_block(w, b);
        else if (!memcmp(b, "K2EE", 4))
            ee_log_status(w, b);
        else if (!memcmp(b, "K2B", 3) && b[3] >= '0' && b[3] <= '9')
            fwb_log_block(w, b);
        else if (!memcmp(b, "K2SM", 4))
            sm_log_block(w, b);
        else if (running == FW_TEST_M0 || !memcmp(b, "K2M0", 4))
            wlog(w, "M0 layout: magic %s, boots %u, counter %lu", memcmp(b, "K2M0", 4) ? "MISSING" : "K2M0", b[4],
                 (unsigned long)le32(b + 8));
        if (running == FW_TEST_M1 || running == FW_TEST_M2 || running == FW_TEST_M3 || running == FW_TEST_M4 ||
            running == FW_TEST_M5 || running == FW_TEST_M6 || running == FW_TEST_B0 || running == FW_TEST_B1 ||
            running == FW_TEST_B2 || running == FW_TEST_B3 || running == FW_TEST_B4)
            wlog(w, "the clone restarts after the peek and renumerates");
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

void fw_set_backup(fw_worker *w, const char *path)
{
    SDL_LockMutex(w->lock);
    SDL_strlcpy(w->backup, path ? path : "", sizeof w->backup);
    SDL_UnlockMutex(w->lock);
}

void fw_set_source(fw_worker *w, source *s)
{
    if (w)
        w->src = s;
}

int fw_start_load(fw_worker *w, const fw_entry *e) { return start(w, JOB_LOAD, e); }
int fw_start_peek(fw_worker *w) { return start(w, JOB_PEEK, NULL); }

void fw_get(fw_worker *w, fw_status *out)
{
    SDL_LockMutex(w->lock);
    *out = w->st;
    SDL_UnlockMutex(w->lock);
}

void fw_observe_source(fw_worker *w, const fw_seen *s)
{
    int pass = -1, rescue = -1, ctl = -1, ctl_state = CK_RUN, ctl_mask = 0, play_pass = 0;
    int ans = -1, ans_state = CK_RUN, ans_next = -1;
    /* an image of ours in RAM that reports its controls: fw-A's clones, and fw-B from B2 on over MIDI */
    int ours = s->live && (is_clone_bcd(s->bcd) || is_fwb_bcd(s->bcd));
    int stock = s->live && s->bcd && !ours;
    SDL_LockMutex(w->lock);
    if (ours)
        w->seen_down = s->down;
    if (w->ans_watch && ours) {
        /* M4, B3: a press of Play or Stop on the image, not one already held when armed */
        if (!w->ans_based) {
            w->ans_down = s->down;
            w->ans_based = 1;
        }
        uint32_t pressed = s->down & ~w->ans_down;
        w->ans_down = s->down;
        if (pressed & (1u << IO_PLAY | 1u << IO_STOP)) {
            ans = w->ans_check;
            ans_state = pressed & 1u << IO_PLAY ? CK_PASS : CK_FAIL;
            ans_next = w->ans_next;
            w->ans_watch = 0;
            w->st.prompt[0] = 0;
        }
    } else if (w->ans_watch && stock) {
        ans = w->ans_check;
        ans_state = CK_SKIP; /* stock came back before an answer */
        ans_next = w->ans_next;
        w->ans_watch = 0;
        w->st.prompt[0] = 0;
    }
    if (ans >= 0 && w->ans_sync) { /* M5: ask() is waiting for it and does the rest */
        w->ans_result = ans_state;
        ans = -1;
    }
    if (w->ctl_watch && ours) {
        /* M3, B2: count only what the image sends after the check is armed */
        if (!w->ctl_based) {
            memcpy(w->ctl_base, s->kind, sizeof w->ctl_base);
            w->ctl_based = 1;
        }
        int missing = 0;
        for (int i = 0; i < 4; i++)
            if (s->kind[ctl_kinds[i].type] <= w->ctl_base[ctl_kinds[i].type])
                missing |= 1 << i;
        if (missing != w->ctl_missing) {
            w->ctl_missing = missing;
            ctl = w->ctl_check;
            ctl_mask = missing;
            if (!missing) {
                ctl_state = CK_PASS;
                w->ctl_watch = 0;
                w->st.prompt[0] = 0;
            }
        }
    } else if (w->ctl_watch && stock) {
        /* stock is back before the clone showed every kind */
        ctl = w->ctl_check;
        ctl_state = CK_FAIL;
        ctl_mask = w->ctl_missing;
        w->ctl_watch = 0;
        w->st.prompt[0] = 0;
    }
    if (w->watch) {
        if (!s->live && !w->saw_lost) {
            /* The device left (a replug, or the image renumerating). Input from
             * stock after that, by its bcdDevice, means stock is back; input from
             * an image that reports it (M3 on) does not count. */
            w->saw_lost = 1;
            w->base_events = s->events;
        } else if (stock && w->saw_lost && s->events > w->base_events && w->watch_rescue && w->rescue_play) {
            /* PLAY alone down, then every button up */
            if (s->down == 1u << IO_PLAY)
                w->play_down = 1;
            else if (s->down && w->play_down)
                w->play_down = 0; /* another button with it: start over */
            else if (!s->down && w->play_down) {
                w->watch = 0;
                w->watch_rescue = 0;
                w->rescue_play = 0;
                w->st.prompt[0] = 0;
                rescue = w->replug_check;
                play_pass = 1;
            }
        } else if (stock && w->saw_lost && s->events > w->base_events && w->watch_rescue) {
            w->watch = 0;
            w->watch_rescue = 0;
            w->st.prompt[0] = 0;
            rescue = w->replug_check;
        } else if (stock && w->saw_lost && s->events > w->base_events) {
            w->watch = 0;
            w->st.dev = DEV_AS_PLUGGED;
            w->st.inputs = 0;
            w->held_known = 0;
            w->running = FW_TEST_NONE;
            pass = w->replug_check;
        } else if (ours)
            w->base_events = s->events; /* the image's own input moves the baseline */
    }
    SDL_UnlockMutex(w->lock);
    if (ans >= 0) {
        if (ans_state == CK_PASS) {
            set_check(w, ans, CK_PASS, "PLAY: every LED matched");
            wlog(w, "LED walk: the person pressed PLAY: every LED lit as the screen showed");
        } else if (ans_state == CK_FAIL) {
            set_check(w, ans, CK_FAIL, "STOP: say which LED was wrong");
            wlog(w, "LED walk: the person pressed STOP: some LED did not light as the screen showed");
        } else {
            set_check(w, ans, CK_FAIL, "no answer before the replug");
            wlog(w, "LED walk: stock came back before PLAY or STOP was pressed");
            if (ans_next >= 0)
                set_check(w, ans_next, CK_SKIP, "stock came back first");
            ans_next = -1;
        }
        if (ans_next >= 0)
            arm_controls(w, ans_next);
    }
    if (ctl >= 0) {
        char note[48], line[96];
        if (ctl_state == CK_PASS) {
            set_check(w, ctl, CK_PASS, "btn touch knob wheel seen");
            wlog(w, "controls: the firmware in RAM (bcdDevice 0x%04x) reported a button, a touch, a knob and the wheel", s->bcd);
        } else if (ctl_state == CK_FAIL) {
            missing_note("missing:", ctl_mask, 0, note, sizeof note);
            missing_note("controls: stock came back before the firmware in RAM reported:", ctl_mask, 1, line, sizeof line);
            set_check(w, ctl, CK_FAIL, "%s", note);
            wlog(w, "%s", line);
        } else {
            missing_note("do:", ctl_mask, 0, note, sizeof note);
            set_check(w, ctl, CK_RUN, "%s", note);
        }
    }
    if (rescue >= 0) {
        set_check(w, rescue, CK_PASS, play_pass ? "PLAY down and up, alone" : "v8 runs from RAM: inputs arrive");
        wlog(w, "rescue: the firmware loaded from the backup reports input as bcdDevice 0x%04x: the chip's own device took "
                "the load, and the panel works",
             s->bcd);
    }
    if (pass >= 0) {
        set_check(w, pass, CK_PASS, "inputs arrive again");
        wlog(w, "replug: the device came back as bcdDevice 0x%04x and reports input, so the stock firmware is running",
             s->bcd);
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
