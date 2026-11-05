/*
 * Outputs (M4): the first writes to the panel PSoCs. Written from stock v8
 * (FIRMWARE_NOTES 10.15):
 *
 *   0c DIMM_LEDS  20 + LED 0..15 to 0x25, then 20 + LED 16..31 to 0x26
 *   0f config     10 + buf[0..8] to 0x24, then 10 + buf[8..10] to 0x27
 *   power-up      the touch config to 0x24, then the startup LED animation
 *
 * The animation runs once per main-loop pass until no LED is lit any more,
 * and sends all 32 LEDs on every pass, so a host 0c during it is overwritten
 * on the next pass (as on stock). The clone runs it after every start, a
 * peek's restart included.
 */
#ifndef FWA_OUTPUTS_H
#define FWA_OUTPUTS_H

#include <stdint.h>
#include "fx2regs.h"

#ifndef FWA_INPUTS
#error "FWA_OUTPUTS needs FWA_INPUTS (the I2C code and the boot IO read)"
#endif

#define LED_COUNT 32

/* Counters and copies for the debug block (fw/common/debug.h). */
extern uint16_t outputs_writes;       /* I2C writes done */
extern uint8_t outputs_write_errors;  /* of those, failed (saturates at 255) */
extern uint8_t outputs_write_last;    /* the last write's status (0 ok, 2 NACK, 3 bus error) */
extern uint8_t outputs_write_bad;     /* 8-bit address of the last failed write, 0 if none */
extern uint8_t outputs_boot_status;   /* the power-up config write's status; 0xFF before it */
extern uint16_t outputs_cmd_0c, outputs_cmd_0f;
extern __xdata uint8_t outputs_last_leds[LED_COUNT]; /* the last 0c's LED bytes, as received */
extern __xdata uint8_t outputs_last_cfg[11];         /* the last 0f's buf[0..10], as received */
extern uint16_t outputs_anim_passes;  /* animation passes sent */
extern uint16_t outputs_anim_phase;
extern uint8_t outputs_anim_step;     /* phase step: 2, or 1 if softkey bit 4 was down at power-up */
extern uint8_t outputs_anim_done;

/* The power-up touch config write to 0x24 (v8 ports_int_init 0x0A45), called
 * by inputs_init before its boot read, where stock has it. */
void outputs_boot_config(void);

/* After inputs_init: picks the animation's speed from the boot IO read (v8
 * 0x0E95) and starts it. */
void outputs_init(void);

/* Once per main-loop pass, after EP1 (v8 0x0EA7, called from main 0x0141). */
void outputs_anim_tick(void);

/* Commands 0c and 0f, from the packet in EP1OUTBUF. Return the reply length (1). */
uint8_t outputs_cmd_leds(void);
uint8_t outputs_cmd_config(void);

#ifdef FWA_SPLASH
/* M5's splash: LED 30 (the LCD backlight) to 63 with one write to 0x26
 * (20 + LED 16..31, the others 0). Call only after the animation has ended.
 * Returns the write's status. */
uint8_t outputs_backlight(void);
#endif

#endif
