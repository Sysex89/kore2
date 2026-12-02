/*
 * SM: the safe-mode test (tools/fx2/README.md "SM"). A RAM-only image with no
 * USB code of its own: it drops off the bus, hands endpoint 0 back to the FX2
 * core (RENUM = 0) and reconnects, so the core enumerates by itself as its
 * built-in device. That device answers the 0xA0 firmware load, which is what
 * a "safe mode" of a firmware stored in U101 would lean on: a starter that
 * cannot or should not start the main firmware does exactly this, and the
 * host loads a repair into RAM. The image writes two registers, CPUCS (the
 * clock, for the delay) and USBCS, and nothing else: no I2C, no ports, no
 * endpoint.
 *
 * Status block at 0x3E00 (0x14 bytes; u32 little-endian):
 *   0x00  magic        "K2SM"
 *   0x04  version      SM_VERSION
 *   0x05  boots        1 on the first run, +1 on each restart (a peek restarts it)
 *   0x06  state        SM_ST_*
 *   0x07  revid        REVID, the chip's revision
 *   0x08  cpucs_found  CPUCS as the firmware before left it
 *   0x09  usbcs_found  USBCS as the firmware before left it (stock: RENUM set)
 *   0x0A  usbcs_off    USBCS read back after DISCON = 1, RENUM = 0
 *   0x0B  usbcs_on     USBCS read back after DISCON = 0
 *   0x0C  usbcs_now    USBCS as the idle loop last read it (b7: high speed)
 *   0x10  spin         u32, incremented forever by the idle loop
 */
#ifndef SAFEMODE_H
#define SAFEMODE_H

#include <stdint.h>

#define SM_STATUS_ADDR 0x3E00
#define SM_STATUS_LEN 0x14
#define SM_VERSION 1
#define SM_OFF_BUS_MS 1500 /* as every fw-A image stays off the bus: long enough for any host to notice */

enum { SM_ST_START = 0, SM_ST_OFF, SM_ST_BACK };

struct sm_status {
    char magic[4];
    uint8_t version, boots, state, revid;
    uint8_t cpucs_found, usbcs_found, usbcs_off, usbcs_on, usbcs_now;
    uint8_t reserved[3];
    uint32_t spin;
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;

/* Off the bus, RENUM cleared, back on the bus; fills the status block and
 * returns. main() calls it once and idles; the host tests and the fake
 * device call it directly. */
void safemode_run(void);
/* One turn of the idle loop. */
void safemode_idle(void);

#endif
