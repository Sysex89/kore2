/* FX2LP RAM access over the 0xA0 vendor request. See kore2_fx2.h for the rules. */
#include "kore2_fx2.h"
#include <libusb-1.0/libusb.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK 16
#define TIMEOUT_MS 1000
#define CPUCS 0xE600
#define VID 0x17cc /* same as K2_VID in kore2.h; not included so the probe kit needs only this pair */
#define PID 0x4712
#define FWB_VID 0x1209 /* fw-B (firmware/common/desc.h): pid.codes' test PID until the project has its own */
#define FWB_PID 0x0001

struct k2_fx2 {
    libusb_context *ctx;
    libusb_device_handle *h;
    /* Opened as the bare chip (k2_fx2_open_bare): its 8051 has sat in reset
     * since power-up over RAM that holds no firmware, so it is released only
     * after a verified load (release() skips every other release). */
    int bare;
};

static void say(const k2_fx2_cb *cb, const char *fmt, ...)
{
    if (!cb || !cb->log)
        return;
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    cb->log(cb->user, b);
}

static void prog(const k2_fx2_cb *cb, const char *stage, unsigned done, unsigned total)
{
    if (cb && cb->progress)
        cb->progress(cb->user, stage, done, total);
}

static void fill_info(k2_fx2_info *info, libusb_device *dev, const struct libusb_device_descriptor *d)
{
    memset(info, 0, sizeof *info);
    info->bcd_device = d->bcdDevice;
    info->bus = libusb_get_bus_number(dev);
    info->address = libusb_get_device_address(dev);
    info->vid = d->idVendor;
    info->pid = d->idProduct;
    info->dev_class = d->bDeviceClass;
    int n = libusb_get_port_numbers(dev, info->port, sizeof info->port);
    info->port_n = n > 0 ? (uint8_t)n : 0;
}

k2_fx2 *k2_fx2_open(k2_fx2_info *info, const char **err)
{
    k2_fx2 *f = calloc(1, sizeof *f);
    if (!f) {
        if (err) *err = "out of memory";
        return NULL;
    }
    if (libusb_init(&f->ctx) < 0) {
        if (err) *err = "libusb_init failed";
        free(f);
        return NULL;
    }
    struct libusb_device_descriptor d;
    f->h = libusb_open_device_with_vid_pid(f->ctx, VID, PID);
    if (!f->h) { /* fw-B: pid.codes' test ID, so only with fw-B's bcdDevice */
        f->h = libusb_open_device_with_vid_pid(f->ctx, FWB_VID, FWB_PID);
        if (f->h && (libusb_get_device_descriptor(libusb_get_device(f->h), &d) < 0 || (d.bcdDevice >> 8) != 0xB0)) {
            libusb_close(f->h);
            f->h = NULL;
        }
    }
    if (!f->h) {
        if (err) *err = "cannot open 17cc:4712 or fw-B's 1209:0001 (not present, or no permission: try sudo or the udev rule)";
        libusb_exit(f->ctx);
        free(f);
        return NULL;
    }
    libusb_device *dev = libusb_get_device(f->h);
    libusb_get_device_descriptor(dev, &d);
    if (info)
        fill_info(info, dev, &d);
    if (err) *err = NULL;
    return f;
}

