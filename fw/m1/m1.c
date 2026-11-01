/*
 * M1: USB enumeration (fw/MILESTONES.md). The clone drops off the bus, comes
 * back with stock v8's descriptors (bcdDevice FWA_BCD and a placeholder serial
 * are the visible differences, desc.h) and answers the standard EP0 requests.
 * EP1 is not serviced yet, so the caiaq protocol does not work: a host driver
 * can configure the device and select alt 1, then waits on EP1 forever.
 *
 * Debug block in XDATA, read with a peek (hold, read, release; the release
 * restarts M1, which renumerates again):
 *
 *   0x3E00  "K2M1"
 *   0x3E04  boots          1 on the first run, +1 on each restart
 *   0x3E05  flags          b0 high speed, b1 configured, b2 reconnected
 *   0x3E06  configuration  as set by the host
 *   0x3E07  alt setting
 *   0x3E08  setups (u16 LE)  SETUP packets this boot
 *   0x3E0A  stalls (u16 LE)  of those, stalled
 *   0x3E0C  bus resets this boot
 *   0x3E0D  ring index     next slot of the trace below
 *   0x3E0E  0
 *   0x3E0F  layout version (1)
 *   0x3E10  trace: the last 16 SETUP packets, 8 bytes each, oldest overwritten
 *   0x3E90  stalled mask (u16 LE): bit i set if trace slot i was stalled
 *
 * Everything but magic and boots is cleared on each boot, so a peek shows what
 * happened since the previous restart.
 */
#include "fx2regs.h"
#include "usb.h"

struct m1_debug {
    uint8_t magic[4];
    uint8_t boots;
    uint8_t flags;
    uint8_t config, alt;
    uint16_t setups, stalls;
    uint8_t resets, ring, zero, version;
    uint8_t trace[16][8];
    uint16_t stalled;
};

__xdata __at(0x3E00) volatile struct m1_debug dbg;

#define FLAG_HS 0x01
#define FLAG_CONFIGURED 0x02
#define FLAG_RECONNECTED 0x04

/* Lets a held read of code RAM, or the bench's image scan, identify the image. */
__code const char fw_id[] = "KORE2-FW-A M1 USB enumeration";

static void debug_boot(void)
{
    uint8_t i, j;
    if (dbg.magic[0] == 'K' && dbg.magic[1] == '2' && dbg.magic[2] == 'M' && dbg.magic[3] == '1') {
        dbg.boots++;
    } else {
        dbg.magic[0] = 'K';
        dbg.magic[1] = '2';
        dbg.magic[2] = 'M';
        dbg.magic[3] = '1';
        dbg.boots = 1;
    }
    dbg.flags = 0;
    dbg.config = 0;
    dbg.alt = 0;
    dbg.setups = 0;
    dbg.stalls = 0;
    dbg.resets = 0;
    dbg.ring = 0;
    dbg.zero = 0;
    dbg.version = 1;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 8; j++)
            dbg.trace[i][j] = 0;
    dbg.stalled = 0;
}

static void debug_setup(void)
{
    uint8_t i, slot = dbg.ring;
    for (i = 0; i < 8; i++)
        dbg.trace[slot][i] = SETUPDAT[i];
    if (usb_last_stall) {
        dbg.stalled |= (uint16_t)1 << slot;
        dbg.stalls++;
    } else
        dbg.stalled &= ~((uint16_t)1 << slot);
    dbg.ring = (slot + 1) & 15;
    dbg.setups++;
}

void main(void)
{
    CPUCS = CPUCS_24MHZ_CLKOUT; /* set the clock rather than inherit it; delay_ms counts on 24 MHz */
    debug_boot();
    usb_renumerate();
    dbg.flags = FLAG_RECONNECTED;
    for (;;) {
        if (usb_poll())
            debug_setup();
        dbg.config = usb_config;
        dbg.alt = usb_alt;
        dbg.resets = usb_resets;
        dbg.flags = FLAG_RECONNECTED | ((USBCS & USBCS_HSM) ? FLAG_HS : 0) | (usb_config ? FLAG_CONFIGURED : 0);
    }
}
