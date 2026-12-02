/*
 * Host tests for firmware/common/usb.c and desc.c: the EP0 code runs under gcc
 * against a mock register file (fx2regs.h, FX2_HOST_TEST). Each request writes
 * a SETUP packet into SETUPDAT, raises SUDAV, calls usb_poll() and checks what
 * would have gone to the host.
 *
 * The configuration descriptor is also walked the way a USB-MIDI class driver
 * reads it (USB MIDI 1.0, chapter 6 and Appendix B): every length adds up,
 * every jack link resolves, and each endpoint's jack list gives the cable
 * numbers desc.h promises.
 */
#include "desc.h"
#include "fx2regs.h"
#include "usb.h"
#include <stdio.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];

static uint8_t got[1024];
static int got_len, packets, packet_len[16], rearms;

void host_ep0_arm(uint8_t n)
{
    if (packets < 16)
        packet_len[packets] = n;
    packets++;
    memcpy(got + got_len, EP0BUF, n);
    got_len += n;
}
void host_ep6_commit(uint8_t n) { (void)n; }
void host_ep2_rearm(void) { rearms++; }
void delay_ms(uint16_t ms) { (void)ms; }

static int fails, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            fails++;                                                                                                   \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static void speed(int high) { USBCS = high ? USBCS_HSM : 0; }

/* Runs one control request. 1 if acknowledged, 0 if stalled. */
static int request(uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint16_t length)
{
    uint8_t s[8] = {type, req, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)index, (uint8_t)(index >> 8),
                    (uint8_t)length, (uint8_t)(length >> 8)};
    memcpy(SETUPDAT, s, 8);
    got_len = packets = 0;
    EP0CS = 0;
    USBIRQ |= USBIRQ_SUDAV;
    if (!usb_poll())
        return -1;
    int stalled = (EP0CS & EPCS_STALL) != 0;
    CHECK(EP0CS & EPCS_HSNAK, "request %02x %02x: HSNAK not released", type, req);
    CHECK(!(USBIRQ & USBIRQ_SUDAV), "SUDAV not cleared");
    CHECK(usb_last_stall == stalled, "usb_last_stall disagrees with EP0CS");
    if (stalled)
        CHECK(got_len == 0 && packets == 0, "stalled request sent data");
    return !stalled;
}

static int get_desc(uint8_t type, uint8_t index, uint16_t length)
{
    return request(0x80, 6, (uint16_t)(type << 8 | index), type == 3 ? 0x0409 : 0, length);
}

static unsigned le16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* ---- the configuration descriptor as a class driver reads it ---- */

struct jack {
    int id, out, type, source;
};

