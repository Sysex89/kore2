/*
 * The fake KORE 2 (fake_dev.h). Built once per milestone: MILESTONE and the
 * FWA_* flags say which clone this copy runs; stock is the same in all. With
 * FWB (0, 1, ...) the clone is fw-B at that milestone instead: midi/common
 * under gcc, whose headers then come first on the include path (they carry
 * the names of fw/common's, and its fx2regs.h has all of fw/common's
 * registers).
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "fake_dev.h"
#include "kore2.h" /* before fx2regs.h, whose host register names are macros */

#include "debug.h"
#include "desc.h"
#ifdef FWB
#include "fx2regs.h"
#include "umidi.h"
#if FWB >= 1
#include "din.h"
void b1_pass(void); /* midi/b1/b1.c's main loop, one pass */
#endif
#if FWB >= 2
#include "panel.h"
void b2_pass(void); /* midi/b2/b2.c's */
#endif
#if FWB >= 3
#include "leds.h"
void b3_pass(void); /* midi/b3/b3.c's */
#endif
#if FWB >= 4
#include "lcd.h"
#include "screen.h"
void b4_pass(void); /* midi/b4/b4.c's */
#endif
#else
#include "ep1.h"
#include "fx2regs.h"
#endif
#include "i2c.h"
#include "usb.h"
#if MILESTONE >= 3
#include "inputs.h"
#endif
#if MILESTONE >= 4
#include "outputs.h"
#endif
#if MILESTONE >= 5
#include "lcd.h"
#include "splash.h"
#endif
#if MILESTONE >= 6
#include "midi.h"
#endif
#ifdef EEDUMP
#include "eedump.h" /* the clone is fw/eedump: the U101 dumper, no USB code */
#define EE_IMAGE_ID "KORE2-FW-A EEDUMP U101 read"
#endif
#ifdef SAFEMODE
#include "safemode.h" /* the clone is fw/safemode: it hands EP0 back to the core */
#define SM_IMAGE_ID "KORE2-FW-A SM safe-mode test"
#endif

/* ---- the two firmware copies ---- */

/* stock: fw/common at M6 level, renamed by kore2view/Makefile */
void stock_usb_renumerate(void);
uint8_t stock_usb_poll(void);
extern uint8_t stock_usb_config, stock_usb_alt;
void stock_ep1_init(void);
uint8_t stock_ep1_poll(void);
void stock_midi_init(void);
void stock_lcd_init(void);
void stock_inputs_init(void);
void stock_outputs_init(void);
void stock_outputs_anim_tick(void);
void stock_inputs_tick(void);
void stock_inputs_isr0(void);
void stock_inputs_isr1(void);
void stock_midi_isr(void);

/* Each copy's zero-initialised globals, gathered into one section by the
 * Makefile, so a restart can clear them as SDCC's startup clears RAM. */
extern char __start_fw_stock_bss[], __stop_fw_stock_bss[];
extern char __start_fw_clone_bss[], __stop_fw_clone_bss[];

typedef struct {
    const char *name;
    unsigned bcd;
    void (*boot)(void);
    void (*pass)(void);
    void (*isr0)(void), (*isr1)(void), (*uart_isr)(void);
} fw_ops;

uint8_t fx2_xdata[0x10000];
uint8_t fx2_sfr[256];

static void lcd_reset(void);

static uint8_t cfg_seen, alt_seen; /* main's own locals in m2..m6.c */

static void stock_boot(void)
{
    memset(__start_fw_stock_bss, 0, (size_t)(__stop_fw_stock_bss - __start_fw_stock_bss));
    cfg_seen = alt_seen = 0;
    CPUCS = CPUCS_24MHZ_CLKOUT;
    stock_usb_renumerate();
    stock_ep1_init();
    stock_midi_init();
    stock_lcd_init();
    lcd_reset();
    stock_inputs_init();
    stock_outputs_init();
}

static void stock_pass(void)
{
    if (stock_usb_poll() && (stock_usb_config != cfg_seen || stock_usb_alt != alt_seen)) {
        cfg_seen = stock_usb_config;
        alt_seen = stock_usb_alt;
        if (cfg_seen)
            stock_ep1_init();
    }
    stock_ep1_poll();
    stock_outputs_anim_tick();
    stock_inputs_tick();
}

static const fw_ops stock_fw = {"stock", 0x0008, stock_boot, stock_pass, stock_inputs_isr0, stock_inputs_isr1,
                                stock_midi_isr};

#ifdef EEDUMP
/* the clone: eedump.c's main. The dump runs whole inside the boot, as on the
 * unit it runs before anything else; the passes do nothing, as its idle loop. */
static void clone_boot(void)
{
    memset(__start_fw_clone_bss, 0, (size_t)(__stop_fw_clone_bss - __start_fw_clone_bss));
    CPUCS = CPUCS_24MHZ_CLKOUT;
    eedump_run();
}

static void clone_pass(void) {}

static const fw_ops clone_fw = {"eedump", 0, clone_boot, clone_pass, NULL, NULL, NULL};
#elif defined(SAFEMODE)
/* the clone: safemode.c's main. It has no variables of its own to clear. */
static void clone_boot(void) { safemode_run(); }
static void clone_pass(void) { safemode_idle(); }

static const fw_ops clone_fw = {"safemode", 0, clone_boot, clone_pass, NULL, NULL, NULL};
#elif defined(FWB)
/* the clone: fw-B. b0.c's main is cut into its start and one pass here; b1.c
 * gives its own pass (b1_pass), the one its image runs. */
static void clone_boot(void)
{
    memset(__start_fw_clone_bss, 0, (size_t)(__stop_fw_clone_bss - __start_fw_clone_bss));
    CPUCS = CPUCS_24MHZ_CLKOUT;
    debug_boot('0' + FWB);
#if FWB >= 2
    panel_debug_boot();
#endif
#if FWB >= 3
    leds_debug_boot();
#endif
#if FWB >= 4
    screen_debug_boot();
    lcd_init();
#endif
    usb_renumerate();
    usb_ep_init();
    umidi_init();
#if FWB >= 1
    din_init();
#endif
#if FWB >= 3
    leds_boot_config();
#endif
#if FWB >= 2
    panel_init();
#endif
#if FWB >= 3
    leds_init();
#endif
#if FWB >= 4
    screen_init();
#endif
}

