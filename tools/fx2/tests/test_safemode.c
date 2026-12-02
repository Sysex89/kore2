/*
 * Host tests for tools/fx2/safemode/safemode.c (the SM image) under gcc, against the
 * mock register file. The delay is a hook, so the test sees what USBCS holds
 * while the image waits off the bus.
 *
 * The mock cannot keep USBCS's read-only speed flag (b7) through a write, so
 * the checks mask it where the image has written the register.
 */
#include "fx2regs.h"
#include "safemode.h"
#include "usb.h"
#include <stdio.h>
#include <string.h>

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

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

#define ST (*(struct sm_status *)&fx2_xdata[SM_STATUS_ADDR])
#define REVID_ADDR 0xE60A
#define CPUCS_ADDR 0xE600
#define USBCS_ADDR 0xE680

static int delays;
static uint16_t delay_was;
static uint8_t usbcs_in_delay, state_in_delay, cpucs_in_delay;

void delay_ms(uint16_t ms)
{
    delays++;
    delay_was = ms;
    usbcs_in_delay = USBCS;
    cpucs_in_delay = CPUCS;
    state_in_delay = ST.state;
}

static uint8_t before[0x10000], sfr_before[256];

/* RAM and registers as a firmware before left them. */
static void power(uint8_t ram_fill, uint8_t cpucs, uint8_t usbcs)
{
    memset(fx2_xdata, ram_fill, 0x4000);
    for (int a = 0xE000; a < 0x10000; a++)
        fx2_xdata[a] = (uint8_t)(a * 7 + 3); /* anything: the image must leave it alone */
    for (int a = 0; a < 256; a++)
        fx2_sfr[a] = (uint8_t)(a * 5 + 1);
    fx2_xdata[CPUCS_ADDR] = cpucs;
    fx2_xdata[USBCS_ADDR] = usbcs;
    fx2_xdata[REVID_ADDR] = 0x01;
}

static void snapshot(void)
{
    memcpy(before, fx2_xdata, sizeof before);
    memcpy(sfr_before, fx2_sfr, sizeof sfr_before);
    delays = 0;
}

/* Addresses that differ from the snapshot, outside the status block, CPUCS and USBCS. */
static int strays(void)
{
    int n = 0;
    for (int a = 0; a < 0x10000; a++) {
        if ((a >= SM_STATUS_ADDR && a < SM_STATUS_ADDR + SM_STATUS_LEN) || a == CPUCS_ADDR || a == USBCS_ADDR)
            continue;
        if (fx2_xdata[a] != before[a]) {
            if (!n)
                printf("  first stray write: xdata 0x%04x\n", a);
            n++;
        }
    }
    for (int a = 0; a < 256; a++)
        n += fx2_sfr[a] != sfr_before[a];
    return n;
}

int main(void)
{
    _Static_assert(sizeof(struct sm_status) == SM_STATUS_LEN, "the status block's layout is fixed (safemode.h)");

    /* ---- 1. the first run, from stock: 24 MHz, high speed, RENUM set ---- */
    power(0xEE, 0x0A, 0x82);
    snapshot();
    safemode_run();
    CHECK(delays == 1 && delay_was == SM_OFF_BUS_MS, "one wait of %u ms off the bus: %d of %u", SM_OFF_BUS_MS, delays,
          delay_was);
    CHECK((usbcs_in_delay & 0x7F) == USBCS_DISCON, "off the bus with RENUM clear while it waits: USBCS %02x",
          usbcs_in_delay);
    CHECK(cpucs_in_delay == CPUCS_24MHZ_CLKOUT, "24 MHz before the wait (the delay counts on it): CPUCS %02x",
          cpucs_in_delay);
    CHECK(state_in_delay == SM_ST_OFF, "state during the wait: %u", state_in_delay);
    CHECK((USBCS & 0x7F) == 0, "back on the bus with RENUM clear: USBCS %02x", USBCS);
    CHECK(!memcmp(ST.magic, "K2SM", 4) && ST.version == SM_VERSION && ST.boots == 1 && ST.state == SM_ST_BACK,
          "block: magic %.4s version %u boots %u state %u", ST.magic, ST.version, ST.boots, ST.state);
    CHECK(ST.revid == 0x01 && ST.cpucs_found == 0x0A && ST.usbcs_found == 0x82, "what it found: revid %02x CPUCS %02x USBCS %02x",
          ST.revid, ST.cpucs_found, ST.usbcs_found);
    CHECK((ST.usbcs_off & 0x7F) == USBCS_DISCON && (ST.usbcs_on & 0x7F) == 0, "read back: off %02x, on %02x", ST.usbcs_off,
          ST.usbcs_on);
    CHECK(ST.spin == 0 && ST.usbcs_now == 0 && !ST.reserved[0] && !ST.reserved[1] && !ST.reserved[2],
          "the rest of the block starts at 0");
    CHECK(strays() == 0, "nothing written but the block, CPUCS and USBCS: %d other bytes changed", strays());

    /* ---- 2. the idle loop: the counter, and USBCS as the core changes it ---- */
    snapshot();
    USBCS = USBCS_HSM; /* the host enumerated the core's device at high speed */
    before[USBCS_ADDR] = USBCS;
    for (int i = 0; i < 1000; i++)
        safemode_idle();
    CHECK(ST.spin == 1000 && ST.usbcs_now == USBCS_HSM, "idle: spin %lu, USBCS now %02x", (unsigned long)ST.spin, ST.usbcs_now);
    CHECK(USBCS == USBCS_HSM && strays() == 0, "the idle loop writes the block only");

    /* ---- 3. a restart (the bench's peek): boots counts, the rest starts over ---- */
    snapshot();
    safemode_run();
    CHECK(ST.boots == 2 && ST.state == SM_ST_BACK && ST.spin == 0, "second run: boots %u, state %u, spin %lu", ST.boots,
          ST.state, (unsigned long)ST.spin);
    CHECK(ST.usbcs_found == USBCS_HSM, "it found what its first run left: USBCS %02x", ST.usbcs_found);
    CHECK(delays == 1 && (usbcs_in_delay & 0x7F) == USBCS_DISCON, "and went off the bus again");
    CHECK(strays() == 0, "nothing else written on the restart");

    /* ---- 4. cleared RAM (a load), another image's block, and a 12 MHz clock ---- */
    power(0x00, 0x02, 0x82);
    snapshot();
    safemode_run();
    CHECK(ST.boots == 1 && ST.cpucs_found == 0x02 && CPUCS == CPUCS_24MHZ_CLKOUT, "cleared RAM, 12 MHz: boots %u, found %02x, now %02x",
          ST.boots, ST.cpucs_found, CPUCS);
    power(0x00, 0x0A, 0x82);
    memcpy(&fx2_xdata[SM_STATUS_ADDR], "K2M0\x07", 5);
    safemode_run();
    CHECK(ST.boots == 1 && !memcmp(ST.magic, "K2SM", 4), "another image's magic: boots %u", ST.boots);
    memcpy(&fx2_xdata[SM_STATUS_ADDR], "K2SM\x01\xFE", 6); /* boots wraps as a byte does */
    safemode_run();
    safemode_run();
    CHECK(ST.boots == 0, "boots is one byte: %u", ST.boots);

    printf("test_safemode: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
