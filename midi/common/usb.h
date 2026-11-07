/*
 * USB device side for fw-B: renumeration, the standard EP0 requests (USB 2.0
 * chapter 9) and the setup of the MIDI endpoints EP2 OUT and EP6 IN, polled
 * from the main loop. No interrupts. Copied from fw-A's fw/common/usb.c at
 * adf55b4 (EP0 as tested on the unit from M1 to M6), with fw-B's two
 * interfaces and endpoints in place of fw-A's one interface and EP1. The
 * descriptors come from desc.c. Vendor and class requests are stalled (the
 * MIDI class defines none that a device without elements must answer); 0xA0
 * never gets here because the FX2 core answers it itself (FIRMWARE_NOTES 10.7).
 */
#ifndef FWB_USB_H
#define FWB_USB_H

#include <stdint.h>

/* Drop off the bus, take over EP0 (RENUM), wait, reconnect. The host then
 * enumerates this firmware's descriptors. */
void usb_renumerate(void);

/* Configures EP2 and EP6 (and turns EP1, EP4 and EP8 off). Once, at boot,
 * before the host can configure the device. */
void usb_ep_init(void);

/* Handles at most one pending bus reset and one SETUP packet. Returns 1 if a
 * SETUP packet was handled (SETUPDAT still holds it), else 0. */
uint8_t usb_poll(void);

/* State the host has set, and counters for the debug block. */
extern uint8_t usb_config;     /* 0 = addressed, 1 = configured */
extern uint8_t usb_last_stall; /* 1 if the last SETUP was stalled */
extern uint8_t usb_resets;     /* bus resets seen */
/* Set to 1 each time the MIDI endpoints start fresh (SET_CONFIGURATION 1,
 * SET_INTERFACE on interface 1): their FIFOs emptied, data toggles reset, EP2
 * armed. The stream code (umidi.c) drops what it held and clears it. */
extern uint8_t usb_ep_fresh;
extern uint8_t usb_ep_resets; /* how many times (debug block) */

/* Supplied by the image: milliseconds of busy wait (delay.c on the device). */
void delay_ms(uint16_t ms);

#endif
