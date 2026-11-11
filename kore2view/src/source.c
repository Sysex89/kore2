#include "source.h"
#include "kore2_fx2.h"
#include "kore2_midi.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QCAP 1024
#define SLICE_MS 50 /* longest sleep before re-checking the quit flag */

struct source {
    SDL_Thread *thread;
    SDL_Mutex *lock;
    SDL_AtomicInt quit;
    SDL_AtomicInt hold, held; /* live: the firmware bench wants the device; the device is closed */
    SDL_AtomicInt bcd;        /* live: bcdDevice of the open device, 0 while none is open */
    /* guarded by lock */
    timed_event q[QCAP];
    int head, count;
    src_state state;
    char detail[128];
    /* set before the thread starts */
    int live, detach;
    char path[512];
    double speed;
};

static void set_status(source *s, src_state st, const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    SDL_LockMutex(s->lock);
    s->state = st;
    SDL_strlcpy(s->detail, buf, sizeof s->detail);
    SDL_UnlockMutex(s->lock);
}

static void push(source *s, long ms, const k2_event *ev, int n)
{
    SDL_LockMutex(s->lock);
    for (int i = 0; i < n; i++) {
        if (s->count == QCAP) { /* UI stalled: drop the oldest rather than block the device */
            s->head = (s->head + 1) % QCAP;
            s->count--;
        }
        timed_event *t = &s->q[(s->head + s->count) % QCAP];
        t->ms = ms;
        t->ev = ev[i];
        s->count++;
    }
    SDL_UnlockMutex(s->lock);
}

static int quitting(source *s) { return SDL_GetAtomicInt(&s->quit) != 0; }
static int holding(source *s) { return SDL_GetAtomicInt(&s->hold) != 0; }

/* ---- live device ---- */

/* fw-B (midi/) from B2 on sends the panel as MIDI on its Controls port: the
 * bcdDevice of such a device on the bus, or 0. B0 and B1 only echo, and the
 * firmware bench talks to them by itself, so they are left alone. Opening
 * takes nothing from anyone (kore2_fx2.h). */
static unsigned fwb_on_bus(void)
{
    k2_fx2_info fi;
    const char *err = NULL;
    k2_fx2 *f = k2_fx2_open(&fi, &err);
    if (!f)
        return 0;
    k2_fx2_close(f);
    return (fi.bcd_device >> 8) == 0xB0 && (fi.bcd_device & 0xFF) >= 2 ? fi.bcd_device : 0;
}

/* The live view of fw-B: its MIDI events, turned by libkore2's map into the
 * events the same controls give under the stock firmware, so the same picture
 * lights. It takes the MIDI interface from the OS's class driver meanwhile
 * (kore2_midi.h) and hands it back when it lets go. Returns when the device
 * is lost, or the bench or the app wants it. */
static void live_midi(source *s, Uint64 t0)
{
    k2m_info mi;
    const char *err = NULL;
    k2m_dev *d = k2m_open(&mi, &err);
    if (!d) {
        set_status(s, SRC_WAITING, "fw-B: %s", err ? err : "open failed");
        for (int i = 0; i < 10 && !quitting(s) && !holding(s); i++)
            SDL_Delay(100);
        return;
    }
    SDL_SetAtomicInt(&s->bcd, (int)mi.bcd_device);
    set_status(s, SRC_LIVE, "device connected: fw-B %x.%02x, the controls as USB-MIDI", mi.bcd_device >> 8,
               mi.bcd_device & 0xFF);
    while (!quitting(s) && !holding(s)) {
        uint8_t in[4 * K2M_PACKET_EVENTS];
        int n = k2m_recv(d, in, K2M_PACKET_EVENTS, 100);
        if (n < 0) {
            set_status(s, SRC_WAITING, "device lost (libusb error %d), retrying", n);
            break;
        }
        k2_event ev[K2M_PACKET_EVENTS];
        int ne = 0;
        for (int i = 0; i < n; i++)
            ne += k2m_map_event(in + 4 * i, &ev[ne]);
        if (ne)
            push(s, (long)(SDL_GetTicks() - t0), ev, ne);
    }
    SDL_SetAtomicInt(&s->bcd, 0);
    k2m_close(d);
}

