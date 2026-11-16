/*
 * The fake KORE 2 behind fake_usb.c: an FX2 core model (0xA0 RAM access and
 * CPUCS in "hardware", EP0 and EP1 through the registers fw/common polls, and
 * for fw-B EP2 and EP6 through the hooks midi/common names),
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
 *           the 8051 with that image's descriptor in RAM. In a build with FWB
 *           it is fw-B instead (midi/common at milestone FWB), a USB-MIDI
 *           device on 1209:0001 that the OS's class driver binds to.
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
#define FDEV_E_NOT_FOUND (-5)
#define FDEV_E_BUSY (-6)
#define FDEV_E_TIMEOUT (-7)
#define FDEV_E_OVERFLOW (-8)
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
/* fw-B's MIDI endpoints (builds with FWB; elsewhere they fail): one packet of
 * up to 512 bytes to EP2 OUT, which waits while both of its buffers are full;
 * one packet from EP6 IN. */
int fdev_midi_out(unsigned gen, const uint8_t *p, int n, unsigned timeout_ms);
int fdev_midi_in(unsigned gen, uint8_t *p, int cap, unsigned timeout_ms);
/* The OS's MIDI class driver, which binds to fw-B about 300 ms after each
 * enumeration: whether it holds interface 0 (AudioControl) or 1
 * (MIDIStreaming); a detach of one interface; and an attach, which probes as
 * the real one does: from interface 0 it binds that and takes interface 1 if
 * midi_free, and nothing binds interface 1 by itself. */
int fdev_kdriver(unsigned gen, int iface);
int fdev_kdriver_detach(unsigned gen, int iface);
int fdev_kdriver_attach(unsigned gen, int iface, int midi_free);
unsigned fdev_kdriver_took(void); /* IN packets the class driver read while it held interface 1 */
void fdev_no_class_driver(void);  /* before fdev_start: an OS with no MIDI class driver, which never binds */
/* The boot EEPROM's 8 KB, as the EE image dumps them: the bench writes them
 * to a file to have a backup to load from (the safe-mode test). After
 * fdev_start. */
void fdev_u101(uint8_t out[0x2000]);
/* Before fdev_start: the core's own device (what the bus shows while RENUM is
 * 0) has Cypress's IDs 04b4:8613 instead of the EEPROM header's. */
void fdev_core_cypress_ids(void);
/* JP2's cap: on (1, as built) or off (0). It counts at the next power-up
 * (fdev_start, or the plug-in after fdev_replug), as on the board: with it
 * off the core does not see U101 and presents Cypress's bare 04b4:8613, its
 * 8051 held in reset over RAM with no firmware in it (notes 10.26). */
void fdev_jumper(int on);
/* Before fdev_start: the cap also carries the I2C bus's pull-up, so with it
 * off the PSoCs do not answer either (the other reading of notes 10.26). */
void fdev_bus_needs_cap(void);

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
