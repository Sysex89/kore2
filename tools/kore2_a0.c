/*
 * kore2_a0: READ-ONLY test of Cypress-style 0xA0 vendor requests on the KORE 2
 * (17cc:4712). Stages 1 and 2 of the plan in FIRMWARE_NOTES.md section 10.
 *
 *   kore2_a0 cpucs                 read CPUCS (0xE600), 1 byte
 *   kore2_a0 dump [file]           read RAM 0x0000..0x3FFF in 16-byte chunks,
 *                                  stop at the first failure, save to file
 *                                  (default kore2_ram.bin), print a summary
 *   kore2_a0 read <addr> <len>     hex dump of a RAM range (addr+len <= 0x4000)
 *   kore2_a0 --version
 *
 * Only one request is ever sent: bmRequestType 0xC0 (vendor, device-to-host),
 * bRequest 0xA0, wValue = address, wLength <= 16. It is a read. This tool has
 * no write path, no CPUCS write, no 0xA2/0xA3/0xA8/0xA9 (the EEPROM requests),
 * no reset, and never touches EP1, the EEPROM or the PSoCs. Addresses
 * outside RAM are refused (CPUCS 0xE600 is reachable only via "cpucs").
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
    fprintf(stderr, "usage: %s cpucs | dump [file] | read <addr> <len> | --version\n", p);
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
    enum { CPUCS, DUMP, READ } mode;
    unsigned addr = 0, len = 0;
    const char *out = "kore2_ram.bin";
    if (!strcmp(argv[1], "cpucs") && argc == 2)
        mode = CPUCS;
    else if (!strcmp(argv[1], "dump") && argc <= 3) {
        mode = DUMP;
        if (argc == 3)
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

    unsigned char buf[RAM_SIZE];
    int status = 0;
    if (mode == CPUCS) {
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
