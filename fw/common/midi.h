/*
 * MIDI (M6, FWA_MIDI): stock v8's UART path (dump 0x0D0E..0x0E58, the report
 * at 0x071C, commands 06 at 0x093D and 07 at 0x094E; FIRMWARE_NOTES 10.21).
 *
 * UART0 in mode 1 at 31,250 baud, timer 2 making both baud rates; its
 * interrupt at high priority puts each received byte in a 200-byte ring. The
 * firmware does no MIDI parsing, as stock: running status and framing are the
 * host's. One port, port 0.
 *
 *   - Received bytes go to the host in report 06 (06 <port 0> <n> <n bytes>,
 *     at most 61), sent before any input report whenever the ring holds a
 *     byte and EP1 IN is free; MIDI reports need no AUTO_MSG flag.
 *   - Command 06 replies with the same report, its port byte echoed.
 *   - Command 07 (07 <port> <n> <n bytes>) sends the bytes on port 0, one at a
 *     time, waiting for each to leave; it replies 07 <port> <count sent>, and
 *     0 for any other port.
 *
 * Three changes from stock, each where stock would lose data or hang:
 *   - 07 stops at the packet's end (61 bytes); stock reads on past the OUT
 *     buffer if n says so (the same change as 08's, M5).
 *   - A full ring drops the new byte and counts it; stock writes over unread
 *     bytes, and once its write index passes the read index the ring looks
 *     empty, losing everything in it.
 *   - The wait for a byte to leave gives up after about 2 ms (a byte takes
 *     320 us) and counts it; stock waits for ever, so a UART that never
 *     interrupted would hang the whole firmware.
 */
#ifndef FWA_MIDI_H
#define FWA_MIDI_H

#include <stdint.h>
#include "fx2regs.h" /* __xdata and __interrupt in the host build */

#ifndef FWA_INPUTS
#error "FWA_MIDI needs FWA_INPUTS (ep1.c's report path)"
#endif

#define MIDI_RING 200   /* stock's size */
#define MIDI_REPORT_MAX 61 /* bytes in one 06: a 64-byte packet less the header */

/* For the debug block (fw/common/debug.h). */
extern volatile __xdata uint8_t midi_w; /* the ring's write index, the ISR's */
extern __xdata uint8_t midi_r;          /* its read index, the main loop's */
extern volatile __xdata uint16_t midi_rx_bytes;
extern volatile __xdata uint8_t midi_rx_dropped; /* ring full; stops at 255 */
extern __xdata uint16_t midi_tx_bytes, midi_reports;
extern __xdata uint8_t midi_tx_timeouts; /* stops at 255 */

void midi_init(void);

/* A received byte is waiting (the ISR's index differs from ours). */
#define midi_pending() (midi_w != midi_r)

/* Sends report 06 with up to 61 waiting bytes and arms EP1 IN (the caller has
 * checked it is free). Returns its length, 3 + n. */
uint8_t midi_report(uint8_t port);

/* Command 07, from the OUT packet; returns the reply length (3). */
uint8_t midi_cmd_write(void);

void midi_isr(void) __interrupt(4);

#endif
