/*
 * What the screen shows: current control state, which controls have ever fired
 * ("seen", for coverage), and a short event log. Pure data, no SDL.
 */
#ifndef UI_H
#define UI_H

#include "source.h"
#include <stdint.h>

#define LOG_LINES 22
#define LOG_LEN 26 /* 25 chars fit the 214 px log panel at 8 px per char */

typedef enum { LOG_PRESS, LOG_RELEASE, LOG_INFO, LOG_UNMAPPED } log_kind;

typedef struct {
    /* buttons and softkeys, IO bits 0..23 */
    uint32_t down, seen;
    /* knobs */
    uint8_t touch, seen_touch, seen_knob;
    float knob_angle[8]; /* radians, clockwise positive */
    float knob_flash[8]; /* ms of "recently turned" highlight left */
    /* wheel */
    float wheel_angle, wheel_flash;
    int wheel_dir, seen_wheel;
    /* rear: raw 12-bit analog values; footswitch "on" = moved away from its first reading */
    int analog[4], analog_base[4];
    uint8_t have_analog, seen_foot;
    /* counters for the header */
    long n_events, n_unmapped;
    long n_kind[5]; /* events by k2_event_type (knob, button, touch, wheel, analog) */
    /* log ring, newest last */
    struct {
        char text[LOG_LEN];
        log_kind kind;
    } log[LOG_LINES];
    int log_n;
    int last_logged_knob; /* knob/wheel spam is collapsed into one line per burst */
    long last_logged_ms;
} ui_state;

void ui_init(ui_state *u);
void ui_apply(ui_state *u, const timed_event *te);
void ui_tick(ui_state *u, float dt_ms); /* decay highlights */
void ui_reset_seen(ui_state *u);
int ui_foot_on(const ui_state *u, int analog_index);
int ui_seen_count_buttons(const ui_state *u);
int ui_seen_count_touch(const ui_state *u);
int ui_seen_count_knobs(const ui_state *u);

#endif
