#include "umidi.h"
#include "desc.h"
#include "fx2regs.h"
#include "usb.h"

uint8_t umidi_rx[4];
uint16_t umidi_out_packets, umidi_out_events, umidi_in_packets, umidi_in_events, umidi_skipped;
uint8_t umidi_no_port;

static uint16_t out_len; /* bytes in the EP2 packet being read; 0 = none taken */
static uint16_t out_pos; /* the next event's offset in it */
static uint8_t in_n;     /* bytes staged in EP6FIFOBUF */

void umidi_init(void)
{
    out_len = 0;
    out_pos = 0;
    in_n = 0;
}

/* After an endpoint reset the FIFOs are empty and EP2 is re-armed: whatever
 * was half read or staged is gone. */
static void fresh(void)
{
    if (usb_ep_fresh) {
        usb_ep_fresh = 0;
        umidi_init();
    }
}

/* Moves past the event at out_pos; the buffer goes back to the host after its
 * last whole event. */
static void advance(void)
{
    out_pos += 4;
    if (out_pos + 4 > out_len) {
        out_len = 0;
        EP2_REARM();
    }
}

uint8_t umidi_peek(void)
{
    volatile __xdata uint8_t *p;
    fresh();
    if (!usb_config)
        return 0;
    for (;;) {
        if (!out_len) {
            if (EP2CS & EPCS_EMPTY)
                return 0;
            out_len = (uint16_t)EP2BCH << 8 | EP2BCL;
            out_pos = 0;
            umidi_out_packets++;
            if (out_len < 4) { /* a zero-length (or broken) packet: nothing to read */
                out_len = 0;
                EP2_REARM();
                continue;
            }
        }
        p = EP2FIFOBUF + out_pos;
        umidi_rx[0] = p[0];
        umidi_rx[1] = p[1];
        umidi_rx[2] = p[2];
        umidi_rx[3] = p[3];
        if ((umidi_rx[0] & 0x0F) >= 2)
            return 1;
        umidi_skipped++; /* CIN 0 and 1 are reserved; hosts may pad with zeros */
        advance();
    }
}

void umidi_next(void)
{
    if (!out_len)
        return;
    umidi_out_events++;
    advance();
}

uint8_t umidi_get(void)
{
    if (!umidi_peek())
        return 0;
    umidi_next();
    return 1;
}

uint8_t umidi_can_put(void)
{
    fresh();
    return usb_config && (in_n || !(EP6CS & EPCS_FULL));
}

uint8_t umidi_put(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3)
{
    volatile __xdata uint8_t *p;
    if (!umidi_can_put())
        return 0;
    p = EP6FIFOBUF + in_n;
    p[0] = b0;
    p[1] = b1;
    p[2] = b2;
    p[3] = b3;
    in_n += 4;
    umidi_in_events++;
    if (in_n == MIDI_IN_PACKET_MAX)
        umidi_flush();
    return 1;
}

void umidi_flush(void)
{
    fresh();
    if (!in_n)
        return;
    EP6_COMMIT(in_n);
    in_n = 0;
    umidi_in_packets++;
}
