/* libusb transport. Blocking, single-threaded. */
#include "kore2.h"
#include <libusb-1.0/libusb.h>
#include <stdlib.h>
#include <time.h>

#define EP_OUT 0x01
#define EP_IN 0x81
#define TIMEOUT_MS 1000
#define LCD_GAP_MS 12 /* OpenKoreBridge paces LCD packets ~12 ms apart; NI's pacing not measured */
#define LCD_ECHO_MS 100 /* the echo comes within microseconds; this only bounds a missing one */

struct k2_dev {
    libusb_context *ctx;
    libusb_device_handle *h;
    struct timespec last_lcd;
};

static void sleep_ms(unsigned ms)
{
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

k2_dev *k2_open(int detach, const char **err)
{
    static const char *e;
    e = NULL;
    k2_dev *d = calloc(1, sizeof *d);
    if (!d) { e = "out of memory"; goto fail; }
    if (libusb_init(&d->ctx) < 0) { e = "libusb_init failed"; goto fail; }
    d->h = libusb_open_device_with_vid_pid(d->ctx, K2_VID, K2_PID);
    if (!d->h) { e = "device 17cc:4712 not found or no permission"; goto fail; }
    if (detach)
        libusb_set_auto_detach_kernel_driver(d->h, 1);
    if (libusb_claim_interface(d->h, 0) < 0) { e = "claim interface failed (kernel driver bound? try detach)"; goto fail; }
    if (libusb_set_interface_alt_setting(d->h, 0, 1) < 0) { e = "set alt setting 1 failed"; goto fail; }
    if (err) *err = NULL;
    return d;
fail:
    if (err) *err = e;
    if (d) {
        if (d->h) libusb_close(d->h);
        if (d->ctx) libusb_exit(d->ctx);
        free(d);
    }
    return NULL;
}

unsigned k2_bcd_device(k2_dev *d)
{
    struct libusb_device_descriptor dd;
    if (libusb_get_device_descriptor(libusb_get_device(d->h), &dd) < 0)
        return 0;
    return dd.bcdDevice;
}

void k2_close(k2_dev *d)
{
    if (!d) return;
    libusb_release_interface(d->h, 0);
    libusb_close(d->h);
    libusb_exit(d->ctx);
    free(d);
}

int k2_send(k2_dev *d, const uint8_t *pkt, size_t n)
{
    int x = 0, rc = libusb_bulk_transfer(d->h, EP_OUT, (unsigned char *)pkt, (int)n, &x, TIMEOUT_MS);
    return rc < 0 ? rc : x;
}

int k2_recv(k2_dev *d, uint8_t *buf, size_t cap, unsigned timeout_ms)
{
    int x = 0, rc = libusb_bulk_transfer(d->h, EP_IN, buf, (int)cap, &x, timeout_ms);
    if (rc == LIBUSB_ERROR_TIMEOUT) return 0;
    return rc < 0 ? rc : x;
}

int k2_get_info(k2_dev *d, k2_info *info)
{
    uint8_t cmd[1], buf[512];
    int rc = k2_send(d, cmd, k2_cmd_get_info(cmd));
    if (rc < 0) return rc;
    for (int i = 0; i < 64; i++) {
        int n = k2_recv(d, buf, sizeof buf, TIMEOUT_MS);
        if (n <= 0) return n < 0 ? n : LIBUSB_ERROR_TIMEOUT;
        if (buf[0] == K2_CMD_GET_INFO)
            return k2_parse_info(buf, (size_t)n, info);
    }
    return LIBUSB_ERROR_TIMEOUT;
}

int k2_lcd_send_usb(void *ctx, const uint8_t *pkt, size_t n)
{
    k2_dev *d = ctx;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long ms = (now.tv_sec - d->last_lcd.tv_sec) * 1000 + (now.tv_nsec - d->last_lcd.tv_nsec) / 1000000;
    if (d->last_lcd.tv_sec && ms >= 0 && ms < LCD_GAP_MS)
        sleep_ms((unsigned)(LCD_GAP_MS - ms));
    int rc = k2_send(d, pkt, n);
    if (rc >= 0) {
        /* The firmware echoes every 08 (one byte) and takes no further OUT
         * packet until that echo has been read (stock's dispatcher, notes 10.10),
         * so read it here; reports that arrive first are dropped. */
        uint8_t buf[512];
        for (int i = 0; i < 8; i++) {
            int k = k2_recv(d, buf, sizeof buf, LCD_ECHO_MS);
            if (k <= 0) {
                if (k < 0)
                    rc = k;
                break;
            }
            if (buf[0] == pkt[0])
                break;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &d->last_lcd);
    return rc;
}

void k2_lcd_delay_usb(void *ctx, unsigned ms)
{
    (void)ctx;
    sleep_ms(ms);
}