k2_fx2 *k2_fx2_open_port(const k2_fx2_info *where, k2_fx2_info *info, const char **err)
{
    const char *e = NULL;
    k2_fx2 *f = NULL;
    libusb_device **list = NULL;
    if (!where->port_n) {
        e = "the KORE 2's USB port is not known (the OS gave no port path), so its device cannot be told from others";
        goto out;
    }
    f = calloc(1, sizeof *f);
    if (!f || libusb_init(&f->ctx) < 0) {
        e = f ? "libusb_init failed" : "out of memory";
        free(f);
        f = NULL;
        goto out;
    }
    ssize_t n = libusb_get_device_list(f->ctx, &list);
    e = "no device on the KORE 2's USB port";
    for (ssize_t i = 0; i < n && !f->h; i++) {
        uint8_t port[7];
        struct libusb_device_descriptor d;
        int pn = libusb_get_port_numbers(list[i], port, sizeof port);
        if (libusb_get_bus_number(list[i]) != where->bus || pn != where->port_n || memcmp(port, where->port, (size_t)pn))
            continue;
        if (libusb_get_device_descriptor(list[i], &d) < 0)
            continue;
        if (d.bDeviceClass != 0xFF) {
            e = "the device on the KORE 2's USB port is not of the vendor class (ff): not opened";
            break;
        }
        if (libusb_open(list[i], &f->h) < 0) {
            f->h = NULL;
            e = "cannot open the device on the KORE 2's USB port (no permission: try sudo)";
            break;
        }
        if (info)
            fill_info(info, list[i], &d);
        e = NULL;
    }
    if (!f->h) {
        libusb_exit(f->ctx);
        free(f);
        f = NULL;
    }
out:
    if (list)
        libusb_free_device_list(list, 1);
    if (err) *err = e;
    return f;
}

k2_fx2 *k2_fx2_open_bare(k2_fx2_info *info, const char **err)
{
    const char *e = NULL;
    libusb_device **list = NULL;
    k2_fx2 *f = calloc(1, sizeof *f);
    if (!f || libusb_init(&f->ctx) < 0) {
        if (err) *err = f ? "libusb_init failed" : "out of memory";
        free(f);
        return NULL;
    }
    ssize_t n = libusb_get_device_list(f->ctx, &list);
    libusb_device *found = NULL;
    struct libusb_device_descriptor fd;
    int count = 0;
    for (ssize_t i = 0; i < n; i++) {
        struct libusb_device_descriptor d;
        if (libusb_get_device_descriptor(list[i], &d) < 0 || d.idVendor != K2_FX2_BARE_VID ||
            d.idProduct != K2_FX2_BARE_PID || d.bDeviceClass != 0xFF)
            continue;
        count++;
        found = list[i];
        fd = d;
    }
    if (!count)
        e = "no bare FX2 (04b4:8613) on the bus: with JP2's cap off the KORE 2 shows that; with the cap on it boots "
            "its own firmware (17cc:4712)";
    else if (count > 1)
        e = "more than one bare FX2 (04b4:8613) on the bus: unplug every one but the KORE 2";
    else if (libusb_open(found, &f->h) < 0) {
        f->h = NULL;
        e = "cannot open the bare FX2 (04b4:8613) (no permission: try sudo or the udev rule)";
    } else {
        f->bare = 1;
        if (info)
            fill_info(info, found, &fd);
    }
    if (list)
        libusb_free_device_list(list, 1);
    if (!f->h) {
        libusb_exit(f->ctx);
        free(f);
        f = NULL;
    }
    if (err) *err = e;
    return f;
}

/* 17cc:4712, or 1209:0001 with fw-B's bcdDevice: what k2_fx2_open accepts. */
static int is_kore2(const struct libusb_device_descriptor *d)
{
    return (d->idVendor == VID && d->idProduct == PID) ||
           (d->idVendor == FWB_VID && d->idProduct == FWB_PID && (d->bcdDevice >> 8) == 0xB0);
}

int k2_fx2_list(k2_fx2_info *out, int max)
{
    libusb_context *ctx;
    libusb_device **list = NULL;
    if (libusb_init(&ctx) < 0)
        return -1;
    ssize_t n = libusb_get_device_list(ctx, &list);
    int count = n < 0 ? -1 : 0;
    for (ssize_t i = 0; i < n; i++) {
        struct libusb_device_descriptor d;
        if (libusb_get_device_descriptor(list[i], &d) < 0 || !is_kore2(&d))
            continue;
        if (count < max)
            fill_info(&out[count], list[i], &d);
        count++;
    }
    if (list)
        libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return count;
}

