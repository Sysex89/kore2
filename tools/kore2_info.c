/*
 * kore2_info: send one EP1 command, GET_DEVICE_INFO (0x01), and decode the
 * reply (Linux struct caiaq_device_spec). Read-only in effect: the command
 * returns a hard-coded block in the v10 firmware and changes no state there.
 * v8 (bcdDevice 0x0008) is not disassembled, so its reply is unverified.
 *
 * Unlike kore2_probe this DOES touch the device: it claims interface 0,
 * selects alt 1 (what the Linux and NI drivers do), and does one bulk OUT of
 * 1 byte plus bulk IN reads. It sends no vendor request (no 0xA0), no write
 * to CPUCS and no reset. The EEPROM and the PSoCs are not involved.
 *
 * If a kernel driver (snd-usb-caiaq) holds the interface, claiming fails
 * with BUSY. Pass --detach to detach it for the run; it is re-attached on
 * release. Without it, nothing of the host's driver state is changed.
 *
 * The stock firmware streams unsolicited reports (0x02 encoders, 0x03 analog,
 * 0x04 IO) once a driver has enabled AUTO_MSG, and that setting survives the
 * driver detaching. Pass --quiet to first send AUTO_MSG with all three flags
 * off (0b 00 00 00): this changes only RAM state in the device and a power
 * cycle restores it. Without it up to 64 packets are read looking for the
 * 0x01 reply.
 *
 * Build: make -C tools kore2_info
 */
#include <libusb-1.0/libusb.h>
#include <stdio.h>
#include <string.h>

#ifndef KORE2_VERSION
#define KORE2_VERSION "unknown"
#endif

#define VID 0x17cc
#define PID 0x4712
#define EP_OUT 0x01
#define EP_IN 0x81
#define CMD_GET_DEVICE_INFO 0x01
#define TIMEOUT_MS 1000

static void hexdump(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++)
        printf("%02x%s", b[i], (i % 16 == 15 || i == n - 1) ? "\n" : " ");
}

int main(int argc, char **argv)
{
    int detach = 0, quiet = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--version")) {
            printf("kore2_info %s\n", KORE2_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "--detach"))
            detach = 1;
        else if (!strcmp(argv[i], "--quiet"))
            quiet = 1;
        else {
            fprintf(stderr, "usage: %s [--detach] [--quiet] [--version]\n", argv[0]);
            return 1;
        }
    }
    printf("kore2_info %s\n", KORE2_VERSION);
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
    if (detach) {
        rc = libusb_set_auto_detach_kernel_driver(h, 1);
        if (rc < 0)
            fprintf(stderr, "auto-detach: %s (continuing)\n", libusb_error_name(rc));
    }

    int ret = 3;
    rc = libusb_claim_interface(h, 0);
    if (rc < 0) {
        fprintf(stderr, "claim_interface: %s%s\n", libusb_error_name(rc),
                rc == LIBUSB_ERROR_BUSY ? " (a kernel driver owns it; rerun with --detach)" : "");
        goto out;
    }
    rc = libusb_set_interface_alt_setting(h, 0, 1);
    if (rc < 0) {
        fprintf(stderr, "set alt 1: %s\n", libusb_error_name(rc));
        goto release;
    }

    int xfer = 0;
    unsigned char buf[512];
    if (quiet) {
        unsigned char am[4] = {0x0b, 0, 0, 0};
        rc = libusb_bulk_transfer(h, EP_OUT, am, sizeof am, &xfer, TIMEOUT_MS);
        if (rc < 0) {
            fprintf(stderr, "bulk OUT (AUTO_MSG off): %s\n", libusb_error_name(rc));
            goto release;
        }
        printf("sent: 0b 00 00 00 (AUTO_MSG off); draining until quiet\n");
        int n = 0;
        while (libusb_bulk_transfer(h, EP_IN, buf, sizeof buf, &xfer, 300) == 0)
            n++;
        printf("drained %d packet(s)\n", n);
    }

    unsigned char cmd = CMD_GET_DEVICE_INFO;
    rc = libusb_bulk_transfer(h, EP_OUT, &cmd, 1, &xfer, TIMEOUT_MS);
    if (rc < 0) {
        fprintf(stderr, "bulk OUT: %s\n", libusb_error_name(rc));
        goto release;
    }
    printf("sent: 01\n");

    /* Unsolicited reports (e.g. MIDI in) may arrive first: print and skip. */
    for (int tries = 0; tries < 64; tries++) {
        rc = libusb_bulk_transfer(h, EP_IN, buf, sizeof buf, &xfer, TIMEOUT_MS);
        if (rc < 0) {
            fprintf(stderr, "bulk IN: %s\n", libusb_error_name(rc));
            goto release;
        }
        printf("recv %d bytes:\n", xfer);
        hexdump(buf, xfer);
        if (xfer >= 15 && buf[0] == CMD_GET_DEVICE_INFO) {
            const unsigned char *s = buf + 1;
            printf("device info (caiaq_device_spec):\n");
            printf("  fw_version        %u\n", s[0] | (s[1] << 8));
            printf("  hw_subtype        %u\n", s[2]);
            printf("  num_erp           %u\n", s[3]);
            printf("  num_analog_in     %u\n", s[4]);
            printf("  num_digital_in    %u\n", s[5]);
            printf("  num_digital_out   %u\n", s[6]);
            printf("  audio out/in analog %u/%u, digital %u/%u\n", s[7], s[8], s[9], s[10]);
            printf("  num_midi_out/in   %u/%u\n", s[11], s[12]);
            printf("  data_alignment    %u\n", s[13]);
            printf("v10 image reports: fw 10, subtype 2, erp 8, analog 3, digital_in 32, midi 1/1, align 2\n");
            ret = 0;
            goto release;
        }
        printf("(not the GET_DEVICE_INFO reply; reading on)\n");
    }
    fprintf(stderr, "no GET_DEVICE_INFO reply within 64 packets\n");

release:
    libusb_release_interface(h, 0);
out:
    libusb_close(h);
    libusb_exit(ctx);
    return ret;
}
