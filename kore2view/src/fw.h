/*
 * Firmware bench: list the RAM images in a directory, load one into the
 * KORE 2 with libkore2's kore2_fx2 (the same code as tools/kore2_load), and
 * run the image's acceptance checks. Device work runs on a worker thread; the
 * UI copies a status snapshot once a frame.
 *
 * What it writes: FX2 RAM below 0x4000 and CPUCS = 0/1, through 0xA0 only
 * (kore2_fx2.h); for M4 also EP1 commands 0c (LEDs) and 0f (NI's default
 * config), which NI's own host sends on every connect; for M5 also 08 (the
 * LCD: NI's init and one picture). Never the EEPROM: the EE image reads it
 * (fw/eedump), and the bench only peeks the result. A replug restores stock.
 * For fw-B (midi/, a USB-MIDI class device) it also sends MIDI: a note on and
 * off and SysExes with the development ID 7D, to both ports; with a cable from
 * MIDI OUT to MIDI IN the second port's go out of the jack and come back.
 * For SM (fw/safemode) it also loads a second image into RAM: NI's own
 * firmware, read from the backup file of U101, through the FX2 core's own
 * device. That is what the chip does with U101 at every power-up.
 * The rescue (no image of ours, JP2's cap off) loads the same through the
 * bare chip, Cypress's 04b4:8613, which is the KORE 2 when U101 is hidden.
 */
#ifndef FW_H
#define FW_H

#include "source.h"
#include <stddef.h>
#include <stdint.h>

#define FW_MAX 32

typedef enum {
    FW_TEST_NONE, /* load and verify only */
    FW_TEST_M0,   /* fw/m0: magic, boot counter, spin counter (fw/MILESTONES.md M0) */
    FW_TEST_M1,   /* fw/m1: renumerates; descriptors compared with stock's (M1) */
    FW_TEST_M2,   /* fw/m2: as M1, plus EP1 replies compared with stock's (M2) */
    FW_TEST_M3,   /* fw/m3: as M2, plus input reads and reports compared with stock's, then the controls (M3) */
    FW_TEST_M4,   /* fw/m4: as M3, plus 0c/0f compared with stock's, the write counters, and an LED walk (M4) */
    FW_TEST_M5,   /* fw/m5: as M4, plus 08, the splash and a picture sent by the host, both judged by the person (M5) */
    FW_TEST_M6,   /* fw/m6: as M5, plus 06/07 compared with stock's, and MIDI OUT looped to MIDI IN if a cable is there (M6) */
    FW_TEST_EEDUMP, /* fw/eedump: the U101 EEPROM read into RAM by the image, peeked twice, decoded and saved (EE) */
    FW_TEST_SAFEMODE, /* fw/safemode: the image hands EP0 back to the FX2 core; what the bus then shows, a peek through it,
                         and NI's firmware loaded into RAM from the backup of U101 through it (SM) */
    FW_TEST_B0,   /* midi/b0: fw-B enumerates as USB-MIDI, the OS's class driver binds, both ports echo (midi/MILESTONES.md B0) */
    FW_TEST_B1,   /* midi/b1: as B0, with port 2 through the 5-pin jacks and a cable from MIDI OUT to MIDI IN (B1) */
    FW_TEST_B2,   /* midi/b2: as B1 for port 2; port 1 silent at rest, the panel's reads in the peek, then the controls
                     through the live view, which reads fw-B's MIDI (B2) */
    FW_TEST_B3,   /* midi/b3: as B2, plus an LED walk sent as MIDI and judged by the person, and the LED writes in the
                     peek (B3) */
    FW_TEST_B4,   /* midi/b4: as B3, plus the display: the init in the peek, a test card sent as fw-B's SysEx, and the
                     firmware's own view of the last control, both judged by the person (B4) */
    FW_TEST_RESCUE, /* no image of ours: the KORE 2 plugged in with JP2's cap off is the bare FX2 (04b4:8613); NI's
                       firmware from the backup of U101 is loaded into RAM through it, the panel must answer, then the
                       cap goes back on (FIRMWARE_NOTES 10.26, OPEN_QUESTIONS A7) */
    FW_TEST_AUTOLOAD, /* no load by the bench: the installed loader (midi/loader, kore2-midi) must put fw-B into RAM at
                         each plug-in; the bench checks it is the image it names, byte for byte, then the controls (B5) */
} fw_test;