static void walk_config(const uint8_t *c, int n, int high, uint8_t type_byte)
{
    const char *sp = high ? "HS" : "FS";
    unsigned maxpacket = high ? 512 : 64;
    CHECK(n == DESC_CONFIG_LEN, "%s config: %d bytes", sp, n);
    CHECK(c[0] == 9 && c[1] == type_byte, "%s config header %02x %02x", sp, c[0], c[1]);
    CHECK(le16(c + 2) == (unsigned)n, "%s config: wTotalLength %u, sent %d", sp, le16(c + 2), n);
    CHECK(c[4] == DESC_N_INTERFACES && c[5] == 1, "%s config: %u interfaces, value %u", sp, c[4], c[5]);
    CHECK(c[7] == 0x80 && c[8] == 200, "%s config: attributes %02x, MaxPower %u", sp, c[7], c[8]);

    struct jack jacks[16];
    int nj = 0, iface = -1, ifaces = 0, eps1 = 0, ms_start = -1, ms_total = -1, ac_header = 0;
    int ep_addr = -1, ep_lists = 0;
    uint8_t out_list[4] = {0}, in_list[4] = {0};
    int out_n = -1, in_n = -1;
    for (int p = 9; p < n;) {
        const uint8_t *d = c + p;
        CHECK(d[0] >= 2 && p + d[0] <= n, "%s: descriptor at %d has bLength %u", sp, p, d[0]);
        if (d[0] < 2 || p + d[0] > n)
            return;
        if (d[1] == 4) { /* interface */
            CHECK(d[0] == 9, "%s: interface length %u", sp, d[0]);
            iface = d[2];
            ifaces++;
            CHECK(d[3] == 0, "%s: interface %d alt %u", sp, iface, d[3]);
            CHECK(d[5] == 1, "%s: interface %d class %02x, not audio", sp, iface, d[5]);
            if (iface == 0)
                CHECK(d[6] == 1 && d[4] == 0, "%s: interface 0 subclass %u, %u endpoints", sp, d[6], d[4]);
            else if (iface == 1) {
                CHECK(d[6] == 3 && d[4] == 2, "%s: interface 1 subclass %u, %u endpoints", sp, d[6], d[4]);
                eps1 = d[4];
            } else
                CHECK(0, "%s: unexpected interface %d", sp, iface);
        } else if (d[1] == 0x24 && iface == 0) { /* AudioControl header */
            CHECK(d[0] == 9 && d[2] == 1 && le16(d + 3) == 0x0100, "%s: AC header", sp);
            CHECK(le16(d + 5) == 9 && d[7] == 1 && d[8] == 1, "%s: AC header names %u interfaces, first %u", sp, d[7],
                  d[8]);
            ac_header = 1;
        } else if (d[1] == 0x24 && iface == 1) {
            if (d[2] == 1) { /* MS header */
                CHECK(d[0] == 7 && le16(d + 3) == 0x0100, "%s: MS header", sp);
                ms_start = p;
                ms_total = (int)le16(d + 5);
            } else if (d[2] == 2 || d[2] == 3) { /* IN / OUT jack */
                CHECK(nj < 16, "too many jacks");
                struct jack *j = &jacks[nj++];
                j->out = d[2] == 3;
                j->type = d[3];
                j->id = d[4];
                j->source = -1;
                CHECK(d[3] == 1 || d[3] == 2, "%s: jack %u type %u", sp, d[4], d[3]);
                if (j->out) {
                    CHECK(d[0] == 9 && d[5] == 1 && d[7] == 1, "%s: OUT jack %u: one input pin, pin 1", sp, d[4]);
                    j->source = d[6];
                    CHECK(d[8] < DESC_N_STRINGS, "%s: jack %u string %u", sp, d[4], d[8]);
                } else {
                    CHECK(d[0] == 6, "%s: IN jack %u length %u", sp, d[4], d[0]);
                    CHECK(d[5] < DESC_N_STRINGS, "%s: jack %u string %u", sp, d[4], d[5]);
                }
            } else
                CHECK(0, "%s: unknown MS descriptor subtype %u", sp, d[2]);
        } else if (d[1] == 5) { /* endpoint, audio class 1.0: 9 bytes */
            CHECK(d[0] == 9, "%s: endpoint length %u", sp, d[0]);
            CHECK(iface == 1, "%s: endpoint outside interface 1", sp);
            CHECK(d[3] == 2, "%s: endpoint %02x not bulk", sp, d[2]);
            CHECK(le16(d + 4) == maxpacket, "%s: endpoint %02x max packet %u", sp, d[2], le16(d + 4));
            ep_addr = d[2];
        } else if (d[1] == 0x25) { /* class-specific endpoint: its embedded jacks */
            CHECK(d[2] == 1 && d[0] == 4 + d[3], "%s: CS endpoint", sp);
            CHECK(d[3] <= 4, "%s: CS endpoint lists %u jacks", sp, d[3]);
            if (ep_addr == EP_MIDI_OUT) {
                out_n = d[3];
                memcpy(out_list, d + 4, d[3] <= 4 ? d[3] : 4);
            } else if (ep_addr == EP_MIDI_IN) {
                in_n = d[3];
                memcpy(in_list, d + 4, d[3] <= 4 ? d[3] : 4);
            } else
                CHECK(0, "%s: CS endpoint after endpoint %02x", sp, ep_addr);
            ep_lists++;
        } else
            CHECK(0, "%s: unexpected descriptor type %02x at %d", sp, d[1], p);
        p += d[0];
    }
    CHECK(ifaces == DESC_N_INTERFACES && eps1 == 2 && ac_header, "%s: interfaces %d, endpoints %d", sp, ifaces, eps1);
    CHECK(ms_start > 0 && ms_total == n - ms_start, "%s: MS wTotalLength %d, the rest is %d", sp, ms_total,
          n - ms_start);
    CHECK(ms_total == DESC_MS_LEN, "%s: MS part %d, desc.h says %d", sp, ms_total, DESC_MS_LEN);
    CHECK(ep_lists == 2, "%s: %d CS endpoint descriptors", sp, ep_lists);

    /* jacks: unique IDs, every OUT jack's source is an IN jack of the other kind */
    for (int a = 0; a < nj; a++) {
        CHECK(jacks[a].id != 0, "%s: jack ID 0", sp);
        for (int b = a + 1; b < nj; b++)
            CHECK(jacks[a].id != jacks[b].id, "%s: jack ID %d twice", sp, jacks[a].id);
        if (jacks[a].out) {
            int found = 0;
            for (int b = 0; b < nj; b++)
                if (jacks[b].id == jacks[a].source && !jacks[b].out) {
                    found = 1;
                    CHECK(jacks[b].type != jacks[a].type, "%s: OUT jack %d fed by a jack of its own kind", sp,
                          jacks[a].id);
                }
            CHECK(found, "%s: OUT jack %d's source %d is not an IN jack", sp, jacks[a].id, jacks[a].source);
        }
    }
    CHECK(nj == 8, "%s: %d jacks", sp, nj);

    /* cables: the OUT endpoint feeds embedded IN jacks, the IN endpoint is fed by embedded OUT jacks */
    CHECK(out_n == 2 && in_n == 2, "%s: endpoint jack lists %d and %d", sp, out_n, in_n);
    for (int k = 0; k < 2; k++) {
        for (int a = 0; a < nj; a++) {
            if (jacks[a].id == out_list[k])
                CHECK(!jacks[a].out && jacks[a].type == 1, "%s: OUT endpoint cable %d -> jack %d", sp, k, out_list[k]);
            if (jacks[a].id == in_list[k])
                CHECK(jacks[a].out && jacks[a].type == 1, "%s: IN endpoint cable %d <- jack %d", sp, k, in_list[k]);
        }
    }
    CHECK(out_list[CABLE_CONTROLS] == JACK_CTL_EMB_IN && out_list[CABLE_DIN] == JACK_DIN_EMB_IN,
          "%s: OUT cables %u %u", sp, out_list[0], out_list[1]);
    CHECK(in_list[CABLE_CONTROLS] == JACK_CTL_EMB_OUT && in_list[CABLE_DIN] == JACK_DIN_EMB_OUT, "%s: IN cables %u %u",
          sp, in_list[0], in_list[1]);
}

