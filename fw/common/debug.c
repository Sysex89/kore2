#include "debug.h"
#include "ep1.h"
#include "fx2regs.h"
#include "usb.h"
#ifdef FWA_OUTPUTS
#include "outputs.h"
#endif
#ifdef FWA_SPLASH
#include "lcd.h"
#include "splash.h"
#endif
#ifdef FWA_MIDI
#include "midi.h"
#endif
#if defined(FWA_MIDI)
#include "inputs.h"
#define DEBUG_VERSION 6
#elif defined(FWA_SPLASH)
#include "inputs.h"
#define DEBUG_VERSION 5
#elif defined(FWA_OUTPUTS)
#include "inputs.h"
#define DEBUG_VERSION 4
#elif defined(FWA_INPUTS)
#include "inputs.h"
#define DEBUG_VERSION 3
#else
#define DEBUG_VERSION 2
#endif

struct fwa_debug {
    uint8_t magic[4];
    uint8_t boots;
    uint8_t flags;
    uint8_t config, alt;
    uint16_t setups, stalls;
    uint8_t resets, ring, ep1_ring, version;
    uint8_t trace[16][8];
    uint16_t stalled;
    uint16_t ep1_cmds, ep1_replies;
    uint8_t auto_io, auto_analog, auto_erp, zero;
    uint8_t ep1_trace[8][4];
#ifdef FWA_INPUTS
    uint16_t reports[3];
    uint16_t int0_io, int0_analog, int1;
    uint8_t i2c_errors, i2c_last;
    uint8_t boot_pins, pins, pending, i2ctl, ioe, last_report, zero2[2];
    uint8_t boot_io[8];
#endif
#ifdef FWA_OUTPUTS
    uint16_t anim_passes, anim_phase;
    uint8_t anim_step, anim_done, boot_cfg, write_errors;
    uint16_t writes;
    uint8_t write_last, write_bad;
    uint16_t cmd_0c, cmd_0f;
    uint8_t leds[32];
    uint8_t cfg[11], zero3;
#endif
#ifdef FWA_SPLASH
    uint16_t cmd_08, lcd_bytes;
    uint8_t lcd_type, lcd_n;
    uint8_t splash_state, splash_scene;
    uint16_t splash_frames, ticks;
    uint8_t backlight, contrast, draw_max, send_max;
#endif
#ifdef FWA_MIDI
    uint16_t midi_rx, midi_tx, midi_reports;
    uint8_t midi_dropped, midi_timeouts, midi_w, midi_r;
    uint8_t scon0, t2con, rcap2h, rcap2l, ie, ip;
#endif
}
#ifdef FX2_HOST_TEST
__attribute__((packed))
#endif
;

/* SDCC lays structs out without padding, so the offsets in debug.h hold. The
 * host build (kore2view/tests' fake device) packs it to match and keeps it in
 * the mock RAM, where a peek over 0xA0 finds it. */
#ifdef FX2_HOST_TEST
#define dbg (*(volatile struct fwa_debug *)FX2_XBUF(DEBUG_ADDR))
_Static_assert(sizeof(struct fwa_debug) == DEBUG_LEN, "the block's layout differs from debug.h's");
#else
__xdata __at(DEBUG_ADDR) volatile struct fwa_debug dbg;
#endif

#define FLAG_HS 0x01
#define FLAG_CONFIGURED 0x02
#define FLAG_RECONNECTED 0x04

void debug_boot(char milestone)
{
    uint8_t i, j;
    if (dbg.magic[0] == 'K' && dbg.magic[1] == '2' && dbg.magic[2] == 'M' && dbg.magic[3] == milestone)
        dbg.boots++;
    else {
        dbg.magic[0] = 'K';
        dbg.magic[1] = '2';
        dbg.magic[2] = 'M';
        dbg.magic[3] = milestone;
        dbg.boots = 1;
    }
    dbg.flags = 0;
    dbg.config = 0;
    dbg.alt = 0;
    dbg.setups = 0;
    dbg.stalls = 0;
    dbg.resets = 0;
    dbg.ring = 0;
    dbg.ep1_ring = 0;
    dbg.version = DEBUG_VERSION;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 8; j++)
            dbg.trace[i][j] = 0;
    dbg.stalled = 0;
    dbg.ep1_cmds = 0;
    dbg.ep1_replies = 0;
    dbg.auto_io = 0;
    dbg.auto_analog = 0;
    dbg.auto_erp = 0;
    dbg.zero = 0;
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++)
            dbg.ep1_trace[i][j] = 0;
#ifdef FWA_INPUTS
    for (i = 0; i < 3; i++)
        dbg.reports[i] = 0;
    dbg.int0_io = dbg.int0_analog = dbg.int1 = 0;
    dbg.i2c_errors = dbg.i2c_last = 0;
    dbg.boot_pins = dbg.pins = dbg.pending = dbg.i2ctl = dbg.ioe = dbg.last_report = 0;
    dbg.zero2[0] = dbg.zero2[1] = 0;
    for (i = 0; i < 8; i++)
        dbg.boot_io[i] = 0;
#endif
#ifdef FWA_OUTPUTS
    dbg.anim_passes = dbg.anim_phase = 0;
    dbg.anim_step = dbg.anim_done = 0;
    dbg.boot_cfg = 0xFF;
    dbg.write_errors = 0;
    dbg.writes = 0;
    dbg.write_last = dbg.write_bad = 0;
    dbg.cmd_0c = dbg.cmd_0f = 0;
    for (i = 0; i < 32; i++)
        dbg.leds[i] = 0;
    for (i = 0; i < 11; i++)
        dbg.cfg[i] = 0;
    dbg.zero3 = 0;
