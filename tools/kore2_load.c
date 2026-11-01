/*
 * kore2_load: put a firmware image into the KORE 2's RAM (and nowhere else).
 * Stages 3 and 4 of FIRMWARE_NOTES.md section 10, for the clean-room firmware
 * in fw/. Needs the 0xA0 path that kore2_a0 has already shown to work.
 *
 *   kore2_load check FILE.ihx                     parse only, no USB
 *   kore2_load peek <addr> <len>                  hold the 8051, read RAM, ALWAYS release
 *   kore2_load ramtest --yes-write-ram [addr]     hold, save 256 bytes, write a pattern,
 *                                                 read it back, restore, verify, release
 *   kore2_load load FILE.ihx --yes-load-ram       hold, clear RAM, write the image,
 *                                                 read it all back, release
 *   kore2_load --version
 *
 * What it can write: bmRequestType 0x40, bRequest 0xA0, wValue = a RAM address
 * below 0x4000, at most 16 bytes at a time, and CPUCS (0xE600) with the value
 * 0x00 or 0x01 only. That is the hold, upload, release sequence NI's own
 * loaders use. Nothing here sends 0xA2/0xA3/0xA8/0xA9 (EEPROM requests), uses
 * EP1, or reaches the EEPROM or the PSoCs. A power cycle restores the stock
 * firmware from U101.
 *
 * Failure handling. Release is only ever done when RAM is known to be good:
 *  - peek: reads only, so it always releases.
 *  - ramtest: releases only if the original bytes were restored and verified.
 *  - load: releases only if the whole image read back correctly.
 * Otherwise the 8051 is LEFT IN RESET and the tool says so; unplug the device.
 *
 * Control transfers need no interface claim, so no driver is detached.
 * Build: make -C tools kore2_load   (root or the udev rule in kore2_probe.c)
 */
#include <libusb-1.0/libusb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef KORE2_VERSION
#define KORE2_VERSION "unknown"
#endif

#define VID 0x17cc
#define PID 0x4712
#define RAM_SIZE 0x4000
#define CHUNK 16
#define TIMEOUT_MS 1000
#define TEST_LEN 256
#define TEST_ADDR_DEFAULT 0x3E00

/* ---- the only two ways this tool talks to the device ---- */

static int ram_read(libusb_device_handle *h, unsigned addr, unsigned char *buf, unsigned len)
{
    unsigned got = 0;
    while (got < len) {
        unsigned n = len - got < CHUNK ? len - got : CHUNK;
        if (addr + got + n > RAM_SIZE)
            return -1;
        int rc = libusb_control_transfer(h, 0xC0, 0xA0, (uint16_t)(addr + got), 0, buf + got,
                                         (uint16_t)n, TIMEOUT_MS);
        if (rc != (int)n)
            return -1;
        got += n;
    }
    return 0;
}

static int ram_write(libusb_device_handle *h, unsigned addr, const unsigned char *buf, unsigned len)
{
    unsigned put = 0;
    while (put < len) {
        unsigned n = len - put < CHUNK ? len - put : CHUNK;
        unsigned char tmp[CHUNK];
        if (addr + put + n > RAM_SIZE)
            return -1;
        memcpy(tmp, buf + put, n);
        int rc = libusb_control_transfer(h, 0x40, 0xA0, (uint16_t)(addr + put), 0, tmp,
                                         (uint16_t)n, TIMEOUT_MS);
        if (rc != (int)n)
            return -1;
        put += n;
    }
    return 0;
}

/* CPUCS = 1 (hold in reset) or 0 (run). No other value can be sent. */
static int cpucs_set(libusb_device_handle *h, int hold)
{
    unsigned char v = hold ? 1 : 0;
    return libusb_control_transfer(h, 0x40, 0xA0, 0xE600, 0, &v, 1, TIMEOUT_MS) == 1 ? 0 : -1;
}

static int cpucs_get(libusb_device_handle *h, unsigned char *v)
{
    return libusb_control_transfer(h, 0xC0, 0xA0, 0xE600, 0, v, 1, TIMEOUT_MS) == 1 ? 0 : -1;
}

/* ---- Intel HEX ---- */

static int hexval(const char *s, int n, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else return -1;
        v = v * 16 + d;
    }
    *out = v;
    return 0;
}

typedef struct {
    unsigned char data[RAM_SIZE];
    unsigned char set[RAM_SIZE];
    unsigned bytes, lo, hi; /* hi is exclusive */
} image;

