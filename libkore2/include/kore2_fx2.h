/*
 * kore2_fx2: put a firmware image into the KORE 2's FX2LP RAM, and nowhere else.
 * Shared by tools/kore2_load (command line) and kore2view (GUI), so both follow
 * exactly the same rules. docs/FIRMWARE_NOTES.md section 10 has the background.
 *
 * Two parts:
 *   kore2_ihex.c  Intel HEX parsing into a 16 KB RAM image. Pure, no USB.
 *   kore2_fx2.c   0xA0 vendor requests (libusb). Needs no interface claim, so it
 *                 works while snd-usb-caiaq or libkore2's own handle is attached.
 *
 * What it can write: bmRequestType 0x40, bRequest 0xA0, wValue = a RAM address
 * below 0x4000, at most 16 bytes at a time, and CPUCS (0xE600) with the value
 * 0x00 or 0x01 only. That is the hold, upload, release sequence NI's own
 * loaders use. Nothing here sends 0xA2/0xA3/0xA8/0xA9 (EEPROM requests), uses
 * EP1, or reaches the EEPROM (U101) or the PSoCs. A power cycle restores the
 * stock firmware from U101.
 *
 * It also reads: standard GET_DESCRIPTOR (k2_fx2_get_descriptor), which every
 * firmware answers and which changes nothing, so the firmware bench can compare
 * a clone's descriptors with stock's.
 *
 * Release policy: the 8051 is only released when RAM is known to be good.
 *   peek     reads only, so it always releases.
 *   ramtest  releases only if the original bytes were restored and verified.
 *   load     releases only if the whole 16 KB read back as intended.
 * Otherwise the 8051 is LEFT IN RESET; the caller must tell the user to unplug.
 */
#ifndef KORE2_FX2_H
#define KORE2_FX2_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define K2_RAM_SIZE 0x4000

/* ---- Intel HEX (kore2_ihex.c, pure) ---- */

typedef struct {
    uint8_t data[K2_RAM_SIZE];
    uint8_t set[K2_RAM_SIZE]; /* 1 where the file gives a byte */
    unsigned bytes, lo, hi;   /* hi is exclusive */
} k2_image;

/* Parse Intel HEX text (data records and one EOF record only, all inside RAM,
 * no address twice, checksums checked). Returns 0, or -1 with a reason in err. */
int k2_ihex_parse(const char *text, size_t len, k2_image *im, char *err, size_t errlen);
/* Same, from a file. The reason names the file and line. */
int k2_ihex_load(const char *path, k2_image *im, char *err, size_t errlen);
/* Find a NUL-terminated string in the image (e.g. a firmware id); 1 if present. */
int k2_image_has(const k2_image *im, const char *s);

/* ---- RAM access over 0xA0 (kore2_fx2.c, libusb) ---- */

typedef struct k2_fx2 k2_fx2;

/* Every step reports through these. Both may be NULL. */
typedef struct {
    void (*log)(void *user, const char *line);                                       /* one line per step */
    void (*progress)(void *user, const char *stage, unsigned done, unsigned total); /* byte counts */
    void *user;
} k2_fx2_cb;

typedef struct {
    uint16_t bcd_device;
    uint8_t bus, address; /* change on every replug */
    uint16_t vid, pid;    /* 17cc:4712, or 1209:0001 for fw-B */
} k2_fx2_info;

/* Opens the KORE 2 without claiming anything: 17cc:4712 (stock and fw-A), or
 * else 1209:0001 running fw-B (midi/), which is accepted only if its bcdDevice
 * is 0xB0nn, since 1209:0001 is pid.codes' shared test ID. The 0xA0 request is
 * answered by the FX2 core whatever runs, so peeks and loads work on both.
 * NULL with a reason in *err. */
k2_fx2 *k2_fx2_open(k2_fx2_info *info, const char **err);
void k2_fx2_close(k2_fx2 *f);

typedef enum {
    K2_FX2_OK = 0,       /* done, 8051 released */
    K2_FX2_NOT_HELD,     /* the hold failed or a read failed before any write: RAM untouched, 8051 running */
    K2_FX2_FAILED,       /* a test failed but RAM was restored: 8051 released, stock still runs */
    K2_FX2_LEFT_HELD,    /* RAM not in a known-good state: 8051 LEFT IN RESET, unplug the device */
} k2_fx2_result;

/* Hold, read len bytes at addr, ALWAYS release. Restarts whatever firmware runs. */
k2_fx2_result k2_fx2_peek(k2_fx2 *f, unsigned addr, uint8_t *buf, unsigned len, const k2_fx2_cb *cb);

/* Hold, save 256 bytes at addr, write a pattern, read it back, restore, verify,
 * release. *pattern_ok says whether the pattern read back. */
#define K2_RAMTEST_LEN 256
#define K2_RAMTEST_ADDR 0x3E00
k2_fx2_result k2_fx2_ramtest(k2_fx2 *f, unsigned addr, int *pattern_ok, const k2_fx2_cb *cb);

/* Hold, optionally run the ramtest first (inside the same hold, so the stock
 * firmware is only lost once the test has passed), clear all 16 KB, write the
 * image, read all 16 KB back, release. */
k2_fx2_result k2_fx2_load(k2_fx2 *f, const k2_image *im, int ramtest_first, const k2_fx2_cb *cb);

/* Standard GET_DESCRIPTOR straight from the device (not the kernel's cache):
 * type 1 device, 2 config, 3 string (langid 0x0409 for 1..n), 6 qualifier,
 * 7 other-speed config. Returns the byte count, or a negative libusb error
 * (LIBUSB_ERROR_PIPE = -9 when the device stalls the request). */
int k2_fx2_get_descriptor(k2_fx2 *f, uint8_t type, uint8_t index, uint16_t langid, uint8_t *buf, int len);

/* Whether a driver of the OS holds an interface now: 1 yes, 0 no, -1 if the
 * OS does not say (Windows) or the call failed. It asks, and changes nothing.
 * For fw-B this is how the bench sees the OS's MIDI class driver bind
 * (interface 0 AudioControl, 1 MIDIStreaming); for stock and fw-A, interface
 * 0 is snd-usb-caiaq's on Linux. */
int k2_fx2_driver_active(k2_fx2 *f, int iface);

#ifdef __cplusplus
}
#endif

#endif
