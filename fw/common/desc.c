#include "desc.h"

#define LO(x) ((uint8_t)((x) & 0xFF))
#define HI(x) ((uint8_t)((x) >> 8))

#define VID 0x17CC
#define PID 0x4712

const __code uint8_t desc_device[DESC_DEVICE_LEN] = {
    18, 1,              /* bLength, DEVICE */
    0x00, 0x02,         /* bcdUSB 2.00 */
    0xFF, 0xFF, 0xFF,   /* vendor class / subclass / protocol */
    64,                 /* bMaxPacketSize0 */
    LO(VID), HI(VID), LO(PID), HI(PID),
    LO(FWA_BCD), HI(FWA_BCD),
    1, 2, DESC_SERIAL_INDEX, /* iManufacturer, iProduct, iSerialNumber */
    1,                  /* bNumConfigurations */
};

const __code uint8_t desc_qualifier[DESC_QUALIFIER_LEN] = {
    10, 6,              /* bLength, DEVICE_QUALIFIER */
    0x00, 0x02,
    0xFF, 0xFF, 0xFF,
    64,
    1,                  /* bNumConfigurations */
    0,                  /* bReserved */
};

/* Interface 0 has a vendor-class alt 0 and alt 1, each with bulk EP1 OUT/IN.
 * The caiaq protocol runs on alt 1; stock offers both at high speed. */
#define CONFIG_HEAD(total, maxpower_2ma)                                                            \
    9, 2, LO(total), HI(total), 1, /* bNumInterfaces */                                                               \
        1,                         /* bConfigurationValue */                                                          \
        0,                         /* iConfiguration */                                                               \
        0x80,                      /* bus powered, no remote wakeup */                                                \
        (maxpower_2ma)
#define INTERFACE(alt, protocol, istring) 9, 4, 0, (alt), 2, 0xFF, 0xFF, (protocol), (istring)
#define BULK_EP(addr, maxpacket) 7, 5, (addr), 0x02, LO(maxpacket), HI(maxpacket), 0

const __code uint8_t desc_hs_config[DESC_HS_CONFIG_LEN] = {
    CONFIG_HEAD(DESC_HS_CONFIG_LEN, 200), /* 400 mA, as v8 */
    INTERFACE(0, 0x00, 3),
    BULK_EP(0x01, 512),
    BULK_EP(0x81, 512),
    INTERFACE(1, 0x00, 4),
    BULK_EP(0x01, 512),
    BULK_EP(0x81, 512),
};

const __code uint8_t desc_fs_config[DESC_FS_CONFIG_LEN] = {
    CONFIG_HEAD(DESC_FS_CONFIG_LEN, 238), /* 476 mA, as v8 */
    INTERFACE(0, 0xFF, 4),
    BULK_EP(0x01, 64), /* v8: 512, not allowed at full speed */
    BULK_EP(0x81, 64),
};

const __code uint8_t desc_langid[4] = {4, 3, 0x09, 0x04}; /* English (US) */

static const __code char s_mfr[] = "Native Instruments";
static const __code char s_product[] = "Kore controller 2";
static const __code char s_hs[] = "Highspeed";
static const __code char s_fs[] = "Fullspeed";
static const __code char s_serial[] = "SN-FWA00000     "; /* same 16-character shape as stock's */

const __code char *const __code desc_strings[DESC_N_STRINGS] = {0, s_mfr, s_product, s_hs, s_fs, s_serial};