static void test_descriptors(int high)
{
    speed(high);
    const char *sp = high ? "HS" : "FS";

    CHECK(get_desc(1, 0, 64) == 1 && got_len == 18 && !memcmp(got, desc_device, 18), "%s device", sp);
    CHECK(got[0] == 18 && got[1] == 1 && le16(got + 2) == 0x0200 && got[4] == 0 && got[7] == 64, "%s device fields",
          sp);
    CHECK(le16(got + 8) == 0x1209 && le16(got + 10) == 0x0001, "%s VID:PID %04x:%04x", sp, le16(got + 8),
          le16(got + 10));
    CHECK(le16(got + 12) == FWB_BCD && (FWB_BCD >> 8) == 0xB0, "%s bcdDevice %04x", sp, le16(got + 12));
    CHECK(got[14] == 1 && got[15] == 2 && got[16] == 0 && got[17] == 1, "%s strings and configurations", sp);
    CHECK(get_desc(1, 0, 8) == 1 && got_len == 8, "%s device, first 8 bytes", sp);

    CHECK(get_desc(6, 0, 10) == 1 && got_len == 10 && got[1] == 6 && got[4] == 0 && got[8] == 1, "%s qualifier", sp);

    CHECK(get_desc(2, 0, 9) == 1 && got_len == 9 && le16(got + 2) == DESC_CONFIG_LEN, "%s config, header only", sp);
    CHECK(get_desc(2, 0, 255) == 1, "%s config", sp);
    CHECK(packets == 3 && packet_len[0] == 64 && packet_len[1] == 64 && packet_len[2] == 5, "%s config: %d packets",
          sp, packets);
    uint8_t cfg[256];
    int n = got_len;
    memcpy(cfg, got, (size_t)n);
    walk_config(cfg, n, high, 2);

    CHECK(get_desc(2, 0, 128) == 1 && got_len == 128 && packets == 2, "%s config cut to 128: %d bytes, %d packets", sp,
          got_len, packets);

    CHECK(get_desc(7, 0, 255) == 1, "%s other-speed", sp);
    memcpy(cfg, got, (size_t)got_len);
    walk_config(cfg, got_len, !high, 7);

    CHECK(get_desc(3, 0, 255) == 1 && got_len == 4 && !memcmp(got, desc_langid, 4), "%s LANGID", sp);
    for (int i = 1; i < DESC_N_STRINGS; i++) {
        const char *s = desc_strings[i];
        int len = (int)strlen(s);
        CHECK(get_desc(3, (uint8_t)i, 255) == 1 && got_len == 2 + 2 * len && got[0] == got_len && got[1] == 3,
              "%s string %d", sp, i);
        int same = 1;
        for (int k = 0; k < len; k++)
            same &= got[2 + 2 * k] == (uint8_t)s[k] && got[3 + 2 * k] == 0;
        CHECK(same, "%s string %d content", sp, i);
        CHECK(len < 31, "string %d too long for one packet", i);
    }
    CHECK(get_desc(3, DESC_N_STRINGS, 255) == 0, "%s string past the table not stalled", sp);
    CHECK(get_desc(4, 0, 9) == 0, "%s GET_DESCRIPTOR(interface) not stalled", sp);
}