static void clone_pass(void)
{
#if FWB >= 4
    b4_pass();
#elif FWB >= 3
    b3_pass();
#elif FWB >= 2
    b2_pass();
#elif FWB >= 1
    b1_pass();
#else
    uint8_t n;
    if (usb_poll())
        debug_setup();
    for (n = 0; n < 32 && umidi_can_put() && umidi_get(); n++)
        umidi_put(umidi_rx[0], umidi_rx[1], umidi_rx[2], umidi_rx[3]);
    umidi_flush();
    debug_state();
#endif
}

static const fw_ops clone_fw = {"fw-B", FWB_BCD, clone_boot, clone_pass,
#if FWB >= 2
                                panel_isr0, panel_isr1, /* B2 on: the panel's interrupts */
#else
                                NULL, NULL,
#endif
#if FWB >= 1
                                din_isr
#else
                                NULL
#endif
};
#else
/* the clone: m<MILESTONE>.c's main, cut into its start and one pass */
static void clone_boot(void)
{
    memset(__start_fw_clone_bss, 0, (size_t)(__stop_fw_clone_bss - __start_fw_clone_bss));
    cfg_seen = alt_seen = 0;
    CPUCS = CPUCS_24MHZ_CLKOUT;
    debug_boot('0' + MILESTONE);
    usb_renumerate();
    ep1_init();
#if MILESTONE >= 6
    midi_init();
#endif
#if MILESTONE >= 5
    lcd_init();
    lcd_reset();
    splash_test_item_steps = 1; /* each drawing item costs one TH0 step (128 us), as on the unit */
    splash_init();
#endif
#if MILESTONE >= 3
    inputs_init();
#endif
#if MILESTONE >= 4
    outputs_init();
#endif
#if MILESTONE >= 3
    debug_inputs_boot();
#endif
}

static void clone_pass(void)
{
    uint8_t r;
    if (usb_poll()) {
        debug_setup();
        if (usb_config != cfg_seen || usb_alt != alt_seen) {
            cfg_seen = usb_config;
            alt_seen = usb_alt;
            if (cfg_seen)
                ep1_init();
        }
    }
    r = ep1_poll();
    if (r == 1) {
        debug_ep1();
#if MILESTONE >= 4
        if (ep1_last[1] == 0x0c || ep1_last[1] == 0x0f)
            debug_outputs();
#endif
    }
#if MILESTONE >= 4
    outputs_anim_tick();
#endif
#if MILESTONE >= 5
    splash_tick();
#endif
#if MILESTONE >= 3
    inputs_tick();
#endif
    debug_state();
}

static const fw_ops clone_fw = {"clone", FWA_BCD, clone_boot, clone_pass,
#if MILESTONE >= 3
                                inputs_isr0, inputs_isr1,
#else
                                NULL, NULL,
#endif
#if MILESTONE >= 6
                                midi_isr
#else
                                NULL
#endif
};
#endif /* EEDUMP */

/* ---- the model's state, all under mu ---- */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static pthread_t thread;
static int quit;

static int plugged;              /* the USB cable */
static long replug_at;           /* ms: plug back in then */
static int midi_cable;
static int held;                 /* CPUCS bit 0, written through 0xA0 */
static int need_boot;            /* the 8051 was released or powered: run the firmware's start */
static const fw_ops *fw;         /* what runs; NULL: RAM holds no image this model knows */
/* JP2 (notes 10.26): with its cap off the core does not see U101 at power-up
 * and presents its bare device, Cypress's 04b4:8613, its 8051 held in reset
 * over RAM that holds no firmware. bus_needs_cap: the cap carries the I2C
 * bus's pull-up, so with it off the PSoCs do not answer either. */
static int cap_off, bus_needs_cap;
static int on_bus;               /* pull-up on, enumerable */
static int left_bus;             /* the device was off the bus since the last boot began */
static unsigned gen;             /* +1 each time the device comes on the bus */
static unsigned enum_gen, enum_done; /* the enumeration under way, and the last one finished */
static unsigned address = 4;
static uint8_t dev_desc[18];
static char trouble[160];

/* EP0 */
static int ep0_busy, ep0_n;
static uint8_t ep0_data[1024];
/* EP1 */
static int out_armed, out_len = -1; /* OUT owned by the core; length of a packet handed to the firmware */
static int in_ready, in_len;
static uint8_t in_buf[64];
#define UNTOUCHED 0xEE /* a byte count no write of the firmware's leaves (EP1 holds 64) */

/* panel */
static uint8_t io[7], analog[9], erp[16], leds[32];
static int knob_deg[8];
static int io_pending, erp_pending;
/* The encoder PSoC raises INT1 for news only once its block has been read
 * since its last INT1, and it starts so, waiting, as fw-B's B3 and B4 found
 * it on the unit (FIRMWARE_NOTES 10.28): a firmware that never reads 0x23
 * unasked hears no knob. News that comes while it waits is signalled as soon
 * as a read arms it. */
static int erp_armed;
static void set_knob(int k);
static long next_io_beat, next_analog_beat;
/* LCD controller: 132 columns, the visible 128 from column 4 (NI's blit, splash.c) */
static uint8_t lcd_ram[8][132];
static int lcd_page, lcd_col, lcd_on, lcd_arg;
/* timer 0 */
static long long timer_last_ns, timer_rem_ns;
#ifdef FWB
/* fw-B's MIDI endpoints, as the core double-buffers them: ep2[0] is the OUT
 * packet in EP2FIFOBUF, ep2[1] the one waiting behind it; ep6[] are the IN
 * packets waiting for the host, oldest first. */
static uint8_t ep2[2][512], ep6[2][64];
static int ep2_len[2], ep2_n, ep6_len[2], ep6_n;
/* fw-B's UART: the byte on its way out of MIDI OUT, and when it is out */
static int uart_leaving = -1;
static long long uart_done_ns;
#define UART_BYTE_NS 320000LL /* 10 bits at 31,250 baud */
/* The OS's MIDI class driver, for fw-B's enumerations: it binds a moment
 * after the configuration, holds both interfaces (as snd-usb-audio does, from
 * the AudioControl one), and reads every IN packet while it holds the
 * MIDIStreaming one. */
static int kdrv[2], kdrv_due, kdrv_absent;
static long kdrv_at;
static unsigned kdrv_took; /* IN packets it read: a bench that left it bound loses its replies */
#define KDRV_BIND_MS 300
#endif

static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}
static long now_ms(void) { return (long)(now_ns() / 1000000LL); }

