#include "fwpanel.h"
#include "draw.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Geometry, canvas pixels. The column sits right of the event log. */
#define PX 1276.0f
#define PY 44.0f
#define PW 304.0f
#define PH 706.0f
#define COLS 36 /* (PW - 16) / 8 px per character */
#define CONFIRM_MS 4000

typedef struct {
    float x, y, w, h;
} box;

static const box DROP = {PX + 8, PY + 40, PW - 16, 20};
static const box LOAD = {PX + 8, PY + 88, 140, 24};
static const box PEEK = {PX + 156, PY + 88, 140, 24};
static const box SAVE = {PX + 8, PY + PH - 30, 140, 22};
#define SAVED_MS 8000
#define ITEM_H 18.0f

static int inside(box b, float x, float y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

static box item_box(int i) { return (box){DROP.x, DROP.y + DROP.h + 2 + (float)i * ITEM_H, DROP.w, ITEM_H}; }

/* Writes the session log next to the app (kore2view/), or to the current
 * directory if that is not writable, and keeps the outcome for the panel. */
static void save_log(fwpanel *p, fw_worker *w)
{
    char name[64] = "kore2view-log.txt", path[700], err[200];
    SDL_Time now;
    SDL_DateTime dt;
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
        snprintf(name, sizeof name, "kore2view-log-%04d%02d%02d-%02d%02d%02d.txt", dt.year, dt.month, dt.day, dt.hour,
                 dt.minute, dt.second);
    const char *base = SDL_GetBasePath(); /* ends in a separator */
    snprintf(path, sizeof path, "%s%s", base ? base : "", name);
    int r = fw_save_log(w, path, err, sizeof err);
    if (r && base) {
        printf("fw: %s; trying the current directory\n", err);
        SDL_strlcpy(path, name, sizeof path);
        r = fw_save_log(w, path, err, sizeof err);
    }
    if (r) {
        printf("fw: SAVE LOG failed: %s\n", err);
        snprintf(p->saved, sizeof p->saved, "save failed: %s", err);
    } else {
        printf("fw: log saved to %s\n", path);
        SDL_strlcpy(p->saved, name, sizeof p->saved); /* "saved" goes beside the button */
    }
    fflush(stdout);
    p->saved_err = r != 0;
    p->saved_until = SDL_GetTicks() + SAVED_MS;
}

static void rescan(fwpanel *p)
{
    char keep[64];
    SDL_strlcpy(keep, p->n ? p->list[p->sel].name : "", sizeof keep);
    p->n = fw_scan2(p->dir, p->dir2, p->list, FW_MAX - 2);
    int fwb = fw_newest_fwb(p->list, p->n);
    if (fwb >= 0) /* the loader check, for the latest fw-B image */
        fw_autoload_entry(&p->list[p->n++], &p->list[fwb]);
    fw_rescue_entry(&p->list[p->n++]); /* always there: it needs no image of ours */
    p->sel = 0;
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->list[i].name, keep))
            p->sel = i;
}

void fwpanel_init(fwpanel *p, const char *dir, const char *dir2, int enabled)
{
    memset(p, 0, sizeof *p);
    SDL_strlcpy(p->dir, dir, sizeof p->dir);
    SDL_strlcpy(p->dir2, dir2 ? dir2 : "", sizeof p->dir2);
    p->enabled = enabled;
    rescan(p);
}

int fwpanel_event(fwpanel *p, fw_worker *w, const SDL_Event *e)
{
    if (e->type == SDL_EVENT_MOUSE_MOTION) {
        p->mx = e->motion.x;
        p->my = e->motion.y;
        return 0;
    }
    if (e->type != SDL_EVENT_MOUSE_BUTTON_DOWN || e->button.button != SDL_BUTTON_LEFT)
        return 0;
    float x = e->button.x, y = e->button.y;
    if (!p->enabled)
        return 0;
    if (p->open) { /* any click closes the list; a click on an item also selects it */
        p->open = 0;
        for (int i = 0; i < p->n; i++)
            if (inside(item_box(i), x, y)) {
                if (i != p->sel)
                    p->confirm_until = 0; /* never carry a LOAD confirmation over to another image */
                p->sel = i;
            }
        return 1;
    }
    if (inside(DROP, x, y)) {
        rescan(p); /* pick up images built since the last look */
        p->open = p->n > 0;
        return 1;
    }
    fw_status s;
    fw_get(w, &s);
    Uint64 now = SDL_GetTicks();
    if (inside(LOAD, x, y)) {
        if (s.busy || !p->n || !p->list[p->sel].ok)
            return 1;
        if (now < p->confirm_until) {
            p->confirm_until = 0;
            fw_start_load(w, &p->list[p->sel]);
        } else
            p->confirm_until = now + CONFIRM_MS;
        return 1;
    }
    if (inside(PEEK, x, y)) {
        if (!s.busy)
            fw_start_peek(w);
        return 1;
    }
    if (inside(SAVE, x, y)) {
        if (s.log_n) /* works while a job runs too: it saves what is there so far */
            save_log(p, w);
        return 1;
    }
    p->confirm_until = 0; /* clicking anywhere else disarms LOAD */
    return 0;
}

