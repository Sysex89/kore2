/*
 * kore2_midi: host side of fw-B (firmware/), the KORE 2 as a USB-MIDI 1.0 class
 * device on 1209:0001 (pid.codes' test ID, so only with bcdDevice 0xB0nn).
 *
 * Three parts:
 *   kore2_umidi.c  MIDI bytes to and from 4-byte USB-MIDI events (USB MIDI
 *                  1.0, chapter 4). Pure, no USB, unit-tested.
 *   kore2_map.c    fw-B's map: which controller each control sends on the
 *                  Controls port (0.9.0; buttons as CCs 0.11.0). Pure, unit-tested.
 *   kore2_midi.c   libusb: takes the MIDIStreaming interface from the OS's
 *                  class driver, and moves events on EP2 OUT and EP6 IN.
 *
 * This is the firmware bench's way to the device (kore2view): it needs no
 * ALSA, CoreMIDI or WinMM, sees every event and packet as it is, and says
 * whether the OS's class driver had bound. It takes the device away from that
 * driver while it is open, so no other MIDI program sees the KORE 2 meanwhile;
 * k2m_close() hands it back. A program that only wants MIDI from the KORE 2
 * should use the OS's MIDI API: that is what class compliance is for, and on
 * Windows libusb cannot open a device the class driver holds at all.
 *
 * The two ports (firmware/common/desc.h): cable 0 "Controls" (the panel), cable 1
 * "MIDI DIN" (the 5-pin jacks).
 */
#ifndef KORE2_MIDI_H
#define KORE2_MIDI_H

#include <stddef.h>
#include <stdint.h>
#include "kore2.h" /* k2_event, for the map */