static void wait_until(long long deadline_ns)
{
    struct timespec t = {(time_t)(deadline_ns / 1000000000LL), (long)(deadline_ns % 1000000000LL)};
    pthread_cond_timedwait(&cv, &mu, &t);
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(trouble, sizeof trouble, fmt, ap);
    va_end(ap);
    fprintf(stderr, "fake device: %s\n", trouble);
}

/* ---- hooks fw/common calls (both copies) ---- */

void host_ep0_arm(uint8_t n)
{
    if (ep0_n + n <= (int)sizeof ep0_data) {
        memcpy(ep0_data + ep0_n, EP0BUF, n);
        ep0_n += n;
    }
}

/* Only usb_renumerate waits (1.5 s off the bus). The model's lock is let go
 * meanwhile, so the host sees a device that is gone. */
void delay_ms(uint16_t ms)
{
    if (USBCS & USBCS_DISCON) {
        on_bus = 0;
        left_bus = 1;
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mu);
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
    pthread_mutex_lock(&mu);
}

#define I2C_ERP_RD 0x47
#define I2C_IO_RD 0x49
#define I2C_ANALOG_RD 0x4F
#define I2C_IO_WR 0x48
#define I2C_LED_LO_WR 0x4A
#define I2C_LED_HI_WR 0x4C
#define I2C_ANALOG_WR 0x4E

/* U101: a 24C64 at 0x51 (the address the FX2 boots a two-byte-address part
 * from) holding a made-up C2 image: the header, two records, the CPUCS
 * record, and a serial string that is no unit's. Reads only; nothing here
 * can change it. */
#define U101_ADDR7 0x51
static uint8_t u101[0x2000];
static unsigned u101_ptr;

static void u101_fill(void)
{
    memset(u101, 0xFF, sizeof u101);
    /* the tester's unit (notes 10.24): C2, VID/PID/DID all 0000 (unused by a
     * C2 load), config 40 (100 kHz, DISCON) */
    static const uint8_t head[8] = {0xC2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40};
    memcpy(u101, head, 8);
    unsigned off = 8;
    static const unsigned lens[2] = {0x0C00, 0x0080}, addrs[2] = {0x0000, 0x1000};
    for (int r = 0; r < 2; r++) {
        u101[off++] = (uint8_t)(lens[r] >> 8);
        u101[off++] = (uint8_t)lens[r];
        u101[off++] = (uint8_t)(addrs[r] >> 8);
        u101[off++] = (uint8_t)addrs[r];
        for (unsigned i = 0; i < lens[r]; i++)
            u101[off++] = (uint8_t)(0x21 * (r + 1) + i * 3);
    }
    static const uint8_t serial[] = {0x18, 0x03, 'S', 0, 'N', 0, '-', 0, 'f', 0, 'a', 0, 'k', 0, 'e', 0,
                                     '0',  0,   '0', 0, '0', 0, '0', 0};
    memcpy(u101 + 8 + 4 + 0x252, serial, sizeof serial); /* where v8's RAM dump has it */
    /* v8's device descriptor where v8 keeps it, so that this image, loaded
     * into RAM from a backup file, is the stock firmware to image_in_ram() */
    static const uint8_t v8_device[18] = {0x12, 0x01, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0xcc,
                                          0x17, 0x12, 0x47, 0x08, 0x00, 0x01, 0x02, 0x05, 0x01};
    memcpy(u101 + 8 + 4 + 0x166, v8_device, sizeof v8_device);
    static const uint8_t cpucs[5] = {0x80, 0x01, 0xE6, 0x00, 0x00};
    memcpy(u101 + off, cpucs, 5);
}

#if defined(FWB) && FWB >= 2
__xdata uint8_t i2c_stop_timeouts; /* midi/common/i2c.c's, which this model stands in for */
#endif

uint8_t i2c_read(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    if (cap_off && bus_needs_cap)
        return I2C_NACK;
    if (addr8 == (U101_ADDR7 << 1 | 1)) { /* a current-address read */
        for (uint8_t i = 0; i < len; i++) {
            buf[i] = u101[u101_ptr];
            u101_ptr = (u101_ptr + 1) % sizeof u101;
        }
        return I2C_OK;
    }
    const uint8_t *src = addr8 == I2C_IO_RD ? io : addr8 == I2C_ANALOG_RD ? analog : addr8 == I2C_ERP_RD ? erp : NULL;
    size_t have = addr8 == I2C_IO_RD ? sizeof io : addr8 == I2C_ANALOG_RD ? sizeof analog : sizeof erp;
    if (!src)
        return I2C_NACK;
    for (uint8_t i = 0; i < len; i++)
        buf[i] = i < have ? src[i] : 0xFF;
    if (addr8 == I2C_ERP_RD)
        erp_armed = 1;
    return I2C_OK;
}

/* fw/eedump's random-address read (i2c.h, FWA_EEPROM) */
uint8_t i2c_read_at(uint8_t addr7, uint8_t abytes, uint16_t addr, volatile __xdata uint8_t *buf, uint8_t len)
{
    if (addr7 != U101_ADDR7 || abytes != 2)
        return I2C_NACK;
    u101_ptr = addr % sizeof u101; /* a 24C64 ignores the address bits above 8 KB */
    return i2c_read((uint8_t)(addr7 << 1 | 1), buf, len);
}

#ifdef EEDUMP
/* The dumper polls I2CS's STOP bit between transfers; here the bus is idle. */
uint8_t host_i2cs_get(void) { return 0; }
#endif

uint8_t i2c_write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    if (cap_off && bus_needs_cap)
        return I2C_NACK;
    /* buf[0] is the PSoC's register byte; the LEDs follow it */
    if ((addr8 == I2C_LED_LO_WR || addr8 == I2C_LED_HI_WR) && len == 17)
        for (int i = 0; i < 16; i++)
            leds[(addr8 == I2C_LED_HI_WR ? 16 : 0) + i] = buf[1 + i];
    else if (addr8 != I2C_IO_WR && addr8 != I2C_ANALOG_WR)
        return I2C_NACK;
    return I2C_OK;
}

#define PC0 0x01
#define PC3 0x08

static void lcd_reset(void)
{
    lcd_on = 0; /* the reset pulse: display off, RAM kept */
    lcd_arg = 0;
}

/* The LCD bus (lcd.c): A0 is PC0, the byte is on Port D. ST7565-class
 * commands, as far as NI's init and the blits use them. */
