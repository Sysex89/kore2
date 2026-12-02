/*
 * fw-B's USB descriptors: a USB-MIDI 1.0 class device (USB Device Class
 * Definition for MIDI Devices 1.0, laid out as its Appendix B example), so
 * every OS's class driver binds without a vendor driver.
 *
 *   Interface 0  AudioControl (class 1, subclass 1), no endpoints; required by
 *                the class, it only points at interface 1.
 *   Interface 1  MIDIStreaming (class 1, subclass 3): bulk EP2 OUT and EP6 IN.
 *   Port 1       "Controls", cable 0: the panel's controls, and the host's
 *                LED and LCD messages (from B2 on).
 *   Port 2       "MIDI DIN", cable 1: the 5-pin MIDI IN and OUT (from B1 on).
 *
 * Each port has the class's four jacks: an embedded IN jack the host's OUT
 * endpoint feeds, an external OUT jack it drives, an external IN jack, and an
 * embedded OUT jack that feeds the host's IN endpoint. A packet's cable
 * number is the jack's place in its endpoint's list (desc.c).
 *
 * USB ID: 1209:0001, pid.codes' test PID, until the project has a PID of its
 * own (firmware/MILESTONES.md). bcdDevice is 0xB000 + the milestone for the full
 * image (B4 is 0xB004) and 0xB080 + the version for the stored image (S1 is
 * 0xB081), so tools tell fw-B (0xB0nn) from stock (0x0008) and fw-A (0xA0nn).
 */
#ifndef FWB_DESC_H
#define FWB_DESC_H

#include "fx2regs.h"

#ifndef FWB_BCD
#define FWB_BCD 0xB000
#endif
#define FWB_VID 0x1209
#define FWB_PID 0x0001

#define DESC_DEVICE_LEN 18
#define DESC_QUALIFIER_LEN 10
#define DESC_CONFIG_LEN 133 /* the same layout at both speeds; only wMaxPacketSize differs */
#define DESC_MS_LEN 97      /* the MIDIStreaming class-specific part, MS header to the last endpoint */
#define DESC_N_INTERFACES 2
#define DESC_N_STRINGS 5    /* index 0 is the LANGID list */

/* Endpoints: MIDI from the host on EP2 OUT, to the host on EP6 IN. Bulk at
 * high speed must declare 512 bytes; full speed allows at most 64. The
 * firmware sends IN packets of at most 64 bytes (16 events) at either speed. */
#define EP_MIDI_OUT 0x02
#define EP_MIDI_IN 0x86
#define MIDI_IN_PACKET_MAX 64

/* Jack IDs (desc.c). The cable numbers follow from the endpoint lists. */
#define JACK_CTL_EMB_IN 1
#define JACK_CTL_EXT_IN 2
#define JACK_CTL_EMB_OUT 3
#define JACK_CTL_EXT_OUT 4
#define JACK_DIN_EMB_IN 5
#define JACK_DIN_EXT_IN 6
#define JACK_DIN_EMB_OUT 7
#define JACK_DIN_EXT_OUT 8
#define CABLE_CONTROLS 0
#define CABLE_DIN 1

extern const __code uint8_t desc_device[DESC_DEVICE_LEN];
extern const __code uint8_t desc_qualifier[DESC_QUALIFIER_LEN];
extern const __code uint8_t desc_hs_config[DESC_CONFIG_LEN]; /* type byte patched when sent as other-speed */
extern const __code uint8_t desc_fs_config[DESC_CONFIG_LEN];
extern const __code uint8_t desc_langid[4];
/* ASCII; sent as UTF-16LE. Index 1..4. Each must stay under 31 characters. */
extern const __code char *const __code desc_strings[DESC_N_STRINGS];

#endif
