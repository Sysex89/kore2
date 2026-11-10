/* Unit tests for the USB-MIDI event packing (kore2_umidi.c). No device, no libusb. */
#include "kore2_midi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Packs bytes on a cable and compares with the expected events. */
static int packs(int cable, const uint8_t *midi, size_t n, const uint8_t *want, int n_want)
{
    uint8_t ev[4 * 64];
    int k = k2m_pack(cable, midi, n, ev, 64);
    return k == n_want && (k <= 0 || !memcmp(ev, want, 4 * (size_t)k));
}
#define PACKS(cable, midi, want) packs(cable, midi, sizeof midi, want, (int)(sizeof want / 4))

/* Events back to bytes. */
static size_t unpack_all(const uint8_t *ev, int n, uint8_t *out)
{
    size_t k = 0;
    for (int i = 0; i < n; i++)
        k += (size_t)k2m_unpack(ev + 4 * i, out + k);
    return k;
}

/* One random whole message appended to out; with_status: channel messages
 * always carry their status (so the bytes survive a round trip unchanged). */
static size_t random_message(uint8_t *out)
{
    size_t n = 0;
    int kind = rand() % 10;
    if (kind < 6) { /* channel message */
        uint8_t st = (uint8_t)(0x80 + (rand() % 7) * 16 + rand() % 16);
        out[n++] = st;
        out[n++] = (uint8_t)(rand() & 0x7F);
        if ((st & 0xE0) != 0xC0)
            out[n++] = (uint8_t)(rand() & 0x7F);
    } else if (kind < 8) { /* SysEx of 0..40 data bytes */
        int len = rand() % 41;
        out[n++] = 0xF0;
        for (int i = 0; i < len; i++)
            out[n++] = (uint8_t)(rand() & 0x7F);
        out[n++] = 0xF7;
    } else if (kind == 8) { /* system common */
        static const uint8_t st[] = {0xF1, 0xF2, 0xF3, 0xF6};
        uint8_t s = st[rand() % 4];
        out[n++] = s;
        if (s != 0xF6)
            out[n++] = (uint8_t)(rand() & 0x7F);
        if (s == 0xF2)
            out[n++] = (uint8_t)(rand() & 0x7F);
    } else /* real time */
        out[n++] = (uint8_t)(0xF8 + rand() % 8);
    return n;
}