void host_lcd_strobe(uint8_t ioc, uint8_t d)
{
    if (ioc & PC0) {
        if (lcd_page < 8 && lcd_col < 132)
            lcd_ram[lcd_page][lcd_col] = d;
        if (lcd_col < 131)
            lcd_col++;
        return;
    }
    if (lcd_arg) { /* the second byte of a two-byte command */
        lcd_arg = 0;
        return;
    }
    if (d == 0x81 || d == 0xF8)
        lcd_arg = 1;
    else if ((d & 0xF0) == 0xB0)
        lcd_page = d & 0x0F;
    else if ((d & 0xF0) == 0x10)
        lcd_col = (lcd_col & 0x0F) | (d & 0x0F) << 4;
    else if ((d & 0xF0) == 0x00)
        lcd_col = (lcd_col & 0xF0) | d;
    else if (d == 0xAF)
        lcd_on = 1;
    else if (d == 0xAE)
        lcd_on = 0;
    else if (d == 0xE2)
        lcd_page = lcd_col = 0;
}

/* A byte leaves at once; with the cable it comes straight back in. In mode 1
 * a received byte also latches its stop bit (1) into RB8, SCON0 bit 2, as on
 * the unit: after the loop SCON0 reads 54, not 50. */
void host_uart_tx(uint8_t b)
{
#ifdef FWB
    if (fw == &clone_fw) {
        /* fw-B's ISR sends the next byte when TI says the last one is out, so
         * a byte takes its time on the wire: uart() delivers TI (and, with the
         * cable, the byte at MIDI IN) 320 us later. */
        if (uart_leaving >= 0)
            say("fw-B wrote SBUF0 while %02x was still leaving", uart_leaving);
        uart_leaving = b;
        uart_done_ns = now_ns() + UART_BYTE_NS;
        return;
    }
#endif
    SCON0 |= SCON0_TI;
    if (midi_cable) {
        SBUF0 = b;
        SCON0 |= SCON0_RI | 0x04;
    }
    if ((IE & IE_EA) && (IE & IE_ES0) && fw && fw->uart_isr)
        fw->uart_isr();
}

#ifdef FWB
/* fw-B starts a byte by setting TI by hand; the 8051 takes the interrupt at once. */
void host_uart_kick(void)
{
    if ((IE & IE_EA) && (IE & IE_ES0) && fw && fw->uart_isr)
        fw->uart_isr();
}

/* The byte on the wire is out: TI, and with the cable it is in at MIDI IN,
 * stop bit and all. Then the interrupt. */
static void uart(void)
{
    if (uart_leaving < 0 || now_ns() < uart_done_ns)
        return;
    SCON0 |= SCON0_TI;
    if (midi_cable) {
        SBUF0 = (uint8_t)uart_leaving;
        SCON0 |= SCON0_RI | SCON0_RB8;
    }
    uart_leaving = -1;
    if ((IE & IE_EA) && (IE & IE_ES0) && fw && fw->uart_isr)
        fw->uart_isr();
}

/* ---- fw-B's MIDI endpoints (the hooks midi/common/fx2regs.h names) ---- */

static void ep2_show(void)
{
    if (!ep2_n) {
        EP2CS |= EPCS_EMPTY;
        return;
    }
    memcpy(EP2FIFOBUF, ep2[0], (size_t)ep2_len[0]);
    EP2BCH = (uint8_t)(ep2_len[0] >> 8);
    EP2BCL = (uint8_t)ep2_len[0];
    EP2CS &= (uint8_t)~EPCS_EMPTY;
}

/* The firmware gives the buffer it read back to the host; the next packet, if
 * one waits, takes its place. After a FIFO reset it does this twice, which
 * also drops whatever the host had sent before the reset, as the reset does. */
void host_ep2_rearm(void)
{
    if (ep2_n) {
        memcpy(ep2[0], ep2[1], sizeof ep2[0]);
        ep2_len[0] = ep2_len[1];
        ep2_n--;
    }
    ep2_show();
    pthread_cond_broadcast(&cv);
}

void host_ep6_commit(uint8_t n)
{
    if (ep6_n == 2 || !n || n > 64 || n % 4) {
        say("fw-B committed an EP6 packet of %u bytes with %d waiting", n, ep6_n);
        return;
    }
    memcpy(ep6[ep6_n], EP6FIFOBUF, n);
    ep6_len[ep6_n++] = n;
    if (ep6_n == 2)
        EP6CS |= EPCS_FULL;
    pthread_cond_broadcast(&cv);
}

static void ep6_take(void)
{
    memcpy(ep6[0], ep6[1], sizeof ep6[0]);
    ep6_len[0] = ep6_len[1];
    ep6_n--;
    EP6CS &= (uint8_t)~EPCS_FULL;
}

/* The OS's class driver: binds when due, and reads what the device sends. */
static void kernel(void)
{
    if (kdrv_due && now_ms() >= kdrv_at) {
        kdrv_due = 0;
        kdrv[0] = kdrv[1] = 1;
        pthread_cond_broadcast(&cv);
    }
    if (kdrv[1] && ep6_n) {
        ep6_take();
        kdrv_took++;
    }
}
#endif

/* ---- the core ---- */

/* The device the core presents by itself while RENUM is 0. Its IDs are the
 * boot EEPROM header's when U101 holds a C2 image (the TRM's account; this
 * fake's header has 0000:0000, as the unit's), or Cypress's own, which is
 * what core_cypress selects, since nobody has seen the unit do either. It has
 * no strings. Bytes moved, or FDEV_E_PIPE for what it stalls. */
static int core_cypress;

static int core_request(uint8_t type, uint8_t req, uint16_t value, uint8_t *data, uint16_t len)
{
    uint8_t d[18] = {18, 1, 0x00, 0x02, 0xFF, 0xFF, 0xFF, 64, 0xB4, 0x04, 0x13, 0x86, 0x01, 0xA0, 0, 0, 0, 1};
    static const uint8_t cfg[18] = {9, 2, 18, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0};
    static const uint8_t qual[10] = {10, 6, 0x00, 0x02, 0xFF, 0xFF, 0xFF, 64, 1, 0};
    uint8_t out[18];
    int n = -1;
    if (!core_cypress && !cap_off && u101[0] == 0xC2)
        memcpy(d + 8, u101 + 1, 6);
    if (type == 0x80 && req == 6) {
        if (value >> 8 == 1)
            memcpy(out, d, n = 18);
        else if (value >> 8 == 2 || value >> 8 == 7) {
            memcpy(out, cfg, n = 18);
            out[1] = (uint8_t)(value >> 8);
        } else if (value >> 8 == 6)
            memcpy(out, qual, n = 10);
    } else if (type == 0x80 && req == 8)
        out[0] = 1, n = 1;
    else if ((type & 0x80) && req == 0)
        out[0] = out[1] = 0, n = 2;
    else if (!(type & 0x80) && (req == 9 || req == 11))
        return 0;
    if (n < 0)
        return FDEV_E_PIPE;
    if (n > len)
        n = len;
    memcpy(data, out, (size_t)n);
    return n;
}