/* ---- drawing ---- */

static void textf(SDL_Renderer *r, float x, float y, rgb c, const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    draw_text(r, x, y, c, b);
}

/* Shows the end of a long string, which is the informative part of a path. */
static void tail(char *out, size_t cap, const char *s, int cols)
{
    size_t n = strlen(s);
    if ((int)n <= cols)
        SDL_strlcpy(out, s, cap);
    else
        snprintf(out, cap, "...%s", s + n - (size_t)(cols - 3));
}

static void button(SDL_Renderer *r, box b, const char *label, int active, int hot, rgb accent)
{
    rgb bg = !active ? (rgb){40, 44, 52} : hot ? (rgb){84, 90, 104} : C_OFF;
    draw_fill(r, b.x - 1, b.y - 1, b.w + 2, b.h + 2, active ? accent : C_EDGE);
    draw_fill(r, b.x, b.y, b.w, b.h, bg);
    float tx = b.x + (b.w - (float)strlen(label) * 8.0f) / 2.0f;
    draw_text(r, tx, b.y + 8, active ? C_OFF_TXT : C_DIM, label);
}

/* Word-wraps s into lines of at most COLS characters. Returns the line count. */
static int wrap(const char *s, char out[][COLS + 1], int max)
{
    int n = 0;
    size_t len = strlen(s), pos = 0;
    while (pos < len && n < max) {
        size_t take = len - pos;
        if (take > COLS) {
            take = COLS;
            for (size_t k = COLS; k > COLS / 2; k--)
                if (s[pos + k] == ' ') {
                    take = k;
                    break;
                }
        }
        memcpy(out[n], s + pos, take);
        out[n][take] = 0;
        n++;
        pos += take;
        while (s[pos] == ' ')
            pos++;
    }
    return n;
}

static rgb log_color(const char *s)
{
    if (!strncmp(s, "!!", 2) || strstr(s, "FAIL") || strstr(s, "refused") || strstr(s, "cannot") ||
        strstr(s, "failed"))
        return C_RED;
    if (!strncmp(s, "----", 4))
        return C_OFF_TXT;
    if (!strncmp(s, "M0:", 3) || !strncmp(s, "replug:", 7) || strstr(s, "identical"))
        return C_LIT;
    return C_DIM;
}

