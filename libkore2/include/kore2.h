/*
 * libkore2: open-source host driver for the Native Instruments KORE 2
 * (USB 17cc:4712) running its STOCK firmware. Speaks the EP1 "caiaq" protocol
 * documented in ../FIRMWARE_NOTES.md (section numbers below refer to it).
 *
 * Layers:
 *   1. Pure protocol (kore2_proto.c, kore2_knob.c, kore2_lcd.c): builds command
 *      packets and decodes reports. No USB, no I/O, unit-tested without a device.
 *   2. USB transport (kore2_usb.c): libusb open/claim/send/receive.
 *   3. Firmware RAM loading (kore2_ihex.c, kore2_fx2.c): see kore2_fx2.h.
 *
 * STATUS: written from the reverse-engineering notes only. Nothing here has
 * been run against a real device yet. Items marked [unverified] are inferred
 * and must be checked on hardware before being relied on.
 */
#ifndef KORE2_H
#define KORE2_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define K2_VID 0x17cc
#define K2_PID 0x4712

/* ---- EP1 commands (4.2) ---- */
enum {
    K2_CMD_RAW_I2C = 0x00,
    K2_CMD_GET_INFO = 0x01,
    K2_CMD_READ_ERP = 0x02,   /* encoders report */
    K2_CMD_READ_ANALOG = 0x03,
    K2_CMD_READ_IO = 0x04,
    K2_CMD_MIDI_READ = 0x06,
    K2_CMD_MIDI_WRITE = 0x07,
    K2_CMD_LCD = 0x08,
    K2_CMD_AUTO_MSG = 0x0b,
    K2_CMD_LEDS = 0x0c,
    K2_CMD_CONFIG = 0x0f,
};

#define K2_NUM_KNOBS 8
#define K2_NUM_LEDS 32
#define K2_LED_MAX 63       /* 6-bit brightness (4.3) */
#define K2_LED_BACKLIGHT 30 /* LCD backlight is LED index 30 (5.2) */

/* ---- command builders: each returns the packet length, written to out ---- */
size_t k2_cmd_get_info(uint8_t *out);
/* NI's service sends (0xff, 2, 5); the firmware only tests for nonzero. */
size_t k2_cmd_auto_msg(uint8_t *out, uint8_t io, uint8_t analog, uint8_t erp);
size_t k2_cmd_leds(uint8_t *out, const uint8_t led[K2_NUM_LEDS]); /* 33 bytes */
/* Config block (5.2): touch sensitivity per knob (clamped to >= 1), constants
 * buf[8]=2, buf[9]=buf[10]=3. Default touch sensitivity 0x6e. 33 bytes. */
size_t k2_cmd_config(uint8_t *out, const uint8_t touch[K2_NUM_KNOBS]);
/* LCD: type 0 = command bytes, type 1 = data (n <= 32 data, <= 2 command) */
size_t k2_cmd_lcd(uint8_t *out, int type, const uint8_t *data, size_t n);

/* ---- GET_DEVICE_INFO reply (15 bytes, struct caiaq_device_spec) ---- */
typedef struct {
    uint16_t fw_version;
    uint8_t hw_subtype, num_erp, num_analog_in, num_digital_in, num_digital_out;
    uint8_t audio_out_analog, audio_in_analog, audio_out_digital, audio_in_digital;
    uint8_t num_midi_out, num_midi_in, data_alignment;
} k2_info;
int k2_parse_info(const uint8_t *reply, size_t n, k2_info *info); /* 0 ok */

/* ---- knob decoding (5.3). Reconstructed, not validated on hardware. ---- */
typedef struct {
    uint8_t pa, pb, aa, ab;  /* pending (last received) and accepted pairs */
    int count, da, db, la, lb;
    int have_pos, turns;
    double last_pos, ref;
} k2_knob;
void k2_knob_init(k2_knob *k);
/* Decode a raw pair to a fraction of a turn in [0,1). */
double k2_knob_decode(int a, int b);
/* Plausibility filter: returns 1 if (a,b) is to be used. */
int k2_knob_filter(k2_knob *k, int a, int b);
/* Feed one raw pair. Returns the reported step delta (1/400 turn per step,
 * capped at +-200, sign as NI reports it, i.e. negated). 0 if nothing moved. */
int k2_knob_update(k2_knob *k, int a, int b);
/* Byte indices of the (a,b) pair for each knob inside the 16-byte payload. */
extern const uint8_t k2_knob_pair[K2_NUM_KNOBS][2];

/* ---- input state and events ---- */
typedef enum {
    K2_EV_KNOB,    /* index = knob 0..7, value = signed step delta */
    K2_EV_BUTTON,  /* index = IO bit 0..23 (see k2_button_led), value 0/1; releases are debounced */
    K2_EV_TOUCH,   /* index = knob 0..7 (via k2_touch_knob), value 0/1 */
    K2_EV_WHEEL,   /* value = signed delta of the scrollwheel */
    K2_EV_ANALOG,  /* index 0..3 (0,1 footswitch?, 2,3 pedal? [unverified]), value 0..4095 raw */
} k2_event_type;

typedef struct {
    k2_event_type type;
    int index, value;
} k2_event;

