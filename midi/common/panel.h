/*
 * The panel (B2): the controls become MIDI on the Controls port (cable 0).
 *
 * The input path is fw-A's (fw/common/inputs.c at 19e6921, which is stock
 * v8's, FIRMWARE_NOTES 10.13, and passed on the unit from M3 to M6): the
 * panel PSoCs signal new data on two interrupt pins, and the main loop reads
 * the block over I2C, one block per pass.
 *
 *   INT1 (PA1)            encoders ready        I2C 0x23, 16 bytes
 *   INT0 (PA0), PC3 high  buttons/touch/wheel   I2C 0x24,  7 bytes
 *   INT0 (PA0), PC3 low   analog jacks          I2C 0x27,  9 bytes
 *
 * What fw-B does with a block is new: it decodes it here, where stock sends
 * it to the host raw, and queues controllers (map.h).
 *
 *   Buttons   a press is sent at once; a release only after the bit has
 *             stayed low for 20 ms, as libkore2 does on the host (one press
 *             in the captures bounced three times, notes 10.6).
 *   Touches   sent as they change (CC 127 / 0).
 *   Knobs     knob.c's decode; the steps go out as relative CCs, at most 63
 *             a message, so a fast turn is several messages.
 *   Wheel     the change of its 8-bit counter, negated as NI's host does
 *             (right = +1 on the unit), as a relative CC.
 *   Jacks     each 12-bit reading as a CC value 0..127, sent when it moves
 *             to another value by 24 counts or more. Raw: which jack is
 *             which, the range and the polarity are OPEN_QUESTIONS C6.
 *
 * The first IO block and the first analog block are the baseline: what is
 * held or plugged at the start sends nothing.
 *
 * When the host does not read (no program has the port open), EP6 fills and
 * nothing more can be queued. Buttons, touches and jacks then keep their
 * state, and the difference goes out when there is room, so a press always
 * gets its release. Knob and wheel movement is kept only up to one
 * message's worth (63 steps) meanwhile. While the device is not configured
 * nothing is kept at all.
 *
 * Changes from fw-A's input path: every I2C wait is bounded (i2c.h); a read
 * that fails is counted and its data not used; and a block's flag is cleared
 * before its read, not after, so a change the PSoC signals during the read
 * is read on the next pass (stock and fw-A lose that edge and wait for the
 * PSoC's next heartbeat, up to a second later).
 *
 * The encoder block is also read once at the start, whatever PA1 says, and
 * again whenever PANEL_ERP_POLL_TICKS have passed without a read. B3 and B4
 * on the unit (2026-11-16) counted no INT1 at all, at rest or with a knob
 * turned, where fw-A counted 5 to 18 at rest in every run, and PA1 read high
 * throughout (FIRMWARE_NOTES 10.28): most likely the encoder PSoC signals
 * once and then waits for its block to be read, which fw-A's bench did with
 * command 02 and fw-B never did. Unlike the other two PSoCs it has no
 * heartbeat to fall back on. A polled block equal to the last one read is
 * not given to the knobs, so with INT1 working they see the same samples as
 * stock's host does; one that differs is a missed INT1 and is counted.
 */
#ifndef FWB_PANEL_H
#define FWB_PANEL_H

#include <stdint.h>
#include "debug.h"
#include "fx2regs.h"

#define IN_IO 0x01
#define IN_ANALOG 0x02
#define IN_ERP 0x04

#define PANEL_DEBOUNCE_TICKS 156 /* 20 ms in TH0's steps of 128 us (timer 0 at 2 MHz) */
#define PANEL_EVENTS_PER_PASS 8  /* so a burst cannot hold up EP0 or the DIN port */
#define PANEL_OWED_MAX 200       /* knob steps waiting to be sent */
#define PANEL_ANALOG_HYST 24     /* raw counts a jack must move before a new value is sent */
#define PANEL_ERP_POLL_TICKS 781 /* 100 ms without an encoder read: read it anyway */

