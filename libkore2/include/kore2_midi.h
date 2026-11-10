/*
 * kore2_midi: host side of fw-B (midi/), the KORE 2 as a USB-MIDI 1.0 class
 * device on 1209:0001 (pid.codes' test ID, so only with bcdDevice 0xB0nn).
 *
 * Two parts:
 *   kore2_umidi.c  MIDI bytes to and from 4-byte USB-MIDI events (USB MIDI
 *                  1.0, chapter 4). Pure, no USB, unit-tested.
 *   kore2_midi.c   libusb: takes the MIDIStreaming interface from the OS's
 *                  class driver, and moves events on EP2 OUT and EP6 IN.
 *
 * This is the firmware bench's way to the device (kore2view): it needs no
 * ALSA, CoreMIDI or WinMM, sees every event and packet as it is, and says
 * whether the OS's class driver had bound. It takes the device away from that
 * driver while it is open, so no other MIDI program sees the KORE 2 meanwhile;
 * k2m_close() hands it back. A program that only wants MIDI from the KORE 2
 * should use the OS's MIDI API: that is what class compliance is for, and on
 * Windows libusb cannot open a device the class driver holds at all.
 *
 * The two ports (midi/common/desc.h): cable 0 "Controls" (the panel), cable 1
 * "MIDI DIN" (the 5-pin jacks).
 */
#ifndef KORE2_MIDI_H
#define KORE2_MIDI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define K2M_VID 0x1209
#define K2M_PID 0x0001
#define K2M_CABLE_CONTROLS 0
#define K2M_CABLE_DIN 1

/* ---- events (kore2_umidi.c, pure) ---- */

/* An event is 4 bytes: byte 0 = cable number (high nibble) and Code Index
 * Number (low nibble), bytes 1..3 = MIDI bytes, zero-padded. */
#define K2M_CABLE(ev) ((ev)[0] >> 4)
#define K2M_CIN(ev) ((ev)[0] & 0x0F)

#define K2M_E_BAD (-1)   /* the bytes are not whole MIDI messages */
#define K2M_E_SPACE (-2) /* more events than the buffer holds */

/* Packs MIDI bytes into events for one cable (0..15). The bytes must be whole
 * messages: channel messages (running status allowed), system common, SysEx
 * from F0 to F7 (3 bytes per event), real-time bytes anywhere. Returns the
 * number of events written to events[] (4 bytes each), K2M_E_SPACE if they do
 * not fit in max_events, or K2M_E_BAD for a data byte with no status before
 * it, a message cut short by a status byte or by the end, or a SysEx with no
 * F7. The undefined F4 and F5, and an F7 outside a SysEx, go as one-byte
 * events, as fw-B's own parser sends them (midi/common/din.c). */
int k2m_pack(int cable, const uint8_t *midi, size_t n, uint8_t *events, size_t max_events);

/* The MIDI bytes one event carries, into out: 1 to 3, or 0 for the reserved
 * CINs 0 and 1 (hosts may pad a packet with zeros). */
int k2m_unpack(const uint8_t ev[4], uint8_t out[3]);

/* ---- the device (kore2_midi.c, libusb) ---- */

typedef struct k2m_dev k2m_dev;

typedef struct {
    uint16_t vid, pid, bcd_device;
    uint8_t bus, address;
    /* Whether a driver of the OS held each interface when it was opened
     * (0 = AudioControl, 1 = MIDIStreaming): 1 yes, 0 no, -1 if the OS does
     * not say (Windows). */
    int driver[2];
} k2m_info;

#define K2M_PACKET_EVENTS 128 /* a 512-byte packet; fw-B sends at most 16 per packet */

/* Opens fw-B's device and claims its MIDIStreaming interface. A class driver
 * of the OS is detached first, from both interfaces (on Linux snd-usb-audio
 * binds the AudioControl interface and holds the other through it, so taking
 * only the second would leave a sound card with dead ports behind).
 * NULL with a reason in *err. */
k2m_dev *k2m_open(k2m_info *info, const char **err);
/* Releases the interface and asks the OS to bind its driver again. */
void k2m_close(k2m_dev *d);

/* Sends n events. Returns how many the device took: n, or fewer if it stopped
 * taking them for timeout_ms (fw-B holds events for the DIN port back while
 * its send ring is full, 3,125 bytes a second); or a negative libusb error if
 * none went. One thread at a time. */
int k2m_send(k2m_dev *d, const uint8_t *events, size_t n, unsigned timeout_ms);
/* Reads the events of the device's next packet into events[], which should
 * hold K2M_PACKET_EVENTS. Returns the count, 0 on timeout, or a negative
 * libusb error. One thread at a time; it may be a different thread from the
 * sender's. */
int k2m_recv(k2m_dev *d, uint8_t *events, size_t max_events, unsigned timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
