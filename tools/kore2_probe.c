/*
 * kore2_probe: read-only bring-up check for the NI KORE 2 (17cc:4712).
 *
 * What it does: opens the device, reads the standard descriptors (device,
 * active configuration, strings) and reports whether NI's driver would
 * consider the running firmware old enough to reload (bcdDevice < 0x000A).
 *
 * What it never does: claim an interface, detach a kernel driver, send any
 * vendor request (no 0xA0, no CPUCS write), touch EP1, or reset the device.
 * The only control transfers are standard GET_DESCRIPTOR reads for strings.
 *
 * Build: make -C tools kore2_probe
 *   Debian/Ubuntu/Raspberry Pi OS: sudo apt install build-essential pkg-config libusb-1.0-0-dev
 *   Fedora:                        sudo dnf install gcc make pkgconf-pkg-config libusb1-devel
 * Without root, string reads need a udev rule such as
 *   SUBSYSTEM=="usb", ATTR{idVendor}=="17cc", ATTR{idProduct}=="4712", MODE="0660", TAG+="uaccess"
 * in /etc/udev/rules.d/70-kore2.rules (then: sudo udevadm control --reload && replug).
 */
#include <libusb-1.0/libusb.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef KORE2_VERSION
#define KORE2_VERSION "unknown"
#endif

#define VID 0x17cc
#define PID 0x4712
#define NI_BUNDLED_FW 0x000A /* v10, from the NI driver images */

static void print_string(libusb_device_handle *h, const char *name, uint8_t idx)
{
    unsigned char buf[256];
    if (idx == 0) {
        printf("  %-14s (none)\n", name);
        return;
    }
    int n = libusb_get_string_descriptor_ascii(h, idx, buf, sizeof buf);
    if (n < 0)
        printf("  %-14s idx %u: error %s\n", name, idx, libusb_error_name(n));
    else
        printf("  %-14s idx %u: \"%s\"\n", name, idx, buf);
}

int main(int argc, char **argv)
{
    (void)argv;
    if (argc > 1) {
        printf("kore2_probe %s\n", KORE2_VERSION);
        return 0;
    }
    printf("kore2_probe %s\n", KORE2_VERSION);
    libusb_context *ctx = NULL;
    int rc = libusb_init(&ctx);
    if (rc < 0) {
        fprintf(stderr, "libusb_init: %s\n", libusb_error_name(rc));
        return 1;
    }

    libusb_device **list;
    ssize_t cnt = libusb_get_device_list(ctx, &list);
    libusb_device *dev = NULL;
    for (ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor d;
        if (libusb_get_device_descriptor(list[i], &d) == 0 &&
            d.idVendor == VID && d.idProduct == PID) {
            dev = list[i];
            break;
        }
    }
    if (!dev) {
        fprintf(stderr, "no %04x:%04x device found\n", VID, PID);
        libusb_free_device_list(list, 1);
        libusb_exit(ctx);
        return 2;
    }

    struct libusb_device_descriptor d;
    libusb_get_device_descriptor(dev, &d);
    printf("Bus %03u Device %03u  speed code %d\n",
           libusb_get_bus_number(dev), libusb_get_device_address(dev),
           libusb_get_device_speed(dev));
    printf("  bcdUSB         %x.%02x\n", d.bcdUSB >> 8, d.bcdUSB & 0xff);
    printf("  class/sub/prot %02x/%02x/%02x\n", d.bDeviceClass,
           d.bDeviceSubClass, d.bDeviceProtocol);
    printf("  bMaxPacketSize0 %u\n", d.bMaxPacketSize0);
    printf("  idVendor:Product %04x:%04x\n", d.idVendor, d.idProduct);
    printf("  bcdDevice      0x%04x\n", d.bcdDevice);
    printf("  NI driver reloads firmware: %s (bundled 0x%04x)\n",
           d.bcdDevice < NI_BUNDLED_FW ? "yes" : "no", NI_BUNDLED_FW);

    /* Active config comes from the OS's cached copy; no claim needed. */
    struct libusb_config_descriptor *cfg;
    rc = libusb_get_active_config_descriptor(dev, &cfg);
    if (rc == 0) {
        printf("Configuration %u: %u interface(s), bmAttributes 0x%02x, "
               "MaxPower %u mA\n", cfg->bConfigurationValue,
               cfg->bNumInterfaces, cfg->bmAttributes, cfg->MaxPower * 2);
        for (int i = 0; i < cfg->bNumInterfaces; i++) {
            const struct libusb_interface *itf = &cfg->interface[i];
            for (int a = 0; a < itf->num_altsetting; a++) {
                const struct libusb_interface_descriptor *id = &itf->altsetting[a];
                printf("  Interface %u alt %u: class/sub/prot %02x/%02x/%02x, "
                       "%u endpoint(s)\n", id->bInterfaceNumber,
                       id->bAlternateSetting, id->bInterfaceClass,
                       id->bInterfaceSubClass, id->bInterfaceProtocol,
                       id->bNumEndpoints);
                for (int e = 0; e < id->bNumEndpoints; e++) {
                    const struct libusb_endpoint_descriptor *ep = &id->endpoint[e];
                    static const char *type[] = {"control", "iso", "bulk", "interrupt"};
                    printf("    EP 0x%02x %-9s %s maxpkt %u interval %u\n",
                           ep->bEndpointAddress, type[ep->bmAttributes & 3],
                           (ep->bEndpointAddress & 0x80) ? "IN " : "OUT",
                           ep->wMaxPacketSize, ep->bInterval);
                }
            }
        }
        libusb_free_config_descriptor(cfg);
    } else {
        printf("active config: %s\n", libusb_error_name(rc));
    }

    libusb_device_handle *h;
    rc = libusb_open(dev, &h);
    if (rc < 0) {
        printf("open failed (%s): string descriptors skipped. "
               "Check udev permissions.\n", libusb_error_name(rc));
    } else {
        printf("Strings:\n");
        print_string(h, "iManufacturer", d.iManufacturer);
        print_string(h, "iProduct", d.iProduct);
        print_string(h, "iSerialNumber", d.iSerialNumber);
        libusb_close(h);
    }

    libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return 0;
}
