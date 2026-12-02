/* The loader's rules: autoload.h. */
#include "autoload.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define K2_VID 0x17cc
#define K2_PID 0x4712
#define FWB_VID 0x1209
#define FWB_PID 0x0001

static void say(const kal *k, const char *fmt, ...)
{
    if (!k->cb.log)
        return;
    char b[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    k->cb.log(k->cb.user, b);
}

/* "1.2" for a port path, "?" if the OS gave none. */
static const char *port_text(const k2_fx2_info *in, char *out, size_t cap)
{
    size_t n = 0;
    out[0] = 0;
    for (int i = 0; i < in->port_n && n + 5 < cap; i++)
        n += (size_t)snprintf(out + n, cap - n, "%s%u", i ? "." : "", in->port[i]);
    if (!in->port_n)
        snprintf(out, cap, "?");
    return out;
}

static int same_port(const k2_fx2_info *a, const k2_fx2_info *b)
{
    if (a->bus != b->bus)
        return 0;
    if (!a->port_n || !b->port_n) /* the OS gives no path: the bus must do */
        return 1;
    return a->port_n == b->port_n && !memcmp(a->port, b->port, a->port_n);
}

static uint32_t crc32_image(const k2_image *im)
{
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned a = 0; a < K2_RAM_SIZE; a++) {
        if (!im->set[a])
            continue;
        c ^= im->data[a];
        for (int b = 0; b < 8; b++)
            c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

int kal_init(kal *k, const char *name, const char *ihx, size_t len, char *err, size_t errlen)
{
    k2_fx2_cb cb = k->cb; /* the caller may have set it first */
    memset(k, 0, sizeof *k);
    k->cb = cb;
    snprintf(k->name, sizeof k->name, "%s", name);
    if (k2_ihex_parse(ihx, len, &k->im, err, errlen))
        return -1;
    /* fw-B's device descriptor (firmware/common/desc.c): 12 01 00 02 00 00 00 40 09 12 01 00, then bcdDevice */
    static const uint8_t head[12] = {0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x09, 0x12, 0x01, 0x00};
    for (unsigned a = 0; a + 18 <= K2_RAM_SIZE && !k->bcd; a++)
        if (!memcmp(k->im.data + a, head, sizeof head))
            k->bcd = (unsigned)(k->im.data[a + 12] | k->im.data[a + 13] << 8);
    if ((k->bcd >> 8) != 0xB0) {
        snprintf(err, errlen, "%s holds no fw-B device descriptor (1209:0001, bcdDevice 0xB0nn)", name);
        return -1;
    }
    if (k->im.lo != 0) {
        snprintf(err, errlen, "%s starts at 0x%04x, not 0x0000, where the 8051 starts", name, k->im.lo);
        return -1;
    }
    k->crc = crc32_image(&k->im);
    return 0;
}

int kal_is_stock(const k2_fx2_info *in) { return in->vid == K2_VID && in->pid == K2_PID && in->bcd_device < 0x0100; }

static int was_tried(const kal *k, const k2_fx2_info *in)
{
    int n = k->n_tried < KAL_TRIED ? k->n_tried : KAL_TRIED;
    for (int i = 0; i < n; i++)
        if (k->tried[i].bus == in->bus && k->tried[i].addr == in->address)
            return 1;
    return 0;
}

static void mark_tried(kal *k, const k2_fx2_info *in)
{
    int i = k->n_tried++ % KAL_TRIED;
    k->tried[i].bus = in->bus;
    k->tried[i].addr = in->address;
}

kal_result kal_poll(kal *k, uint64_t now_ms)
{
    k2_fx2_info list[8];
    char port[32];
    int n = k2_fx2_list(list, 8);
    if (n < 0) {
        say(k, "cannot list the USB devices (libusb)");
        return KAL_IDLE;
    }
    if (n > 8)
        n = 8;

    if (k->pending) {
        for (int i = 0; i < n; i++) {
            const k2_fx2_info *in = &list[i];
            if (in->vid == FWB_VID && in->pid == FWB_PID && in->bcd_device == k->bcd && same_port(in, &k->pend) &&
                in->address != k->pend.address) {
                k->pending = 0;
                k->running++;
                say(k, "%s runs: 1209:0001 bcdDevice 0x%04x on bus %u port %s, address %u, %u ms after the load", k->name,
                    in->bcd_device, in->bus, port_text(in, port, sizeof port), in->address,
                    (unsigned)(now_ms - k->pend_since));
                return KAL_RUNNING;
            }
        }
        if (now_ms - k->pend_since < KAL_BACK_MS)
            return KAL_LOADED;
        k->pending = 0;
        k->failed++;
        say(k, "%s did not come back on bus %u port %s within %u ms of the load. Unplug the KORE 2 and plug it in "
               "again; NI's firmware starts from its boot EEPROM",
            k->name, k->pend.bus, port_text(&k->pend, port, sizeof port), KAL_BACK_MS);
        return KAL_FAILED;
    }

    for (int i = 0; i < n; i++) {
        const k2_fx2_info *in = &list[i];
        if (!kal_is_stock(in) || was_tried(k, in))
            continue;
        if (k->only && (in->bus != k->only_bus || in->address != k->only_addr))
            continue;
        mark_tried(k, in);
        k->loads++;
        say(k, "KORE 2 with NI's firmware (bcdDevice 0x%04x) on bus %u port %s, address %u: loading %s (%u bytes, "
               "bcdDevice 0x%04x, CRC-32 %08x) into its RAM",
            in->bcd_device, in->bus, port_text(in, port, sizeof port), in->address, k->name, k->im.bytes, k->bcd,
            (unsigned)k->crc);
        const char *err = NULL;
        k2_fx2_info at;
        k2_fx2 *f = k2_fx2_open_at(in, &at, &err);
        if (!f) {
            k->failed++;
            say(k, "cannot open it: %s", err ? err : "?");
            return KAL_FAILED;
        }
        k2_fx2_result r = k2_fx2_load(f, &k->im, 1, &k->cb);
        k2_fx2_close(f);
        if (r == K2_FX2_OK) {
            k->pending = 1;
            k->pend = at;
            k->pend_since = now_ms;
            return KAL_LOADED;
        }
        k->failed++;
        if (r == K2_FX2_LEFT_HELD) {
            say(k, "the load failed and the KORE 2 is held: unplug it and plug it in again");
            return KAL_HELD;
        }
        say(k, "the load failed before RAM was changed: NI's firmware runs on. It is tried again at the next plug-in");
        return KAL_FAILED;
    }
    return KAL_IDLE;
}
