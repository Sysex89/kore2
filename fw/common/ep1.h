/*
 * EP1, the caiaq command channel (FIRMWARE_NOTES 4.2), polled from the main
 * loop as stock does. The host sends a command in EP1 OUT; the reply, if any,
 * goes back in EP1 IN with the command byte echoed in byte 0.
 */
#ifndef FWA_EP1_H
#define FWA_EP1_H

#include <stdint.h>

/* Both EP1 endpoints bulk with 64-byte buffers, and EP1 OUT armed. */
void ep1_init(void);

/* Handles at most one command, and only when both EP1 buffers are free (the
 * previous reply was taken, a command is waiting). Returns 1 if it did. With
 * FWA_INPUTS (M3 on) it may send an input report instead and return 2. */
uint8_t ep1_poll(void);

/* AUTO_MSG (0b): which unsolicited reports the host allows (IO, analog,
 * encoders). Stored as stock does; M2 sends no reports, M3 on does. */
extern uint8_t ep1_auto_io, ep1_auto_analog, ep1_auto_erp;

/* The command ep1_poll just handled, for the debug block: the OUT byte count,
 * then the packet's first three bytes. */
extern uint8_t ep1_last[4];
extern uint8_t ep1_last_reply; /* reply length sent for it, 0 = none */

#endif
