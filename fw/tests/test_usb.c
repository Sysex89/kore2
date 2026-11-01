/*
 * Host tests for fw/common/usb.c and desc.c: the EP0 code runs under gcc
 * against a mock register file (fx2regs.h, FX2_HOST_TEST). Each test writes a
 * SETUP packet into SETUPDAT, raises SUDAV, calls usb_poll() and checks what
 * would have gone to the host.
 *
 * The expected descriptors are stock v8's as read from the dump (FIRMWARE_NOTES
 * 4.1); the serial string is not in this file. If the local, untracked dump
 * work/fw/kore2_v8_ram.bin exists, the literals are also checked against it.
 */
#include "desc.h"
#include "fx2regs.h"
#include "usb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];

/* What the host received for the last request. */
static uint8_t got[1024];
static int got_len, packets, packet_len[16];

void host_ep0_arm(uint8_t n)
{
    if (packets < 16)
        packet_len[packets] = n;
    packets++;
    memcpy(got + got_len, EP0BUF, n);
    got_len += n;
}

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

/* Runs one control request. Returns 1 if acknowledged, 0 if stalled. */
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

/* ---- stock v8, from the dump at 0x166 (FIRMWARE_NOTES 4.1) ---- */
static const uint8_t v8_device[18] = {0x12, 0x01, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0xcc,
                                      0x17, 0x12, 0x47, 0x08, 0x00, 0x01, 0x02, 0x05, 0x01};
static const uint8_t v8_qualifier[10] = {0x0a, 0x06, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0x01, 0x00};
static const uint8_t v8_hs_config[55] = {
    0x09, 0x02, 0x37, 0x00, 0x01, 0x01, 0x00, 0x80, 0xc8, 0x09, 0x04, 0x00, 0x00, 0x02, 0xff, 0xff, 0x00, 0x03, 0x07,
    0x05, 0x01, 0x02, 0x00, 0x02, 0x00, 0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00, 0x09, 0x04, 0x00, 0x01, 0x02, 0xff,
    0xff, 0x00, 0x04, 0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x00, 0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00};
/* v8 stores its full-speed config with type 07 and 512-byte bulk endpoints. */
static const uint8_t v8_fs_config[32] = {0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0xee, 0x09, 0x04,
                                         0x00, 0x00, 0x02, 0xff, 0xff, 0xff, 0x04, 0x07, 0x05, 0x01, 0x02,
                                         0x00, 0x02, 0x00, 0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00};
static const char *const v8_strings[5] = {NULL, "Native Instruments", "Kore controller 2", "Highspeed", "Fullspeed"};
#define V8_DESC_OFFSET 0x166

static void expect_string(int index, const char *ascii)
{
    CHECK(get_desc(3, (uint8_t)index, 255) == 1, "string %d stalled", index);
    int n = (int)strlen(ascii);
    CHECK(got_len == 2 + 2 * n && got[0] == got_len && got[1] == 3, "string %d header/length (%d)", index, got_len);
    for (int i = 0; i < n && 2 + 2 * i + 1 < got_len; i++)
        CHECK(got[2 + 2 * i] == (uint8_t)ascii[i] && got[3 + 2 * i] == 0, "string %d char %d", index, i);
}

