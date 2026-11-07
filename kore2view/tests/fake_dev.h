/*
 * The fake KORE 2 behind fake_usb.c: an FX2 core model (0xA0 RAM access and
 * CPUCS in "hardware", EP0 and EP1 through the registers fw/common polls),
 * the panel PSoCs, the LCD controller and the MIDI port, with fw/common's own
 * code as the firmware. Two copies of it run, one at a time, as the real
 * device would:
 *
 *   stock   fw/common at M6 level with bcdDevice 0x0008 and its symbols
 *           renamed stock_* (kore2view/Makefile), standing in for v8: what
 *           stock does is what fw/common copied from v8, so stock and the
 *           clone agree wherever the clone is right. No splash, no debug block.
 *   clone   fw/common at the milestone under test (MILESTONE, FWA_*), the
 *           code its image was built from, started when the bench releases
 *           the 8051 with that image's descriptor in RAM.
 *
 * A device thread runs the firmware's main-loop passes and delivers its
 * interrupts between them. Every call takes the model's lock.
 */
#ifndef FAKE_DEV_H
#define FAKE_DEV_H

#include <stdint.h>

/* libusb's error codes (fake_usb.c checks they match) */
#define FDEV_E_IO (-1)
#define FDEV_E_NO_DEVICE (-4)
#define FDEV_E_BUSY (-6)
#define FDEV_E_TIMEOUT (-7)
#define FDEV_E_PIPE (-9)

/* Plugs the device in, running stock. cable: a cable from MIDI OUT to MIDI IN. */
void fdev_start(int cable);
void fdev_stop(void);

/* ---- the host side (fake_usb.c) ---- */

/* The device's current enumeration, 0 if it is off the bus. Enumerates it
 * (as the host's USB core would) the first time it is asked after the device
 * came on the bus. A handle opened under one enumeration fails with
 * FDEV_E_NO_DEVICE once the device has left the bus. */
unsigned fdev_attach(void);
int fdev_alive(unsigned gen);
void fdev_info(unsigned gen, uint8_t dev_desc[18], unsigned *bus, unsigned *addr);
/* A control transfer: bytes moved, or an FDEV_E_* code. */
int fdev_control(unsigned gen, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint8_t *data,
                 uint16_t len, unsigned timeout_ms);
int fdev_bulk_out(unsigned gen, const uint8_t *p, int n, unsigned timeout_ms);
int fdev_bulk_in(unsigned gen, uint8_t *p, int cap, unsigned timeout_ms);

/* ---- the person's side (bench.c) ---- */

void fdev_replug(void);              /* off the bus, then stock boots again */
void fdev_button(int io_bit, int down); /* IO bits 0..23, as libkore2 numbers them */
void fdev_touch(int knob, int on);   /* knob 0..7 */
void fdev_knob_turn(int knob, int degrees); /* turned in small steps, one encoder report each */
void fdev_wheel(int clicks);
void fdev_leds(uint8_t out[32]);     /* what the LED PSoCs were last told */
/* The visible 128x64 picture in the LCD's page layout (as libkore2's frame
 * buffer), 1 if the display is on. */
int fdev_lcd(uint8_t out[1024]);
unsigned fdev_bcd(void);             /* of the firmware running now, 0 if none */
/* What the model saw go wrong (an unknown image, a stuck firmware), "" if nothing. */
const char *fdev_trouble(void);

#endif
