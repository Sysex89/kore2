/*
 * The KORE 2's USB descriptors, as stock v8 reports them (FIRMWARE_NOTES 4.1,
 * measured with kore2_probe (tag research-2026-12) and read from the v8 dump), with three deliberate
 * differences, all in fw/MILESTONES.md M1 (tag research-2026-12):
 *   bcdDevice   FWA_BCD, so tools and people can tell the clone from stock.
 *   serial      a placeholder of the same shape; the real one is per unit and
 *               never goes into a committed file.
 *   FS config   bulk wMaxPacketSize 64. v8 declares 512, which full speed does
 *               not allow; at high speed this only shows in the other-speed
 *               descriptor.
 */
#ifndef FWA_DESC_H
#define FWA_DESC_H

#include "fx2regs.h"

#ifndef FWA_BCD
#define FWA_BCD 0xA001 /* "fw-A, milestone 1"; stock is 0x0008 (v8) or 0x000A (v10) */
#endif

#define DESC_DEVICE_LEN 18
#define DESC_QUALIFIER_LEN 10
#define DESC_HS_CONFIG_LEN 55
#define DESC_FS_CONFIG_LEN 32
#define DESC_N_STRINGS 6 /* index 0 is the LANGID list */
#define DESC_SERIAL_INDEX 5

extern const __code uint8_t desc_device[DESC_DEVICE_LEN];
extern const __code uint8_t desc_qualifier[DESC_QUALIFIER_LEN];
extern const __code uint8_t desc_hs_config[DESC_HS_CONFIG_LEN]; /* type byte patched when sent */
extern const __code uint8_t desc_fs_config[DESC_FS_CONFIG_LEN];
extern const __code uint8_t desc_langid[4];
/* ASCII; sent as UTF-16LE. Index 1..5. Each must stay under 31 characters. */
extern const __code char *const __code desc_strings[DESC_N_STRINGS];

#endif
