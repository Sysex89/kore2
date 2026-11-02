#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "usb.h"

struct fwa_debug {
    uint8_t magic[4];
    uint8_t boots;
    uint8_t flags;
    uint8_t config, alt;
    uint16_t setups, stalls;
    uint8_t resets, ring, ep1_ring, version;
    uint8_t trace[16][8];
    uint16_t stalled;
    uint16_t ep1_cmds, ep1_replies;
    uint8_t auto_io, auto_analog, auto_erp, zero;
    uint8_t ep1_trace[8][4];
};

/* SDCC lays structs out without padding, so the offsets in debug.h hold. */
__xdata __at(DEBUG_ADDR) volatile struct fwa_debug dbg;

#define FLAG_HS 0x01
#define FLAG_CONFIGURED 0x02
#define FLAG_RECONNECTED 0x04

void debug_boot(char milestone)
{
    uint8_t i, j;
    if (dbg.magic[0] == 'K' && dbg.magic[1] == '2' && dbg.magic[2] == 'M' && dbg.magic[3] == milestone)
        dbg.boots++;
    else {
        dbg.magic[0] = 'K';
        dbg.magic[1] = '2';
        dbg.magic[2] = 'M';
        dbg.magic[3] = milestone;
        dbg.boots = 1;
    }
    dbg.flags = 0;
    dbg.config = 0;
    dbg.alt = 0;
    dbg.setups = 0;
    dbg.stalls = 0;
    dbg.resets = 0;
    dbg.ring = 0;
    dbg.ep1_ring = 0;
    dbg.version = 2;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 8; j++)
            dbg.trace[i][j] = 0;
    dbg.stalled = 0;
    dbg.ep1_cmds = 0;
    dbg.ep1_replies = 0;
    dbg.auto_io = 0;
    dbg.auto_analog = 0;
    dbg.auto_erp = 0;
    dbg.zero = 0;
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++)
            dbg.ep1_trace[i][j] = 0;
}

void debug_setup(void)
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

void debug_ep1(void)
{
    uint8_t i, slot = dbg.ep1_ring;
    for (i = 0; i < 4; i++)
        dbg.ep1_trace[slot][i] = ep1_last[i];
    dbg.ep1_ring = (slot + 1) & 7;
    dbg.ep1_cmds++;
    if (ep1_last_reply)
        dbg.ep1_replies++;
    dbg.auto_io = ep1_auto_io;
    dbg.auto_analog = ep1_auto_analog;
    dbg.auto_erp = ep1_auto_erp;
}

void debug_state(void)
{
    dbg.config = usb_config;
    dbg.alt = usb_alt;
    dbg.resets = usb_resets;
    dbg.flags = FLAG_RECONNECTED | ((USBCS & USBCS_HSM) ? FLAG_HS : 0) | (usb_config ? FLAG_CONFIGURED : 0);
}
