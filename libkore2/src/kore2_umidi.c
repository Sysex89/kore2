/* MIDI bytes to and from USB-MIDI events (USB MIDI 1.0, chapter 4). Pure. */
#include "kore2_midi.h"

/* Code Index Numbers (table 4-1) */
enum {
    CIN_SYSCOM_2 = 0x2,
    CIN_SYSCOM_3 = 0x3,
    CIN_SYSEX_START = 0x4, /* SysEx starts or continues: 3 bytes */
    CIN_SYSEX_END_1 = 0x5, /* SysEx ends with 1 byte, or a 1-byte system common message */
    CIN_SINGLE_BYTE = 0xF, /* real time */
};

/* MIDI bytes in an event, by CIN. */
static const uint8_t cin_len[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1};

typedef struct {
    uint8_t *out;
    size_t max, n;
    uint8_t head; /* the cable, in the high nibble */
} sink;

static int put(sink *s, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    if (s->n == s->max)
        return 0;
    uint8_t *e = s->out + 4 * s->n++;
    e[0] = (uint8_t)(s->head | cin);
    e[1] = b1;
    e[2] = b2;
    e[3] = b3;
    return 1;
}

int k2m_pack(int cable, const uint8_t *midi, size_t n, uint8_t *events, size_t max_events)
{
    sink s = {events, max_events, 0, (uint8_t)((cable & 0x0F) << 4)};
    uint8_t msg[3]; /* the open message's bytes, or SysEx bytes not yet sent */
    int have = 0;   /* bytes in msg[] */
    int need = 0;   /* data bytes the status in msg[0] takes; 0 = no such status */
    int done = 0;   /* a message has been completed under that status (running status may follow) */
    int sysex = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = midi[i];
        if (b >= 0xF8) { /* real time: anywhere, and changes nothing */
            if (!put(&s, CIN_SINGLE_BYTE, b, 0, 0))
                return K2M_E_SPACE;
            continue;
        }
        if (b & 0x80) {
            if (sysex) {
                if (b != 0xF7)
                    return K2M_E_BAD; /* a SysEx cut short */
                msg[have++] = 0xF7;
                if (!put(&s, (uint8_t)(CIN_SYSEX_START + have), msg[0], have > 1 ? msg[1] : 0, have > 2 ? msg[2] : 0))
                    return K2M_E_SPACE;
                sysex = have = 0;
                continue;
            }
            if (need && (have > 1 || !done))
                return K2M_E_BAD; /* a status byte inside a message */
            msg[0] = b;
            have = 1;
            done = 0;
            if (b < 0xF0)
                need = (b & 0xE0) == 0xC0 ? 1 : 2; /* Cn and Dn take one data byte */
            else {
                need = 0;
                if (b == 0xF0)
                    sysex = 1;
                else if (b == 0xF1 || b == 0xF3)
                    need = 1;
                else if (b == 0xF2)
                    need = 2;
                else { /* F6, the undefined F4 and F5, a lone F7 */
                    if (!put(&s, CIN_SYSEX_END_1, b, 0, 0))
                        return K2M_E_SPACE;
                    have = 0;
                }
            }
            continue;
        }
        if (sysex) {
            msg[have++] = b;
            if (have == 3) {
                if (!put(&s, CIN_SYSEX_START, msg[0], msg[1], msg[2]))
                    return K2M_E_SPACE;
                have = 0;
            }
            continue;
        }
        if (!need)
            return K2M_E_BAD; /* a data byte with no status to belong to */
        msg[have++] = b;
        if (have > need) {
            if (msg[0] < 0xF0) {
                if (!put(&s, msg[0] >> 4, msg[0], msg[1], need == 2 ? msg[2] : 0))
                    return K2M_E_SPACE;
                have = 1; /* running status */
                done = 1;
            } else {
                if (!put(&s, need == 1 ? CIN_SYSCOM_2 : CIN_SYSCOM_3, msg[0], msg[1], need == 2 ? msg[2] : 0))
                    return K2M_E_SPACE;
                need = have = 0;
            }
        }
    }
    if (sysex || (need && (have > 1 || !done)))
        return K2M_E_BAD; /* the bytes end inside a message */
    return (int)s.n;
}

int k2m_unpack(const uint8_t ev[4], uint8_t out[3])
{
    int n = cin_len[ev[0] & 0x0F];
    for (int i = 0; i < n; i++)
        out[i] = ev[1 + i];
    return n;
}
