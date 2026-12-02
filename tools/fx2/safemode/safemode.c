/*
 * SM: hand USB back to the FX2 core (safemode.h has the layout; the plan is
 * in tools/fx2/README.md "SM").
 *
 * The question it answers on the unit: when firmware that was started with
 * RENUM = 1 clears RENUM and reconnects, does the core enumerate by itself,
 * with which IDs, and does that device take a 0xA0 load? The TRM says yes,
 * and that the IDs are the EEPROM header's when U101 holds a C2 image (the
 * unit's are 0000:0000) and Cypress's 04b4:8613 otherwise; nobody has seen
 * it on this board (FIRMWARE_NOTES 10.25).
 *
 * USBCS is written whole, never read-modify-write: b7 is the read-only speed
 * flag, b3 DISCON, b1 RENUM, and b2 (NOSYNSOF) and b0 (SIGRSUME) stay 0.
 */
#include "safemode.h"
#include "fx2regs.h"
#include "usb.h" /* delay_ms */

#ifndef FX2_HOST_TEST
__code const char fw_id[] = "KORE2-FW-A SM safe-mode test";
#endif

#define ST (*(volatile __xdata struct sm_status *)FX2_XBUF(SM_STATUS_ADDR))
#define REVID FX2_XREG(0xE60A)

void safemode_run(void)
{
    uint8_t i;
    if (ST.magic[0] == 'K' && ST.magic[1] == '2' && ST.magic[2] == 'S' && ST.magic[3] == 'M')
        ST.boots++;
    else {
        ST.magic[0] = 'K';
        ST.magic[1] = '2';
        ST.magic[2] = 'S';
        ST.magic[3] = 'M';
        ST.boots = 1;
    }
    for (i = 6; i < SM_STATUS_LEN; i++) /* everything after boots */
        FX2_XBUF(SM_STATUS_ADDR)[i] = 0;
    ST.version = SM_VERSION;
    ST.state = SM_ST_START;
    ST.revid = REVID;
    ST.cpucs_found = CPUCS;
    ST.usbcs_found = USBCS;
    CPUCS = CPUCS_24MHZ_CLKOUT; /* delay_ms counts on 24 MHz */

    USBCS = USBCS_DISCON; /* off the bus, and RENUM = 0: the core owns endpoint 0 again */
    ST.usbcs_off = USBCS;
    ST.state = SM_ST_OFF;
    delay_ms(SM_OFF_BUS_MS);
    USBCS = 0; /* back on the bus: the host enumerates whatever the core presents */
    ST.usbcs_on = USBCS;
    ST.state = SM_ST_BACK;
}

void safemode_idle(void)
{
    ST.usbcs_now = USBCS;
    ST.spin++;
}

#ifndef FX2_HOST_TEST
void main(void)
{
    safemode_run();
    for (;;)
        safemode_idle();
}
#endif
