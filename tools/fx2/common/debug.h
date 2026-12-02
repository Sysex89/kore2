/*
 * The debug block at 0x3E00, for images from M2 on (M1 keeps its own copy,
 * fw/m1/m1.c (tag research-2026-12), so its tested image does not change). Read with a peek: hold,
 * read, release; the release restarts the image.
 *
 *   0x3E00  "K2M" + milestone digit
 *   0x3E04  boots          1 on the first run, +1 on each restart
 *   0x3E05  flags          b0 high speed, b1 configured, b2 reconnected
 *   0x3E06  configuration  as set by the host
 *   0x3E07  alt setting
 *   0x3E08  setups (u16 LE)  SETUP packets this boot
 *   0x3E0A  stalls (u16 LE)  of those, stalled
 *   0x3E0C  bus resets this boot
 *   0x3E0D  SETUP ring index  next slot of the trace below
 *   0x3E0E  EP1 ring index    next slot of the EP1 trace
 *   0x3E0F  layout version (2)
 *   0x3E10  SETUP trace: the last 16 SETUP packets, 8 bytes each
 *   0x3E90  stalled mask (u16 LE): bit i set if SETUP slot i was stalled
 *   0x3E92  EP1 commands (u16 LE) handled this boot
 *   0x3E94  EP1 replies (u16 LE) sent this boot
 *   0x3E96  AUTO_MSG io, analog, erp as last set
 *   0x3E99  0
 *   0x3E9A  EP1 trace: the last 8 commands, 4 bytes each: OUT byte count,
 *           the packet's first 3 bytes (common/ep1.h); reply lengths are
 *           not kept, the bench knows them from what it received
 *
 * From M3 on (FWA_INPUTS; layout version 3, the block grows to 0xD8):
 *   0x3EBA  reports sent (u16 LE each): IO (04), analog (03), encoders (02),
 *           unsolicited and as replies to commands 04, 03, 02
 *   0x3EC0  interrupts (u16 LE each): INT0 with PC3 high (IO), INT0 with PC3
 *           low (analog), INT1 (encoders)
 *   0x3EC6  I2C reads that failed; 0x3EC7 the last read's status (0 ok, 2
 *           NACK, 3 bus error)
 *   0x3EC8  pins at inputs_init: b0 PA0 (INT0#), b1 PA1 (INT1#), b3 PC3
 *   0x3EC9  the same pins now
 *   0x3ECA  pending report flags (b0 IO, b1 analog, b2 encoders)
 *   0x3ECB  I2CTL (b0 400 kHz)
 *   0x3ECC  IOE (b0 PE0, b7 PE7)
 *   0x3ECD  command byte of the last report sent
 *   0x3ECE  0, 0
 *   0x3ED0  the IO block read at boot (7 bytes), then 0
 *
 * From M4 on (FWA_OUTPUTS; layout version 4, the block grows to 0x114):
 *   0x3ED8  startup animation: passes sent (u16 LE), phase (u16 LE), step,
 *           done (1 once it has ended)
 *   0x3EDE  status of the power-up config write to 0x24 (0xFF: not done)
 *   0x3EDF  I2C writes that failed (saturates at 255)
 *   0x3EE0  I2C writes (u16 LE); 0x3EE2 the last one's status; 0x3EE3 the
 *           8-bit address of the last failed one (0: none)
 *   0x3EE4  commands 0c and 0f handled (u16 LE each)
 *   0x3EE8  the last 0c's 32 LED bytes, as received
 *   0x3F08  the last 0f's config bytes buf[0..10], as received, then 0
 *
 * From M5 on (FWA_LCD and FWA_SPLASH; layout version 5, the block grows to 0x124):
 *   0x3F14  commands 08 handled (u16 LE); 0x3F16 bytes they put on the LCD
 *           bus (u16 LE)
 *   0x3F18  the last 08's type and n bytes (EP1OUTBUF[1], [2]), as received
 *   0x3F1A  splash state (common/splash.h: 4 idle, 5 sending, 6 the host's, 7 drawing),
 *           scene 0..4
 *   0x3F1C  splash frames sent (u16 LE); 0x3F1E timer 0 ticks of 32.768 ms (u16 LE)
 *   0x3F20  the backlight write's status (0 ok; 0xFE skipped, the host sent
 *           0c first; 0xFF not yet)
 *   0x3F21  the contrast the splash sent
 *   0x3F22  the longest drawing pass and page send, in TH0 steps of 128 us
 *           (in M5 as first run on the unit, 8e67c31: a whole frame's draw)
 *   0x3F24  MIDI bytes received (u16 LE); 0x3F26 bytes sent (u16 LE);
 *           0x3F28 reports 06 sent, unsolicited or as replies (u16 LE)
 *   0x3F2A  received bytes dropped, the ring full (stops at 255); 0x3F2B
 *           sends that gave up waiting for the last byte to leave (stops at 255)
 *   0x3F2C  the ring's write and read index (0..199)
 *   0x3F2E  SCON0, T2CON, RCAP2H, RCAP2L, IE, IP as last seen (M6: 50 34 ff e8,
 *           IE with ES0 0x10 and EA 0x80, IP with PS0 0x10)
 *
 * 0x00..0x91 is M1's layout apart from byte 0x0E and the version, so the
 * bench decodes the common part once.
 */
#ifndef FWA_DEBUG_H
#define FWA_DEBUG_H

#include <stdint.h>

#define DEBUG_ADDR 0x3E00
#if defined(FWA_MIDI)
#define DEBUG_LEN 0x134
#elif defined(FWA_SPLASH)
#define DEBUG_LEN 0x124
#elif defined(FWA_OUTPUTS)
#define DEBUG_LEN 0x114
#elif defined(FWA_INPUTS)
#define DEBUG_LEN 0xD8
#else
#define DEBUG_LEN 0xBA
#endif

/* Keeps boots across restarts (when the magic matches), clears the rest. */
void debug_boot(char milestone);
void debug_setup(void); /* after usb_poll() handled a SETUP */
void debug_ep1(void);   /* after ep1_poll() handled a command */
void debug_state(void); /* once a main-loop pass: config, alt, flags, resets */
#ifdef FWA_INPUTS
void debug_inputs_boot(void); /* after inputs_init() */
#endif
#ifdef FWA_OUTPUTS
void debug_outputs(void); /* after ep1_poll() handled a 0c or 0f */
#endif
#if defined(FWA_SPLASH) && !defined(FWA_LCD)
#error "FWA_SPLASH needs FWA_LCD"
#endif

#endif