/* A release of the 8051 (CPUCS) restarts it and nothing else: the USB core
 * keeps RENUM, as the firmware before left it. Everything else here starts
 * over, which is more than the chip does but no firmware in this model
 * depends on a leftover. */
static void reset_core(void)
{
    uint8_t renum = USBCS & USBCS_RENUM;
    memset(fx2_sfr, 0, sizeof fx2_sfr);
    memset(fx2_xdata + 0xE000, 0, 0x2000);
    USBCS = renum;
    IOA = 0x03; /* INT0# and INT1# idle high */
    EP1OUTBC = UNTOUCHED;
    EP1INBC = UNTOUCHED;
    out_armed = in_ready = 0;
    out_len = -1;
    timer_last_ns = now_ns();
    timer_rem_ns = 0;
#ifdef FWB
    ep2_n = ep6_n = 0;
    EP2CS = EPCS_EMPTY;
    uart_leaving = -1;
#endif
}

/* What the RAM holds, by the device descriptor in it (bcdDevice). */
static const fw_ops *image_in_ram(void)
{
    /* The two images with no descriptor are known by their id strings, and
     * come first: the dumper's buffer holds a copy of U101, device descriptor
     * and all, which is data there and not the firmware that runs. */
#ifdef EEDUMP
    if (memmem(fx2_xdata, 0x4000, EE_IMAGE_ID, strlen(EE_IMAGE_ID)))
        return &clone_fw;
#endif
#ifdef SAFEMODE
    if (memmem(fx2_xdata, 0x4000, SM_IMAGE_ID, strlen(SM_IMAGE_ID)))
        return &clone_fw;
#endif
    static const uint8_t head[12] = {0x12, 0x01, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0xcc, 0x17, 0x12, 0x47};
    for (int a = 0; a + 14 <= 0x4000; a++)
        if (!memcmp(fx2_xdata + a, head, sizeof head)) {
            unsigned bcd = fx2_xdata[a + 12] | fx2_xdata[a + 13] << 8;
            if (bcd == stock_fw.bcd)
                return &stock_fw;
            if (bcd == clone_fw.bcd)
                return &clone_fw;
            say("RAM holds an image with bcdDevice 0x%04x; this build runs stock and M%d (0x%04x) only, so the "
                "device stays silent", bcd, MILESTONE, clone_fw.bcd);
            return NULL;
        }
#ifdef FWB
    /* fw-B's device descriptor: class 0, 1209:0001 (midi/common/desc.c) */
    static const uint8_t headb[12] = {0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x09, 0x12, 0x01, 0x00};
    for (int a = 0; a + 14 <= 0x4000; a++)
        if (!memcmp(fx2_xdata + a, headb, sizeof headb)) {
            unsigned bcd = fx2_xdata[a + 12] | fx2_xdata[a + 13] << 8;
            if (bcd == clone_fw.bcd)
                return &clone_fw;
            say("RAM holds a fw-B image with bcdDevice 0x%04x; this build runs stock and B%d (0x%04x) only, so the "
                "device stays silent", bcd, FWB, clone_fw.bcd);
            return NULL;
        }
#endif
    say("RAM holds no KORE 2 device descriptor; the device stays silent");
    return NULL;
}

/* Power on: stock v8 boots from the EEPROM into RAM. */
static void power_on(void)
{
    static const uint8_t v8_device[18] = {0x12, 0x01, 0x00, 0x02, 0xff, 0xff, 0xff, 0x40, 0xcc,
                                          0x17, 0x12, 0x47, 0x08, 0x00, 0x01, 0x02, 0x05, 0x01};
    plugged = 1;
    replug_at = 0;
    if (cap_off) {
        /* no boot EEPROM seen: the bare device at once, the 8051 held over
         * power-up junk, which a release would run (image_in_ram complains) */
        for (int a = 0; a < 0x4000; a++)
            fx2_xdata[a] = (uint8_t)(a * 37 + (a >> 7));
        USBCS = 0;
        held = 1;
        fw = NULL;
        need_boot = 0;
        on_bus = 1;
        gen++;
        pthread_cond_broadcast(&cv);
    } else {
        memset(fx2_xdata, 0, 0x4000);
        memcpy(fx2_xdata + 0x166, v8_device, sizeof v8_device); /* where v8 keeps it (FIRMWARE_NOTES 4.1) */
        USBCS = USBCS_RENUM; /* a C2 boot hands EP0 to the firmware it loaded */
        held = 0;
        fw = &stock_fw;
        need_boot = 1;
    }
    memset(lcd_ram, 0, sizeof lcd_ram);
    lcd_on = 0;
    memset(leds, 0, sizeof leds);
}

static void timer0(void)
{
    long long t = now_ns(), dt = t - timer_last_ns + timer_rem_ns;
    timer_last_ns = t;
    long long ticks = dt / 500; /* CLKOUT / 12 at 24 MHz: 2 MHz */
    timer_rem_ns = dt % 500;
    if (!(TCON & TCON_TR0) || ticks <= 0)
        return;
    long long cnt = (TH0 << 8 | TL0) + ticks;
    if (cnt > 0xFFFF)
        TCON |= TCON_TF0;
    TH0 = (uint8_t)(cnt >> 8);
    TL0 = (uint8_t)cnt;
}

/* After a pass: what the firmware did to EP1 (an arm, a reply). */
static void service_ep1(void)
{
    if (!out_armed && EP1OUTBC != UNTOUCHED && EP1OUTBC != out_len) { /* a write arms OUT; it writes 0 */
        out_armed = 1;
        out_len = -1;
    }
    if (out_len == 0) { /* a zero-length packet leaves no trace; count it taken */
        out_armed = 1;
        out_len = -1;
    }
    EP1OUTCS = (uint8_t)((EP1OUTCS & ~EPCS_BUSY) | (out_armed ? EPCS_BUSY : 0));
    if (!in_ready && EP1INBC != UNTOUCHED) {
        in_len = EP1INBC > 64 ? 64 : EP1INBC;
        memcpy(in_buf, EP1INBUF, (size_t)in_len);
        in_ready = 1;
    }
    EP1INCS = (uint8_t)((EP1INCS & ~EPCS_BUSY) | (in_ready ? EPCS_BUSY : 0));
}

