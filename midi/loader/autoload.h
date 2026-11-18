/*
 * autoload: put fw-B into the KORE 2's RAM whenever it shows up with NI's
 * firmware, the core of kore2-midi (B5, ../MILESTONES.md). The program polls
 * kal_poll; kore2view's fake bench links the same file and polls it from a
 * thread of its own, so the bench tests the logic the program runs.
 *
 * The rules:
 * - Only 17cc:4712 with a bcdDevice below 0x0100 is loaded: NI's firmware,
 *   as the FX2 booted it from U101 (v8 on the tester's unit, 0x0008). A
 *   fw-A image (0xA0nn) and fw-B (1209:0001, 0xB0nn) are left alone, and so
 *   is the bare chip (04b4:8613, JP2's cap off), which is the rescue's.
 * - Each device instance gets one attempt. An instance is a bus and an
 *   address; a replug or a power cycle gives a new address, so the next
 *   plug-in is tried again, and a failed load is not repeated in a loop.
 * - The load is libkore2's k2_fx2_load with the RAM test first, in the same
 *   hold: RAM below 0x4000 and CPUCS only, through 0xA0, never U101 or the
 *   PSoCs. If the test fails, NI's firmware runs on. If RAM is not known to
 *   be good, the 8051 is left in reset and the line says to unplug.
 * - After a load, the image must come back as 1209:0001 with its own
 *   bcdDevice on the same USB port within KAL_BACK_MS.
 */
#ifndef KORE2_AUTOLOAD_H
#define KORE2_AUTOLOAD_H

#include "kore2_fx2.h"
#include <stddef.h>
#include <stdint.h>

#define KAL_BACK_MS 10000 /* fw-B is off the bus about 1.5 s, then enumerated (2.1 s on the unit) */
#define KAL_TRIED 32

typedef enum {
    KAL_IDLE,     /* nothing to do: no KORE 2 with NI's firmware that was not tried already */
    KAL_LOADED,   /* loaded and released; waiting for the image to come back */
    KAL_RUNNING,  /* the image came back on the bus after a load */
    KAL_FAILED,   /* a load failed with NI's firmware still running, or the image did not come back */
    KAL_HELD,     /* a load failed with RAM not known to be good: the 8051 is held, unplug the KORE 2 */
} kal_result;

typedef struct {
    k2_image im;    /* the image to load */
    unsigned bcd;   /* its bcdDevice (0xB0nn), from its device descriptor */
    char name[64];  /* for the log, e.g. "b4.ihx" */
    uint32_t crc;   /* CRC-32 of the image's bytes in address order, for --version and the log */
    k2_fx2_cb cb;   /* every line goes to cb.log */
    int only;       /* 1: only the device at only_bus/only_addr (udev and systemd name it) */
    uint8_t only_bus, only_addr;
    struct {
        uint8_t bus, addr;
    } tried[KAL_TRIED]; /* a ring of device instances already tried */
    int n_tried;
    int pending;        /* a load is out: waiting for the image on pend's port */
    k2_fx2_info pend;
    uint64_t pend_since;
    unsigned loads, running, failed; /* counts, for the log */
} kal;

/* Parses the image (Intel HEX text, as midi/build/b<N>.ihx) and finds its
 * bcdDevice. 0, or -1 with a reason in err. */
int kal_init(kal *k, const char *name, const char *ihx, size_t len, char *err, size_t errlen);
/* One look at the bus at time now_ms (any clock in milliseconds that only
 * goes forward). Loads at most one device per call. */
kal_result kal_poll(kal *k, uint64_t now_ms);
/* 1 if info is NI's firmware, the only thing kal_poll loads. */
int kal_is_stock(const k2_fx2_info *info);

#endif