/* Which bit of IO byte 3 each knob's touch sensor sets, and the inverse.
 * Measured on one unit (FIRMWARE_NOTES.md 10.6): knob 1..8 -> bits 6 4 2 0 7 5 3 1. */
extern const uint8_t k2_touch_bit[K2_NUM_KNOBS];
extern const uint8_t k2_touch_knob[8];

#define K2_DEBOUNCE_MS 20 /* default release debounce for buttons (one press chattered 3x in 260 ms) */

typedef struct {
    k2_knob knob[K2_NUM_KNOBS];
    uint8_t io[7];
    int have_io, have_wheel;
    uint8_t wheel;
    uint16_t analog[4];
    int have_analog;
    /* button debounce: press edges are reported at once, a release only after the
     * bit has stayed low for debounce_ms. Touch bits are not debounced here (the
     * firmware debounces them). */
    unsigned debounce_ms;
    uint32_t btn_reported, rel_pending;
    long rel_at[24];
} k2_state;

void k2_state_init(k2_state *s);
/* Decode one EP1 IN packet (report[0] = command byte). Writes up to max events
 * and returns the number written. Reports of other kinds yield 0. This variant
 * has no clock, so button releases are NOT debounced. */
int k2_state_feed(k2_state *s, const uint8_t *report, size_t n, k2_event *out, int max);
/* Same, with a millisecond clock (any epoch, must not go backwards): button
 * releases are held back for s->debounce_ms and cancelled if the button comes
 * back. Call k2_state_poll when no report arrives so a due release is not
 * delayed until the next heartbeat; k2_state_wait_ms gives the recv timeout. */
int k2_state_feed_at(k2_state *s, long now_ms, const uint8_t *report, size_t n, k2_event *out, int max);
int k2_state_poll(k2_state *s, long now_ms, k2_event *out, int max);
/* Milliseconds until the next pending release is due (0 if overdue), or -1 if none. */
int k2_state_wait_ms(const k2_state *s, long now_ms);

/* ---- LEDs (4.3, 5.4). Brightness 0..63; linear (NI's curves not decoded). ---- */
typedef struct {
    uint8_t v[K2_NUM_LEDS];
} k2_leds;
void k2_leds_clear(k2_leds *l);
void k2_leds_set(k2_leds *l, int led_index, int value);
void k2_leds_set_ring(k2_leds *l, int knob, int value);
void k2_leds_set_softkey(k2_leds *l, int knob, int value);
void k2_leds_set_button(k2_leds *l, int io_bit, int value); /* io_bit 0..15 */
void k2_leds_set_backlight(k2_leds *l, int value);
extern const uint8_t k2_ring_led[K2_NUM_KNOBS];
extern const uint8_t k2_softkey_led[K2_NUM_KNOBS];
extern const uint8_t k2_button_led[16];

/* ---- LCD: 128x64, 1 bpp, 8 pages x 128 columns (5.5) ---- */
#define K2_LCD_W 128
#define K2_LCD_PAGES 8
#define K2_LCD_BYTES (K2_LCD_W * K2_LCD_PAGES)
typedef int (*k2_send_fn)(void *ctx, const uint8_t *pkt, size_t n);
typedef void (*k2_delay_fn)(void *ctx, unsigned ms);
typedef struct {
    k2_send_fn send;
    k2_delay_fn delay;
    void *ctx;
    uint8_t shadow[K2_LCD_BYTES];
    int shadow_valid;
} k2_lcd;
void k2_lcd_setup(k2_lcd *l, k2_send_fn send, k2_delay_fn delay, void *ctx);
/* NI's init sequence (5.5). contrast 0..63. Marks the shadow invalid so the
 * next blit sends everything. */
int k2_lcd_init(k2_lcd *l, int contrast, int inverted);
/* Send only the 32-column chunks that differ from the shadow (first call:
 * everything). fb is 1024 bytes, page-major, one byte per 8 vertical pixels. */
int k2_lcd_blit(k2_lcd *l, const uint8_t *fb);

/* ---- USB transport (kore2_usb.c, needs libusb-1.0) ---- */
typedef struct k2_dev k2_dev;
/* detach != 0: auto-detach a kernel driver (snd-usb-caiaq) while open. */
k2_dev *k2_open(int detach, const char **err);
void k2_close(k2_dev *d);
/* bcdDevice of the open device: 0x0008 for the stock v8 EEPROM firmware,
 * 0xA000 + milestone for fw-A images (tag research-2026-12). */
unsigned k2_bcd_device(k2_dev *d);
int k2_send(k2_dev *d, const uint8_t *pkt, size_t n);
/* Returns bytes read (> 0), 0 on timeout, < 0 on error. */
int k2_recv(k2_dev *d, uint8_t *buf, size_t cap, unsigned timeout_ms);
/* Send GET_DEVICE_INFO and wait for the reply, skipping other reports. */
int k2_get_info(k2_dev *d, k2_info *info);
/* Adapter for k2_lcd: ctx is a k2_dev*. LCD packets are paced (~12 ms), and
 * each one's echo is read before it returns (the firmware waits for that;
 * input reports read meanwhile are dropped). */
int k2_lcd_send_usb(void *ctx, const uint8_t *pkt, size_t n);
void k2_lcd_delay_usb(void *ctx, unsigned ms);

#ifdef __cplusplus
}
#endif
#endif