/* The PSoCs: a heartbeat on INT0 for the IO block (PC3 high, about 1.0 s)
 * and the analog one (PC3 low, about 1.18 s), as measured on stock (notes
 * 10.6), and an edge for every change. */
static void panel(void)
{
    long t = now_ms();
    if (!(TCON & TCON_IE0)) {
        if (io_pending || t >= next_io_beat) {
            IOC |= PC3;
            TCON |= TCON_IE0;
            io_pending = 0;
            next_io_beat = t + 1000;
        } else if (t >= next_analog_beat) {
            IOC &= (uint8_t)~PC3;
            TCON |= TCON_IE0;
            next_analog_beat = t + 1180;
        }
    }
    if (erp_pending && erp_armed && !(TCON & TCON_IE1)) {
        TCON |= TCON_IE1;
        erp_pending = 0;
        erp_armed = 0;
    }
}

static void interrupts(void)
{
    if (!(IE & IE_EA))
        return;
    if ((TCON & TCON_IE0) && (IE & IE_EX0) && fw->isr0) {
        TCON &= (uint8_t)~TCON_IE0; /* the core clears an edge's flag on entry */
        fw->isr0();
    }
    if ((TCON & TCON_IE1) && (IE & IE_EX1) && fw->isr1) {
        TCON &= (uint8_t)~TCON_IE1;
        fw->isr1();
    }
}

static void *device_main(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mu);
    while (!quit) {
        if (!plugged) {
            if (replug_at && now_ms() >= replug_at)
                power_on();
            else
                wait_until(now_ns() + 5000000LL);
            continue;
        }
        if (need_boot && !held) {
            need_boot = 0;
            reset_core();
            if (fw) {
                /* A new enumeration only if the device left the bus: a clone
                 * renumerates, stock after a replug was gone; an image with
                 * no USB code (the dumper) keeps the enumeration it found. */
                left_bus = !on_bus;
                fw->boot();
                on_bus = plugged && !(USBCS & USBCS_DISCON) && !held;
                if (on_bus && left_bus)
                    gen++;
#ifdef FWB
                if (left_bus)
                    kdrv[0] = kdrv[1] = kdrv_due = 0; /* a driver goes with the device it was bound to */
#endif
                long t = now_ms();
                next_io_beat = t + 1000;
                next_analog_beat = t + 1180;
            }
            pthread_cond_broadcast(&cv);
            continue;
        }
        if (held || !fw || need_boot) {
            wait_until(now_ns() + 2000000LL);
            continue;
        }
        timer0();
        fw->pass();
        service_ep1();
        panel();
        interrupts();
#ifdef FWB
        if (fw == &clone_fw) {
            uart();
            kernel();
        }
#endif
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mu);
        struct timespec nap = {0, 20000};
        nanosleep(&nap, NULL);
        pthread_mutex_lock(&mu);
    }
    pthread_mutex_unlock(&mu);
    return NULL;
}

void fdev_start(int cable)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_mutex_lock(&mu);
    midi_cable = cable;
    u101_fill();
    for (int k = 0; k < 8; k++) /* the knobs where they rest: real wiper readings, as the PSoC reports them */
        set_knob(k);
    erp_armed = 0;
    power_on();
    pthread_mutex_unlock(&mu);
    pthread_create(&thread, NULL, device_main, NULL);
}

void fdev_stop(void)
{
    pthread_mutex_lock(&mu);
    quit = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    pthread_join(thread, NULL);
}

/* ---- host side ---- */

static int alive(unsigned g) { return on_bus && g == gen; }
int fdev_alive(unsigned g)
{
    pthread_mutex_lock(&mu);
    int r = alive(g);
    pthread_mutex_unlock(&mu);
    return r;
}

static long long deadline(unsigned timeout_ms)
{
    return timeout_ms ? now_ns() + (long long)timeout_ms * 1000000LL : now_ns() + 3600LL * 1000000000LL;
}

/* 0xA0: the core reads and writes RAM itself, and CPUCS, even with the 8051 held. */
static int core_a0(uint8_t type, uint16_t addr, uint8_t *data, uint16_t len)
{
    if (addr == 0xE600 && len == 1) {
        if (type & 0x80) {
            data[0] = (uint8_t)((CPUCS & ~1) | held);
            return 1;
        }
        int h = data[0] & 1;
        if (held && !h) { /* released: the 8051 starts from 0x0000 with whatever RAM holds */
            held = 0;
            fw = image_in_ram();
            need_boot = 1;
        } else if (h)
            held = 1;
        pthread_cond_broadcast(&cv);
        return 1;
    }
    if (addr + len > 0x4000)
        return FDEV_E_PIPE;
    if (type & 0x80)
        memcpy(data, fx2_xdata + addr, len);
    else
        memcpy(fx2_xdata + addr, data, len);
    return len;
}

static int control_locked(unsigned g, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint8_t *data,
                          uint16_t len, unsigned timeout_ms)
{
    if (!alive(g))
        return FDEV_E_NO_DEVICE;
    if (req == 0xA0 && (type & 0x60) == 0x40)
        return core_a0(type, value, data, len);
    if (req == 5 && type == 0) /* SET_ADDRESS: the core's */
        return 0;
    if (!(USBCS & USBCS_RENUM)) /* no firmware answers for it: the core's own device does */
        return core_request(type, req, value, data, len);
    long long end = deadline(timeout_ms);
    while (ep0_busy && alive(g) && now_ns() < end)
        wait_until(end);
    if (!alive(g))
        return FDEV_E_NO_DEVICE;
    if (ep0_busy)
        return FDEV_E_TIMEOUT;
    ep0_busy = 1;
    uint8_t s[8] = {type, req, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)index, (uint8_t)(index >> 8),
                    (uint8_t)len, (uint8_t)(len >> 8)};
    memcpy(SETUPDAT, s, 8);
    EP0CS = 0;
    ep0_n = 0;
    USBIRQ |= USBIRQ_SUDAV;
    /* with the 8051 held or not running, the core NAKs until the timeout */
    while (alive(g) && !(EP0CS & EPCS_HSNAK) && now_ns() < end)
        wait_until(end);
    int rc;
    if (!alive(g))
        rc = FDEV_E_NO_DEVICE;
    else if (!(EP0CS & EPCS_HSNAK))
        rc = FDEV_E_TIMEOUT;
    else if (EP0CS & EPCS_STALL)
        rc = FDEV_E_PIPE;
    else if (type & 0x80) {
        rc = ep0_n < len ? ep0_n : len;
        memcpy(data, ep0_data, (size_t)rc);
    } else
        rc = 0;
    if (!(EP0CS & EPCS_HSNAK))
        USBIRQ &= (uint8_t)~USBIRQ_SUDAV;
    ep0_busy = 0;
    pthread_cond_broadcast(&cv);
    return rc;
}

