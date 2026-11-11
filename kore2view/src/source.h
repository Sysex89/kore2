/*
 * Event source: a worker thread that produces libkore2 events from either the
 * live device or a recorded file, and a queue the UI thread drains once a frame.
 */
#ifndef SOURCE_H
#define SOURCE_H

#include "kore2.h"

typedef struct {
    long ms; /* milliseconds since the source started (file time when replaying) */
    k2_event ev;
} timed_event;

typedef enum {
    SRC_WAITING,  /* live: no device yet, retrying */
    SRC_LIVE,     /* live: connected and receiving */
    SRC_REPLAY,   /* replaying a file */
    SRC_FINISHED, /* replay reached the end of the file */
    SRC_ERROR,    /* cannot read the replay file, or the live device failed (live keeps retrying) */
} src_state;

typedef struct source source;

/* detach != 0: auto-detach snd-usb-caiaq while the device is open. */
source *source_start_live(int detach);
/* speed > 0 scales the recorded timing (2.0 = twice as fast). */
source *source_start_replay(const char *path, double speed);
/* Copies up to max queued events into out and returns the count. Never blocks. */
int source_poll(source *s, timed_event *out, int max);
/* Current state and a human-readable detail string (copied into detail, cap bytes). */
src_state source_status(source *s, char *detail, int cap);
void source_stop(source *s); /* joins the thread and frees s */
/* Live only: on != 0 makes the thread close the device and leave it closed,
 * so the firmware bench can claim the interface; 0 lets it reconnect. The
 * close happens within about 200 ms; source_held() says when it has. */
void source_hold(source *s, int on);
int source_held(source *s); /* 1 when held and closed (always 1 when replaying) */
/* Live only: bcdDevice of the device the source has open, 0 if none (or
 * replaying). 0x0008 is stock v8; 0xA0xx a fw-A image (the firmware bench);
 * 0xB0xx fw-B from B2 on, whose controls arrive as USB-MIDI and are turned
 * into the same events by libkore2's map. */
unsigned source_bcd(source *s);

#endif
