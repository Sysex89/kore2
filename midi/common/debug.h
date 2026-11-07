/*
 * fw-B's debug block: a fixed layout at 0x3E00, above the linker's XDATA, so
 * SDCC's startup does not clear it and `boots` counts restarts. Read it with
 * an 0xA0 peek (tools/kore2_load peek 0x3e00 0x60), which holds the 8051 and
 * releases it, so the image restarts and renumerates.
 *
 *   0x00  magic      "K2B" + the milestone digit
 *   0x04  version    DEBUG_VERSION
 *   0x05  boots      starts since the magic was last written
 *   0x06  flags      b0 high speed, b1 configured
 *   0x07  resets     USB bus resets
 *   0x08  setups     u16, SETUP packets handled
 *   0x0A  stalls     u16, of which stalled
 *   0x0C  ep_resets  MIDI endpoint resets (SET_CONFIGURATION, SET_INTERFACE 1)
 *   0x0D  ring       next slot in trace[]
 *   0x0E  out_packets, 0x10 out_events   u16, from the host (EP2)
 *   0x12  in_packets,  0x14 in_events    u16, to the host (EP6)
 *   0x16  skipped    u16, events with a reserved CIN (0, 1) dropped
 *   0x18  stalled    the last stalled SETUP packet
 *   0x20  trace      the last 8 SETUP packets, oldest at `ring`
 * All u16 little-endian.
 */
#ifndef FWB_DEBUG_H
#define FWB_DEBUG_H

#include <stdint.h>

#define DEBUG_ADDR 0x3E00
#define DEBUG_LEN 0x60
#define DEBUG_VERSION 1

struct fwb_debug {
    char magic[4];
    uint8_t version, boots, flags, resets;
    uint16_t setups, stalls;
    uint8_t ep_resets, ring;
    uint16_t out_packets, out_events, in_packets, in_events, skipped;
    uint8_t stalled[8];
    uint8_t trace[8][8];
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;

/* At the top of main: magic, boots, everything else zeroed. */
void debug_boot(char milestone);
/* After usb_poll() handled a SETUP. */
void debug_setup(void);
/* Once per main-loop pass: flags and counters. */
void debug_state(void);

#endif
