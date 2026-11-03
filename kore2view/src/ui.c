#include "ui.h"
#include "layout.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KNOB_STEPS_PER_TURN 400.0f /* libkore2 quantum; physical steps per turn is still open (notes 10.6) */
#define WHEEL_RAD_PER_CLICK (2.0f * (float)M_PI / 24.0f) /* detent count unknown: cosmetic */
#define FLASH_MS 250.0f
#define FOOT_THRESHOLD 1024 /* of 4095: NI learns polarity from the first reading; this mimics it */

static const char *kbits[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};

static void logf_(ui_state *u, log_kind kind, long ms, const char *fmt, ...)
{
    if (u->log_n == LOG_LINES) {
        memmove(&u->log[0], &u->log[1], sizeof u->log[0] * (LOG_LINES - 1));
        u->log_n--;
    }
    char line[96];
    int n = snprintf(line, sizeof line, "%5.1f ", (double)ms / 1000.0);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    /* clip to the panel width on purpose */
    memcpy(u->log[u->log_n].text, line, LOG_LEN - 1);
    u->log[u->log_n].text[LOG_LEN - 1] = 0;
    u->log[u->log_n].kind = kind;
    u->log_n++;
}

void ui_init(ui_state *u)
{
    memset(u, 0, sizeof *u);
    u->last_logged_knob = -1;
}

void ui_reset_seen(ui_state *u)
{
    u->seen = 0;
    u->seen_touch = u->seen_knob = 0;
    u->seen_wheel = 0;
    u->seen_foot = 0;
    u->n_unmapped = 0;
}

void ui_apply(ui_state *u, const timed_event *te)
{
    const k2_event *e = &te->ev;
    u->n_events++;
    if ((unsigned)e->type < 5)
        u->n_kind[e->type]++;
    switch (e->type) {
    case K2_EV_BUTTON: {
        if (e->index < 0 || e->index > 23)
            break;
        const widget *w = layout_button(e->index);
        if (e->value) {
            u->down |= 1u << e->index;
            u->seen |= 1u << e->index;
        } else {
            u->down &= ~(1u << e->index);
        }
        if (w)
            logf_(u, e->value ? LOG_PRESS : LOG_RELEASE, te->ms, "bit %2d %s %s", e->index, e->value ? "dn" : "up", w->label);
        else {
            u->n_unmapped++;
            logf_(u, LOG_UNMAPPED, te->ms, "bit %2d %s NO WIDGET", e->index, e->value ? "dn" : "up");
        }
        break;
    }
    case K2_EV_TOUCH:
        if (e->index < 0 || e->index > 7)
            break;
        if (e->value) {
            u->touch |= 1u << e->index;
            u->seen_touch |= 1u << e->index;
        } else {
            u->touch &= ~(1u << e->index);
        }
        logf_(u, e->value ? LOG_PRESS : LOG_RELEASE, te->ms, "touch K%s %s", kbits[e->index], e->value ? "on" : "off");
        break;
    case K2_EV_KNOB:
        if (e->index < 0 || e->index > 7)
            break;
        u->knob_angle[e->index] += (float)e->value * 2.0f * (float)M_PI / KNOB_STEPS_PER_TURN;
        u->knob_flash[e->index] = FLASH_MS;
        u->seen_knob |= 1u << e->index;
        if (u->last_logged_knob != e->index || te->ms - u->last_logged_ms > 500) {
            logf_(u, LOG_INFO, te->ms, "knob K%s %s", kbits[e->index], e->value > 0 ? "cw" : "ccw");
            u->last_logged_knob = e->index;
        }
        u->last_logged_ms = te->ms;
        break;
    case K2_EV_WHEEL:
        u->wheel_angle += (float)e->value * WHEEL_RAD_PER_CLICK;
        u->wheel_flash = FLASH_MS;
        u->wheel_dir = e->value > 0 ? 1 : -1;
        if (u->last_logged_knob != 8 || te->ms - u->last_logged_ms > 500) {
            logf_(u, LOG_INFO, te->ms, "wheel %s", e->value > 0 ? "right" : "left");
            u->last_logged_knob = 8;
        }
        u->last_logged_ms = te->ms;
        u->seen_wheel = 1;
        break;
    case K2_EV_ANALOG: {
        if (e->index < 0 || e->index > 3)
            break;
        int was_on = ui_foot_on(u, e->index);
        u->analog[e->index] = e->value;
        if (!(u->have_analog & (1u << e->index))) {
            u->have_analog |= 1u << e->index;
            u->analog_base[e->index] = e->value;
        }
        if (e->index < 2) {
            int on = ui_foot_on(u, e->index);
            if (on)
                u->seen_foot |= 1u << e->index;
            if (on != was_on)
                logf_(u, on ? LOG_PRESS : LOG_RELEASE, te->ms, "foot %d %s", e->index + 1, on ? "on" : "off");
        }
        break;
    }
    }
}

void ui_tick(ui_state *u, float dt)
{
    for (int i = 0; i < 8; i++)
        u->knob_flash[i] = u->knob_flash[i] > dt ? u->knob_flash[i] - dt : 0;
    u->wheel_flash = u->wheel_flash > dt ? u->wheel_flash - dt : 0;
}

int ui_foot_on(const ui_state *u, int i)
{
    if (i < 0 || i > 1 || !(u->have_analog & (1u << i)))
        return 0;
    return abs(u->analog[i] - u->analog_base[i]) > FOOT_THRESHOLD;
}

/* Count only bits that have a widget: unmapped bits (backlight, spacer) are not "untested". */
int ui_seen_count_buttons(const ui_state *u)
{
    int n = 0;
    for (int b = 0; b < 24; b++)
        if (((u->seen >> b) & 1) && layout_button(b))
            n++;
    return n;
}
int ui_seen_count_touch(const ui_state *u) { return __builtin_popcount(u->seen_touch); }
int ui_seen_count_knobs(const ui_state *u) { return __builtin_popcount(u->seen_knob); }