static int live_main(void *arg)
{
    source *s = arg;
    Uint64 t0 = SDL_GetTicks();
    while (!quitting(s)) {
        if (holding(s)) {
            if (!SDL_GetAtomicInt(&s->held)) {
                set_status(s, SRC_WAITING, "paused: the firmware bench is using the device");
                SDL_SetAtomicInt(&s->held, 1);
            }
            SDL_Delay(20);
            continue;
        }
        SDL_SetAtomicInt(&s->held, 0);
        const char *err = NULL;
        k2_dev *d = k2_open(s->detach, &err);
        if (!d) {
            if (fwb_on_bus()) {
                live_midi(s, t0);
                continue;
            }
            set_status(s, SRC_WAITING, "%s", err ? err : "open failed");
            for (int i = 0; i < 10 && !quitting(s) && !holding(s); i++)
                SDL_Delay(100);
            continue;
        }
        SDL_SetAtomicInt(&s->bcd, (int)k2_bcd_device(d));
        set_status(s, SRC_LIVE, "device connected");
        k2_state st;
        k2_event ev[64];
        uint8_t pkt[64], buf[512];
        k2_state_init(&st);
        k2_send(d, pkt, k2_cmd_auto_msg(pkt, 0xff, 2, 5));
        while (!quitting(s) && !holding(s)) {
            long now = (long)(SDL_GetTicks() - t0);
            int w = k2_state_wait_ms(&st, now);
            /* short timeout so a due release and the quit flag are both noticed */
            unsigned tmo = (w >= 0 && w < 200) ? (unsigned)w + 1 : 200;
            int n = k2_recv(d, buf, sizeof buf, tmo);
            if (n < 0) {
                set_status(s, SRC_WAITING, "device lost (libusb error %d), retrying", n);
                break;
            }
            now = (long)(SDL_GetTicks() - t0);
            int ne = n == 0 ? k2_state_poll(&st, now, ev, 64) : k2_state_feed_at(&st, now, buf, (size_t)n, ev, 64);
            if (ne)
                push(s, now, ev, ne);
        }
        SDL_SetAtomicInt(&s->bcd, 0);
        k2_close(d);
    }
    return 0;
}

/* ---- replay of `kore2ctl record` files: "<ms> <hex bytes>" per line ---- */

typedef struct {
    long ms;
    uint8_t b[512];
    size_t n;
} rec;

static rec *load(const char *path, int *count)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    rec *r = NULL;
    int n = 0, cap = 0;
    char line[1500];
    while (fgets(line, sizeof line, f)) {
        char *p = line, *end;
        long ms = strtol(p, &end, 10);
        if (end == p)
            continue; /* comment or blank */
        if (n == cap) {
            cap = cap ? cap * 2 : 1024;
            rec *g = realloc(r, (size_t)cap * sizeof *r);
            if (!g) { free(r); fclose(f); return NULL; }
            r = g;
        }
        r[n].ms = ms;
        r[n].n = 0;
        for (p = end; r[n].n < sizeof r[n].b; r[n].n++) {
            unsigned long v = strtoul(p, &end, 16);
            if (end == p)
                break;
            r[n].b[r[n].n] = (uint8_t)v;
            p = end;
        }
        n++;
    }
    fclose(f);
    *count = n;
    if (!r)
        r = malloc(sizeof *r); /* an empty file is valid, and NULL means "cannot read" to the caller */
    return r;
}

