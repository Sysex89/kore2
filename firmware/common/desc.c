#include "desc.h"

#define LO(x) ((uint8_t)((x) & 0xFF))
#define HI(x) ((uint8_t)((x) >> 8))

const __code uint8_t desc_device[DESC_DEVICE_LEN] = {
    18, 1,              /* bLength, DEVICE */
    0x00, 0x02,         /* bcdUSB 2.00 */
    0x00, 0x00, 0x00,   /* class defined by the interfaces */
    64,                 /* bMaxPacketSize0 */
    LO(FWB_VID), HI(FWB_VID), LO(FWB_PID), HI(FWB_PID),
    LO(FWB_BCD), HI(FWB_BCD),
    1, 2, 0,            /* iManufacturer, iProduct, no serial number */
    1,                  /* bNumConfigurations */
};

const __code uint8_t desc_qualifier[DESC_QUALIFIER_LEN] = {
    10, 6,              /* bLength, DEVICE_QUALIFIER */
    0x00, 0x02,
    0x00, 0x00, 0x00,
    64,
    1,                  /* bNumConfigurations */
    0,                  /* bReserved */
};

#define CS_INTERFACE 0x24
#define CS_ENDPOINT 0x25
#define MS_HEADER 0x01
#define MIDI_IN_JACK 0x02
#define MIDI_OUT_JACK 0x03
#define MS_GENERAL 0x01
#define JACK_EMBEDDED 0x01
#define JACK_EXTERNAL 0x02

/* One MIDI IN jack, and one MIDI OUT jack with a single input pin. */
#define IN_JACK(type, id, istring) 6, CS_INTERFACE, MIDI_IN_JACK, (type), (id), (istring)
#define OUT_JACK(type, id, source, istring) 9, CS_INTERFACE, MIDI_OUT_JACK, (type), (id), 1, (source), 1, (istring)

/* A port: the host's data enters the embedded IN jack and leaves through the
 * external OUT jack; data from the external IN jack leaves for the host
 * through the embedded OUT jack. Only the embedded jacks are named: they are
 * what the host's MIDI API shows. */
#define PORT(emb_in, ext_in, emb_out, ext_out, istring)                                                                \
    IN_JACK(JACK_EMBEDDED, (emb_in), (istring)), IN_JACK(JACK_EXTERNAL, (ext_in), 0),                                  \
        OUT_JACK(JACK_EMBEDDED, (emb_out), (ext_in), (istring)), OUT_JACK(JACK_EXTERNAL, (ext_out), (emb_in), 0)

/* Audio class 1.0 endpoints are 9 bytes (bRefresh, bSynchAddress), each
 * followed by the class-specific list of the embedded jacks it carries, in
 * cable order: cable 0 = Controls, cable 1 = MIDI DIN. */
#define BULK_EP(addr, maxpacket) 9, 5, (addr), 0x02, LO(maxpacket), HI(maxpacket), 0, 0, 0
#define MS_EP(jack0, jack1) 6, CS_ENDPOINT, MS_GENERAL, 2, (jack0), (jack1)

#define CONFIG(maxpacket)                                                                                              \
    /* configuration */                                                                                                \
    9, 2, LO(DESC_CONFIG_LEN), HI(DESC_CONFIG_LEN), DESC_N_INTERFACES, 1, /* bConfigurationValue */                    \
        0, 0x80,                                    /* no string; bus powered, no remote wakeup */                    \
        200,                                        /* 400 mA, as stock v8 asks at high speed */                       \
        /* interface 0: AudioControl, and its header naming interface 1 */                                             \
        9, 4, 0, 0, 0, 0x01, 0x01, 0x00, 0,                                                                            \
        9, CS_INTERFACE, 0x01, 0x00, 0x01, 9, 0, 1, 1, /* HEADER, bcdADC 1.00, wTotalLength 9, one interface: 1 */      \
        /* interface 1: MIDIStreaming */                                                                               \
        9, 4, 1, 0, 2, 0x01, 0x03, 0x00, 0,                                                                            \
        7, CS_INTERFACE, MS_HEADER, 0x00, 0x01, LO(DESC_MS_LEN), HI(DESC_MS_LEN), /* bcdMSC 1.00 */                    \
        PORT(JACK_CTL_EMB_IN, JACK_CTL_EXT_IN, JACK_CTL_EMB_OUT, JACK_CTL_EXT_OUT, 3),                                 \
        PORT(JACK_DIN_EMB_IN, JACK_DIN_EXT_IN, JACK_DIN_EMB_OUT, JACK_DIN_EXT_OUT, 4),                                 \
        BULK_EP(EP_MIDI_OUT, (maxpacket)), MS_EP(JACK_CTL_EMB_IN, JACK_DIN_EMB_IN),                                    \
        BULK_EP(EP_MIDI_IN, (maxpacket)), MS_EP(JACK_CTL_EMB_OUT, JACK_DIN_EMB_OUT)

const __code uint8_t desc_hs_config[DESC_CONFIG_LEN] = {CONFIG(512)};
const __code uint8_t desc_fs_config[DESC_CONFIG_LEN] = {CONFIG(64)};

const __code uint8_t desc_langid[4] = {4, 3, 0x09, 0x04}; /* English (US) */

static const __code char s_mfr[] = "kore2 fw-B";
static const __code char s_product[] = "KORE 2 MIDI";
static const __code char s_controls[] = "Controls";
static const __code char s_din[] = "MIDI DIN";

const __code char *const __code desc_strings[DESC_N_STRINGS] = {0, s_mfr, s_product, s_controls, s_din};