static void test_requests(void)
{
    speed(1);
    /* a bus reset: unconfigured */
    usb_config = 1;
    USBIRQ |= USBIRQ_URES;
    usb_poll();
    CHECK(usb_config == 0 && !(USBIRQ & USBIRQ_URES), "bus reset");

    CHECK(request(0x80, 0, 0, 0, 2) == 1 && got_len == 2 && got[0] == 0 && got[1] == 0, "GET_STATUS device");
    CHECK(request(0x81, 0, 0, 1, 2) == 0, "GET_STATUS interface before configuration not stalled");
    CHECK(request(0x81, 10, 0, 0, 1) == 0, "GET_INTERFACE before configuration not stalled");
    CHECK(request(0x01, 11, 0, 1, 0) == 0, "SET_INTERFACE before configuration not stalled");

    rearms = 0;
    usb_ep_fresh = 0;
    EP2CS = EPCS_STALL;
    EP6CS = EPCS_STALL;
    CHECK(request(0x00, 9, 1, 0, 0) == 1 && usb_config == 1, "SET_CONFIGURATION 1");
    CHECK(rearms == 2 && usb_ep_fresh == 1, "SET_CONFIGURATION: EP2 armed %d times, fresh %d", rearms, usb_ep_fresh);
    CHECK(!(EP2CS & EPCS_STALL) && !(EP6CS & EPCS_STALL), "SET_CONFIGURATION: halts not cleared");
    CHECK(FIFORESET == 0, "SET_CONFIGURATION: FIFORESET left at %02x", FIFORESET);
    CHECK(request(0x80, 8, 0, 0, 1) == 1 && got_len == 1 && got[0] == 1, "GET_CONFIGURATION");
    CHECK(request(0x00, 9, 2, 0, 0) == 0, "SET_CONFIGURATION 2 not stalled");

    for (int i = 0; i < DESC_N_INTERFACES; i++) {
        CHECK(request(0x81, 10, 0, (uint16_t)i, 1) == 1 && got_len == 1 && got[0] == 0, "GET_INTERFACE %d", i);
        CHECK(request(0x81, 0, 0, (uint16_t)i, 2) == 1 && got_len == 2, "GET_STATUS interface %d", i);
    }
    CHECK(request(0x81, 10, 0, 2, 1) == 0, "GET_INTERFACE 2 not stalled");
    CHECK(request(0x81, 0, 0, 2, 2) == 0, "GET_STATUS interface 2 not stalled");

    rearms = 0;
    usb_ep_fresh = 0;
    CHECK(request(0x01, 11, 0, 0, 0) == 1 && rearms == 0 && !usb_ep_fresh, "SET_INTERFACE 0: no endpoint reset");
    CHECK(request(0x01, 11, 0, 1, 0) == 1 && rearms == 2 && usb_ep_fresh, "SET_INTERFACE 1: endpoints reset");
    CHECK(request(0x01, 11, 1, 1, 0) == 0, "SET_INTERFACE 1 alt 1 not stalled");
    CHECK(request(0x01, 11, 0, 2, 0) == 0, "SET_INTERFACE 2 not stalled");

    /* endpoint halt */
    CHECK(request(0x82, 0, 0, EP_MIDI_OUT, 2) == 1 && got[0] == 0, "GET_STATUS EP2");
    CHECK(request(0x02, 3, 0, EP_MIDI_IN, 0) == 1 && (EP6CS & EPCS_STALL), "SET_FEATURE halt EP6");
    CHECK(request(0x82, 0, 0, EP_MIDI_IN, 2) == 1 && got[0] == 1, "GET_STATUS EP6 halted");
    CHECK(request(0x02, 1, 0, EP_MIDI_IN, 0) == 1 && !(EP6CS & EPCS_STALL), "CLEAR_FEATURE halt EP6");
    CHECK(TOGCTL == ((EP_MIDI_IN & 0x0F) | TOGCTL_IO | TOGCTL_R), "CLEAR_FEATURE: EP6 toggle not reset (%02x)",
          TOGCTL);
    CHECK(request(0x82, 0, 0, 0x01, 2) == 0, "GET_STATUS EP1 OUT (absent) not stalled");
    CHECK(request(0x82, 0, 0, 0x81, 2) == 0, "GET_STATUS EP1 IN (absent) not stalled");
    CHECK(request(0x02, 3, 0, 0x81, 0) == 0, "SET_FEATURE halt on EP1 IN (absent) not stalled");

    /* class and vendor requests: none answered */
    CHECK(request(0xA1, 0x81, 0x0100, 0x0000, 2) == 0, "class GET_CUR not stalled");
    CHECK(request(0x21, 0x01, 0x0100, 0x0000, 0) == 0, "class SET_CUR not stalled");
    CHECK(request(0x40, 0x01, 0, 0, 0) == 0, "vendor request not stalled");

    CHECK(request(0x00, 9, 0, 0, 0) == 1 && usb_config == 0, "SET_CONFIGURATION 0");
}

int main(void)
{
    test_descriptors(1);
    test_descriptors(0);
    test_requests();
    printf("test_usb: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
