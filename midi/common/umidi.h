/*
 * The USB-MIDI event stream (USB MIDI 1.0, chapter 4): every message travels
 * as a 4-byte event, byte 0 = cable number (high nibble) and Code Index
 * Number (low nibble), bytes 1..3 = the MIDI bytes, zero-padded.
 *
 * From the host: EP2 OUT packets of up to 512 bytes (high speed), read one
 * event at a time; the buffer goes back to the host when its last event is
 * taken, so a slow consumer makes the host wait (NAK) rather than lose data.
 * An event can be looked at (umidi_peek) and taken later (umidi_next), so a
 * consumer with no room (B1's DIN send ring) leaves it where it is.
 * To the host: events are staged in EP6's buffer and sent as one packet when
 * 16 are there (64 bytes, legal at both speeds) or at umidi_flush().
 */
#ifndef FWB_UMIDI_H
#define FWB_UMIDI_H

#include <stdint.h>

/* The event umidi_get() took. */
extern uint8_t umidi_rx[4];

/* Counters for the debug block. */
extern uint16_t umidi_out_packets, umidi_out_events; /* from the host */
extern uint16_t umidi_in_packets, umidi_in_events;   /* to the host */
extern uint16_t umidi_skipped;                       /* events with CIN 0 or 1 (reserved), dropped */
extern uint8_t umidi_no_port; /* events for a cable with no port, dropped; the main loop counts them */

void umidi_init(void);

/* Copies the next event from the host into umidi_rx without taking it: the
 * same event comes back until umidi_next(). 1 if there is one. Events with a
 * reserved CIN are dropped on the way. */
uint8_t umidi_peek(void);

/* Takes the event umidi_peek() returned (counted in umidi_out_events). Call it
 * in the same main-loop pass, with no usb_poll() in between. */
void umidi_next(void);

/* umidi_peek() and umidi_next() together. 1 if an event was taken. */
uint8_t umidi_get(void);

/* 1 if umidi_put() can take an event now. */
uint8_t umidi_can_put(void);

/* Queues one event for the host. 0 (not queued) if the device is not
 * configured or both of EP6's buffers are still waiting for the host. */
uint8_t umidi_put(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3);

/* Sends the staged events, if any. Once per main-loop pass. */
void umidi_flush(void);

/* Code Index Numbers used by the firmware (USB MIDI 1.0, table 4-1). */
#define CIN_SYSCOM_2 0x2 /* a 2-byte system common message (F1, F3) */
#define CIN_SYSCOM_3 0x3 /* a 3-byte system common message (F2) */
#define CIN_SYSEX_START 0x4 /* SysEx starts or continues: 3 bytes */
#define CIN_SYSEX_END_1 0x5 /* SysEx ends with 1 byte, or a 1-byte system common message */
#define CIN_SYSEX_END_2 0x6
#define CIN_SYSEX_END_3 0x7
#define CIN_NOTE_OFF 0x8
#define CIN_NOTE_ON 0x9
#define CIN_CC 0xB
#define CIN_SINGLE_BYTE 0xF /* one byte: real-time messages */

#endif
