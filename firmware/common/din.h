/*
 * The 5-pin MIDI jacks (B1): port 2, "MIDI DIN", cable 1.
 *
 * The UART is fw-A's (fw/common/midi.c at adf55b4, which passed on the unit
 * with a cable from MIDI OUT to MIDI IN, FIRMWARE_NOTES 10.22): UART0 in mode
 * 1 at 31,250 baud, timer 2 making both baud rates, its interrupt at high
 * priority. What is new here:
 *
 *   DIN IN   the ISR puts each byte in a 256-byte ring; the main loop runs
 *            them through a parser that makes USB-MIDI events (running
 *            status, SysEx in 3-byte chunks, real-time bytes anywhere, even
 *            inside another message) and queues them for the host on cable 1.
 *            When EP6 has no room the bytes wait in the ring; a full ring
 *            drops the newest byte and counts it.
 *   DIN OUT  the host's cable 1 events become bytes in a 128-byte send ring,
 *            which the ISR empties one byte per TI. An event is taken from
 *            EP2 only when all its bytes fit, so a fast host waits (EP2 is
 *            not given back) instead of losing data. Every message goes out
 *            with its status byte: no running status on the way out.
 *
 * What changes on the way through: out, nothing (the bytes of each event, as
 * the host wrote them). In, every message reaches the host whole, with its
 * status byte even where the wire used running status; a real-time byte that
 * came inside a message reaches the host before that message; data bytes with
 * no status before them are dropped (din_rx_stray); and a SysEx that a status
 * byte cut short ends with the bytes it had, without an F7 (din_rx_cut).
 */
#ifndef FWB_DIN_H
#define FWB_DIN_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata and __interrupt in the host build */

#define DIN_RX_RING 256 /* uint8_t indices wrap by themselves */
#define DIN_TX_RING 128 /* a power of two: indices are masked */
#define DIN_IN_PER_PASS 32 /* bytes parsed per main-loop pass, so DIN IN cannot hold up EP0 */

/* For the debug block (din_debug) and the tests. u16 counters wrap; u8 ones
 * stop at 255. */
extern volatile __xdata uint16_t din_rx_bytes, din_tx_bytes; /* the ISR's */
extern volatile __xdata uint8_t din_rx_dropped, din_framing;
extern __xdata uint16_t din_rx_events, din_tx_events, din_tx_waits;
extern __xdata uint8_t din_rx_stray, din_rx_cut, din_rx_peak;

/* The events din_parse() made from its last byte (at most 2), each with
 * cable 1 in its first byte. */
extern __xdata uint8_t din_ev[2][4];

/* The UART, the rings and the parser; turns interrupts on (EA). */
void din_init(void);

/* One byte from DIN IN through the parser; returns the number of events it
 * completed into din_ev (0..2: two when a status byte cuts a SysEx short and
 * itself makes a 1-byte message). The main loop calls it through
 * din_in_poll(); the tests call it directly. */
uint8_t din_parse(uint8_t b);

/* Moves received bytes through the parser and their events to the host
 * (umidi_put), up to DIN_IN_PER_PASS bytes, stopping when EP6 has no room.
 * While the device is not configured, received bytes are thrown away. */
void din_in_poll(void);

/* umidi_rx, an event from the host on cable 1, into the send ring. 1 if it
 * was taken; 0 if its bytes do not fit yet (counted in din_tx_waits), and the
 * caller leaves the event in EP2 for a later pass. */
uint8_t din_send(void);

/* Copies the counters and the last bytes each way into the debug block. */
void din_debug(void);

/* The UART interrupt: TI sends the next byte of the send ring, RI puts the
 * received byte in the receive ring. Declared here so that the file holding
 * main() sees it, which SDCC needs to fill the vector. */
void din_isr(void) __interrupt(4);

#endif
