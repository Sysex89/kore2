/*
 * kore2_load: put a firmware image into the KORE 2's RAM (and nowhere else).
 * Any image: the firmware in ../firmware, or the tool images in fx2/. Works
 * on NI's firmware and on fw-B, through the 0xA0 request the FX2 core answers
 * itself (docs/FIRMWARE_NOTES.md section 10).
 *
 *   kore2_load check FILE.ihx                     parse only, no USB
 *   kore2_load peek <addr> <len> [--out FILE]     hold the 8051, read RAM, ALWAYS release;
 *                                                 with --out the bytes go to FILE as well
 *   kore2_load ramtest --yes-write-ram [addr]     hold, save 256 bytes, write a pattern,
 *                                                 read it back, restore, verify, release
 *   kore2_load load FILE.ihx --yes-load-ram       hold, clear RAM, write the image,
 *                                                 read it all back, release
 *   kore2_load --version
 *
 * All device access is in kore2_fx2.c (shared with kore2view); its header lists
 * exactly what can be written and when the 8051 is released. In short: RAM below
 * 0x4000 and CPUCS = 0/1 through 0xA0, nothing else; never the EEPROM or the
 * PSoCs. If RAM is not known to be good, the 8051 is LEFT IN RESET and this
 * tool says so; unplug the device.
 *
 * Control transfers need no interface claim, so no driver is detached.
 * Build: make -C tools   (root, or the udev rule in ../README.md)
 */
#include "kore2_fx2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef KORE2_VERSION
#define KORE2_VERSION "unknown"
#endif

static void log_line(void *user, const char *line)
{
    (void)user;
    printf("%s\n", line);
}

static const k2_fx2_cb CB = {log_line, NULL, NULL};

static void hexdump(unsigned base, const uint8_t *b, unsigned n)
{
    for (unsigned i = 0; i < n; i += 16) {
        printf("%04x:", base + i);
        for (unsigned j = i; j < i + 16 && j < n; j++)
            printf(" %02x", b[j]);
        printf("\n");
    }
}

static int usage(const char *p)
{
    fprintf(stderr,
            "usage: %s check FILE.ihx\n"
            "       %s peek <addr> <len> [--out FILE]\n"
            "       %s ramtest --yes-write-ram [addr]\n"
            "       %s load FILE.ihx --yes-load-ram\n"
            "       %s --version\n",
            p, p, p, p, p);
    return 1;
}

static int parse(const char *path, k2_image *im)
{
    char err[200];
    if (k2_ihex_load(path, im, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return -1;
    }
    return 0;
}

/* 0 ok, 3 device-side failure (as before the move to kore2_fx2.c). */
static int exit_code(k2_fx2_result r) { return r == K2_FX2_OK ? 0 : 3; }

int main(int argc, char **argv)
{
    static k2_image im;
    static uint8_t buf[K2_RAM_SIZE];

    if (argc >= 2 && !strcmp(argv[1], "--version")) {
        printf("kore2_load %s\n", KORE2_VERSION);
        return 0;
    }
    if (argc < 2)
        return usage(argv[0]);

    if (!strcmp(argv[1], "check") && argc == 3) {
        if (parse(argv[2], &im))
            return 1;
        if (im.lo != 0)
            fprintf(stderr, "warning: image starts at 0x%04x, not 0x0000; the 8051 resets to 0x0000\n", im.lo);
        printf("%s: %u bytes in 0x%04x..0x%04x, checksums ok\n", argv[2], im.bytes, im.lo, im.hi - 1);
        return 0;
    }

    enum { PEEK, RAMTEST, LOAD } mode;
    unsigned addr = K2_RAMTEST_ADDR, len = 0;
    const char *out = NULL;
    if (!strcmp(argv[1], "peek") && (argc == 4 || (argc == 6 && !strcmp(argv[4], "--out")))) {
        mode = PEEK;
        addr = (unsigned)strtoul(argv[2], NULL, 0);
        len = (unsigned)strtoul(argv[3], NULL, 0);
        if (argc == 6)
            out = argv[5];
        if (!len || addr + len > K2_RAM_SIZE) {
            fprintf(stderr, "range must lie inside 0x0000..0x3FFF\n");
            return 1;
        }
    } else if (!strcmp(argv[1], "ramtest") && (argc == 3 || argc == 4) && !strcmp(argv[2], "--yes-write-ram")) {
        mode = RAMTEST;
        if (argc == 4)
            addr = (unsigned)strtoul(argv[3], NULL, 0);
        if (addr + K2_RAMTEST_LEN > K2_RAM_SIZE) {
            fprintf(stderr, "test range must lie inside 0x0000..0x3FFF\n");
            return 1;
        }
    } else if (!strcmp(argv[1], "load") && argc == 4 && !strcmp(argv[3], "--yes-load-ram")) {
        mode = LOAD;
        if (parse(argv[2], &im))
            return 1;
    } else
        return usage(argv[0]);

    printf("kore2_load %s\n", KORE2_VERSION);
    const char *err;
    k2_fx2_info info;
    k2_fx2 *f = k2_fx2_open(&info, &err);
    if (!f) {
        fprintf(stderr, "%s\n", err);
        return 2;
    }
    printf("device %04x:%04x, bcdDevice 0x%04x\n", info.vid, info.pid, info.bcd_device);

    int rc;
    if (mode == PEEK) {
        k2_fx2_result r = k2_fx2_peek(f, addr, buf, len, &CB);
        if (r == K2_FX2_OK) {
            /* with a file, the screen gets the first 64 bytes only (an 8 KB dump is 512 lines) */
            hexdump(addr, buf, out && len > 64 ? 64 : len);
            if (out) {
                FILE *fp = fopen(out, "wb");
                if (!fp || fwrite(buf, 1, len, fp) != len || fclose(fp)) {
                    fprintf(stderr, "cannot write %s\n", out);
                    r = K2_FX2_FAILED;
                } else
                    printf("%u bytes from 0x%04x written to %s\n", len, addr, out);
            }
        }
        rc = exit_code(r);
    } else if (mode == RAMTEST) {
        int ok;
        rc = exit_code(k2_fx2_ramtest(f, addr, &ok, &CB));
    } else {
        /* The command line keeps ramtest as its own step (tools/README.txt item 6). */
        rc = exit_code(k2_fx2_load(f, &im, 0, &CB));
    }
    k2_fx2_close(f);
    return rc;
}
