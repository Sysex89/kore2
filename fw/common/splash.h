/*
 * The splash (M5, FWA_SPLASH): fw-A's first feature stock does not have.
 * Stock leaves the LCD as its reset left it (dark) until the host sends NI's
 * init through command 08. The clone sends that same init itself, then plays
 * animated scenes with messages, until the host sends its first 08: from then
 * on the LCD is the host's, as on stock, until the next restart.
 *
 * It also lights the LCD backlight (LED 30) once the startup animation is
 * over, unless the host has sent a 0c by then (then the LEDs are the host's).
 *
 * Paced by timer 0, polled (no interrupt): 16 bits counting CLKOUT / 12, 2 MHz
 * at 24 MHz, so it overflows every 32.768 ms (a tick). A frame is drawn every
 * SPLASH_FRAME_TICKS ticks in one main-loop pass, then sent one page per
 * pass, so no pass blocks USB for long.
 */
#ifndef FWA_SPLASH_H
#define FWA_SPLASH_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata in the host build */

#ifndef FWA_OUTPUTS
#error "FWA_SPLASH needs FWA_OUTPUTS (the backlight is LED 30)"
#endif

#define SPLASH_CONTRAST 45   /* 0..63; NI's default is not known, OpenKoreBridge uses 45 */
#define SPLASH_FRAME_TICKS 2 /* about 15 frames a second */
#define SPLASH_SCENE_FRAMES 120 /* about 8 s per scene */
#define SPLASH_SCENES 5

enum {
    SPLASH_INIT,  /* sends E2 A1 C8 A2 2C, then waits 4 ticks */
    SPLASH_WAIT1, /* then 2E, waits 4 ticks */
    SPLASH_WAIT2, /* then 2F 27 81 <contrast> A6 88 EF */
    SPLASH_CLEAR, /* clears the LCD RAM, one page (132 columns) per pass, then AF (display on) */
    SPLASH_IDLE,  /* waits for the next frame's tick, then draws it */
    SPLASH_SEND,  /* sends the frame, one page per pass */
    SPLASH_HOST   /* the host sent 08: nothing more */
};

/* For the debug block (fw/common/debug.h). */
extern __xdata uint8_t splash_state, splash_scene;
extern __xdata uint16_t splash_frames, splash_ticks;
extern __xdata uint8_t splash_backlight; /* the backlight write's status; 0xFE skipped (host 0c first), 0xFF not yet */
extern __xdata uint8_t splash_draw_max, splash_send_max; /* longest draw and page send, in TH0 steps of 128 us */

void splash_init(void); /* after lcd_init: starts timer 0 and the init sequence */
void splash_tick(void); /* once per main-loop pass */
void splash_stop(void); /* the host sent 08 */

/* Draws scene s at frame splash_frames into gfx_fb, which the caller has
 * cleared. The scroller keeps its own position and moves 3 pixels a call. */
void splash_draw(uint8_t s);

#endif