static void test_descriptors(void)
{
    speed(1);
    /* device: stock apart from bcdDevice */
    CHECK(get_desc(1, 0, 64) == 1 && got_len == 18, "device descriptor length %d", got_len);
    CHECK(!memcmp(got, v8_device, 12) && !memcmp(got + 14, v8_device + 14, 4), "device descriptor differs from v8");
    CHECK(got[12] == (FWA_BCD & 0xff) && got[13] == FWA_BCD >> 8, "bcdDevice");
    CHECK(FWA_BCD != 0x0008 && FWA_BCD != 0x000A, "bcdDevice must differ from stock");
    /* the host's first request on some systems: 8 bytes only */
    CHECK(get_desc(1, 0, 8) == 1 && got_len == 8 && packets == 1, "device descriptor truncated to 8");

    CHECK(get_desc(6, 0, 10) == 1 && got_len == 10 && !memcmp(got, v8_qualifier, 10), "qualifier");

    /* high speed: config = v8's, both lengths a host uses */
    CHECK(get_desc(2, 0, 9) == 1 && got_len == 9 && !memcmp(got, v8_hs_config, 9), "HS config head");
    CHECK(get_desc(2, 0, 255) == 1 && got_len == 55 && !memcmp(got, v8_hs_config, 55), "HS config");
    CHECK(packets == 1 && packet_len[0] == 55, "HS config is one short packet");

    /* high speed: other-speed = the FS config, type 7, v8's except 64-byte packets */
    CHECK(get_desc(7, 0, 255) == 1 && got_len == 32, "other-speed (FS) length %d", got_len);
    for (int i = 0; i < 32; i++) {
        int mps_lo = i == 22 || i == 29, mps_hi = i == 23 || i == 30;
        uint8_t want = mps_lo ? 64 : mps_hi ? 0 : v8_fs_config[i];
        CHECK(got[i] == want, "other-speed byte %d: %02x, want %02x", i, got[i], want);
    }

    /* full speed: config is the FS one with type 2; other-speed is the HS one with type 7 */
    speed(0);
    CHECK(get_desc(2, 0, 255) == 1 && got_len == 32 && got[1] == 2, "FS config type 2");
    CHECK(get_desc(7, 0, 255) == 1 && got_len == 55 && got[1] == 7 && !memcmp(got + 2, v8_hs_config + 2, 53),
          "FS other-speed = HS config with type 7");
    speed(1);

    /* strings */
    CHECK(get_desc(3, 0, 255) == 1 && got_len == 4 && got[2] == 0x09 && got[3] == 0x04, "LANGID");
    for (int i = 1; i <= 4; i++)
        expect_string(i, v8_strings[i]);
    CHECK(get_desc(3, 5, 255) == 1 && got_len == 34, "serial: 16 characters like stock (%d)", got_len);
    CHECK(get_desc(3, 1, 2) == 1 && got_len == 2 && got[0] == 38, "string truncated to wLength 2");
    CHECK(get_desc(3, DESC_N_STRINGS, 255) == 0, "string past the table must stall");

    /* none of these need the multi-packet / zero-length-packet path */
    CHECK(DESC_HS_CONFIG_LEN < EP0_SIZE && DESC_FS_CONFIG_LEN < EP0_SIZE, "a descriptor grew past one packet: test the ZLP path");

    /* unknown or misdirected */
    CHECK(get_desc(4, 0, 9) == 0, "GET_DESCRIPTOR(INTERFACE) must stall");
    CHECK(get_desc(0x21, 0, 9) == 0, "GET_DESCRIPTOR(class) must stall");
    CHECK(request(0x81, 6, 0x0100, 0, 18) == 0, "GET_DESCRIPTOR to an interface must stall");
}

static void test_state(void)
{
    speed(1);
    usb_config = usb_alt = 0;
    CHECK(request(0x80, 0, 0, 0, 2) == 1 && got_len == 2 && got[0] == 0 && got[1] == 0, "GET_STATUS(device)");
    CHECK(request(0x80, 8, 0, 0, 1) == 1 && got_len == 1 && got[0] == 0, "GET_CONFIGURATION before set");
    CHECK(request(0x81, 10, 0, 0, 1) == 0, "GET_INTERFACE while unconfigured must stall");
    CHECK(request(0x01, 11, 1, 0, 0) == 0, "SET_INTERFACE while unconfigured must stall");

    TOGCTL = 0;
    CHECK(request(0x00, 9, 1, 0, 0) == 1 && usb_config == 1 && got_len == 0, "SET_CONFIGURATION 1");
    CHECK(TOGCTL & TOGCTL_R, "SET_CONFIGURATION resets EP1 toggles");
    CHECK(request(0x80, 8, 0, 0, 1) == 1 && got[0] == 1, "GET_CONFIGURATION = 1");
    CHECK(request(0x00, 9, 2, 0, 0) == 0 && usb_config == 1, "SET_CONFIGURATION 2 must stall");

    CHECK(request(0x81, 10, 0, 0, 1) == 1 && got_len == 1 && got[0] == 0, "GET_INTERFACE = 0");
    CHECK(request(0x01, 11, 1, 0, 0) == 1 && usb_alt == 1, "SET_INTERFACE alt 1 (high speed)");
    CHECK(request(0x81, 10, 0, 0, 1) == 1 && got[0] == 1, "GET_INTERFACE = 1");
    CHECK(request(0x01, 11, 2, 0, 0) == 0 && usb_alt == 1, "SET_INTERFACE alt 2 must stall");
    CHECK(request(0x01, 11, 0, 1, 0) == 0, "SET_INTERFACE on interface 1 must stall");
    speed(0);
    CHECK(request(0x01, 11, 1, 0, 0) == 0, "alt 1 does not exist at full speed");
    speed(1);

    /* endpoint halt */
    EP1INCS = 0;
    CHECK(request(0x82, 0, 0, 0x81, 2) == 1 && got[0] == 0, "GET_STATUS(EP 0x81) = 0");
    CHECK(request(0x02, 3, 0, 0x81, 0) == 1 && (EP1INCS & EPCS_STALL), "SET_FEATURE(HALT, 0x81)");
    CHECK(request(0x82, 0, 0, 0x81, 2) == 1 && got[0] == 1, "GET_STATUS(EP 0x81) = halted");
    TOGCTL = 0;
    CHECK(request(0x02, 1, 0, 0x81, 0) == 1 && !(EP1INCS & EPCS_STALL), "CLEAR_FEATURE(HALT, 0x81)");
    CHECK((TOGCTL & 0x1F) == (0x01 | TOGCTL_IO) && (TOGCTL & TOGCTL_R), "CLEAR_FEATURE resets 0x81's toggle");
    CHECK(request(0x82, 0, 0, 0x02, 2) == 0, "GET_STATUS(EP 0x02) must stall: no such endpoint");
    CHECK(request(0x02, 1, 0, 0x00, 0) == 1, "CLEAR_FEATURE(HALT, EP0) is accepted");
    CHECK(request(0x00, 3, 1, 0, 0) == 0, "SET_FEATURE(REMOTE_WAKEUP) must stall: not offered");
    CHECK(request(0x00, 3, 2, 0x0100, 0) == 0, "SET_FEATURE(TEST_MODE) stalls: not implemented");

    /* other requests */
    CHECK(request(0x40, 0x01, 0, 0, 0) == 0, "vendor request must stall");
    CHECK(request(0xC0, 0x01, 0, 0, 4) == 0, "vendor IN request must stall");
    CHECK(request(0x21, 0x0A, 0, 0, 0) == 0, "class request must stall");
    CHECK(request(0x00, 7, 0x0100, 0, 18) == 0, "SET_DESCRIPTOR must stall");
    CHECK(request(0x82, 12, 0, 0x81, 2) == 0, "SYNCH_FRAME must stall");
    CHECK(request(0x00, 0x0D, 0, 0, 0) == 0, "undefined request 13 must stall");

    /* bus reset drops the configuration */
    USBIRQ |= USBIRQ_URES;
    uint8_t before = usb_resets;
    CHECK(usb_poll() == 0, "a bus reset alone is not a SETUP");
    CHECK(usb_config == 0 && usb_alt == 0 && usb_resets == (uint8_t)(before + 1), "bus reset clears the state");
    CHECK(!(USBIRQ & USBIRQ_URES), "URES cleared");
    CHECK(usb_poll() == 0, "nothing pending");
}