static int replay_main(void *arg)
{
    source *s = arg;
    int n = 0;
    rec *r = load(s->path, &n);
    if (!r) {
        set_status(s, SRC_ERROR, "cannot read %s", s->path);
        return 1;
    }
    set_status(s, SRC_REPLAY, "replaying %s (%d reports, x%.3g)", s->path, n, s->speed);
    k2_state st;
    k2_event ev[64];
    k2_state_init(&st);
    Uint64 t0 = SDL_GetTicks();
    /* Virtual clock in FILE milliseconds, so the 20 ms release debounce behaves as it did live. */
#define VT() ((long)((double)(SDL_GetTicks() - t0) * s->speed))
    for (int i = 0; i < n && !quitting(s); i++) {
        for (;;) {
            long vt = VT();
            if (vt >= r[i].ms || quitting(s))
                break;
            int w = k2_state_wait_ms(&st, vt);
            long gap = r[i].ms - vt;
            long nap = (w >= 0 && w + 1 < gap) ? w + 1 : gap;
            long real = (long)((double)nap / s->speed);
            SDL_Delay((Uint32)SDL_clamp(real, 1, SLICE_MS));
            int ne = k2_state_poll(&st, VT(), ev, 64);
            if (ne)
                push(s, VT(), ev, ne);
        }
        if (quitting(s))
            break;
        int ne = k2_state_feed_at(&st, r[i].ms, r[i].b, r[i].n, ev, 64);
        if (ne)
            push(s, r[i].ms, ev, ne);
    }
    /* let any release still inside the debounce window come out */
    for (int i = 0; i < 20 && !quitting(s); i++) {
        long vt = (n ? r[n - 1].ms : 0) + i * 10;
        int ne = k2_state_poll(&st, vt, ev, 64);
        if (ne)
            push(s, vt, ev, ne);
    }
    free(r);
    set_status(s, SRC_FINISHED, "replay finished: %s", s->path);
    return 0;
}

static source *start(int live, int detach, const char *path, double speed)
{
    source *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->lock = SDL_CreateMutex();
    s->live = live;
    s->detach = detach;
    s->speed = speed > 0 ? speed : 1.0;
    if (path)
        SDL_strlcpy(s->path, path, sizeof s->path);
    s->state = live ? SRC_WAITING : SRC_REPLAY;
    SDL_strlcpy(s->detail, live ? "looking for 17cc:4712" : "loading", sizeof s->detail);
    s->thread = SDL_CreateThread(live ? live_main : replay_main, "kore2-source", s);
    if (!s->thread) {
        SDL_DestroyMutex(s->lock);
        free(s);
        return NULL;
    }
    return s;
}

source *source_start_live(int detach) { return start(1, detach, NULL, 1.0); }
source *source_start_replay(const char *path, double speed) { return start(0, 0, path, speed); }

int source_poll(source *s, timed_event *out, int max)
{
    SDL_LockMutex(s->lock);
    int n = s->count < max ? s->count : max;
    for (int i = 0; i < n; i++)
        out[i] = s->q[(s->head + i) % QCAP];
    s->head = (s->head + n) % QCAP;
    s->count -= n;
    SDL_UnlockMutex(s->lock);
    return n;
}

void source_hold(source *s, int on)
{
    if (s)
        SDL_SetAtomicInt(&s->hold, on != 0);
}

int source_held(source *s) { return !s || !s->live || SDL_GetAtomicInt(&s->held); }

unsigned source_bcd(source *s) { return s && s->live ? (unsigned)SDL_GetAtomicInt(&s->bcd) : 0; }

src_state source_status(source *s, char *detail, int cap)
{
    SDL_LockMutex(s->lock);
    src_state st = s->state;
    if (detail && cap > 0)
        SDL_strlcpy(detail, s->detail, (size_t)cap);
    SDL_UnlockMutex(s->lock);
    return st;
}

void source_stop(source *s)
{
    if (!s)
        return;
    SDL_SetAtomicInt(&s->quit, 1);
    SDL_WaitThread(s->thread, NULL);
    SDL_DestroyMutex(s->lock);
    free(s);
}