k2_fx2 *k2_fx2_open_at(const k2_fx2_info *which, k2_fx2_info *info, const char **err)
{
    const char *e = "the KORE 2 is no longer at that address (unplugged, or renumerated)";
    libusb_device **list = NULL;
    k2_fx2 *f = calloc(1, sizeof *f);
    if (!f || libusb_init(&f->ctx) < 0) {
        if (err) *err = f ? "libusb_init failed" : "out of memory";
        free(f);
        return NULL;
    }
    ssize_t n = libusb_get_device_list(f->ctx, &list);
    for (ssize_t i = 0; i < n && !f->h; i++) {
        struct libusb_device_descriptor d;
        if (libusb_get_bus_number(list[i]) != which->bus || libusb_get_device_address(list[i]) != which->address ||
            libusb_get_device_descriptor(list[i], &d) < 0)
            continue;
        if (!is_kore2(&d) || d.idVendor != which->vid || d.idProduct != which->pid ||
            d.bcdDevice != which->bcd_device) {
            e = "another device is at that address now";
            break;
        }
        if (libusb_open(list[i], &f->h) < 0) {
            f->h = NULL;
            e = "cannot open the KORE 2 (no permission: try sudo or the udev rule)";
            break;
        }
        if (info)
            fill_info(info, list[i], &d);
        e = NULL;
    }
    if (list)
        libusb_free_device_list(list, 1);
    if (!f->h) {
        libusb_exit(f->ctx);
        free(f);
        f = NULL;
    }
    if (err) *err = e;
    return f;
}

void k2_fx2_close(k2_fx2 *f)
{
    if (!f)
        return;
    libusb_close(f->h);
    libusb_exit(f->ctx);
    free(f);
}

int k2_fx2_get_descriptor(k2_fx2 *f, uint8_t type, uint8_t index, uint16_t langid, uint8_t *buf, int len)
{
    if (len > 255)
        len = 255; /* what hosts ask for; also keeps every descriptor of interest whole */
    return libusb_control_transfer(f->h, 0x80, 6, (uint16_t)(type << 8 | index), langid, buf, (uint16_t)len,
                                   TIMEOUT_MS);
}

int k2_fx2_driver_active(k2_fx2 *f, int iface)
{
    int r = libusb_kernel_driver_active(f->h, iface);
    return r == 1 ? 1 : r == 0 ? 0 : -1;
}

/* ---- the only two ways this file talks to the device's RAM ---- */

static int ram_read(k2_fx2 *f, unsigned addr, uint8_t *buf, unsigned len, const k2_fx2_cb *cb, const char *stage)
{
    unsigned got = 0;
    while (got < len) {
        unsigned n = len - got < CHUNK ? len - got : CHUNK;
        if (addr + got + n > K2_RAM_SIZE)
            return -1;
        int rc = libusb_control_transfer(f->h, 0xC0, 0xA0, (uint16_t)(addr + got), 0, buf + got, (uint16_t)n,
                                         TIMEOUT_MS);
        if (rc != (int)n)
            return -1;
        got += n;
        if (stage && (got % 1024 == 0 || got == len))
            prog(cb, stage, got, len);
    }
    return 0;
}

static int ram_write(k2_fx2 *f, unsigned addr, const uint8_t *buf, unsigned len)
{
    unsigned put = 0;
    while (put < len) {
        unsigned n = len - put < CHUNK ? len - put : CHUNK;
        uint8_t tmp[CHUNK];
        if (addr + put + n > K2_RAM_SIZE)
            return -1;
        memcpy(tmp, buf + put, n);
        int rc = libusb_control_transfer(f->h, 0x40, 0xA0, (uint16_t)(addr + put), 0, tmp, (uint16_t)n, TIMEOUT_MS);
        if (rc != (int)n)
            return -1;
        put += n;
    }
    return 0;
}

/* CPUCS = 1 (hold in reset) or 0 (run). No other value can be sent. */
static int cpucs_set(k2_fx2 *f, int hold)
{
    uint8_t v = hold ? 1 : 0;
    return libusb_control_transfer(f->h, 0x40, 0xA0, CPUCS, 0, &v, 1, TIMEOUT_MS) == 1 ? 0 : -1;
}

