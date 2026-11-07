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
 * at 24 MHz, so it overflows every 32.768 ms (a tick). A frame is started
 * every SPLASH_FRAME_TICKS ticks, drawn in small items over several main-loop
 * passes (each pass stops once SPLASH_PASS_STEPS of TH0 have gone by), then
 * sent one page per pass, so no pass holds up USB for long. Drawing a whole
 * frame in one pass took up to 26.9 ms on the unit and slowed EP1 (2026-11-07,
 * FIRMWARE_NOTES 10.20).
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
#define SPLASH_PASS_STEPS 8 /* TH0 steps of 128 us: a drawing pass ends after the item that reaches 1 ms */

enum {
    SPLASH_INIT,  /* sends E2 A1 C8 A2 2C, then waits 4 ticks */
    SPLASH_WAIT1, /* then 2E, waits 4 ticks */
    SPLASH_WAIT2, /* then 2F 27 81 <contrast> A6 88 EF */
    SPLASH_CLEAR, /* clears the LCD RAM, one page (132 columns) per pass, then AF (display on) */
    SPLASH_IDLE,  /* waits for the next frame's tick */
    SPLASH_SEND,  /* sends the frame, one page per pass */
    SPLASH_HOST,  /* the host sent 08: nothing more */
    SPLASH_DRAW   /* draws the frame, items until SPLASH_PASS_STEPS per pass (last, so the
                     values the debug block reports for the others stay as they were) */
};

/* For the debug block (fw/common/debug.h). */
extern __xdata uint8_t splash_state, splash_scene;
extern __xdata uint16_t splash_frames, splash_ticks;
extern __xdata uint8_t splash_backlight; /* the backlight write's status; 0xFE skipped (host 0c first), 0xFF not yet */
extern __xdata uint8_t splash_draw_max, splash_send_max; /* longest drawing pass and page send, in TH0 steps of 128 us */

void splash_init(void); /* after lcd_init: starts timer 0 and the init sequence */
void splash_tick(void); /* once per main-loop pass */
void splash_stop(void); /* the host sent 08 */

/* Draws the next piece of the current frame (scene splash_scene at frame
 * splash_frames) into gfx_fb. splash_tick calls it until it returns
 * SPLASH_ITEM_NONE; exported so that the simulator test can find it. */
#define SPLASH_ITEM_NONE 0 /* the frame is complete */
#define SPLASH_ITEM_DONE 1 /* an item drawn: the next one follows */
#define SPLASH_ITEM_MORE 2 /* part of an item drawn (a ring or a line in slices): call it again */
#define SPLASH_ITEM_NEXT 3 /* nothing drawn, this part of the scene is over: the next part */
uint8_t splash_item(void);

#ifdef FX2_HOST_TEST
/* The host tests' clock: TH0 advances this many steps per item (0: a whole
 * frame in one pass). */
extern uint8_t splash_test_item_steps;
/* Draws all of scene s at frame splash_frames into gfx_fb, which the caller
 * has cleared. The scroller keeps its own position and moves 3 pixels a call. */
void splash_draw(uint8_t s);
#endif

#endif
