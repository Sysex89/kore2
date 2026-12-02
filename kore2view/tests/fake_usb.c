/*
 * A fake libusb-1.0: exactly the calls libkore2 and kore2view make, answered
 * by the fake KORE 2 (fake_dev.h) instead of a USB bus. Linked in place of
 * -lusb-1.0. One device at most: 17cc:4712 (stock, fw-A), 1209:0001 while
 * it runs fw-B, or the FX2 core's own device while no firmware answers for it
 * (tools/fx2/safemode), by the device descriptor it enumerated with. It always sits
 * on the same port: bus 2, port 3.
 */
#include "fake_dev.h"
#include <libusb-1.0/libusb.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

_Static_assert(FDEV_E_IO == LIBUSB_ERROR_IO && FDEV_E_NO_DEVICE == LIBUSB_ERROR_NO_DEVICE &&
                   FDEV_E_BUSY == LIBUSB_ERROR_BUSY && FDEV_E_TIMEOUT == LIBUSB_ERROR_TIMEOUT &&
                   FDEV_E_PIPE == LIBUSB_ERROR_PIPE && FDEV_E_NOT_FOUND == LIBUSB_ERROR_NOT_FOUND &&
                   FDEV_E_OVERFLOW == LIBUSB_ERROR_OVERFLOW,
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
    int auto_detach;
};

/* Who has claimed each interface (one handle at a time, as the kernel
 * enforces). Stock and fw-A have interface 0 only; fw-B has 0 (AudioControl)
 * and 1 (MIDIStreaming, with its two endpoints). */
static pthread_mutex_t claim_mu = PTHREAD_MUTEX_INITIALIZER;
static libusb_device_handle *claimer[2];

static int is_fwb(const libusb_device *d) { return d->desc[8] == 0x09 && d->desc[9] == 0x12; }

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
    unsigned g = fdev_attach();
    if (!g)
        return NULL;
    libusb_device_handle *h = calloc(1, sizeof *h);
    if (!h)
        return NULL;
    h->dev.gen = g;
    fdev_info(g, h->dev.desc, &h->dev.bus, &h->dev.addr);
    if ((h->dev.desc[8] | h->dev.desc[9] << 8) != vid || (h->dev.desc[10] | h->dev.desc[11] << 8) != pid) {
        free(h); /* the device on the bus is the other one */
        return NULL;
    }
    return h;
}

/* The device list: the one device, if it is on the bus, whatever its IDs. */
ssize_t LIBUSB_CALL libusb_get_device_list(libusb_context *ctx, libusb_device ***list)
{
    (void)ctx;
    libusb_device **l = calloc(2, sizeof *l);
    if (!l)
        return LIBUSB_ERROR_NO_MEM;
    unsigned g = fdev_attach();
    if (g && (l[0] = calloc(1, sizeof **l))) {
        l[0]->gen = g;
        fdev_info(g, l[0]->desc, &l[0]->bus, &l[0]->addr);
    }
    *list = l;
    return l[0] ? 1 : 0;
}

void LIBUSB_CALL libusb_free_device_list(libusb_device **list, int unref_devices)
{
    (void)unref_devices; /* a handle keeps its own copy of the device */
    if (!list)
        return;
    for (int i = 0; list[i]; i++)
        free(list[i]);
    free(list);
}

int LIBUSB_CALL libusb_get_port_numbers(libusb_device *dev, uint8_t *ports, int len)
{
    (void)dev;
    if (len < 1)
        return LIBUSB_ERROR_OVERFLOW;
    ports[0] = 3;
    return 1;
}

int LIBUSB_CALL libusb_open(libusb_device *dev, libusb_device_handle **out)
{
    if (!fdev_alive(dev->gen))
        return LIBUSB_ERROR_NO_DEVICE;
    libusb_device_handle *h = calloc(1, sizeof *h);
    if (!h)
        return LIBUSB_ERROR_NO_MEM;
    h->dev = *dev;
    *out = h;
    return 0;
}

void LIBUSB_CALL libusb_close(libusb_device_handle *h)
{
    if (!h)
        return;
    pthread_mutex_lock(&claim_mu);
    for (int i = 0; i < 2; i++)
        if (claimer[i] == h)
            claimer[i] = NULL;
    pthread_mutex_unlock(&claim_mu);
    free(h);
}

