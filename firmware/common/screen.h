/*
 * The display (B4): the 128x64 LCD on lcd.c's bus. No frame buffer: every
 * byte goes straight to the controller, which keeps the picture.
 *
 * At the start, NI's init (FIRMWARE_NOTES 5.5, as fw-A's M5 sends it: E2 A1
 * C8 A2 2C, 100 ms, 2E, 100 ms, 2F 27 81 <contrast> A6 88 EF), the RAM
 * cleared a page a pass, then display on (AF). Visible column x is the
 * controller's column x + 4 (NI's blit). fw-A's splash is not copied (the
 * code budget, firmware/MILESTONES.md B4).
 *
 * Until the host writes the display, the firmware's own view: the last
 * control the panel sent (panel.c calls screen_sent), as
 *   pages 0-1  its name, big          KNOB 3
 *   page 3     the CC and what kind   CC 18 TURN
 *   pages 4-5  the value, big         +5   (steps), ON/OFF, or 0..127
 *   page 7     a bar, for the jacks only
 * with an idle screen before the first control. One page is redrawn per
 * main-loop pass, and only a page whose text changed.
 *
 * The host's SysEx, on the Controls port (cable 0):
 *
 *   F0 7D 4B 32 <cmd> <args...> F7
 *
 * 7D is MIDI's ID for non-commercial and development use; 4B 32 ("K2") marks
 * the message as fw-B's. Other SysExes are counted and ignored.
 *
 *   01 <page 0..7> <x 0..127> <data...>   pixels: 8-bit bytes, one a column,
 *        bit 0 the page's top row, from column x on, packed 7 into 8 (each
 *        group is one byte holding the top bits of the up to 7 bytes that
 *        follow it, the first in bit 0); columns past 127 are dropped. A full
 *        page is 128 bytes, 147 packed.
 *   02 <page 0..7> <x 0..127> <flags> <text...>   text in the firmware's 5x7
 *        font from column x: 6 columns a character, or with flags bit 0 big
 *        (12 columns, pages page and page + 1, so page 0..6). ' '..'`';
 *        lower case prints as upper case, anything else as '?'. Stops at
 *        column 128.
 *   03          clear the whole display
 *   04 <0..63>  contrast (the controller's 81 command)
 *   05          give the display back to the firmware's own view
 *   06          give every LED back to the panel (leds.h)
 *
 * 01, 02 and 03 take the display from the firmware's view until 05 or a
 * restart. 01 and 02 draw as their bytes arrive; 03 to 06 act at their F7,
 * so a message cut short does nothing. A message with an unknown command or
 * an argument out of range is dropped, counted, to its F7.
 *
 * While the init runs (about 0.3 s from the start), SysEx on the Controls
 * port waits in EP2: the main loop does not take it (screen_ready).
 */
#ifndef FWB_SCREEN_H
#define FWB_SCREEN_H

#include <stdint.h>
#include "debug.h"
#include "fx2regs.h"

#define SCREEN_CONTRAST 17 /* 0..63; NI's default is not known. Chosen by eye on the owner's unit
                              (2026-12-02), sweeping 0..63 on a test card; OpenKoreBridge and M5
                              use 45. The best value differs by panel and temperature: the host
                              sets its own with SysEx 04. */
#define SCREEN_ID0 0x7D
#define SCREEN_ID1 0x4B
#define SCREEN_ID2 0x32
#define SCREEN_CMD_PIXELS 0x01
#define SCREEN_CMD_TEXT 0x02
#define SCREEN_CMD_CLEAR 0x03
#define SCREEN_CMD_CONTRAST 0x04
#define SCREEN_CMD_LOCAL 0x05
#define SCREEN_CMD_LEDS 0x06

/* The display's part of the debug block, at 0x3F00 (layout 5: debug.h, then
 * panel.h's and leds.h's parts, then this). u16 little-endian; u8 counters
 * stop at 255. */
struct fwb_debug_screen {
    uint16_t sysex;     /* 0x100 fw-B's messages, to their F7 */
    uint16_t bytes;     /* 0x102 SysEx bytes from the host on Controls */
    uint8_t foreign;    /* 0x104 SysExes that are not fw-B's */
    uint8_t bad;        /* 0x105 fw-B's with an unknown command or an argument out of range */
    uint8_t cut;        /* 0x106 SysExes cut short by a status byte */
    uint8_t state;      /* 0x107 b0 the init is done, b1 the host has the display */
    uint16_t lcd_bytes; /* 0x108 data bytes put on the LCD's bus */
    uint16_t pages;     /* 0x10A pages of the firmware's own view drawn */
    uint8_t cmds[6];    /* 0x10C messages with each command 01..06 */
    uint8_t contrast;   /* 0x112 the contrast last sent */
    uint8_t last_cc;    /* 0x113 the last control's CC the view showed (0xFF none yet) */
    uint8_t last_value; /* 0x114 and its value */
    uint8_t page_max;   /* 0x115 the longest page draw of the view, in TH0 steps of 128 us */
    uint8_t init_ticks; /* 0x116 timer 0 overflows (32.8 ms) from the init's start to display on */
    uint8_t reserved[9];
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;
#define SCREEN_DEBUG_ADDR 0x3F00
#define SCREEN_DEBUG_LEN 0x20
#define SCREEN_DEBUG_VERSION 5
#define SCREEN_READY 0x01
#define SCREEN_HOST 0x02
#define DBGS (*(volatile __xdata struct fwb_debug_screen *)FX2_XBUF(SCREEN_DEBUG_ADDR))

/* The 5x7 font, ' '..'`' (the host tests read the display back with it). */
extern const __code uint8_t screen_font[65][5];

/* After leds_debug_boot(): clears the display's part and marks layout 5. */
void screen_debug_boot(void);

/* After lcd_init() and panel_init() (timer 0 runs): the idle view, and the
 * init's start. */
void screen_init(void);

/* 1 once the init is done and the host's SysEx can be taken. */
uint8_t screen_ready(void);

/* The host's event in umidi_rx, a SysEx part (CIN 4..7) on the Controls port. */
void screen_host(void);

/* panel.c, for each event it queued on the Controls port: the CC and its value. */
void screen_sent(uint8_t cc, uint8_t value);

/* Once per main-loop pass: a step of the init, or one page of the
 * firmware's view that changed. */
void screen_poll(void);

#endif
