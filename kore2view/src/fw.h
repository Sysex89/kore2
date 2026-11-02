/*
 * Firmware bench: list the RAM images in a directory, load one into the
 * KORE 2 with libkore2's kore2_fx2 (the same code as tools/kore2_load), and
 * run the image's acceptance checks. Device work runs on a worker thread; the
 * UI copies a status snapshot once a frame.
 *
 * What it writes: FX2 RAM below 0x4000 and CPUCS = 0/1, through 0xA0 only
 * (kore2_fx2.h). Never the EEPROM, never the PSoCs. A replug restores stock.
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
const char *fw_test_name(fw_test t);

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
#define FW_CHECKS 10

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
void fw_get(fw_worker *w, fw_status *out);
/* Called once a frame with the live input source's state; this is how the
 * "replug restores stock" check sees the device come back. */
void fw_observe_source(fw_worker *w, int live, long n_events);
/* Writes the device state, the current checklist and every log line since the
 * app started (the panel shows only the newest) to path. 0 on success,
 * otherwise -1 with the reason in err. */
int fw_save_log(fw_worker *w, const char *path, char *err, size_t errlen);

#endif
