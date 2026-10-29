/*
 * kore2_a0: test of Cypress-style 0xA0 vendor requests on the KORE 2
 * (17cc:4712). Stages 1 and 2 of the plan in FIRMWARE_NOTES.md section 10.
 * Everything is read-only EXCEPT "dump-held --yes-hold-reset" (see below).
 *
 *   kore2_a0 cpucs                 read CPUCS (0xE600), 1 byte
 *   kore2_a0 dump [file]           read RAM 0x0000..0x3FFF in 16-byte chunks,
 *                                  stop at the first failure, save to file
 *                                  (default kore2_ram.bin), print a summary
 *   kore2_a0 read <addr> <len>     hex dump of a RAM range (addr+len <= 0x4000)
 *   kore2_a0 dump-held [file] --yes-hold-reset
 *                                  hold the 8051 in reset (CPUCS=1), read all
 *                                  of RAM twice, ALWAYS release (CPUCS=0),
 *                                  save the first read, report whether the
 *                                  two reads agree. Needed because reads while
 *                                  the 8051 runs return unstable bus data.
 *   kore2_a0 --version
 *
 * Reads: bmRequestType 0xC0, bRequest 0xA0, wValue = address, wLength <= 16.
 * The only write is in dump-held: bmRequestType 0x40, bRequest 0xA0,
 * wValue 0xE600 (CPUCS), one byte, value 0x01 or 0x00 only, the same hold and
 * release NI's own loader does. It is RAM-only; the 8051 restarts from 0x0000
 * on release, and unplugging the device restores everything. The tool has no
 * 0xA2/0xA3/0xA8/0xA9 (EEPROM requests), never touches EP1, the EEPROM or the
 * PSoCs, and refuses addresses outside RAM (CPUCS only via cpucs/dump-held).
 * A stalled request is an ordinary EP0 STALL with no side effect on the
 * device. Control transfers need no interface claim, so no driver detaching.
 *
 * Build: make -C tools kore2_a0   (needs root or the udev rule in kore2_probe.c)
 */
#include <libusb-1.0/libusb.h>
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

/* Read-only: direction bit fixed to device-to-host. */
static int a0_read(libusb_device_handle *h, unsigned addr, unsigned char *buf, int len)
{
    return libusb_control_transfer(h, 0xC0, 0xA0, (uint16_t)addr, 0, buf,
                                   (uint16_t)len, TIMEOUT_MS);
}

/* The only write the tool can make: CPUCS = 0 (run) or 1 (hold in reset). */
static int cpucs_write(libusb_device_handle *h, unsigned char v)
{
    if (v > 1)
        return LIBUSB_ERROR_INVALID_PARAM;
    return libusb_control_transfer(h, 0x40, 0xA0, 0xE600, 0, &v, 1, TIMEOUT_MS);
}

