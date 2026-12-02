/* fw-B's USB-MIDI device over libusb. Blocking; see kore2_midi.h. */
#include "kore2_midi.h"
#include <libusb-1.0/libusb.h>
#include <stdlib.h>
#include <time.h>

#define IF_CONTROL 0 /* AudioControl: no endpoints; the class driver binds here */
#define IF_MIDI 1    /* MIDIStreaming: EP2 OUT, EP6 IN (firmware/common/desc.h) */
#define EP_OUT 0x02
#define EP_IN 0x86
#define PACKET 512

struct k2m_dev {
    libusb_context *ctx;
    libusb_device_handle *h;
    int reattach; /* a driver was detached from the AudioControl interface: bind it again at close */
};

static int driver_state(libusb_device_handle *h, int iface)
{
    int r = libusb_kernel_driver_active(h, iface);
    return r == 1 ? 1 : r == 0 ? 0 : -1;
}

k2m_dev *k2m_open(k2m_info *info, const char **err)
{
    static const char *e;
    e = NULL;
    struct libusb_device_descriptor dd;
    k2m_dev *d = calloc(1, sizeof *d);
    if (!d) { e = "out of memory"; goto fail; }
    if (libusb_init(&d->ctx) < 0) { e = "libusb_init failed"; goto fail; }
    d->h = libusb_open_device_with_vid_pid(d->ctx, K2M_VID, K2M_PID);
    if (!d->h) { e = "fw-B's device 1209:0001 not found or no permission"; goto fail; }
    libusb_device *dev = libusb_get_device(d->h);
    /* 1209:0001 is pid.codes' shared test ID: only fw-B's bcdDevice is ours */
    if (libusb_get_device_descriptor(dev, &dd) < 0 || (dd.bcdDevice >> 8) != 0xB0) {
        e = "the device on 1209:0001 is not fw-B (bcdDevice is not b0.nn)";
        goto fail;
    }
    int drv[2] = {driver_state(d->h, IF_CONTROL), driver_state(d->h, IF_MIDI)};
    /* The AudioControl interface first: on Linux that is where snd-usb-audio
     * is bound, and its disconnect there takes the sound card down. It may
     * keep the MIDIStreaming interface claimed, so look again and free that
     * too. Failures show as a failed claim below. */
    if (drv[IF_CONTROL] == 1 && libusb_detach_kernel_driver(d->h, IF_CONTROL) == 0)
        d->reattach = 1;
    if (libusb_kernel_driver_active(d->h, IF_MIDI) == 1)
        libusb_detach_kernel_driver(d->h, IF_MIDI);
    if (libusb_claim_interface(d->h, IF_MIDI) < 0) {
        e = "cannot claim the MIDI interface (the OS's driver holds it and could not be detached)";
        goto fail;
    }
    if (info) {
        info->vid = dd.idVendor;
        info->pid = dd.idProduct;
        info->bcd_device = dd.bcdDevice;
        info->bus = libusb_get_bus_number(dev);
        info->address = libusb_get_device_address(dev);
        info->driver[0] = drv[0];
        info->driver[1] = drv[1];
    }
    if (err) *err = NULL;
    return d;
fail:
    if (err) *err = e;
    if (d) {
        if (d->h) {
            if (d->reattach)
                libusb_attach_kernel_driver(d->h, IF_CONTROL);
            libusb_close(d->h);
        }
        if (d->ctx) libusb_exit(d->ctx);
        free(d);
    }
    return NULL;
}

void k2m_close(k2m_dev *d)
{
    if (!d) return;
    libusb_release_interface(d->h, IF_MIDI);
    /* The class driver probes the AudioControl interface and takes the MIDI
     * one from there, so that is the one to hand back. Errors (the device is
     * gone, the OS has no such call) change nothing. */
    if (d->reattach)
        libusb_attach_kernel_driver(d->h, IF_CONTROL);
    libusb_close(d->h);
    libusb_exit(d->ctx);
    free(d);
}

static long ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)(t.tv_sec * 1000L + t.tv_nsec / 1000000L);
}

int k2m_send(k2m_dev *d, const uint8_t *events, size_t n, unsigned timeout_ms)
{
    size_t sent = 0; /* bytes */
    long end = ms_now() + (long)timeout_ms;
    while (sent < 4 * n) {
        /* One packet per transfer, so a timeout leaves whole packets sent. */
        int len = 4 * n - sent > PACKET ? PACKET : (int)(4 * n - sent), x = 0;
        long left = end - ms_now();
        int rc = libusb_bulk_transfer(d->h, EP_OUT, (unsigned char *)events + sent, len, &x,
                                      left > 1 ? (unsigned)left : 1);
        sent += (size_t)(x > 0 ? x : 0);
        if (rc == LIBUSB_ERROR_TIMEOUT)
            break;
        if (rc < 0)
            return sent ? (int)(sent / 4) : rc;
    }
    return (int)(sent / 4);
}

int k2m_recv(k2m_dev *d, uint8_t *events, size_t max_events, unsigned timeout_ms)
{
    int cap = max_events > K2M_PACKET_EVENTS ? PACKET : (int)(4 * max_events), x = 0;
    int rc = libusb_bulk_transfer(d->h, EP_IN, events, cap, &x, timeout_ms ? timeout_ms : 1);
    /* At full speed a 64-byte packet is a full one, so the transfer waits for
     * more and can time out with data in hand: that data counts. */
    if (rc < 0 && !(rc == LIBUSB_ERROR_TIMEOUT && x > 0))
        return rc == LIBUSB_ERROR_TIMEOUT ? 0 : rc;
    return x / 4;
}