/* Returns 0 on success; prints the reason and returns -1 otherwise. */
static int load_ihx(const char *path, image *im)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return -1;
    }
    memset(im, 0, sizeof *im);
    im->lo = RAM_SIZE;
    char line[600];
    int ln = 0, eof = 0;
    while (fgets(line, sizeof line, f)) {
        ln++;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' '))
            line[--n] = 0;
        if (!n)
            continue;
        unsigned len, addr, type, sum = 0, v;
        if (line[0] != ':' || n < 11 || hexval(line + 1, 2, &len) || hexval(line + 3, 4, &addr) ||
            hexval(line + 7, 2, &type) || n != 11 + 2 * len) {
            fprintf(stderr, "%s:%d: malformed record\n", path, ln);
            fclose(f);
            return -1;
        }
        sum = len + (addr >> 8) + (addr & 0xff) + type;
        unsigned char b[256];
        for (unsigned i = 0; i < len; i++) {
            if (hexval(line + 9 + 2 * i, 2, &v)) {
                fprintf(stderr, "%s:%d: bad hex\n", path, ln);
                fclose(f);
                return -1;
            }
            b[i] = (unsigned char)v;
            sum += v;
        }
        if (hexval(line + 9 + 2 * len, 2, &v) || ((sum + v) & 0xff)) {
            fprintf(stderr, "%s:%d: checksum error\n", path, ln);
            fclose(f);
            return -1;
        }
        if (type == 1) {
            eof = 1;
            break;
        }
        if (type != 0) {
            fprintf(stderr, "%s:%d: record type %u not supported (RAM image only)\n", path, ln, type);
            fclose(f);
            return -1;
        }
        if (addr + len > RAM_SIZE) {
            fprintf(stderr, "%s:%d: data at 0x%04x..0x%04x is outside RAM (0x0000..0x3FFF)\n", path, ln,
                    addr, addr + len - 1);
            fclose(f);
            return -1;
        }
        for (unsigned i = 0; i < len; i++) {
            if (im->set[addr + i]) {
                fprintf(stderr, "%s:%d: address 0x%04x written twice\n", path, ln, addr + i);
                fclose(f);
                return -1;
            }
            im->data[addr + i] = b[i];
            im->set[addr + i] = 1;
            im->bytes++;
            if (addr + i < im->lo) im->lo = addr + i;
            if (addr + i + 1 > im->hi) im->hi = addr + i + 1;
        }
    }
    fclose(f);
    if (!eof) {
        fprintf(stderr, "%s: no end-of-file record\n", path);
        return -1;
    }
    if (!im->bytes) {
        fprintf(stderr, "%s: no data\n", path);
        return -1;
    }
    if (im->lo != 0)
        fprintf(stderr, "warning: image starts at 0x%04x, not 0x0000; the 8051 resets to 0x0000\n", im->lo);
    return 0;
}

/* ---- helpers ---- */

static void hexdump(unsigned base, const unsigned char *b, unsigned n)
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
            "       %s peek <addr> <len>\n"
            "       %s ramtest --yes-write-ram [addr]\n"
            "       %s load FILE.ihx --yes-load-ram\n"
            "       %s --version\n",
            p, p, p, p, p);
    return 1;
}

static libusb_device_handle *open_dev(libusb_context **ctx)
{
    if (libusb_init(ctx) < 0) {
        fprintf(stderr, "libusb_init failed\n");
        return NULL;
    }
    libusb_device_handle *h = libusb_open_device_with_vid_pid(*ctx, VID, PID);
    if (!h) {
        fprintf(stderr, "cannot open %04x:%04x (not present, or no permission: try sudo or the udev rule)\n", VID,
                PID);
        libusb_exit(*ctx);
        return NULL;
    }
    struct libusb_device_descriptor d;
    libusb_get_device_descriptor(libusb_get_device(h), &d);
    printf("bcdDevice 0x%04x\n", d.bcdDevice);
    return h;
}

static int hold(libusb_device_handle *h)
{
    unsigned char c = 0xff;
    if (cpucs_get(h, &c))
        printf("CPUCS read failed; continuing is pointless\n");
    else
        printf("CPUCS before: 0x%02x\n", c);
    if (c == 0xff || cpucs_set(h, 1)) {
        printf("hold failed; nothing was changed\n");
        return -1;
    }
    printf("8051 held in reset\n");
    return 0;
}

static void release(libusb_device_handle *h)
{
    if (cpucs_set(h, 0))
        printf("!! release failed: unplug the device to restore it\n");
    else
        printf("released (CPUCS=0): the 8051 restarts from 0x0000\n");
}

static void left_held(void)
{
    printf("!! 8051 LEFT IN RESET: RAM is not in a known-good state. Unplug the device and plug it in again; "
           "the stock firmware reloads from U101.\n");
}

/* ---- commands ---- */

static int cmd_peek(libusb_device_handle *h, unsigned addr, unsigned len)
{
    static unsigned char buf[RAM_SIZE];
    if (!len || addr + len > RAM_SIZE) {
        fprintf(stderr, "range must lie inside 0x0000..0x3FFF\n");
        return 1;
    }
    if (hold(h))
        return 3;
    int rc = ram_read(h, addr, buf, len);
    release(h);
    if (rc) {
        printf("read failed\n");
        return 3;
    }
    hexdump(addr, buf, len);
    return 0;
}

