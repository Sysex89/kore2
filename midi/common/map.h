/*
 * fw-B's map (B2): the MIDI message each control sends on the Controls port,
 * all on channel 1. The host's copy, with the table in words, is libkore2's
 * kore2_midi.h and kore2_map.c; tests/test_panel.c fails if the two differ.
 */
#ifndef FWB_MAP_H
#define FWB_MAP_H

#include <stdint.h>
#include "fx2regs.h"

#define MAP_CHANNEL 0   /* channel 1 */
#define MAP_CC_KNOB 16  /* + knob 0..7, relative */
#define MAP_CC_TOUCH 24 /* + knob 0..7: 127 touched, 0 released */
#define MAP_CC_WHEEL 15 /* relative */
#define MAP_REL_ZERO 64 /* relative: 64 + steps */
#define MAP_REL_MAX 63
#define MAP_NONE 0xFF

extern const __code uint8_t map_note[24];      /* IO bit -> note, MAP_NONE for bits 1 and 7 */
extern const __code uint8_t map_touch_knob[8]; /* IO byte 3 bit -> knob 0..7 (measured, notes 10.6) */
extern const __code uint8_t map_cc_analog[4];  /* FS 1, FS 2, PEDAL 1, PEDAL 2 */

#endif
