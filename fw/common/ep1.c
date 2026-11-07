/*
 * EP1 command dispatcher, written from stock v8's (dump 0x0788..0x09EF; v10 is
 * the same, FIRMWARE_NOTES 4.2):
 *
 *   - nothing happens while EP1 IN still holds a reply or EP1 OUT is empty;
 *   - the IN buffer is zeroed, then byte 0 gets the command byte;
 *   - the handler fills the reply and its length (0 = no reply);
 *   - a non-zero length arms EP1 IN; EP1 OUT is always re-armed.
 *
 * M2 implements what needs no peripheral: 01 (device info), 05 and 0b
 * (acknowledged), 09 (no reply). Commands that need I2C, the LCD or the UART
 * (00, 02..04, 06..08, 0c, 0f) get no reply until their milestone; stock's
 * default (0a, 0d, 0e, 10..ff) is no reply too.
 *
 * With FWA_INPUTS (M3 on, fw/common/inputs.h): before looking for a command,
 * a pass sends one pending input report if EP1 IN is free, and if it does,
 * that is all it does (stock reaches its reports by ljmp, 0x0788). Commands
 * 02, 03 and 04 read their block into the zeroed buffer and arm IN themselves.
 *
 * With FWA_OUTPUTS (M4 on, fw/common/outputs.h): 0c (LEDs) and 0f (config)
 * write to the PSoCs from the OUT packet and reply with the echo alone.
 * 00 (raw I2C) stays silent: on stock it reads or writes any address on the
 * bus, the boot EEPROM U101 included.
 *
 * With FWA_LCD (M5 on, fw/common/lcd.h): 08 puts its bytes on the LCD bus and
 * replies with the echo alone. With FWA_SPLASH, any 08 also ends the splash:
 * the LCD is the host's from then on.
 *
 * With FWA_MIDI (M6 on, fw/common/midi.h): received MIDI bytes go out as
 * report 06 before any input report, as on stock; 06 replies with the same
 * report, and 07 sends its bytes on the MIDI out port.
 */
#include "ep1.h"
#include "fx2regs.h"
#ifdef FWA_INPUTS
#include "inputs.h"
#endif
#ifdef FWA_OUTPUTS
#include "outputs.h"
#endif
#ifdef FWA_LCD
#include "lcd.h"
#endif
#ifdef FWA_SPLASH
#include "splash.h"
#endif
#ifdef FWA_MIDI
#include "midi.h"
#endif

uint8_t ep1_auto_io, ep1_auto_analog, ep1_auto_erp;
uint8_t ep1_last[4];
uint8_t ep1_last_reply;

/* v8's GET_DEVICE_INFO reply after the echoed 01, measured on the unit
 * (FIRMWARE_NOTES 4.1, "v8 GET_DEVICE_INFO"): fw_version 8 (u16), hw_subtype 2,
 * num_erp 8, num_analog_in 3, num_digital_in 32, digital_out 0, audio 0/0/0/0,
 * midi out 1, midi in 1, data_alignment 2. fw_version stays 8 so hosts treat
 * the clone as the firmware they know; bcdDevice tells them apart. */
static const __code uint8_t device_info[14] = {0x08, 0x00, 0x02, 0x08, 0x03, 0x20, 0x00,
                                               0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02};

void ep1_init(void)
{
    EP1OUTCFG = EP1CFG_VALID_BULK;
    SYNCDELAY;
    EP1INCFG = EP1CFG_VALID_BULK;
    SYNCDELAY;
    EP1OUTBC = 0; /* any write arms OUT */
    SYNCDELAY;
}

uint8_t ep1_poll(void)
{
    uint8_t i, cmd, n = 0;
#ifdef FWA_MIDI
    if (!(EP1INCS & EPCS_BUSY) && midi_pending()) { /* stock's first report */
        midi_report(0);
        return 2;
    }
#endif
#ifdef FWA_INPUTS
    if (!(EP1INCS & EPCS_BUSY) && inputs_report())
        return 2;
#endif
    if ((EP1INCS | EP1OUTCS) & EPCS_BUSY)
        return 0;
    for (i = 0; i < EP1_SIZE; i++)
        EP1INBUF[i] = 0;
    cmd = EP1OUTBUF[0];
    EP1INBUF[0] = cmd;
    ep1_last[0] = EP1OUTBC;
    ep1_last[1] = cmd;
    ep1_last[2] = EP1OUTBUF[1];
    ep1_last[3] = EP1OUTBUF[2];
    switch (cmd) {
    case 0x01: /* GET_DEVICE_INFO */
        for (i = 0; i < sizeof device_info; i++)
            EP1INBUF[1 + i] = device_info[i];
        n = 1 + sizeof device_info;
        break;
    case 0x05: /* WRITE_IO: stock only acknowledges */
        n = 1;
        break;
    case 0x0b: /* AUTO_MSG: io, analog, erp; stock reads the bytes whatever the packet length */
        ep1_auto_io = EP1OUTBUF[1];
        ep1_auto_analog = EP1OUTBUF[2];
        ep1_auto_erp = EP1OUTBUF[3];
        n = 1;
        break;
#ifdef FWA_INPUTS
    case 0x02: /* READ_ERP */
        ep1_last_reply = inputs_send_erp();
        goto rearm;
    case 0x03: /* READ_ANALOG */
        ep1_last_reply = inputs_send_analog();
        goto rearm;
    case 0x04: /* READ_IO */
        ep1_last_reply = inputs_send_io();
        goto rearm;
#endif
#ifdef FWA_OUTPUTS
    case 0x0c: /* DIMM_LEDS */
        n = outputs_cmd_leds();
        break;
    case 0x0f: /* config: touch sensitivity and the analog masks */
        n = outputs_cmd_config();
        break;
#endif
#ifdef FWA_MIDI
    case 0x06: /* MIDI_READ: the report, whatever is waiting, the port byte echoed */
        ep1_last_reply = midi_report(EP1OUTBUF[1]);
        goto rearm;
    case 0x07: /* MIDI_WRITE */
        n = midi_cmd_write();
        break;
#endif
#ifdef FWA_LCD
    case 0x08: /* LCD */
#ifdef FWA_SPLASH
        splash_stop();
#endif
        n = lcd_cmd();
        break;
#endif
    }
    ep1_last_reply = n;
    if (n) {
        EP1INBC = n;
        SYNCDELAY;
    }
#ifdef FWA_INPUTS
rearm:
#endif
    EP1OUTBC = 0;
    SYNCDELAY;
    return 1;
}
