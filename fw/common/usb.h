/*
 * USB device side for fw-A: renumeration and the standard EP0 requests (USB 2.0
 * chapter 9), polled from the main loop. No interrupts. The descriptors come
 * from desc.c. Vendor and class requests are stalled; 0xA0 never gets here
 * because the FX2 core answers it itself (FIRMWARE_NOTES 10.7, 10.8).
 */
#ifndef FWA_USB_H
#define FWA_USB_H

#include <stdint.h>

/* Drop off the bus, take over EP0 (RENUM), wait, reconnect. The host then
 * enumerates this firmware's descriptors. */
void usb_renumerate(void);

/* Handles at most one pending bus reset and one SETUP packet. Returns 1 if a
 * SETUP packet was handled (SETUPDAT still holds it), else 0. */
uint8_t usb_poll(void);

/* State the host has set, and counters for the debug block. */
extern uint8_t usb_config;     /* 0 = addressed, 1 = configured */
extern uint8_t usb_alt;        /* interface 0's alternate setting */
extern uint8_t usb_last_stall; /* 1 if the last SETUP was stalled */
extern uint8_t usb_resets;     /* bus resets seen */

/* Supplied by the image: milliseconds of busy wait (delay.c on the device). */
void delay_ms(uint16_t ms);

#endif