static int cmd_ramtest(libusb_device_handle *h, unsigned addr)
{
    unsigned char orig[TEST_LEN], pat[TEST_LEN], back[TEST_LEN];
    if (addr + TEST_LEN > RAM_SIZE) {
        fprintf(stderr, "test range must lie inside 0x0000..0x3FFF\n");
        return 1;
    }
    for (unsigned i = 0; i < TEST_LEN; i++)
        pat[i] = (unsigned char)(i * 7 + 0x5a);
    if (hold(h))
        return 3;
    if (ram_read(h, addr, orig, TEST_LEN)) {
        printf("could not read the original %u bytes at 0x%04x; nothing written\n", TEST_LEN, addr);
        release(h); /* only reads happened, RAM is untouched */
        return 3;
    }
    int wrote = !ram_write(h, addr, pat, TEST_LEN);
    int match = wrote && !ram_read(h, addr, back, TEST_LEN) && !memcmp(back, pat, TEST_LEN);
    printf("pattern write + readback of %u bytes at 0x%04x: %s\n", TEST_LEN, addr, match ? "OK" : "FAILED");
    int restored = !ram_write(h, addr, orig, TEST_LEN) && !ram_read(h, addr, back, TEST_LEN) &&
                   !memcmp(back, orig, TEST_LEN);
    printf("original bytes restored and verified: %s\n", restored ? "yes" : "NO");
    if (!restored) {
        left_held();
        return 3;
    }
    release(h);
    return match ? 0 : 3;
}

static int cmd_load(libusb_device_handle *h, const image *im)
{
    static unsigned char zero[RAM_SIZE], back[RAM_SIZE];
    printf("image: %u bytes in 0x%04x..0x%04x\n", im->bytes, im->lo, im->hi - 1);
    if (hold(h))
        return 3;
    /* Clear all of RAM first so the new firmware does not see v8's leftovers. */
    if (ram_write(h, 0, zero, RAM_SIZE)) {
        printf("clearing RAM failed\n");
        left_held();
        return 3;
    }
    unsigned i = 0;
    int ok = 1;
    while (i < RAM_SIZE && ok) {
        if (!im->set[i]) {
            i++;
            continue;
        }
        unsigned j = i;
        while (j < RAM_SIZE && im->set[j] && j - i < CHUNK * 16)
            j++;
        ok = !ram_write(h, i, im->data + i, j - i);
        i = j;
    }
    if (!ok) {
        printf("writing the image failed\n");
        left_held();
        return 3;
    }
    if (ram_read(h, 0, back, RAM_SIZE)) {
        printf("reading RAM back failed\n");
        left_held();
        return 3;
    }
    for (unsigned a = 0; a < RAM_SIZE; a++) {
        unsigned char want = im->set[a] ? im->data[a] : 0;
        if (back[a] != want) {
            printf("verify FAILED at 0x%04x: wrote %02x, read %02x\n", a, want, back[a]);
            left_held();
            return 3;
        }
    }
    printf("RAM cleared, image written, all %u bytes read back identical\n", RAM_SIZE);
    release(h);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--version")) {
        printf("kore2_load %s\n", KORE2_VERSION);
        return 0;
    }
    if (argc < 2)
        return usage(argv[0]);

    if (!strcmp(argv[1], "check") && argc == 3) {
        static image im;
        if (load_ihx(argv[2], &im))
            return 1;
        printf("%s: %u bytes in 0x%04x..0x%04x, checksums ok\n", argv[2], im.bytes, im.lo, im.hi - 1);
        return 0;
    }

    enum { PEEK, RAMTEST, LOAD } mode;
    unsigned addr = TEST_ADDR_DEFAULT, len = 0;
    static image im;
    if (!strcmp(argv[1], "peek") && argc == 4) {
        mode = PEEK;
        addr = (unsigned)strtoul(argv[2], NULL, 0);
        len = (unsigned)strtoul(argv[3], NULL, 0);
    } else if (!strcmp(argv[1], "ramtest") && (argc == 3 || argc == 4) && !strcmp(argv[2], "--yes-write-ram")) {
        mode = RAMTEST;
        if (argc == 4)
            addr = (unsigned)strtoul(argv[3], NULL, 0);
    } else if (!strcmp(argv[1], "load") && argc == 4 && !strcmp(argv[3], "--yes-load-ram")) {
        mode = LOAD;
        if (load_ihx(argv[2], &im))
            return 1;
    } else
        return usage(argv[0]);

    printf("kore2_load %s\n", KORE2_VERSION);
    libusb_context *ctx;
    libusb_device_handle *h = open_dev(&ctx);
    if (!h)
        return 2;
    int rc = mode == PEEK ? cmd_peek(h, addr, len) : mode == RAMTEST ? cmd_ramtest(h, addr) : cmd_load(h, &im);
    libusb_close(h);
    libusb_exit(ctx);
    return rc;
}