#endif
#ifdef FWA_SPLASH
    dbg.cmd_08 = dbg.lcd_bytes = 0;
    dbg.lcd_type = dbg.lcd_n = 0;
    dbg.splash_state = dbg.splash_scene = 0;
    dbg.splash_frames = dbg.ticks = 0;
    dbg.backlight = 0xFF;
    dbg.contrast = dbg.draw_max = dbg.send_max = 0;
#endif
#ifdef FWA_MIDI
    dbg.midi_rx = dbg.midi_tx = dbg.midi_reports = 0;
    dbg.midi_dropped = dbg.midi_timeouts = dbg.midi_w = dbg.midi_r = 0;
    dbg.scon0 = dbg.t2con = dbg.rcap2h = dbg.rcap2l = dbg.ie = dbg.ip = 0;
#endif
}

#ifdef FWA_INPUTS
/* After inputs_init: what it found. */
void debug_inputs_boot(void)
{
    uint8_t i;
    dbg.boot_pins = inputs_boot_pins;
    for (i = 0; i < 7; i++)
        dbg.boot_io[i] = inputs_boot_io[i];
}
#endif

void debug_setup(void)
{
    uint8_t i, slot = dbg.ring;
    for (i = 0; i < 8; i++)
        dbg.trace[slot][i] = SETUPDAT[i];
    if (usb_last_stall) {
        dbg.stalled |= (uint16_t)1 << slot;
        dbg.stalls++;
    } else
        dbg.stalled &= ~((uint16_t)1 << slot);
    dbg.ring = (slot + 1) & 15;
    dbg.setups++;
}

void debug_ep1(void)
{
    uint8_t i, slot = dbg.ep1_ring;
    for (i = 0; i < 4; i++)
        dbg.ep1_trace[slot][i] = ep1_last[i];
    dbg.ep1_ring = (slot + 1) & 7;
    dbg.ep1_cmds++;
    if (ep1_last_reply)
        dbg.ep1_replies++;
    dbg.auto_io = ep1_auto_io;
    dbg.auto_analog = ep1_auto_analog;
    dbg.auto_erp = ep1_auto_erp;
}

void debug_state(void)
{
    dbg.config = usb_config;
    dbg.alt = usb_alt;
    dbg.resets = usb_resets;
    dbg.flags = FLAG_RECONNECTED | ((USBCS & USBCS_HSM) ? FLAG_HS : 0) | (usb_config ? FLAG_CONFIGURED : 0);
#ifdef FWA_INPUTS
    {
        uint8_t i;
        for (i = 0; i < 3; i++)
            dbg.reports[i] = inputs_reports[i];
        dbg.int0_io = inputs_int0_io;
        dbg.int0_analog = inputs_int0_analog;
        dbg.int1 = inputs_int1;
        dbg.i2c_errors = inputs_i2c_errors;
        dbg.i2c_last = inputs_i2c_last;
        dbg.pins = (IOA & 0x03) | (IOC & 0x08);
        dbg.pending = inputs_pending;
        dbg.i2ctl = I2CTL;
        dbg.ioe = IOE;
        dbg.last_report = inputs_last_report;
    }
#endif
#ifdef FWA_OUTPUTS
    dbg.anim_passes = outputs_anim_passes;
    dbg.anim_phase = outputs_anim_phase;
    dbg.anim_step = outputs_anim_step;
    dbg.anim_done = outputs_anim_done;
    dbg.boot_cfg = outputs_boot_status;
    dbg.write_errors = outputs_write_errors;
    dbg.writes = outputs_writes;
    dbg.write_last = outputs_write_last;
    dbg.write_bad = outputs_write_bad;
    dbg.cmd_0c = outputs_cmd_0c;
    dbg.cmd_0f = outputs_cmd_0f;
#endif
#ifdef FWA_SPLASH
    dbg.cmd_08 = lcd_cmd_08;
    dbg.lcd_bytes = lcd_host_bytes;
    dbg.lcd_type = lcd_last_type;
    dbg.lcd_n = lcd_last_n;
    dbg.splash_state = splash_state;
    dbg.splash_scene = splash_scene;
    dbg.splash_frames = splash_frames;
    dbg.ticks = splash_ticks;
    dbg.backlight = splash_backlight;
    dbg.contrast = SPLASH_CONTRAST;
    dbg.draw_max = splash_draw_max;
    dbg.send_max = splash_send_max;
#endif
#ifdef FWA_MIDI
    dbg.midi_rx = midi_rx_bytes;
    dbg.midi_tx = midi_tx_bytes;
    dbg.midi_reports = midi_reports;
    dbg.midi_dropped = midi_rx_dropped;
    dbg.midi_timeouts = midi_tx_timeouts;
    dbg.midi_w = midi_w;
    dbg.midi_r = midi_r;
    dbg.scon0 = SCON0;
    dbg.t2con = T2CON;
    dbg.rcap2h = RCAP2H;
    dbg.rcap2l = RCAP2L;
    dbg.ie = IE;
    dbg.ip = IP;
#endif
}

#ifdef FWA_OUTPUTS
/* After a 0c or 0f: the bytes the clone received (copied here rather than
 * every pass, since they are 43 bytes). */
void debug_outputs(void)
{
    uint8_t i;
    for (i = 0; i < 32; i++)
        dbg.leds[i] = outputs_last_leds[i];
    for (i = 0; i < 11; i++)
        dbg.cfg[i] = outputs_last_cfg[i];
}
#endif