int fdev_control(unsigned g, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint8_t *data, uint16_t len,
                 unsigned timeout_ms)
{
    pthread_mutex_lock(&mu);
    int rc = control_locked(g, type, req, value, index, data, len, timeout_ms);
    pthread_mutex_unlock(&mu);
    return rc;
}

/* The host's USB core: a bus reset, the device descriptor, an address, the
 * configuration. Then a driver may open it. */
unsigned fdev_attach(void)
{
    pthread_mutex_lock(&mu);
    unsigned g = 0;
    if (on_bus) {
        g = gen;
        if (enum_gen != g) {
            enum_gen = g;
            USBIRQ |= USBIRQ_URES;
            USBCS |= USBCS_HSM; /* high speed, as the unit enumerates */
            uint8_t d[18];
            int n = control_locked(g, 0x80, 6, 0x0100, 0, d, sizeof d, 1000);
            if (n == 18 && control_locked(g, 0x00, 9, 1, 0, NULL, 0, 1000) == 0) {
                memcpy(dev_desc, d, sizeof d);
                address++;
                enum_done = g;
#ifdef FWB
                if (fw == &clone_fw && !kdrv_absent) { /* a USB-MIDI class device: the OS's driver takes it shortly */
                    kdrv_due = 1;
                    kdrv_at = now_ms() + KDRV_BIND_MS;
                }
#endif
            } else if (alive(g))
                say("the %s firmware did not answer its enumeration (%d)", fw ? fw->name : "?", n);
            pthread_cond_broadcast(&cv);
        }
        long long end = deadline(2000);
        while (enum_done != g && alive(g) && enum_gen == g && now_ns() < end)
            wait_until(end);
        if (enum_done != g || !alive(g))
            g = 0;
    }
    pthread_mutex_unlock(&mu);
    return g;
}

void fdev_info(unsigned g, uint8_t d[18], unsigned *bus, unsigned *addr)
{
    (void)g;
    pthread_mutex_lock(&mu);
    memcpy(d, dev_desc, 18);
    *bus = 2;
    *addr = address;
    pthread_mutex_unlock(&mu);
}

int fdev_bulk_out(unsigned g, const uint8_t *p, int n, unsigned timeout_ms)
{
    pthread_mutex_lock(&mu);
    long long end = deadline(timeout_ms);
    while (alive(g) && !out_armed && !(EP1OUTCS & EPCS_STALL) && now_ns() < end)
        wait_until(end);
    int rc;
    if (!alive(g))
        rc = FDEV_E_NO_DEVICE;
    else if (EP1OUTCS & EPCS_STALL)
        rc = FDEV_E_PIPE;
    else if (!out_armed)
        rc = FDEV_E_TIMEOUT;
    else {
        rc = n > 64 ? 64 : n;
        memcpy(EP1OUTBUF, p, (size_t)rc);
        EP1OUTBC = (uint8_t)rc;
        out_len = rc;
        out_armed = 0;
        EP1OUTCS &= (uint8_t)~EPCS_BUSY;
    }
    pthread_mutex_unlock(&mu);
    return rc;
}

int fdev_bulk_in(unsigned g, uint8_t *p, int cap, unsigned timeout_ms)
{
    pthread_mutex_lock(&mu);
    long long end = deadline(timeout_ms);
    while (alive(g) && !in_ready && !(EP1INCS & EPCS_STALL) && now_ns() < end)
        wait_until(end);
    int rc;
    if (!alive(g))
        rc = FDEV_E_NO_DEVICE;
    else if (EP1INCS & EPCS_STALL)
        rc = FDEV_E_PIPE;
    else if (!in_ready)
        rc = FDEV_E_TIMEOUT;
    else {
        rc = in_len < cap ? in_len : cap;
        memcpy(p, in_buf, (size_t)rc);
        in_ready = 0;
        EP1INBC = UNTOUCHED;
        EP1INCS &= (uint8_t)~EPCS_BUSY;
    }
    pthread_mutex_unlock(&mu);
    return rc;
}

#ifdef FWB
int fdev_midi_out(unsigned g, const uint8_t *p, int n, unsigned timeout_ms)
{
    pthread_mutex_lock(&mu);
    long long end = deadline(timeout_ms);
    while (alive(g) && ep2_n == 2 && !(EP2CS & EPCS_STALL) && now_ns() < end)
        wait_until(end);
    int rc;
    if (!alive(g) || fw != &clone_fw)
        rc = FDEV_E_NO_DEVICE;
    else if (EP2CS & EPCS_STALL)
        rc = FDEV_E_PIPE;
    else if (ep2_n == 2)
        rc = FDEV_E_TIMEOUT;
    else {
        rc = n > 512 ? 512 : n;
        memcpy(ep2[ep2_n], p, (size_t)rc);
        ep2_len[ep2_n++] = rc;
        if (ep2_n == 1)
            ep2_show();
    }
    pthread_mutex_unlock(&mu);
    return rc;
}

int fdev_midi_in(unsigned g, uint8_t *p, int cap, unsigned timeout_ms)
{
    pthread_mutex_lock(&mu);
    long long end = deadline(timeout_ms);
    while (alive(g) && !ep6_n && !(EP6CS & EPCS_STALL) && now_ns() < end)
        wait_until(end);
    int rc;
    if (!alive(g) || fw != &clone_fw)
        rc = FDEV_E_NO_DEVICE;
    else if (EP6CS & EPCS_STALL)
        rc = FDEV_E_PIPE;
    else if (!ep6_n)
        rc = FDEV_E_TIMEOUT;
    else {
        rc = ep6_len[0] <= cap ? ep6_len[0] : FDEV_E_OVERFLOW; /* a packet larger than the buffer is lost */
        if (rc > 0)
            memcpy(p, ep6[0], (size_t)rc);
        ep6_take();
    }
    pthread_mutex_unlock(&mu);
    return rc;
}