static int cpucs_get(k2_fx2 *f, uint8_t *v)
{
    return libusb_control_transfer(f->h, 0xC0, 0xA0, CPUCS, 0, v, 1, TIMEOUT_MS) == 1 ? 0 : -1;
}

/* ---- hold and release ---- */

static int hold(k2_fx2 *f, const k2_fx2_cb *cb)
{
    uint8_t c = 0xff;
    if (cpucs_get(f, &c))
        say(cb, "CPUCS read failed; continuing is pointless");
    else
        say(cb, "CPUCS before: 0x%02x", c);
    if (c == 0xff || cpucs_set(f, 1)) {
        say(cb, "hold failed; nothing was changed");
        return -1;
    }
    say(cb, "8051 held in reset");
    return 0;
}

static void release(k2_fx2 *f, const k2_fx2_cb *cb)
{
    if (f->bare) {
        say(cb, "not released: the bare chip's RAM holds no firmware, so its 8051 stays in reset as it powered up");
        return;
    }
    if (cpucs_set(f, 0))
        say(cb, "!! release failed: unplug the device to restore it");
    else
        say(cb, "released (CPUCS=0): the 8051 restarts from 0x0000");
}

static k2_fx2_result left_held(const k2_fx2_cb *cb)
{
    say(cb, "!! 8051 LEFT IN RESET: RAM is not in a known-good state. Unplug the device and plug it in again; "
            "the stock firmware reloads from U101.");
    return K2_FX2_LEFT_HELD;
}

/* ---- operations ---- */

k2_fx2_result k2_fx2_peek(k2_fx2 *f, unsigned addr, uint8_t *buf, unsigned len, const k2_fx2_cb *cb)
{
    if (!len || addr + len > K2_RAM_SIZE) {
        say(cb, "range must lie inside 0x0000..0x3FFF");
        return K2_FX2_NOT_HELD;
    }
    if (hold(f, cb))
        return K2_FX2_NOT_HELD;
    int rc = ram_read(f, addr, buf, len, NULL, NULL);
    release(f, cb);
    if (rc) {
        say(cb, "read failed");
        return K2_FX2_FAILED;
    }
    return K2_FX2_OK;
}

/* The ramtest body, with the 8051 already held. Returns 1 if RAM is back to
 * its original contents (verified), 0 if not; *pattern_ok as in the header. */
static int ramtest_held(k2_fx2 *f, unsigned addr, int *pattern_ok, int *read_failed, const k2_fx2_cb *cb)
{
    uint8_t orig[K2_RAMTEST_LEN], pat[K2_RAMTEST_LEN], back[K2_RAMTEST_LEN];
    for (unsigned i = 0; i < K2_RAMTEST_LEN; i++)
        pat[i] = (uint8_t)(i * 7 + 0x5a);
    *pattern_ok = 0;
    *read_failed = 0;
    if (ram_read(f, addr, orig, K2_RAMTEST_LEN, NULL, NULL)) {
        say(cb, "could not read the original %u bytes at 0x%04x; nothing written", K2_RAMTEST_LEN, addr);
        *read_failed = 1;
        return 1; /* only reads happened, RAM is untouched */
    }
    prog(cb, "RAM write test", 0, 1);
    int wrote = !ram_write(f, addr, pat, K2_RAMTEST_LEN);
    *pattern_ok = wrote && !ram_read(f, addr, back, K2_RAMTEST_LEN, NULL, NULL) && !memcmp(back, pat, K2_RAMTEST_LEN);
    say(cb, "pattern write + readback of %u bytes at 0x%04x: %s", K2_RAMTEST_LEN, addr, *pattern_ok ? "OK" : "FAILED");
    int restored = !ram_write(f, addr, orig, K2_RAMTEST_LEN) && !ram_read(f, addr, back, K2_RAMTEST_LEN, NULL, NULL) &&
                   !memcmp(back, orig, K2_RAMTEST_LEN);
    say(cb, "original bytes restored and verified: %s", restored ? "yes" : "NO");
    prog(cb, "RAM write test", 1, 1);
    return restored;
}

