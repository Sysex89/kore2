/*
 * The knob decode on the 8051 (B2): a fixed-point port of libkore2's
 * k2_knob_update (libkore2/src/kore2_knob.c at 19e6921), which is NI's host
 * code read from NIHardwareService.exe (FIRMWARE_NOTES 5.3) and was checked
 * against the tester's captures (10.6). Each knob is an endless pot read as
 * two bytes, two triangle waves a quarter period apart.
 *
 *   filter   NI's plausibility filter, integer already; copied as it is.
 *   decode   the position as a fraction of a turn. libkore2 computes it in
 *            doubles with a denominator of 100 * 550 and quarters and halves
 *            in the terms; times 8 it is an exact integer below 440,000, one
 *            turn. A step (1/400 turn) is 1,100 of these units.
 *   steps    the movement since the last step sent is kept as an exact sum
 *            (acc), so nothing drifts. A step is taken when acc is more than
 *            half a step away from zero.
 *
 * It gives the same steps as libkore2 on every capture (tests/test_knob.c).
 * The one place they can differ is a sum of exactly half a step: libkore2
 * rounds a double there that is a hair to one side or the other, and this
 * takes no step until the knob moves on (rounding a half away from zero, in
 * exact arithmetic, would report +1 and -1 in turn while the knob rests).
 */
#ifndef FWB_KNOB_H
#define FWB_KNOB_H

#include <stdint.h>
#include "fx2regs.h"

#define KNOB_N 8
#define KNOB_TURN 440000L /* position units in one decode turn */
#define KNOB_STEP 1100    /* position units in one step: 400 steps a turn */
#define KNOB_MAX_STEPS 200 /* steps one update reports, as NI's host caps them */

void knob_init(void);

/* The decoded position for a raw pair, 0 .. KNOB_TURN - 1. */
uint32_t knob_pos(uint8_t a, uint8_t b);

/* One raw pair for knob i (0..7). Returns the steps to report, signed as NI's
 * host reports them (clockwise positive on the unit, notes 10.6), within
 * +-KNOB_MAX_STEPS; 0 if nothing moved. */
int16_t knob_update(uint8_t i, uint8_t a, uint8_t b);

/* The (a, b) byte offsets of each knob's pair in the 16-byte encoder block
 * (NI's table, confirmed for all eight on the unit, notes 10.6). */
extern const __code uint8_t knob_pair[KNOB_N][2];

#ifdef FX2_HOST_TEST
int32_t knob_test_acc(uint8_t i); /* knob i's movement not yet reported, in position units */
#endif

#endif