#ifdef __cplusplus
extern "C" {
#endif

#define K2M_VID 0x1209
#define K2M_PID 0x0001
#define K2M_CABLE_CONTROLS 0
#define K2M_CABLE_DIN 1

/* ---- events (kore2_umidi.c, pure) ---- */

/* An event is 4 bytes: byte 0 = cable number (high nibble) and Code Index
 * Number (low nibble), bytes 1..3 = MIDI bytes, zero-padded. */
#define K2M_CABLE(ev) ((ev)[0] >> 4)
#define K2M_CIN(ev) ((ev)[0] & 0x0F)

#define K2M_E_BAD (-1)   /* the bytes are not whole MIDI messages */
#define K2M_E_SPACE (-2) /* more events than the buffer holds */

/* Packs MIDI bytes into events for one cable (0..15). The bytes must be whole
 * messages: channel messages (running status allowed), system common, SysEx
 * from F0 to F7 (3 bytes per event), real-time bytes anywhere. Returns the
 * number of events written to events[] (4 bytes each), K2M_E_SPACE if they do
 * not fit in max_events, or K2M_E_BAD for a data byte with no status before
 * it, a message cut short by a status byte or by the end, or a SysEx with no
 * F7. The undefined F4 and F5, and an F7 outside a SysEx, go as one-byte
 * events, as fw-B's own parser sends them (firmware/common/din.c). */
int k2m_pack(int cable, const uint8_t *midi, size_t n, uint8_t *events, size_t max_events);

/* The MIDI bytes one event carries, into out: 1 to 3, or 0 for the reserved
 * CINs 0 and 1 (hosts may pad a packet with zeros). */
int k2m_unpack(const uint8_t ev[4], uint8_t out[3]);

/* ---- fw-B's map (kore2_map.c, pure) ----
 *
 * What each control sends on the Controls port (cable 0), all on MIDI channel
 * 1. The firmware holds the same numbers (firmware/common/map.c), and
 * firmware/tests/test_panel.c fails if the two differ.
 *
 *   Knob 1..8 turned     CC 16..23, relative: 64 + steps, clockwise above 64
 *                        ("binary offset"; 400 steps a decode turn, at most
 *                        63 a message)
 *   Knob 1..8 touched    CC 24..31: 127 on touch, 0 on release
 *   Wheel                CC 15, relative: 65 one click right, 63 one left
 *   Buttons              a controller each (k2m_cc_button): 127 when
 *                        pressed, 0 when released (0.11.0; notes until then)
 *   FS 1, FS 2           CC 64, CC 66: the jack's raw reading, 0..127
 *   PEDAL 1, PEDAL 2     CC 11, CC 4: likewise
 *
 * The rear jacks are raw: which is which, their range and their polarity are
 * not measured yet (OPEN_QUESTIONS C6).
 *
 * The buttons send controllers, not notes, so that a DAW that takes the
 * Controls port as a keyboard does not play sounds when a button is pressed.
 * Their numbers are MIDI's undefined controllers 102..119 and 85..88, so no
 * button moves a synth's volume, sustain or modulation unmapped.
 *
 * From B3 on, the host sets an LED by sending the controller its control
 * sends back on the Controls port, channel 1 (k2m_led_cc; value 0..127 is
 * brightness value / 2): a button's or softkey's CC for its LED, a knob's
 * turn CC (16..23) for its ring, the wheel's CC 15 for its LED (25), and
 * K2M_CC_BACKLIGHT for the LCD backlight (30). Until the host has set an LED
 * it follows its own control (lit while held or touched; the wheel's LED and
 * the backlight lit), and from then on the host's value, until the firmware
 * restarts (firmware/MILESTONES.md B3). */
#define K2M_CHANNEL 0   /* channel 1 */
#define K2M_CC_KNOB 16  /* + knob 0..7 */
#define K2M_CC_TOUCH 24 /* + knob 0..7 */
#define K2M_CC_WHEEL 15
#define K2M_REL_ZERO 64 /* a relative CC's "no change" */
#define K2M_REL_MAX 63  /* the most steps one relative CC carries */
#define K2M_CC_NONE 0xFF
#define K2M_CC_BACKLIGHT 89 /* B3: LED 30, the LCD backlight; no control sends it */

/* The controller for each IO bit 0..23 (kore2.h, K2_EV_BUTTON), K2M_CC_NONE
 * for the two bits with no button behind them (1 and 7). Softkeys S1..S8 are
 * 102 to 109, then Control, Sound, F1, F2, Enter, Esc, Up, Down, Left, Right
 * are 110 to 119, and Stop, Play, Rec, Listen are 85 to 88. */
extern const uint8_t k2m_cc_button[24];
/* The printed name of each IO bit's button, NULL for bits 1 and 7. */
extern const char *const k2m_button_name[24];
/* The controller for each analog input 0..3 (FS 1, FS 2, PEDAL 1, PEDAL 2). */
extern const uint8_t k2m_cc_analog[4];

/* The IO bit whose button sends controller cc, or -1. */
int k2m_button_bit(int cc);

/* B3: the controller that sets each LED 0..31 (kore2.h's LED numbers), and
 * the LED a controller sets, or -1. */
extern const uint8_t k2m_led_cc[K2_NUM_LEDS];
int k2m_cc_led(int cc);
/* The event that sets LED led to brightness 0..63 (clamped): CC value
 * 2 * value, 63 as 127. Returns 1, or 0 for an LED out of range. */
int k2m_led_make(int led, int value, uint8_t ev[4]);

/* Turns one event from the Controls port into the libkore2 event the same
 * control gives under the stock firmware: 1 with *out filled, or 0 if the
 * event is not a control's message (another cable or channel, a note, a
 * controller the map does not use, a relative CC of 64). An analog value
 * 0..127 is scaled to the 12 bits K2_EV_ANALOG carries. */
int k2m_map_event(const uint8_t ev[4], k2_event *out);

/* The event fw-B sends for a control change: the inverse of k2m_map_event,
 * for tests and the bench. Knob and wheel values are steps, clamped to
 * +-K2M_REL_MAX; an analog value is 0..4095. Returns 1, or 0 if the control
 * sends nothing (a bit with no button, zero steps). */
int k2m_map_make(const k2_event *in, uint8_t ev[4]);

/* ---- fw-B's display (B4, kore2_map.c, pure) ----
 *
 * SysEx on the Controls port: F0 7D 4B 32 <cmd> <args> F7 (firmware/common/
 * screen.h has the protocol). Each builder writes the whole message, F0 to
 * F7, into out (cap bytes) and returns its length, or -1 if it does not fit
 * or an argument is out of range. Send it with k2m_pack on cable 0. */
#define K2M_LCD_PIXELS 0x01
#define K2M_LCD_TEXT 0x02
#define K2M_LCD_CLEAR 0x03
#define K2M_LCD_CONTRAST 0x04
#define K2M_LCD_LOCAL 0x05 /* the display back to the firmware's own view */
#define K2M_LCD_LEDS 0x06  /* every LED back to the panel */
#define K2M_LCD_PAGE_SYSEX 155 /* a whole page: F0 and 4 header bytes, 2 arguments, 147 packed, F7 */

/* n (0..128) pixel columns of page 0..7 from column x 0..127: bit 0 the
 * page's top row, as kore2.h's LCD frame buffer has them. */
int k2m_lcd_pixels(int page, int x, const uint8_t *cols, int n, uint8_t *out, size_t cap);
/* Text in the firmware's 5x7 font at page 0..7, column x (big: 12 columns a
 * character over two pages, page 0..6). Printable ASCII; the firmware shows
 * lower case as upper case. */
int k2m_lcd_text(int page, int x, int big, const char *s, uint8_t *out, size_t cap);
/* K2M_LCD_CLEAR, K2M_LCD_LOCAL and K2M_LCD_LEDS (arg ignored), or
 * K2M_LCD_CONTRAST with arg 0..63. */
int k2m_lcd_cmd(int cmd, int arg, uint8_t *out, size_t cap);

/* ---- the device (kore2_midi.c, libusb) ---- */

typedef struct k2m_dev k2m_dev;

typedef struct {
    uint16_t vid, pid, bcd_device;
    uint8_t bus, address;
    /* Whether a driver of the OS held each interface when it was opened
     * (0 = AudioControl, 1 = MIDIStreaming): 1 yes, 0 no, -1 if the OS does
     * not say (Windows). */
    int driver[2];
} k2m_info;

#define K2M_PACKET_EVENTS 128 /* a 512-byte packet; fw-B sends at most 16 per packet */

/* Opens fw-B's device and claims its MIDIStreaming interface. A class driver
 * of the OS is detached first, from both interfaces (on Linux snd-usb-audio
 * binds the AudioControl interface and holds the other through it, so taking
 * only the second would leave a sound card with dead ports behind).
 * NULL with a reason in *err. */
k2m_dev *k2m_open(k2m_info *info, const char **err);
/* Releases the interface and asks the OS to bind its driver again. */
void k2m_close(k2m_dev *d);

/* Sends n events. Returns how many the device took: n, or fewer if it stopped
 * taking them for timeout_ms (fw-B holds events for the DIN port back while
 * its send ring is full, 3,125 bytes a second); or a negative libusb error if
 * none went. One thread at a time. */
int k2m_send(k2m_dev *d, const uint8_t *events, size_t n, unsigned timeout_ms);
/* Reads the events of the device's next packet into events[], which should
 * hold K2M_PACKET_EVENTS. Returns the count, 0 on timeout, or a negative
 * libusb error. One thread at a time; it may be a different thread from the
 * sender's. */
int k2m_recv(k2m_dev *d, uint8_t *events, size_t max_events, unsigned timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
