/*
 * fw-B's debug block: a fixed layout at 0x3E00, above the linker's XDATA, so
 * SDCC's startup does not clear it and `boots` counts restarts. Read it with
 * an 0xA0 peek (tools/kore2_load peek 0x3e00 0x80), which holds the 8051 and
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
 * From layout 2 (B1) on, the DIN port (din.c writes it; zero in B0):
 *   0x60  din_rx_bytes   u16, bytes received on DIN IN
 *   0x62  din_rx_events  u16, events made from them, sent to the host on cable 1
 *   0x64  din_tx_bytes   u16, bytes sent on DIN OUT
 *   0x66  din_tx_events  u16, the host's cable 1 events taken for DIN OUT
 *   0x68  din_tx_waits   u16, times an event waited for room in the send ring
 *   0x6A  din_rx_dropped receive ring full, byte lost (stops at 255)
 *   0x6B  din_rx_stray   data bytes with no status before them, dropped (255)
 *   0x6C  din_rx_cut     SysExes ended by a status byte instead of F7 (255)
 *   0x6D  din_framing    bytes received with a stop bit of 0 (255)
 *   0x6E  din_rx_peak    most bytes ever waiting in the receive ring
 *   0x6F  no_port        the host's events for a cable with no port (255)
 *   0x70  din_rx_last    the last 8 bytes received; slot din_rx_bytes & 7 is next
 *   0x78  din_tx_last    the last 8 bytes sent; slot din_tx_bytes & 7 is next
 * From layout 3 (B2) on, the panel's part follows, 0x80..0xCF: panel.h, which
 * also marks the block as layout 3 (B0 and B1 stay layout 2).
 * All u16 little-endian.
 */
#ifndef FWB_DEBUG_H
#define FWB_DEBUG_H

#include <stdint.h>
#include "fx2regs.h"

#define DEBUG_ADDR 0x3E00
#define DEBUG_LEN 0x80
#define DEBUG_VERSION 2

struct fwb_debug {
    char magic[4];
    uint8_t version, boots, flags, resets;
    uint16_t setups, stalls;
    uint8_t ep_resets, ring;
    uint16_t out_packets, out_events, in_packets, in_events, skipped;
    uint8_t stalled[8];
    uint8_t trace[8][8];
    uint16_t din_rx_bytes, din_rx_events, din_tx_bytes, din_tx_events, din_tx_waits;
    uint8_t din_rx_dropped, din_rx_stray, din_rx_cut, din_framing, din_rx_peak, no_port;
    uint8_t din_rx_last[8], din_tx_last[8];
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;

/* The block itself, for debug.c and din.c. */
#define DBG (*(volatile __xdata struct fwb_debug *)FX2_XBUF(DEBUG_ADDR))

/* At the top of main: magic, boots, everything else zeroed. */
void debug_boot(char milestone);
/* After usb_poll() handled a SETUP. */
void debug_setup(void);
/* Once per main-loop pass: flags and counters. */
void debug_state(void);

#endif
