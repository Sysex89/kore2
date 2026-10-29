/*
 * kore2_i2c: READ-ONLY look at the KORE 2's panel I2C bus through EP1 command
 * 0x00 (raw I2C passthrough; present in v8 at 0x82d and v10 at 0x847).
 *
 *   kore2_i2c [--detach] scan                 read 1 byte from 0x23..0x27, print status
 *   kore2_i2c [--detach] read <addr7> <len>   addr7 in 0x23..0x27, len 1..32
 *   kore2_i2c [--detach] snapshot             what the firmware's own reports read:
 *                                             0x23 x16, 0x24 x7, 0x27 x9, next to the
 *                                             device's 02/04/03 replies
 *   kore2_i2c --version
 *
 * Wire command: 00 <addr7<<1|1> <len> 00 (bit 0 set = read, nostop 0). Reply:
 * 00 <status> <data...>; status 0 = ok. The tool CANNOT write: the address
 * byte always has bit 0 set, only 0x23..0x27 are accepted (the five panel
 * PSoCs; not the boot EEPROM at 0x50..0x57), and no other command is sent
 * except 0b 00 00 00 (AUTO_MSG off, RAM only) and the 02/03/04 reads for
 * "snapshot". The firmware itself polls these same chips continuously, so a
 * read is what it does anyway. The PSoCs' register-pointer behaviour on a
 * bare read is untested; unplug/replug resets everything.
 *
 * Build: make -C tools kore2_i2c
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
#define EP_OUT 0x01
#define EP_IN 0x81
#define TIMEOUT_MS 1000
#define MAXLEN 32

static libusb_device_handle *h;

static void hexdump(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++)
        printf("%02x%s", b[i], (i % 16 == 15 || i == n - 1) ? "\n" : " ");
}

/* Send cmd[0..n), return first reply with buf[0] == cmd[0]; other packets
 * (unsolicited reports) are skipped. Returns length or negative libusb error. */
static int xfer(const unsigned char *cmd, int n, unsigned char *buf, int cap)
{
    int x = 0, rc = libusb_bulk_transfer(h, EP_OUT, (unsigned char *)cmd, n, &x, TIMEOUT_MS);
    if (rc < 0)
        return rc;
    for (int t = 0; t < 64; t++) {
        rc = libusb_bulk_transfer(h, EP_IN, buf, cap, &x, TIMEOUT_MS);
        if (rc < 0)
            return rc;
        if (x >= 1 && buf[0] == cmd[0])
            return x;
    }
    return LIBUSB_ERROR_TIMEOUT;
}

static int i2c_read(unsigned addr7, unsigned len, unsigned char *out, int *status)
{
    if (addr7 < 0x23 || addr7 > 0x27 || len < 1 || len > MAXLEN)
        return LIBUSB_ERROR_INVALID_PARAM;
    unsigned char cmd[4] = {0x00, (unsigned char)((addr7 << 1) | 1), (unsigned char)len, 0x00};
    unsigned char buf[512];
    int n = xfer(cmd, 4, buf, sizeof buf);
    if (n < 0)
        return n;
    if (n < 2)
        return LIBUSB_ERROR_IO;
    *status = buf[1];
    memcpy(out, buf + 2, n - 2 < MAXLEN ? n - 2 : MAXLEN);
    return n - 2;
}

static void show(unsigned addr7, unsigned len)
{
    unsigned char d[MAXLEN] = {0};
    int st = -1, n = i2c_read(addr7, len, d, &st);
    if (n < 0)
        printf("0x%02x x%-2u: error %s\n", addr7, len, libusb_error_name(n));
    else {
        printf("0x%02x x%-2u: status %d, %d data byte(s):", addr7, len, st, n);
        for (int i = 0; i < n; i++)
            printf(" %02x", d[i]);
        printf("\n");
    }
}

int main(int argc, char **argv)
{
    int detach = 0, a = 1;
    if (argc > 1 && !strcmp(argv[1], "--version")) {
        printf("kore2_i2c %s\n", KORE2_VERSION);
        return 0;
    }
    if (a < argc && !strcmp(argv[a], "--detach")) {
        detach = 1;
        a++;
    }
    enum { SCAN, READ, SNAP } mode;
    unsigned addr = 0, len = 0;
    if (a < argc && !strcmp(argv[a], "scan") && a + 1 == argc)
        mode = SCAN;
    else if (a < argc && !strcmp(argv[a], "snapshot") && a + 1 == argc)
        mode = SNAP;
    else if (a + 3 == argc && !strcmp(argv[a], "read")) {
        mode = READ;
        addr = strtoul(argv[a + 1], NULL, 0);
        len = strtoul(argv[a + 2], NULL, 0);
        if (addr < 0x23 || addr > 0x27 || len < 1 || len > MAXLEN) {
            fprintf(stderr, "refused: addr7 must be 0x23..0x27, len 1..%d\n", MAXLEN);
            return 1;
        }
    } else {
        fprintf(stderr, "usage: %s [--detach] scan | read <addr7> <len> | snapshot | --version\n", argv[0]);
        return 1;
    }

    printf("kore2_i2c %s\n", KORE2_VERSION);
    libusb_context *ctx;
    if (libusb_init(&ctx) < 0)
        return 1;
    h = libusb_open_device_with_vid_pid(ctx, VID, PID);
    if (!h) {
        fprintf(stderr, "cannot open %04x:%04x (not present, or no permission: try sudo)\n", VID, PID);
        libusb_exit(ctx);
        return 2;
    }
    if (detach)
        libusb_set_auto_detach_kernel_driver(h, 1);
    int ret = 3, rc = libusb_claim_interface(h, 0);
    if (rc < 0) {
        fprintf(stderr, "claim_interface: %s%s\n", libusb_error_name(rc),
                rc == LIBUSB_ERROR_BUSY ? " (rerun with --detach)" : "");
        goto out;
    }
    if (libusb_set_interface_alt_setting(h, 0, 1) < 0)
        goto release;

    int x = 0;
    unsigned char buf[512], am[4] = {0x0b, 0, 0, 0};
    if (libusb_bulk_transfer(h, EP_OUT, am, sizeof am, &x, TIMEOUT_MS) < 0)
        goto release;
    int drained = 0;
    while (libusb_bulk_transfer(h, EP_IN, buf, sizeof buf, &x, 300) == 0)
        drained++;
    printf("AUTO_MSG off, drained %d packet(s)\n", drained);

    if (mode == SCAN) {
        for (unsigned ad = 0x23; ad <= 0x27; ad++)
            show(ad, 1);
    } else if (mode == READ) {
        show(addr, len);
    } else {
        show(0x23, 16);
        show(0x24, 7);
        show(0x27, 9);
        static const struct { unsigned char c; const char *name; } rep[] = {
            {0x02, "02 READ_ERP"}, {0x04, "04 READ_IO"}, {0x03, "03 READ_ANALOG"}};
        for (int i = 0; i < 3; i++) {
            int n = xfer(&rep[i].c, 1, buf, sizeof buf);
            if (n < 0)
                printf("%s: error %s\n", rep[i].name, libusb_error_name(n));
            else {
                printf("%s (%d bytes): ", rep[i].name, n);
                for (int j = 1; j < n; j++)
                    printf("%02x ", buf[j]);
                printf("\n");
            }
        }
        printf("(controls untouched between reads: the I2C rows should match the 02/04/03 payloads)\n");
    }
    ret = 0;
release:
    libusb_release_interface(h, 0);
out:
    libusb_close(h);
    libusb_exit(ctx);
    return ret;
}