static void test_renumerate(void)
{
    USBCS = 0;
    USBIRQ = 0xFF;
    usb_config = 1;
    usb_renumerate();
    CHECK((USBCS & USBCS_RENUM) && !(USBCS & USBCS_DISCON), "RENUM set, DISCON released");
    CHECK(USBIRQ == 0 && usb_config == 0, "stale IRQs and state cleared");
}

/* Checks the literals above against the local dump, if it is there. Reads it as
 * data only. Never prints the serial. */
static void test_against_dump(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("(skipped: %s not present)\n", path);
        return;
    }
    static uint8_t d[0x4000];
    size_t n = fread(d, 1, sizeof d, f);
    fclose(f);
    CHECK(n == sizeof d, "dump size %zu", n);
    const uint8_t *p = d + V8_DESC_OFFSET;
    CHECK(!memcmp(p, v8_device, 18), "dump: device");
    p += 18;
    CHECK(!memcmp(p, v8_qualifier, 10), "dump: qualifier");
    p += 10;
    CHECK(!memcmp(p, v8_hs_config, 55), "dump: HS config");
    p += 55;
    /* stock keeps each descriptor at an even address (the FX2's SUDPTR needs
     * that), so one pad byte follows the 55-byte HS config */
    p += (p - d) & 1;
    CHECK(!memcmp(p, v8_fs_config, 32), "dump: FS config");
    p += 32;
    CHECK(p[0] == 4 && p[1] == 3 && p[2] == 0x09 && p[3] == 0x04, "dump: LANGID");
    p += 4;
    for (int i = 1; i <= 4; i++) {
        int len = (int)strlen(v8_strings[i]);
        int ok = p[0] == 2 + 2 * len && p[1] == 3;
        for (int k = 0; ok && k < len; k++)
            ok = p[2 + 2 * k] == (uint8_t)v8_strings[i][k] && p[3 + 2 * k] == 0;
        CHECK(ok, "dump: string %d", i);
        p += p[0];
    }
    CHECK(p[0] == 34 && p[1] == 3, "dump: serial is 16 characters (contents not checked)");
    printf("(v8 literals match %s)\n", path);
}

int main(int argc, char **argv)
{
    test_descriptors();
    test_state();
    test_renumerate();
    test_against_dump(argc > 1 ? argv[1] : "../work/fw/kore2_v8_ram.bin");
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "usb tests passed", checks, fails);
    return fails != 0;
}
