/*
 * The LEDs (B3). The output path is fw-A's M4 (fw/common/outputs.c at
 * 19e6921, which is stock v8's, FIRMWARE_NOTES 10.15, and passed on the unit
 * from M4 to M6): 32 LEDs in two PSoCs, each written as a register byte 20
 * and 16 brightness bytes (0..63).
 *
 *   I2C 0x25 (write 0x4A)  20 + LED 0..15
 *   I2C 0x26 (write 0x4C)  20 + LED 16..31
 *   I2C 0x24 (write 0x48)  10 + the touch config, once at power-up
 *
 * At the start: the touch config (NI's default bytes, as M4), then NI's
 * startup sweep (M4's animation, v8 0x0EA7), both LED banks on every pass
 * until it is over.
 *
 * Then each LED shows one of two things:
 *   - until the host sets it, its own control: a button's or softkey's LED
 *     while it is held (the debounced state, panel.h), a knob's ring while
 *     the knob is touched; the wheel's LED (25) and the backlight (30) lit;
 *   - once the host has sent the CC that LED's control sends (map.h,
 *     map_led_cc), the host's value, value / 2 as brightness 0..63, from then
 *     until the firmware restarts (or, from B4 on, until the host's SysEx
 *     06 gives them all back). The backlight's CC is MAP_CC_BACKLIGHT.
 * The host takes the LEDs one at a time, so a host that drives only the
 * transport leaves the rest showing the panel. Only CCs on channel 1 of the
 * Controls port count; any other event there is counted and dropped.
 *
 * A bank is written when one of its LEDs changes, one bank a main-loop pass,
 * so a burst of CCs costs at most two writes. A write that fails is tried
 * again on the next passes, LEDS_WRITE_TRIES in all, and then given up until
 * the next change (stock ignores the status altogether).
 */
#ifndef FWB_LEDS_H
#define FWB_LEDS_H

#include <stdint.h>
#include "debug.h"
#include "fx2regs.h"

#define LED_N 32
#define LED_MAX 63
#define LEDS_WRITE_TRIES 3

/* The LEDs' part of the debug block, at 0x3ED0 (layout 4: debug.h, then
 * panel.h's part, then this). u16 little-endian; u8 counters stop at 255. */
struct fwb_debug_leds {
    uint16_t writes;      /* 0xD0 I2C writes done */
    uint8_t write_errors; /* 0xD2 of those, failed */
    uint8_t write_last;   /* 0xD3 the last write's status (i2c.h) */
    uint8_t write_bad;    /* 0xD4 the 8-bit address of the last failed write, 0 if none */
    uint8_t boot_cfg;     /* 0xD5 the power-up touch config write's status, 0xFF before it */
    uint16_t anim_passes; /* 0xD6 animation passes sent */
    uint8_t flags;        /* 0xD8 b0 the animation is over, b1 it ran at half speed (S5 held at the start) */
    uint8_t ignored;      /* 0xD9 the host's events on the Controls port that set no LED */
    uint16_t from_host;   /* 0xDA the host's CCs that set an LED */
    uint8_t owned[4];     /* 0xDC the LEDs the host has set: LED i is bit i % 8 of byte i / 8 */
    uint8_t led[32];      /* 0xE0 what each LED was last written (a write given up on included) */
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;
#define LEDS_DEBUG_ADDR 0x3ED0
#define LEDS_DEBUG_LEN 0x30
#define LEDS_DEBUG_VERSION 4
#define LEDS_ANIM_DONE 0x01
#define LEDS_ANIM_SLOW 0x02
#define DBGL (*(volatile __xdata struct fwb_debug_leds *)FX2_XBUF(LEDS_DEBUG_ADDR))

/* After panel_debug_boot(): clears the LEDs' part and marks layout 4. */
void leds_debug_boot(void);

/* The power-up touch config to 0x24 (v8 ports_int_init 0x0A45; M4's bytes:
 * 10, eight 6e, 02). Before panel_init(), whose boot read stock does after it. */
void leds_boot_config(void);

/* After panel_init(): the animation's speed from the boot IO read (v8
 * 0x0E95: S5, IO bit 20, held at the start halves it), and its start. */
void leds_init(void);

/* The host's event in umidi_rx, which came on the Controls port. Returns 1
 * if it set an LED. */
uint8_t leds_host(void);

/* Once per main-loop pass, after panel_poll(): an animation step, or what
 * changed since the last pass, at most one bank written. */
void leds_poll(void);

/* B4: every LED back to the panel (the host's SysEx 06, screen.h). */
void leds_release(void);

#endif