k2_fx2_result k2_fx2_ramtest(k2_fx2 *f, unsigned addr, int *pattern_ok, const k2_fx2_cb *cb)
{
    int ok = 0, read_failed = 0;
    if (pattern_ok) *pattern_ok = 0;
    if (addr + K2_RAMTEST_LEN > K2_RAM_SIZE) {
        say(cb, "test range must lie inside 0x0000..0x3FFF");
        return K2_FX2_NOT_HELD;
    }
    if (hold(f, cb))
        return K2_FX2_NOT_HELD;
    if (!ramtest_held(f, addr, &ok, &read_failed, cb))
        return left_held(cb);
    release(f, cb);
    if (pattern_ok) *pattern_ok = ok;
    return ok ? K2_FX2_OK : K2_FX2_FAILED;
}

k2_fx2_result k2_fx2_load(k2_fx2 *f, const k2_image *im, int ramtest_first, const k2_fx2_cb *cb)
{
    static uint8_t zero[K2_RAM_SIZE], back[K2_RAM_SIZE];
    say(cb, "image: %u bytes in 0x%04x..0x%04x", im->bytes, im->lo, im->hi - 1);
    if (im->lo != 0)
        say(cb, "warning: image starts at 0x%04x, not 0x0000; the 8051 resets to 0x0000", im->lo);
    if (hold(f, cb))
        return K2_FX2_NOT_HELD;
    if (ramtest_first) {
        int ok = 0, read_failed = 0;
        if (!ramtest_held(f, K2_RAMTEST_ADDR, &ok, &read_failed, cb))
            return left_held(cb);
        if (!ok) {
            /* RAM is as it was, so the stock firmware can simply run on. */
            say(cb, read_failed ? "RAM read failed: not loading" : "RAM write test failed: not loading");
            release(f, cb);
            return read_failed ? K2_FX2_NOT_HELD : K2_FX2_FAILED;
        }
    }
    /* Clear all of RAM first so the new firmware does not see v8's leftovers. */
    prog(cb, "clearing RAM", 0, K2_RAM_SIZE);
    for (unsigned a = 0; a < K2_RAM_SIZE; a += 1024) {
        if (ram_write(f, a, zero + a, 1024)) {
            say(cb, "clearing RAM failed");
            return left_held(cb);
        }
        prog(cb, "clearing RAM", a + 1024, K2_RAM_SIZE);
    }
    unsigned i = 0;
    int ok = 1;
    prog(cb, "writing image", 0, im->hi);
    while (i < K2_RAM_SIZE && ok) {
        if (!im->set[i]) {
            i++;
            continue;
        }
        unsigned j = i;
        while (j < K2_RAM_SIZE && im->set[j] && j - i < CHUNK * 16)
            j++;
        ok = !ram_write(f, i, im->data + i, j - i);
        i = j;
        prog(cb, "writing image", i < im->hi ? i : im->hi, im->hi);
    }
    if (!ok) {
        say(cb, "writing the image failed");
        return left_held(cb);
    }
    if (ram_read(f, 0, back, K2_RAM_SIZE, cb, "verifying")) {
        say(cb, "reading RAM back failed");
        return left_held(cb);
    }
    for (unsigned a = 0; a < K2_RAM_SIZE; a++) {
        uint8_t want = im->set[a] ? im->data[a] : 0;
        if (back[a] != want) {
            say(cb, "verify FAILED at 0x%04x: wrote %02x, read %02x", a, want, back[a]);
            return left_held(cb);
        }
    }
    say(cb, "RAM cleared, image written, all %u bytes read back identical", K2_RAM_SIZE);
    f->bare = 0; /* RAM now holds the image: this is the release a bare chip waits for */
    release(f, cb);
    return K2_FX2_OK;
}