static int read_ram(libusb_device_handle *h, unsigned char *buf, unsigned total)
{
    unsigned got = 0;
    while (got < total) {
        int n = total - got < CHUNK ? (int)(total - got) : CHUNK;
        int rc = a0_read(h, got, buf + got, n);
        if (rc != n) {
            printf("read stopped at 0x%04x: %s\n", got,
                   rc < 0 ? libusb_error_name(rc) : "short read");
            break;
        }
        got += n;
    }
    return got;
}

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
    fprintf(stderr, "usage: %s cpucs | dump [file] | read <addr> <len> |\n"
            "       dump-held [file] --yes-hold-reset | --version\n", p);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--version")) {
        printf("kore2_a0 %s\n", KORE2_VERSION);
        return 0;
    }
    if (argc < 2)
        return usage(argv[0]);
    enum { CPUCS, DUMP, READ, HELD } mode;
    unsigned addr = 0, len = 0;
    const char *out = "kore2_ram.bin";
    if (!strcmp(argv[1], "cpucs") && argc == 2)
        mode = CPUCS;
    else if (!strcmp(argv[1], "dump") && argc <= 3) {
        mode = DUMP;
        if (argc == 3)
            out = argv[2];
    } else if (!strcmp(argv[1], "dump-held") && argc >= 3 && argc <= 4 &&
               !strcmp(argv[argc - 1], "--yes-hold-reset")) {
        mode = HELD;
        if (argc == 4)
            out = argv[2];
    } else if (!strcmp(argv[1], "read") && argc == 4) {
        mode = READ;
        addr = strtoul(argv[2], NULL, 0);
        len = strtoul(argv[3], NULL, 0);
        if (len == 0 || addr >= RAM_SIZE || len > RAM_SIZE - addr) {
            fprintf(stderr, "refused: need 0 < len and addr+len <= 0x%x\n", RAM_SIZE);
            return 1;
        }
    } else
        return usage(argv[0]);

    printf("kore2_a0 %s\n", KORE2_VERSION);
    libusb_context *ctx;
    int rc = libusb_init(&ctx);
    if (rc < 0) {
        fprintf(stderr, "libusb_init: %s\n", libusb_error_name(rc));
        return 1;
    }
    libusb_device_handle *h = libusb_open_device_with_vid_pid(ctx, VID, PID);
    if (!h) {
        fprintf(stderr, "cannot open %04x:%04x (not present, or no permission: try sudo)\n", VID, PID);
        libusb_exit(ctx);
        return 2;
    }
    struct libusb_device_descriptor d;
    libusb_get_device_descriptor(libusb_get_device(h), &d);
    printf("bcdDevice 0x%04x\n", d.bcdDevice);

    unsigned char buf[RAM_SIZE], buf2[RAM_SIZE];
    int status = 0;
    if (mode == HELD) {
        unsigned char c0 = 0xff;
        rc = a0_read(h, 0xE600, &c0, 1);
        printf("CPUCS before: %s0x%02x\n", rc == 1 ? "" : "(read failed) ", c0);
        rc = cpucs_write(h, 1);
        if (rc != 1) {
            printf("hold write failed (%s); nothing changed, not releasing\n",
                   libusb_error_name(rc));
            status = 3;
        } else {
            unsigned char c1 = 0xff;
            rc = a0_read(h, 0xE600, &c1, 1);
            printf("8051 held; CPUCS now %s0x%02x\n", rc == 1 ? "" : "(read failed) ", c1);
            unsigned g1 = read_ram(h, buf, RAM_SIZE);
            unsigned g2 = read_ram(h, buf2, RAM_SIZE);
            rc = cpucs_write(h, 0);
            printf("release (CPUCS=0): %s\n", rc == 1 ? "ok" : libusb_error_name(rc));
            if (rc != 1)
                printf("!! release failed: unplug the device to restore it\n");
            printf("pass 1: %u bytes, pass 2: %u bytes, %s\n", g1, g2,
                   (g1 == g2 && !memcmp(buf, buf2, g1)) ? "IDENTICAL (deterministic)"
                                                          : "DIFFERENT (not a stable image)");
            if (g1) {
                unsigned last = g1;
                while (last && buf[last - 1] == 0)
                    last--;
                printf("last non-zero byte at 0x%04x\n", last ? last - 1 : 0);
                FILE *f = fopen(out, "wb");
                if (f && fwrite(buf, 1, g1, f) == g1)
                    printf("saved %u bytes to %s\n", g1, out);
                else
                    fprintf(stderr, "cannot write %s\n", out);
                if (f)
                    fclose(f);
                hexdump(0, buf, g1 < 64 ? g1 : 64);
            }
            if (g1 != RAM_SIZE || g2 != RAM_SIZE)
                status = 3;
        }
    } else if (mode == CPUCS) {
        rc = a0_read(h, 0xE600, buf, 1);
        if (rc == 1)
            printf("CPUCS = 0x%02x (bit0 8051RES=%d, CLKSPD=%d, CLKOE=%d)\n", buf[0],
                   buf[0] & 1, (buf[0] >> 3) & 3, (buf[0] >> 1) & 1);
        else {
            printf("CPUCS read failed: %s -> 0xA0 is probably NOT implemented\n",
                   rc < 0 ? libusb_error_name(rc) : "short read");
            status = 3;
        }
    } else {
        unsigned total = (mode == DUMP) ? RAM_SIZE : len, base = (mode == DUMP) ? 0 : addr;
        unsigned got = 0;
        while (got < total) {
            int n = total - got < CHUNK ? (int)(total - got) : CHUNK;
            rc = a0_read(h, base + got, buf + got, n);
            if (rc != n) {
                printf("stopped at 0x%04x: %s\n", base + got,
                       rc < 0 ? libusb_error_name(rc) : "short read");
                status = 3;
                break;
            }
            got += n;
        }
        printf("read %u of %u bytes from 0x%04x\n", got, total, base);
        if (mode == READ)
            hexdump(base, buf, got);
        else if (got) {
            unsigned last = got;
            while (last && buf[last - 1] == 0)
                last--;
            printf("last non-zero byte at 0x%04x\n", last ? last - 1 : 0);
            FILE *f = fopen(out, "wb");
            if (f && fwrite(buf, 1, got, f) == got)
                printf("saved %u bytes to %s\n", got, out);
            else
                fprintf(stderr, "cannot write %s\n", out);
            if (f)
                fclose(f);
            hexdump(0, buf, got < 64 ? got : 64);
        }
    }
    libusb_close(h);
    libusb_exit(ctx);
    return status;
}
