#include "debug.h"
#include "fx2regs.h"
#include "umidi.h"
#include "usb.h"

#ifdef FX2_HOST_TEST
_Static_assert(sizeof(struct fwb_debug) == DEBUG_LEN, "the debug block's layout is fixed (debug.h)");
#endif
#define dbg DBG

void debug_boot(char milestone)
{
    uint8_t i;
    if (dbg.magic[0] == 'K' && dbg.magic[1] == '2' && dbg.magic[2] == 'B' && dbg.magic[3] == milestone)
        dbg.boots++;
    else {
        dbg.magic[0] = 'K';
        dbg.magic[1] = '2';
        dbg.magic[2] = 'B';
        dbg.magic[3] = milestone;
        dbg.boots = 1;
    }
    dbg.version = DEBUG_VERSION;
    for (i = 6; i < DEBUG_LEN; i++) /* everything after boots */
        FX2_XBUF(DEBUG_ADDR)[i] = 0;
}

void debug_setup(void)
{
    uint8_t i, r = dbg.ring;
    for (i = 0; i < 8; i++)
        dbg.trace[r][i] = SETUPDAT[i];
    dbg.ring = (uint8_t)((r + 1) & 7);
    dbg.setups++;
    if (usb_last_stall) {
        dbg.stalls++;
        for (i = 0; i < 8; i++)
            dbg.stalled[i] = SETUPDAT[i];
    }
}

void debug_state(void)
{
    dbg.flags = (uint8_t)(((USBCS & USBCS_HSM) ? 1 : 0) | (usb_config ? 2 : 0));
    dbg.resets = usb_resets;
    dbg.ep_resets = usb_ep_resets;
    dbg.out_packets = umidi_out_packets;
    dbg.out_events = umidi_out_events;
    dbg.in_packets = umidi_in_packets;
    dbg.in_events = umidi_in_events;
    dbg.skipped = umidi_skipped;
    dbg.no_port = umidi_no_port;
}