void fwpanel_draw(SDL_Renderer *r, const fwpanel *p, const fw_status *s)
{
    draw_fill(r, PX, PY, PW, PH, C_PLATE);
    draw_text(r, PX + 8, PY + 8, C_OFF_TXT, "FIRMWARE (RAM only)");
    draw_text(r, PX + 8, PY + 20, C_DIM, "replug = stock firmware again");

    if (!p->enabled) {
        draw_text(r, PX + 8, PY + 48, C_DIM, "Live mode only (not in --replay).");
        return;
    }

    /* dropdown box */
    char b[128], t[64];
    int hot_drop = inside(DROP, p->mx, p->my) && !s->busy;
    draw_fill(r, DROP.x - 1, DROP.y - 1, DROP.w + 2, DROP.h + 2, hot_drop ? C_OFF_TXT : C_EDGE);
    draw_fill(r, DROP.x, DROP.y, DROP.w, DROP.h, (rgb){24, 26, 32});
    if (p->n) {
        const fw_entry *e = &p->list[p->sel];
        draw_text(r, DROP.x + 6, DROP.y + 6, e->ok ? C_OFF_TXT : C_RED, e->name);
    } else
        draw_text(r, DROP.x + 6, DROP.y + 6, C_DIM, "no *.ihx found");
    draw_text(r, DROP.x + DROP.w - 14, DROP.y + 6, C_DIM, "v");

    /* what the selected image is */
    if (p->n) {
        const fw_entry *e = &p->list[p->sel];
        if (e->test == FW_TEST_AUTOLOAD) {
            textf(r, PX + 8, PY + 66, C_DIM, "kore2-midi loads it at the plug-in");
            textf(r, PX + 8, PY + 76, C_DIM, "check: %s", fw_test_name(e->test));
        } else if (e->test == FW_TEST_RESCUE) {
            textf(r, PX + 8, PY + 66, C_DIM, "v8 from u101-*.bin via 04b4:8613");
            textf(r, PX + 8, PY + 76, C_DIM, "check: %s", fw_test_name(e->test));
        } else if (e->ok) {
            textf(r, PX + 8, PY + 66, C_DIM, "%u B, 0x%04x..0x%04x", e->bytes, e->lo, e->hi - 1);
            textf(r, PX + 8, PY + 76, C_DIM, "check: %s", fw_test_name(e->test));
        } else {
            tail(t, sizeof t, e->err, COLS);
            draw_text(r, PX + 8, PY + 66, C_RED, t);
        }
    } else {
        tail(t, sizeof t, p->dir, COLS - 4);
        textf(r, PX + 8, PY + 66, C_DIM, "in %s", t);
    }

    /* buttons */
    Uint64 now = SDL_GetTicks();
    int can_load = !s->busy && p->n && p->list[p->sel].ok;
    int armed = can_load && now < p->confirm_until;
    button(r, LOAD, armed ? "CONFIRM LOAD" : "LOAD", can_load, inside(LOAD, p->mx, p->my), armed ? C_TURN : C_LIT);
    button(r, PEEK, "PEEK 0x3E00", !s->busy, inside(PEEK, p->mx, p->my), C_TOUCH);
    if (armed)
        draw_text(r, PX + 8, PY + 116, C_TURN, "writes device RAM: click again");

    /* device state */
    float y = PY + 132;
    switch (s->dev) {
    case DEV_AS_PLUGGED: draw_text(r, PX + 8, y, C_OFF_TXT, "device: firmware from EEPROM"); break;
    case DEV_LOADED:
        snprintf(b, sizeof b, "device: %s in RAM", s->dev_image);
        draw_text(r, PX + 8, y, C_TURN, b);
        break;
    case DEV_HELD: draw_text(r, PX + 8, y, C_RED, "device: 8051 HELD - replug it"); break;
    }

    /* progress */
    y += 14;
    if (s->busy) {
        draw_text(r, PX + 8, y, C_TOUCH, s->stage[0] ? s->stage : "working...");
        float frac = s->total ? (float)s->done / (float)s->total : 0.0f;
        draw_fill(r, PX + 8, y + 11, PW - 16, 5, C_OFF);
        draw_fill(r, PX + 8, y + 11, (PW - 16) * SDL_clamp(frac, 0.0f, 1.0f), 5, C_TOUCH);
    }

    /* checklist */
    y += 26;
    draw_fill(r, PX + 8, y - 4, PW - 16, 1, C_EDGE);
    if (s->n_check) {
        tail(t, sizeof t, s->title, COLS);
        draw_text(r, PX + 8, y, C_OFF_TXT, t);
        y += 14;
        for (int i = 0; i < s->n_check; i++) {
            const fw_check *c = &s->check[i];
            static const char *const tag[] = {"[    ]", "[ .. ]", "[PASS]", "[FAIL]", "[skip]"};
            const rgb col[] = {C_DIM, C_TOUCH, C_LIT, C_RED, C_DIM};
            draw_text(r, PX + 8, y, col[c->st], tag[c->st]);
            draw_text(r, PX + 64, y, c->st == CK_WAIT || c->st == CK_SKIP ? C_DIM : C_OFF_TXT, c->name);
            y += 10;
            if (c->note[0]) {
                snprintf(t, sizeof t, "%.*s", COLS - 7, c->note); /* notes are written to fit */
                draw_text(r, PX + 64, y, C_DIM, t);
                y += 10;
            }
            y += 3;
        }
    } else {
        draw_text(r, PX + 8, y, C_DIM, "Pick an image, LOAD it; the");
        draw_text(r, PX + 8, y + 10, C_DIM, "checks for it run by themselves.");
        y += 24;
    }

    /* last peek */
    y = SDL_max(y + 6, PY + 400);
    draw_fill(r, PX + 8, y - 4, PW - 16, 1, C_EDGE);
    draw_text(r, PX + 8, y, C_OFF_TXT, "LAST PEEK 0x3E00");
    if (s->have_peek) {
        const uint8_t *k = s->peek;
        for (int row = 0; row < 2; row++) {
            const uint8_t *q = k + row * 8;
            textf(r, PX + 8, y + 12 + row * 10, C_DIM, "%04x: %02x %02x %02x %02x %02x %02x %02x %02x", 0x3E00 + row * 8,
                  q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7]);
        }
        if (!memcmp(k, "K2M0", 4))
            textf(r, PX + 8, y + 34, C_LIT, "K2M0 boots %u counter %lu", k[4],
                  (unsigned long)k[8] | (unsigned long)k[9] << 8 | (unsigned long)k[10] << 16 |
                      (unsigned long)k[11] << 24);
        else if (!memcmp(k, "K2M", 3) && k[3] >= '1' && k[3] <= '9') /* fw/m1/m1.c, fw/common/debug.h */
            textf(r, PX + 8, y + 34, C_LIT, "K2M%c boots %u cfg %u alt %u %s", k[3], k[4], k[6], k[7],
                  k[5] & 1 ? "HS" : "FS");
        else if (!memcmp(k, "K2EE", 4)) /* fw/eedump/eedump.h */
            textf(r, PX + 8, y + 34, C_LIT, "K2EE boots %u state %u chip %02x done %u", k[5], k[6], k[7],
                  k[10] | k[11] << 8);
    } else
        draw_text(r, PX + 8, y + 12, C_DIM, "none yet");

    /* log, newest at the bottom, wrapped */
    float top = y + 52, bottom = SAVE.y - 18;
    draw_fill(r, PX + 8, top - 4, PW - 16, 1, C_EDGE);
    draw_text(r, PX + 8, top, C_OFF_TXT, "LOG (SAVE LOG keeps all of it)");
    top += 14;
    int cap = (int)((bottom - top) / 10.0f);
    char lines[64][COLS + 1];
    rgb lc[64];
    int nl = 0;
    for (int i = s->log_n - 1; i >= 0 && nl < cap; i--) {
        char wr[8][COLS + 1];
        int k = wrap(s->log[i], wr, 8);
        rgb c = log_color(s->log[i]);
        for (int j = k - 1; j >= 0 && nl < cap && nl < 64; j--) {
            memcpy(lines[nl], wr[j], sizeof lines[nl]);
            lc[nl++] = c;
        }
    }
    for (int i = 0; i < nl; i++) /* lines[] runs newest first */
        draw_text(r, PX + 8, top + (float)(nl - 1 - i) * 10.0f, lc[i], lines[i]);

    /* save */
    draw_fill(r, PX + 8, SAVE.y - 16, PW - 16, 1, C_EDGE);
    if (now < p->saved_until) {
        tail(t, sizeof t, p->saved, COLS);
        draw_text(r, PX + 8, SAVE.y - 12, p->saved_err ? C_RED : C_LIT, t);
    }
    button(r, SAVE, "SAVE LOG", s->log_n > 0, inside(SAVE, p->mx, p->my), C_LIT);
    if (now < p->saved_until && !p->saved_err)
        draw_text(r, SAVE.x + SAVE.w + 10, SAVE.y + 8, C_LIT, "saved");

    /* the open dropdown list goes on top of everything else in the column */
    if (p->open) {
        for (int i = 0; i < p->n; i++) {
            box ib = item_box(i);
            int hot = inside(ib, p->mx, p->my);
            draw_fill(r, ib.x - 1, ib.y - 1, ib.w + 2, ib.h + 2, C_EDGE);
            draw_fill(r, ib.x, ib.y, ib.w, ib.h, hot ? (rgb){60, 66, 80} : (rgb){28, 30, 38});
            const fw_entry *e = &p->list[i];
            if (e->test == FW_TEST_RESCUE)
                snprintf(b, sizeof b, "%-22.22s", e->name);
            else if (e->ok)
                snprintf(b, sizeof b, "%-22.22s %6u B", e->name, e->bytes);
            else
                snprintf(b, sizeof b, "%-22.22s    bad", e->name);
            draw_text(r, ib.x + 6, ib.y + 5, e->ok ? (i == p->sel ? C_LIT : C_OFF_TXT) : C_RED, b);
        }
    }
}