/* The panel's part of the debug block, at 0x3E80 (layout 3; debug.h has the
 * first 0x80 bytes). All u16 little-endian; u8 counters stop at 255. */
struct fwb_debug_panel {
    uint16_t int0_io, int0_analog, int1;        /* 0x80 interrupts: IO, analog, encoders */
    uint16_t reads_io, reads_analog, reads_erp; /* 0x86 block reads that succeeded */
    uint8_t i2c_errors, i2c_last;               /* 0x8C reads that failed; the last read's status */
    uint8_t i2c_timeouts;                       /* 0x8E of the failures, waits for DONE that ran out */
    uint8_t boot_pins;                          /* 0x8F at panel_init: b0 PA0, b1 PA1, b3 PC3 */
    uint16_t ev_buttons, ev_touch, ev_knob, ev_wheel, ev_analog; /* 0x90 events queued for the host */
    uint8_t unmapped;                           /* 0x9A changes of an IO bit with no button */
    uint8_t pins;                               /* 0x9B the same three pins, now */
    uint8_t i2ctl, ioe;                         /* 0x9C the registers, now */
    uint16_t from_host;                         /* 0x9E the host's events on cable 0 (unused until B3) */
    uint8_t io[7];                              /* 0xA0 the last IO block read */
    uint8_t pending;                            /* 0xA7 blocks flagged and not yet read */
    uint8_t erp[16];                            /* 0xA8 the last encoder block */
    uint8_t analog[8];                          /* 0xB8 the last analog block (its first 8 bytes) */
    uint8_t i2c_stop_timeouts;                  /* 0xC0 waits for STOP that ran out */
    uint8_t late;                               /* 0xC1 knob or wheel movement cut while the host was not reading */
    uint8_t bounces;                            /* 0xC2 releases the debounce merged away */
    uint8_t have;                               /* 0xC3 b0 an IO baseline, b1 an analog baseline */
    uint8_t boot_io[7];                         /* 0xC4 the IO block read at panel_init */
    uint16_t erp_polls;                         /* 0xCB encoder reads started by the 100 ms poll (with the one at the start) */
    uint8_t erp_poll_news;                      /* 0xCD polled blocks that differed from the last: an INT1 missed */
    uint8_t reserved[2];                        /* 0xCE */
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;
#define PANEL_DEBUG_ADDR 0x3E80
#define PANEL_DEBUG_LEN 0x50
#define PANEL_DEBUG_VERSION 3
#define DBGP (*(volatile __xdata struct fwb_debug_panel *)FX2_XBUF(PANEL_DEBUG_ADDR))

extern volatile uint8_t panel_pending; /* IN_* flags set by the interrupts */
/* The buttons' debounced state (IO bits 0..23, bit i of byte i / 8: a press
 * at once, a release 20 ms after the bit went low) and the touch bits as last
 * read (IO byte 3). B3's LEDs follow them until the host sets an LED. */
extern __xdata uint8_t panel_btn[3];
extern __xdata uint8_t panel_touch;

/* After debug_boot(): clears the panel's part of the debug block and marks
 * the block as layout 3. */
void panel_debug_boot(void);

/* Stock's port setup and interrupt pins, timer 0 as the debounce clock, the
 * knob state, and one read each of the IO block and the encoder block as the
 * baselines. Turns interrupts on. A pin found low after those reads counts
 * as pending (fw-A's rule: a PSoC may have pulled it before the RAM load). */
void panel_init(void);

/* Once per main-loop pass: reads at most one pending block (or the encoder
 * block when its poll is due), lets due releases through, and queues up to
 * PANEL_EVENTS_PER_PASS events. */
void panel_poll(void);

/* Once per pass: the counters the interrupts keep, and the pins, into the
 * debug block. */
void panel_debug(void);

/* The interrupt handlers. The file with main() must see the prototypes, so
 * SDCC puts their vectors in the image. */
void panel_isr0(void) __interrupt(0);
void panel_isr1(void) __interrupt(2);

#endif