typedef struct {
    char name[64];
    char path[600];
    int ok;        /* parsed cleanly */
    char err[160]; /* why not */
    unsigned bytes, lo, hi;
    fw_test test;
} fw_entry;

/* Fills out[] with the *.ihx files in dir, sorted by name. Returns the count. */
int fw_scan(const char *dir, fw_entry *out, int max);
/* The same over two directories (fw-A's images, then fw-B's), each sorted by
 * name; dir2 may be NULL or missing. */
int fw_scan2(const char *dir, const char *dir2, fw_entry *out, int max);
const char *fw_test_name(fw_test t);
/* The dropdown's rescue entry (FW_TEST_RESCUE), which loads no file of the
 * list: the panel puts it after the images. */
void fw_rescue_entry(fw_entry *e);
/* The dropdown's loader entry (FW_TEST_AUTOLOAD), for the fw-B image the
 * installed loader should hold: the bench loads nothing, the loader does at
 * each plug-in, and the bench compares RAM with image's file. */
void fw_autoload_entry(fw_entry *e, const fw_entry *image);
/* The index of the latest fw-B milestone in list (b4.ihx before b3.ihx), -1 if none. */
int fw_newest_fwb(const fw_entry *list, int n);

typedef enum { CK_WAIT, CK_RUN, CK_PASS, CK_FAIL, CK_SKIP } ck_state;

typedef struct {
    char name[40];
    ck_state st;
    char note[48];
} fw_check;

typedef enum {
    DEV_AS_PLUGGED, /* whatever the EEPROM booted (stock v8 on the test unit) */
    DEV_LOADED,     /* our image is running from RAM */
    DEV_HELD,       /* a load failed with RAM not known-good: 8051 held, must replug */
} dev_ram;

#define FW_LOG 64
#define FW_LOGW 200
#define FW_CHECKS 24 /* M6 has 17; set_checks asserts the bound at compile time */

typedef struct {
    int busy;
    char stage[40];
    unsigned done, total;
    char log[FW_LOG][FW_LOGW]; /* newest last */
    int log_n;
    char title[100]; /* what the checks are for */
    fw_check check[FW_CHECKS];
    int n_check;
    dev_ram dev;
    char dev_image[64];
    int have_peek;
    uint8_t peek[16];
    int inputs; /* the image in RAM reports input (M3 on), so the live view should show it */
    /* M4's LED walk: the LEDs the bench has just lit, for the screen to show
     * next to the controls, and what the person is asked to do (header) */
    int led_show;
    uint8_t led[32];
    char prompt[120];
    /* M5: the picture the bench has just sent to the LCD (1024 bytes, the
     * LCD's page layout), for the screen to show in place of the display */
    int lcd_show;
    uint8_t lcd[1024];
} fw_status;

typedef struct fw_worker fw_worker;

fw_worker *fw_create(void);
void fw_destroy(fw_worker *w); /* waits for a running job: a load is never abandoned half way */
/* Start a job. 0 if started, -1 if a job is already running. */
int fw_start_load(fw_worker *w, const fw_entry *e);
int fw_start_peek(fw_worker *w);
/* The live view, so M2's checks can hold it off the device while they claim
 * the interface (source_hold). Call once, before any job. */
void fw_set_source(fw_worker *w, source *s);
/* The backup of U101 (a u101-*.bin the EE image's check saved) that SM loads
 * NI's firmware from: a file, or a directory to take the newest from. NULL or
 * "": the newest one next to the app, then in the current directory. */
void fw_set_backup(fw_worker *w, const char *path);
void fw_get(fw_worker *w, fw_status *out);
/* What the live view saw, once a frame. This is how the "replug restores
 * stock" check sees stock come back (bcdDevice 0x0008 and input), and how
 * M3's controls check sees the clone's input (its own bcdDevice). */
typedef struct {
    int live;     /* the source has a device open */
    unsigned bcd; /* that device's bcdDevice, 0 if none */
    long events;  /* events so far */
    long kind[5]; /* events so far by k2_event_type */
    uint32_t down; /* buttons held now, by IO bit (M4's answer: Play = bit 14, Stop = bit 15) */
} fw_seen;
void fw_observe_source(fw_worker *w, const fw_seen *s);
/* Writes the device state, the current checklist and every log line since the
 * app started (the panel shows only the newest) to path. 0 on success,
 * otherwise -1 with the reason in err. */
int fw_save_log(fw_worker *w, const char *path, char *err, size_t errlen);

#endif