int main(void)
{
    /* ---- channel messages: CIN = the status's high nibble ---- */
    {
        const uint8_t on[] = {0x90, 0x3C, 0x7F}, ev_on[] = {0x09, 0x90, 0x3C, 0x7F};
        CHECK(PACKS(0, on, ev_on));
        const uint8_t ev_on1[] = {0x19, 0x90, 0x3C, 0x7F};
        CHECK(PACKS(1, on, ev_on1));
        const uint8_t ev_on15[] = {0xF9, 0x90, 0x3C, 0x7F};
        CHECK(PACKS(15, on, ev_on15));
        const uint8_t off[] = {0x83, 0x3C, 0x40}, ev_off[] = {0x08, 0x83, 0x3C, 0x40};
        CHECK(PACKS(0, off, ev_off));
        const uint8_t cc[] = {0xB0, 0x10, 0x41}, ev_cc[] = {0x0B, 0xB0, 0x10, 0x41};
        CHECK(PACKS(0, cc, ev_cc));
        const uint8_t pc[] = {0xC5, 0x07}, ev_pc[] = {0x0C, 0xC5, 0x07, 0x00};
        CHECK(PACKS(0, pc, ev_pc));
        const uint8_t at[] = {0xD0, 0x55}, ev_at[] = {0x0D, 0xD0, 0x55, 0x00};
        CHECK(PACKS(0, at, ev_at));
        const uint8_t bend[] = {0xE1, 0x00, 0x40}, ev_bend[] = {0x0E, 0xE1, 0x00, 0x40};
        CHECK(PACKS(0, bend, ev_bend));
        const uint8_t poly[] = {0xA2, 0x3C, 0x11}, ev_poly[] = {0x0A, 0xA2, 0x3C, 0x11};
        CHECK(PACKS(0, poly, ev_poly));
    }
    /* ---- running status: each message goes out whole ---- */
    {
        const uint8_t run[] = {0x90, 0x3C, 0x7F, 0x3E, 0x7F, 0x40, 0x00};
        const uint8_t want[] = {0x09, 0x90, 0x3C, 0x7F, 0x09, 0x90, 0x3E, 0x7F, 0x09, 0x90, 0x40, 0x00};
        CHECK(PACKS(0, run, want));
        const uint8_t run1[] = {0xC0, 0x01, 0x02, 0x03};
        const uint8_t want1[] = {0x0C, 0xC0, 0x01, 0x00, 0x0C, 0xC0, 0x02, 0x00, 0x0C, 0xC0, 0x03, 0x00};
        CHECK(PACKS(0, run1, want1));
        /* a real-time byte between two running-status messages, and inside one */
        const uint8_t rt[] = {0x90, 0x3C, 0xF8, 0x7F, 0xFE, 0x3E, 0x7F};
        const uint8_t want_rt[] = {0x0F, 0xF8, 0x00, 0x00, 0x09, 0x90, 0x3C, 0x7F,
                                   0x0F, 0xFE, 0x00, 0x00, 0x09, 0x90, 0x3E, 0x7F};
        CHECK(PACKS(0, rt, want_rt));
    }
    /* ---- SysEx: 3 bytes per event, the end by its length ---- */
    {
        const uint8_t s2[] = {0xF0, 0xF7}, e2[] = {0x06, 0xF0, 0xF7, 0x00};
        CHECK(PACKS(0, s2, e2));
        const uint8_t s3[] = {0xF0, 0x7D, 0xF7}, e3[] = {0x07, 0xF0, 0x7D, 0xF7};
        CHECK(PACKS(0, s3, e3));
        const uint8_t s4[] = {0xF0, 0x7D, 0x01, 0xF7}, e4[] = {0x04, 0xF0, 0x7D, 0x01, 0x05, 0xF7, 0x00, 0x00};
        CHECK(PACKS(0, s4, e4));
        const uint8_t s5[] = {0xF0, 0x7D, 0x01, 0x02, 0xF7}, e5[] = {0x04, 0xF0, 0x7D, 0x01, 0x06, 0x02, 0xF7, 0x00};
        CHECK(PACKS(0, s5, e5));
        /* the bench's: F0 7D 01 02 03 04 05 F7 is CIN 4, 4, 6 (as B0 counted on the unit) */
        const uint8_t s8[] = {0xF0, 0x7D, 0x01, 0x02, 0x03, 0x04, 0x05, 0xF7};
        const uint8_t e8[] = {0x14, 0xF0, 0x7D, 0x01, 0x14, 0x02, 0x03, 0x04, 0x16, 0x05, 0xF7, 0x00};
        CHECK(PACKS(1, s8, e8));
        /* real time inside a SysEx goes ahead of the chunk it interrupts */
        const uint8_t srt[] = {0xF0, 0x7D, 0xF8, 0x01, 0xF7};
        const uint8_t ert[] = {0x0F, 0xF8, 0x00, 0x00, 0x04, 0xF0, 0x7D, 0x01, 0x05, 0xF7, 0x00, 0x00};
        CHECK(PACKS(0, srt, ert));
    }
    /* ---- system common ---- */
    {
        const uint8_t f1[] = {0xF1, 0x23}, e1[] = {0x02, 0xF1, 0x23, 0x00};
        CHECK(PACKS(0, f1, e1));
        const uint8_t f2[] = {0xF2, 0x01, 0x02}, e2[] = {0x03, 0xF2, 0x01, 0x02};
        CHECK(PACKS(0, f2, e2));
        const uint8_t f3[] = {0xF3, 0x05}, e3[] = {0x02, 0xF3, 0x05, 0x00};
        CHECK(PACKS(0, f3, e3));
        const uint8_t f6[] = {0xF6}, e6[] = {0x05, 0xF6, 0x00, 0x00};
        CHECK(PACKS(0, f6, e6));
        const uint8_t f8[] = {0xF8}, e8[] = {0x0F, 0xF8, 0x00, 0x00};
        CHECK(PACKS(0, f8, e8));
        /* F4, F5 and a lone F7: one byte each, as fw-B's parser sends them */
        const uint8_t odd[] = {0xF4, 0xF5, 0xF7};
        const uint8_t eodd[] = {0x05, 0xF4, 0x00, 0x00, 0x05, 0xF5, 0x00, 0x00, 0x05, 0xF7, 0x00, 0x00};
        CHECK(PACKS(0, odd, eodd));
        /* system common ends running status */
        const uint8_t after[] = {0x90, 0x3C, 0x7F, 0xF6, 0x3E, 0x7F};
        uint8_t ev[32];
        CHECK(k2m_pack(0, after, sizeof after, ev, 8) == K2M_E_BAD);
    }
    /* ---- what is not whole messages ---- */
    {
        uint8_t ev[64];
        const uint8_t stray[] = {0x3C, 0x7F};
        CHECK(k2m_pack(0, stray, sizeof stray, ev, 16) == K2M_E_BAD);
        const uint8_t lone[] = {0x90};
        CHECK(k2m_pack(0, lone, sizeof lone, ev, 16) == K2M_E_BAD);
        const uint8_t half[] = {0x90, 0x3C};
        CHECK(k2m_pack(0, half, sizeof half, ev, 16) == K2M_E_BAD);
        const uint8_t half_run[] = {0x90, 0x3C, 0x7F, 0x3E};
        CHECK(k2m_pack(0, half_run, sizeof half_run, ev, 16) == K2M_E_BAD);
        const uint8_t cut[] = {0x90, 0x3C, 0x80, 0x3C, 0x40};
        CHECK(k2m_pack(0, cut, sizeof cut, ev, 16) == K2M_E_BAD);
        const uint8_t replaced[] = {0x90, 0x80, 0x3C, 0x40};
        CHECK(k2m_pack(0, replaced, sizeof replaced, ev, 16) == K2M_E_BAD);
        const uint8_t open[] = {0xF0, 0x7D, 0x01};
        CHECK(k2m_pack(0, open, sizeof open, ev, 16) == K2M_E_BAD);
        const uint8_t sx_cut[] = {0xF0, 0x7D, 0x90, 0x3C, 0x7F};
        CHECK(k2m_pack(0, sx_cut, sizeof sx_cut, ev, 16) == K2M_E_BAD);
        const uint8_t f2_short[] = {0xF2, 0x01};
        CHECK(k2m_pack(0, f2_short, sizeof f2_short, ev, 16) == K2M_E_BAD);
        const uint8_t f1_none[] = {0xF1};
        CHECK(k2m_pack(0, f1_none, sizeof f1_none, ev, 16) == K2M_E_BAD);
        CHECK(k2m_pack(0, NULL, 0, ev, 16) == 0);
        /* a new status after a complete message is fine */
        const uint8_t two[] = {0x90, 0x3C, 0x7F, 0x80, 0x3C, 0x40};
        CHECK(k2m_pack(0, two, sizeof two, ev, 16) == 2);
    }
    /* ---- room ---- */
    {
        uint8_t ev[64];
        const uint8_t two[] = {0x90, 0x3C, 0x7F, 0x80, 0x3C, 0x40};
        memset(ev, 0xEE, sizeof ev);
        CHECK(k2m_pack(0, two, sizeof two, ev, 1) == K2M_E_SPACE);
        CHECK(ev[4] == 0xEE); /* nothing written past the room given */
        CHECK(k2m_pack(0, two, sizeof two, ev, 2) == 2);
        const uint8_t sx[] = {0xF0, 1, 2, 3, 4, 5, 0xF7};
        CHECK(k2m_pack(0, sx, sizeof sx, ev, 2) == K2M_E_SPACE);
        CHECK(k2m_pack(0, sx, sizeof sx, ev, 3) == 3);
        CHECK(k2m_pack(0, sx, sizeof sx, ev, 0) == K2M_E_SPACE);
    }
    /* ---- unpack: bytes per CIN (table 4-1), padding ---- */
    {
        static const int len[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1};
        for (int cin = 0; cin < 16; cin++) {
            uint8_t ev[4] = {(uint8_t)(0x30 | cin), 0xA1, 0xA2, 0xA3}, out[3] = {0, 0, 0};
            int n = k2m_unpack(ev, out);
            CHECK(n == len[cin]);
            CHECK(!memcmp(out, ev + 1, (size_t)n));
            CHECK(K2M_CABLE(ev) == 3 && K2M_CIN(ev) == cin);
        }
        const uint8_t pad[4] = {0, 0, 0, 0};
        uint8_t out[3];
        CHECK(k2m_unpack(pad, out) == 0);
    }
    /* ---- the bench's long SysEx: 2,003 bytes are 667 full events and a 2-byte end ---- */
    {
        static uint8_t sx[2003], ev[4 * 700], back[2100];
        sx[0] = 0xF0;
        sx[1] = 0x7D;
        for (int i = 0; i < 2000; i++)
            sx[2 + i] = (uint8_t)(i & 0x7F);
        sx[2002] = 0xF7;
        int k = k2m_pack(1, sx, sizeof sx, ev, 700);
        CHECK(k == 668);
        CHECK(K2M_CIN(ev) == 4 && K2M_CIN(ev + 4 * 666) == 4 && K2M_CIN(ev + 4 * 667) == 6);
        CHECK(unpack_all(ev, k, back) == sizeof sx && !memcmp(back, sx, sizeof sx));
        CHECK(k2m_pack(1, sx, sizeof sx, ev, 667) == K2M_E_SPACE);
    }
    /* ---- round trip: random whole messages, every status present, come back byte for byte ---- */
    {
        static uint8_t midi[70000], ev[4 * 70000], back[70000];
        srand(20261110);
        size_t n = 0;
        int msgs = 0;
        while (n < 60000) {
            n += random_message(midi + n);
            msgs++;
        }
        int k = k2m_pack(2, midi, n, ev, 70000);
        CHECK(k > msgs / 2);
        int cables_ok = 1;
        for (int i = 0; i < k; i++)
            cables_ok &= K2M_CABLE(ev + 4 * i) == 2;
        CHECK(cables_ok);
        size_t nb = unpack_all(ev, k, back);
        CHECK(nb == n && !memcmp(back, midi, n));
        printf("  round trip: %d messages, %zu bytes, %d events\n", msgs, n, k);
    }
    printf("test_umidi: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
