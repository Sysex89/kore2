/*
 * kore2_fx2: put a firmware image into the KORE 2's FX2LP RAM, and nowhere else.
 * Shared by tools/kore2_load (command line) and kore2view (GUI), so both follow
 * exactly the same rules. docs/FIRMWARE_NOTES.md section 10 has the background.
 *
 * Three parts:
 *   kore2_ihex.c  Intel HEX parsing into a 16 KB RAM image. Pure, no USB.
 *   kore2_c2.c    The same from an FX2 "C2" boot image, which is what the boot
 *                 EEPROM U101 holds and the bench's backup file is. Pure.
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

/* ---- FX2 boot image (kore2_c2.c, pure) ---- */

typedef struct {
    uint16_t vid, pid, did; /* the header's IDs: used by the core only when no firmware answers for it */
    uint8_t config;         /* the header's config byte: b0 400 kHz I2C, b6 DISCON */
    unsigned records;       /* data records; the last one, which starts the 8051, is not counted */
    unsigned end;           /* the offset just past that last record */
} k2_c2_info;

/* Parses a C2 boot image into the RAM image the chip's own boot loader would
 * make of it: an 8-byte header (C2, VID, PID, DID, config), then records of a
 * 16-bit length and a 16-bit address (both MSB first) and the data, the last
 * with bit 15 of its length set and writing 00 to CPUCS (0xE600) to start the
 * 8051. Every other record must lie in RAM, and no address may be loaded
 * twice. Bytes after the last record are ignored (an EEPROM dump is 0xFF
 * there). Returns 0, or -1 with a reason in err. */
int k2_c2_parse(const uint8_t *ee, size_t len, k2_image *im, k2_c2_info *info, char *err, size_t errlen);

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
    uint8_t bus, address; /* the address changes on every replug and renumeration */
    uint16_t vid, pid;    /* 17cc:4712, or 1209:0001 for fw-B */
    uint8_t dev_class;    /* bDeviceClass: ff for stock, fw-A and the FX2's own device, 00 for fw-B */
    uint8_t port[7];      /* the USB port it is plugged into, hub by hub from the root */
    uint8_t port_n;       /* how many of port[] count; 0 if the OS does not say */
} k2_fx2_info;

/* Opens the KORE 2 without claiming anything: 17cc:4712 (stock and fw-A), or
 * else 1209:0001 running fw-B (firmware/), which is accepted only if its bcdDevice
 * is 0xB0nn, since 1209:0001 is pid.codes' shared test ID. The 0xA0 request is
 * answered by the FX2 core whatever runs, so peeks and loads work on both.
 * NULL with a reason in *err. */
k2_fx2 *k2_fx2_open(k2_fx2_info *info, const char **err);
/* Opens whatever device is on the USB port `where` names (the bus and port
 * path an earlier k2_fx2_open gave for the KORE 2), whatever its IDs, if its
 * device class is vendor-specific (ff). This is for the FX2's own built-in
 * device, which the KORE 2 is while no firmware answers for it (tools/fx2/safemode
 * hands EP0 back to the core; a unit with no valid boot EEPROM starts that
 * way): its IDs are the chip's or the EEPROM header's, not ours, so the port
 * is what says it is the same hardware. It answers 0xA0 as every state of the
 * chip does. NULL with a reason in *err, also when where has no port path. */
k2_fx2 *k2_fx2_open_port(const k2_fx2_info *where, k2_fx2_info *info, const char **err);
/* Opens the FX2's bare device, Cypress's 04b4:8613 of the vendor class (ff),
 * which is what the KORE 2 shows when it is plugged in with JP2's cap off:
 * the chip then does not see the boot EEPROM U101 and presents its own
 * device (FIRMWARE_NOTES 10.26). Those IDs are any blank FX2's, not only the
 * KORE 2's, so it refuses when more than one such device is on the bus, and
 * the caller should say which hardware it expects. It answers 0xA0 as every
 * state of the chip does. On Linux the usbtest driver binds to it; nothing
 * here needs an interface, so that is no obstacle. With no boot EEPROM the
 * chip keeps its 8051 in reset over RAM that holds no firmware, so on a
 * handle from here every release is skipped (the 8051 stays in reset)
 * except the one at the end of a verified k2_fx2_load: a peek or a failed
 * ramtest leaves it held where the rules below say "released". 0.10.0.
 * NULL with a reason in *err. */
#define K2_FX2_BARE_VID 0x04b4
#define K2_FX2_BARE_PID 0x8613
k2_fx2 *k2_fx2_open_bare(k2_fx2_info *info, const char **err);
void k2_fx2_close(k2_fx2 *f);
/* Every KORE 2 on the bus now, opening none: 17cc:4712 (NI's firmware from
 * U101, or a fw-A image) and 1209:0001 with fw-B's bcdDevice 0xB0nn, as
 * k2_fx2_open accepts them. The bare chip (04b4:8613) is not listed. Up to
 * max go into out; returns how many there are (which may be more than max),
 * or -1 if libusb could not list the bus. For a loader that watches the bus
 * (firmware/loader). 0.13.0. */
int k2_fx2_list(k2_fx2_info *out, int max);
/* Opens the KORE 2 at which's bus and address (from k2_fx2_list), if a
 * device there still has the same IDs and bcdDevice; a replug or a
 * renumeration gives it a new address, so an old entry finds nothing.
 * NULL with a reason in *err. 0.13.0. */
k2_fx2 *k2_fx2_open_at(const k2_fx2_info *which, k2_fx2_info *info, const char **err);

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
