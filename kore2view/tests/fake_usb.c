/*
 * A fake libusb-1.0: exactly the calls libkore2 and kore2view make, answered
 * by the fake KORE 2 (fake_dev.h) instead of a USB bus. Linked in place of
 * -lusb-1.0. One device, 17cc:4712, at most.
 */
#include "fake_dev.h"
#include <libusb-1.0/libusb.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(FDEV_E_IO == LIBUSB_ERROR_IO && FDEV_E_NO_DEVICE == LIBUSB_ERROR_NO_DEVICE &&
                   FDEV_E_BUSY == LIBUSB_ERROR_BUSY && FDEV_E_TIMEOUT == LIBUSB_ERROR_TIMEOUT &&
                   FDEV_E_PIPE == LIBUSB_ERROR_PIPE,
               "fake_dev.h's error codes must be libusb's");

struct libusb_context {
    int unused;
};

struct libusb_device {
    unsigned gen;
    uint8_t desc[18];
    unsigned bus, addr;
};

struct libusb_device_handle {
    struct libusb_device dev;
    int claimed;
};

/* Who has claimed interface 0 (one handle at a time, as the kernel enforces). */
static pthread_mutex_t claim_mu = PTHREAD_MUTEX_INITIALIZER;
static libusb_device_handle *claimer;

int LIBUSB_CALL libusb_init(libusb_context **ctx)
{
    libusb_context *c = calloc(1, sizeof *c);
    if (!c)
        return LIBUSB_ERROR_NO_MEM;
    if (ctx)
        *ctx = c;
    else
        free(c);
    return 0;
}

void LIBUSB_CALL libusb_exit(libusb_context *ctx) { free(ctx); }

libusb_device_handle *LIBUSB_CALL libusb_open_device_with_vid_pid(libusb_context *ctx, uint16_t vid, uint16_t pid)
{
    (void)ctx;
    if (vid != 0x17cc || pid != 0x4712)
        return NULL;
    unsigned g = fdev_attach();
    if (!g)
        return NULL;
    libusb_device_handle *h = calloc(1, sizeof *h);
    if (!h)
        return NULL;
    h->dev.gen = g;
    fdev_info(g, h->dev.desc, &h->dev.bus, &h->dev.addr);
    return h;
}

void LIBUSB_CALL libusb_close(libusb_device_handle *h)
{
    if (!h)
        return;
    pthread_mutex_lock(&claim_mu);
    if (claimer == h)
        claimer = NULL;
    pthread_mutex_unlock(&claim_mu);
    free(h);
}

int LIBUSB_CALL libusb_set_auto_detach_kernel_driver(libusb_device_handle *h, int enable)
{
    (void)h;
    (void)enable;
    return 0;
}

int LIBUSB_CALL libusb_claim_interface(libusb_device_handle *h, int iface)
{
    if (iface != 0)
        return LIBUSB_ERROR_NOT_FOUND;
    if (!fdev_alive(h->dev.gen))
        return LIBUSB_ERROR_NO_DEVICE;
    pthread_mutex_lock(&claim_mu);
    int rc = claimer && claimer != h ? LIBUSB_ERROR_BUSY : 0;
    if (!rc)
        claimer = h;
    pthread_mutex_unlock(&claim_mu);
    return rc;
}

int LIBUSB_CALL libusb_release_interface(libusb_device_handle *h, int iface)
{
    (void)iface;
    pthread_mutex_lock(&claim_mu);
    int rc = claimer == h ? 0 : LIBUSB_ERROR_NOT_FOUND;
    if (claimer == h)
        claimer = NULL;
    pthread_mutex_unlock(&claim_mu);
    return rc;
}

int LIBUSB_CALL libusb_set_interface_alt_setting(libusb_device_handle *h, int iface, int alt)
{
    int rc = fdev_control(h->dev.gen, 0x01, 11, (uint16_t)alt, (uint16_t)iface, NULL, 0, 1000);
    return rc < 0 ? rc : 0;
}

libusb_device *LIBUSB_CALL libusb_get_device(libusb_device_handle *h) { return &h->dev; }

int LIBUSB_CALL libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *d)
{
    const uint8_t *b = dev->desc;
    d->bLength = b[0];
    d->bDescriptorType = b[1];
    d->bcdUSB = (uint16_t)(b[2] | b[3] << 8);
    d->bDeviceClass = b[4];
    d->bDeviceSubClass = b[5];
    d->bDeviceProtocol = b[6];
    d->bMaxPacketSize0 = b[7];
    d->idVendor = (uint16_t)(b[8] | b[9] << 8);
    d->idProduct = (uint16_t)(b[10] | b[11] << 8);
    d->bcdDevice = (uint16_t)(b[12] | b[13] << 8);
    d->iManufacturer = b[14];
    d->iProduct = b[15];
    d->iSerialNumber = b[16];
    d->bNumConfigurations = b[17];
    return 0;
}

uint8_t LIBUSB_CALL libusb_get_bus_number(libusb_device *dev) { return (uint8_t)dev->bus; }
uint8_t LIBUSB_CALL libusb_get_device_address(libusb_device *dev) { return (uint8_t)dev->addr; }

int LIBUSB_CALL libusb_control_transfer(libusb_device_handle *h, uint8_t type, uint8_t req, uint16_t value,
                                        uint16_t index, unsigned char *data, uint16_t len, unsigned int timeout)
{
    return fdev_control(h->dev.gen, type, req, value, index, data, len, timeout);
}

int LIBUSB_CALL libusb_bulk_transfer(libusb_device_handle *h, unsigned char ep, unsigned char *data, int len,
                                     int *transferred, unsigned int timeout)
{
    int rc = ep == 0x01   ? fdev_bulk_out(h->dev.gen, data, len, timeout)
             : ep == 0x81 ? fdev_bulk_in(h->dev.gen, data, len, timeout)
                          : LIBUSB_ERROR_INVALID_PARAM;
    if (transferred)
        *transferred = rc > 0 ? rc : 0;
    return rc < 0 ? rc : 0;
}