int fdev_kdriver(unsigned g, int iface)
{
    pthread_mutex_lock(&mu);
    int rc = !alive(g) ? FDEV_E_NO_DEVICE : iface >= 0 && iface < 2 && fw == &clone_fw ? kdrv[iface] : 0;
    pthread_mutex_unlock(&mu);
    return rc;
}

int fdev_kdriver_detach(unsigned g, int iface)
{
    pthread_mutex_lock(&mu);
    int rc = !alive(g) ? FDEV_E_NO_DEVICE : iface >= 0 && iface < 2 && fw == &clone_fw && kdrv[iface] ? 0 : FDEV_E_NOT_FOUND;
    if (!rc)
        kdrv[iface] = 0; /* from interface 0, the driver keeps interface 1 claimed, as snd-usb-audio does */
    pthread_mutex_unlock(&mu);
    return rc;
}

int fdev_kdriver_attach(unsigned g, int iface, int midi_free)
{
    pthread_mutex_lock(&mu);
    int rc = 0;
    if (!alive(g))
        rc = FDEV_E_NO_DEVICE;
    else if (fw != &clone_fw || iface < 0 || iface > 1 || kdrv[iface])
        rc = FDEV_E_BUSY;
    else if (iface == 0 && !kdrv_absent) { /* the class driver's probe: the AudioControl interface, and the other through it */
        kdrv[0] = 1;
        if (midi_free)
            kdrv[1] = 1;
    } /* nothing matches the MIDIStreaming interface by itself: it stays free */
    pthread_mutex_unlock(&mu);
    return rc;
}

unsigned fdev_kdriver_took(void)
{
    pthread_mutex_lock(&mu);
    unsigned n = kdrv_took;
    pthread_mutex_unlock(&mu);
    return n;
}

void fdev_no_class_driver(void) { kdrv_absent = 1; }
#else
int fdev_midi_out(unsigned g, const uint8_t *p, int n, unsigned timeout_ms)
{
    (void)g, (void)p, (void)n, (void)timeout_ms;
    return FDEV_E_IO;
}
int fdev_midi_in(unsigned g, uint8_t *p, int cap, unsigned timeout_ms)
{
    (void)g, (void)p, (void)cap, (void)timeout_ms;
    return FDEV_E_IO;
}
int fdev_kdriver(unsigned g, int iface)
{
    (void)g, (void)iface;
    return 0;
}
int fdev_kdriver_detach(unsigned g, int iface)
{
    (void)g, (void)iface;
    return FDEV_E_NOT_FOUND;
}
int fdev_kdriver_attach(unsigned g, int iface, int midi_free)
{
    (void)g, (void)iface, (void)midi_free;
    return FDEV_E_NOT_FOUND;
}
unsigned fdev_kdriver_took(void) { return 0; }
void fdev_no_class_driver(void) {}
#endif

void fdev_u101(uint8_t out[0x2000])
{
    pthread_mutex_lock(&mu);
    memcpy(out, u101, sizeof u101);
    pthread_mutex_unlock(&mu);
}

void fdev_core_cypress_ids(void) { core_cypress = 1; }

void fdev_jumper(int on)
{
    pthread_mutex_lock(&mu);
    cap_off = !on;
    pthread_mutex_unlock(&mu);
}

void fdev_bus_needs_cap(void) { bus_needs_cap = 1; }

/* ---- the person's side ---- */

void fdev_replug(void)
{
    pthread_mutex_lock(&mu);
    plugged = 0;
    on_bus = 0;
    fw = NULL;
#ifdef FWB
    kdrv[0] = kdrv[1] = kdrv_due = 0;
#endif
    replug_at = now_ms() + 800;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

void fdev_button(int bit, int down)
{
    pthread_mutex_lock(&mu);
    if (down)
        io[bit / 8] |= (uint8_t)(1u << (bit % 8));
    else
        io[bit / 8] &= (uint8_t)~(1u << (bit % 8));
    io_pending = 1;
    pthread_mutex_unlock(&mu);
}

void fdev_touch(int knob, int on)
{
    pthread_mutex_lock(&mu);
    if (on)
        io[3] |= (uint8_t)(1u << k2_touch_bit[knob]);
    else
        io[3] &= (uint8_t)~(1u << k2_touch_bit[knob]);
    io_pending = 1;
    pthread_mutex_unlock(&mu);
}

/* A pot's two wipers, a quarter turn apart, each a triangle over the
 * 0..255 the PSoC reports. */
static uint8_t wiper(int deg)
{
    deg = ((deg % 360) + 360) % 360;
    int v = deg < 180 ? deg * 255 / 180 : (360 - deg) * 255 / 180;
    return (uint8_t)v;
}

static void set_knob(int k)
{
    erp[k2_knob_pair[k][0]] = wiper(knob_deg[k]);
    erp[k2_knob_pair[k][1]] = wiper(knob_deg[k] + 90);
}

void fdev_knob_turn(int knob, int degrees)
{
    int step = degrees < 0 ? -3 : 3;
    for (int n = (degrees < 0 ? -degrees : degrees) / 3; n > 0; n--) {
        pthread_mutex_lock(&mu);
        knob_deg[knob] += step;
        set_knob(knob);
        erp_pending = 1;
        pthread_mutex_unlock(&mu);
        struct timespec t = {0, 10000000L};
        nanosleep(&t, NULL);
    }
}

void fdev_wheel(int clicks)
{
    pthread_mutex_lock(&mu);
    io[4] = (uint8_t)(io[4] - clicks);
    io_pending = 1;
    pthread_mutex_unlock(&mu);
}

void fdev_leds(uint8_t out[32])
{
    pthread_mutex_lock(&mu);
    memcpy(out, leds, sizeof leds);
    pthread_mutex_unlock(&mu);
}

int fdev_lcd(uint8_t out[1024])
{
    pthread_mutex_lock(&mu);
    for (int p = 0; p < 8; p++)
        memcpy(out + p * 128, &lcd_ram[p][4], 128);
    int on = lcd_on;
    pthread_mutex_unlock(&mu);
    return on;
}

unsigned fdev_bcd(void)
{
    pthread_mutex_lock(&mu);
    unsigned b = fw && on_bus ? fw->bcd : 0;
    pthread_mutex_unlock(&mu);
    return b;
}

const char *fdev_trouble(void) { return trouble; }
