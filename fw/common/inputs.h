/*
 * Inputs (M3): the panel PSoCs signal new data on two interrupt pins, the
 * firmware reads the block over I2C and sends it to the host on EP1 IN.
 * Written from stock v8 (FIRMWARE_NOTES 10.13):
 *
 *   INT1 (PA1)            encoders ready        I2C 0x23, 16 bytes, report 02
 *   INT0 (PA0), PC3 high  buttons/touch/wheel   I2C 0x24,  7 bytes, report 04
 *   INT0 (PA0), PC3 low   analog jacks          I2C 0x27,  9 bytes, report 03
 *
 * The interrupts only set flags; the main loop sends at most one report per
 * pass, when EP1 IN is free, in the order IO, encoders, analog, and only for
 * the kinds the host enabled with AUTO_MSG (0b). A disabled kind keeps its
 * flag, so it goes out as soon as the host enables it. Stock has no timer:
 * the heartbeats a host sees at rest (about 1.0 s for 04, 1.18 s for 03,
 * notes 10.6) come from the PSoCs.
 */
#ifndef FWA_INPUTS_H
#define FWA_INPUTS_H

#include <stdint.h>
#include "fx2regs.h"

#define IN_IO 0x01
#define IN_ANALOG 0x02
#define IN_ERP 0x04

/* Report lengths, as stock writes them to EP1INBC. Bytes past the block are
 * whatever the IN buffer held (stock does not clear it for reports). */
#define REPORT_IO_LEN 9      /* 04 + 7 bytes + 1 stale */
#define REPORT_ANALOG_LEN 33 /* 03 + 9 bytes + 23 stale */
#define REPORT_ERP_LEN 33    /* 02 + 16 bytes + 16 stale */

extern volatile uint8_t inputs_pending; /* IN_* flags set by the interrupts */

/* Counters for the debug block (fw/common/debug.h). */
extern volatile uint16_t inputs_int0_io, inputs_int0_analog, inputs_int1;
extern uint16_t inputs_reports[3]; /* sent as reports or command replies: IO, analog, encoders */
extern uint8_t inputs_i2c_errors, inputs_i2c_last; /* reads that failed; the last read's status */
extern uint8_t inputs_boot_pins;   /* at inputs_init: b0 PA0, b1 PA1, b3 PC3 */
extern uint8_t inputs_last_report; /* 0, or the command byte of the report just sent */
extern __xdata uint8_t inputs_boot_io[7]; /* the IO block read by inputs_init */

/* Stock's port setup (v8 hw_init and ports_int_init; the touch config write
 * only with FWA_OUTPUTS, M4 on, fw/common/outputs.h): port directions, PA0/PA1 as INT0#/INT1# on falling
 * edges, interrupts on, then one read of the IO block as stock does at
 * power-up. Then, a clone addition: a PSoC may have pulled its pin low before
 * the RAM load and still be waiting to be read, which an edge-triggered pin
 * would never report, so a pin found low counts as pending. */
void inputs_init(void);

/* When EP1 IN is free: sends one pending, enabled report and returns 1, or 0. */
uint8_t inputs_report(void);

/* Fill EP1 IN from I2C and arm it; used by the reports and by commands 02,
 * 03, 04 (whose buffer the dispatcher zeroed first). Return the length. */
uint8_t inputs_send_io(void);
uint8_t inputs_send_analog(void);
uint8_t inputs_send_erp(void);

/* Once per main-loop pass: stock drives PE0 from its pass counter, high for
 * 4096 passes, low for 4096 (dump 0x0148). What PE0 does is not known; the
 * clone copies it. */
void inputs_tick(void);

/* The interrupt handlers. Their prototypes must be seen by the file with
 * main(), so SDCC puts their vectors in the image. */
void inputs_isr0(void) __interrupt(0);
void inputs_isr1(void) __interrupt(2);

#endif