int LIBUSB_CALL libusb_set_auto_detach_kernel_driver(libusb_device_handle *h, int enable)
{
    h->auto_detach = enable;
    return 0;
}

/* The OS's driver on an interface: only fw-B has one here (its MIDI class
 * driver, fake_dev.h); snd-usb-caiaq on stock is not modelled. */
int LIBUSB_CALL libusb_kernel_driver_active(libusb_device_handle *h, int iface)
{
    return fdev_kdriver(h->dev.gen, iface);
}

int LIBUSB_CALL libusb_detach_kernel_driver(libusb_device_handle *h, int iface)
{
    return fdev_kdriver_detach(h->dev.gen, iface);
}

int LIBUSB_CALL libusb_attach_kernel_driver(libusb_device_handle *h, int iface)
{
    pthread_mutex_lock(&claim_mu);
    int rc = iface >= 0 && iface < 2 && claimer[iface] ? LIBUSB_ERROR_BUSY
                                                        : fdev_kdriver_attach(h->dev.gen, iface, !claimer[1]);
    pthread_mutex_unlock(&claim_mu);
    return rc;
}

int LIBUSB_CALL libusb_claim_interface(libusb_device_handle *h, int iface)
{
    if (iface < 0 || iface > (is_fwb(&h->dev) ? 1 : 0))
        return LIBUSB_ERROR_NOT_FOUND;
    if (!fdev_alive(h->dev.gen))
        return LIBUSB_ERROR_NO_DEVICE;
    if (fdev_kdriver(h->dev.gen, iface) == 1 && (!h->auto_detach || fdev_kdriver_detach(h->dev.gen, iface)))
        return LIBUSB_ERROR_BUSY; /* the OS's driver holds it */
    pthread_mutex_lock(&claim_mu);
    int rc = claimer[iface] && claimer[iface] != h ? LIBUSB_ERROR_BUSY : 0;
    if (!rc)
        claimer[iface] = h;
    pthread_mutex_unlock(&claim_mu);
    return rc;
}

int LIBUSB_CALL libusb_release_interface(libusb_device_handle *h, int iface)
{
    if (iface < 0 || iface > 1)
        return LIBUSB_ERROR_NOT_FOUND;
    pthread_mutex_lock(&claim_mu);
    int rc = claimer[iface] == h ? 0 : LIBUSB_ERROR_NOT_FOUND;
    if (claimer[iface] == h)
        claimer[iface] = NULL;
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
    if (ep == 0x02 || ep == 0x86) {
        /* fw-B's MIDI endpoints. usbfs lets only the interface's holder use
         * them: with the OS's driver bound the transfer is refused. */
        pthread_mutex_lock(&claim_mu);
        int mine = claimer[1] == h;
        pthread_mutex_unlock(&claim_mu);
        if (transferred)
            *transferred = 0;
        if (!is_fwb(&h->dev))
            return LIBUSB_ERROR_INVALID_PARAM;
        if (!mine)
            return fdev_kdriver(h->dev.gen, 1) == 1 ? LIBUSB_ERROR_BUSY : LIBUSB_ERROR_IO;
        if (ep == 0x86) {
            int rc = fdev_midi_in(h->dev.gen, data, len, timeout);
            if (transferred && rc > 0)
                *transferred = rc;
            return rc < 0 ? rc : 0;
        }
        /* OUT: the host controller cuts a transfer into 512-byte packets (high
         * speed), and the timeout runs over all of them. */
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        long long end = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000 + (timeout ? timeout : 3600000u);
        int sent = 0;
        do {
            clock_gettime(CLOCK_MONOTONIC, &t);
            long long left = end - ((long long)t.tv_sec * 1000 + t.tv_nsec / 1000000);
            int rc = fdev_midi_out(h->dev.gen, data + sent, len - sent, left > 0 ? (unsigned)left : 1);
            if (rc < 0) {
                if (transferred)
                    *transferred = sent;
                return rc;
            }
            sent += rc;
        } while (sent < len);
        if (transferred)
            *transferred = sent;
        return 0;
    }
    int rc = ep == 0x01   ? fdev_bulk_out(h->dev.gen, data, len, timeout)
             : ep == 0x81 ? fdev_bulk_in(h->dev.gen, data, len, timeout)
                          : LIBUSB_ERROR_INVALID_PARAM;
    if (transferred)
        *transferred = rc > 0 ? rc : 0;
    return rc < 0 ? rc : 0;
}
