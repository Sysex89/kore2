/*
 * Written from stock v8 (FIRMWARE_NOTES 10.15; dump addresses below):
 *   command 0c 0x0997, command 0f 0x09CE, LED writer 0x0AFA, config writers
 *   0x0AE3 (0x24) and 0x0ACC (0x27), power-up config in ports_int_init
 *   0x0A45, animation 0x0EA7 with its table at 0x0FB8, its speed set in
 *   0x0E95, I2C write 0x0BE3.
 *
 * Each writer puts the register byte in front of its block in the buffer
 * itself, overwriting what was there: so 0c's second write overwrites LED 15's
 * byte, and 0f's second write overwrites buf[7], each after the first write
 * has sent it. On the wire that gives 20 + LED 0..15, 20 + LED 16..31, and
 * 10 + buf[0..8], 10 + buf[8..10]. Stock ignores the write status; so does
 * this, apart from counting it.
 */
#include "outputs.h"
#include "i2c.h"
#include "inputs.h"

#define I2C_IO_WR 0x48     /* 0x24: buttons, touch, wheel; takes the touch config */
#define I2C_LED_LO_WR 0x4A /* 0x25: LED 0..15 */
#define I2C_LED_HI_WR 0x4C /* 0x26: LED 16..31 */
#define I2C_ANALOG_WR 0x4E /* 0x27: analog jacks */
#define REG_LED 0x20
#define REG_CFG 0x10

uint16_t outputs_writes;
uint8_t outputs_write_errors, outputs_write_last, outputs_write_bad;
uint8_t outputs_boot_status = 0xFF;
uint16_t outputs_cmd_0c, outputs_cmd_0f;
__xdata uint8_t outputs_last_leds[LED_COUNT];
__xdata uint8_t outputs_last_cfg[11];
uint16_t outputs_anim_passes, outputs_anim_phase;
uint8_t outputs_anim_step, outputs_anim_done;

/* The animation's LED buffer, laid out as stock's at 0x36DD: the register
 * byte, then LED i at 1 + i. */
static __xdata uint8_t shadow[1 + LED_COUNT];
static __xdata uint8_t boot_cfg[10];

/* The animation's ten steps, four LEDs each (0xFF = none), v8 0x0FB8. Steps
 * 0..3 sweep the knob columns (softkey, ring, ring, softkey), then the
 * buttons, the wheel ring (25) and the backlight (30). */
static const __code uint8_t anim_leds[10][4] = {
    {8, 10, 9, 11},         {12, 14, 13, 15},       {0, 2, 1, 3},   {4, 6, 5, 7},          {0xFF, 0xFF, 18, 23},
    {30, 16, 20, 21},       {0xFF, 0xFF, 22, 19},   {26, 27, 24, 17}, {25, 0xFF, 0xFF, 0xFF}, {31, 28, 29, 0xFF},
};

static uint8_t write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st = i2c_write(addr8, buf, len);
    outputs_writes++;
    outputs_write_last = st;
    if (st != I2C_OK) {
        outputs_write_bad = addr8;
        if (outputs_write_errors != 0xFF)
            outputs_write_errors++;
    }
    return st;
}

/* v8 0x0AFA, called twice: buf[0] gets the register byte, LED 0..15 follow;
 * then buf[16] gets it, LED 16..31 follow. */
static void send_leds(volatile __xdata uint8_t *buf)
{
    buf[0] = REG_LED;
    write(I2C_LED_LO_WR, buf, 17);
    buf[16] = REG_LED;
    write(I2C_LED_HI_WR, buf + 16, 17);
}

/* v8 0x0AE3 then 0x0ACC: buf[0] = 10, buf[0..9] to 0x24; buf[8] = 10,
 * buf[8..11] to 0x27. buf is the 0f packet, so buf[1..] is the config block. */
static void send_config(volatile __xdata uint8_t *buf)
{
    buf[0] = REG_CFG;
    write(I2C_IO_WR, buf, 10);
    buf[8] = REG_CFG;
    write(I2C_ANALOG_WR, buf + 8, 4);
}

/* Stock stores 0x6E into 0x3600..0x3607, then its writer puts the register
 * byte at 0x3600 and sends 0x3600..0x3609: 10, seven 6e, and two bytes of
 * memory nothing initialised (8e de in the dump). The clone sends what NI's
 * host sends in its 0f with the default sensitivity (FIRMWARE_NOTES 5.2):
 * eight 6e and the constant 02. */
void outputs_boot_config(void)
{
    uint8_t i;
    boot_cfg[0] = REG_CFG;
    for (i = 1; i < 9; i++)
        boot_cfg[i] = 0x6E;
    boot_cfg[9] = 0x02;
    outputs_boot_status = write(I2C_IO_WR, boot_cfg, 10);
}

void outputs_init(void)
{
    uint8_t i;
    for (i = 0; i < sizeof shadow; i++)
        shadow[i] = 0;
    outputs_anim_phase = 0;
    outputs_anim_done = 0;
    outputs_anim_passes = 0;
    /* v8 0x0E95: IO byte 2 bit 4 (a softkey) down at power-up halves the speed */
    outputs_anim_step = (inputs_boot_io[2] & 0x10) ? 1 : 2;
}

/* v8 0x0EA7. For step i, t = phase - 16 i (16-bit, signed); above 64 it
 * folds back to 128 - t, below 0 it is 0: a triangle 0 -> 64 -> 0 over 128
 * phase units, each step starting 16 units after the one before. Every pass
 * writes all ten steps' LEDs and sends the buffer; once no LED is lit (and
 * the phase has left 0) the animation is over for good. The peak, 64 (0x40),
 * is one above the 6-bit LED range; stock sends it too. */
void outputs_anim_tick(void)
{
    uint8_t i, j, led, lit = 0;
    int16_t t;
    if (outputs_anim_done)
        return;
    for (i = 0; i < 10; i++) {
        t = (int16_t)(outputs_anim_phase - (uint16_t)i * 16);
        if (t > 64)
            t = 128 - t;
        if (t < 0)
            t = 0;
        if (t > 0)
            lit = 1;
        for (j = 0; j < 4; j++) {
            led = anim_leds[i][j];
            if (led != 0xFF)
                shadow[1 + led] = (uint8_t)t;
        }
    }
    send_leds(shadow);
    outputs_anim_passes++;
    if (!lit && outputs_anim_phase != 0)
        outputs_anim_done = 1;
    outputs_anim_phase += outputs_anim_step;
}

uint8_t outputs_cmd_leds(void)
{
    uint8_t i;
    for (i = 0; i < LED_COUNT; i++)
        outputs_last_leds[i] = EP1OUTBUF[1 + i];
    outputs_cmd_0c++;
    send_leds(EP1OUTBUF);
    return 1;
}

#ifdef FWA_SPLASH
/* M5: LED 30 (the LCD backlight) at 63, through the same writer, to the chip
 * that holds it only (0x26: 20 + LED 16..31). Called once the animation is
 * over, so every other LED in the buffer is 0. */
uint8_t outputs_backlight(void)
{
    shadow[1 + 30] = 0x3F;
    shadow[16] = REG_LED;
    return write(I2C_LED_HI_WR, shadow + 16, 17);
}
#endif

uint8_t outputs_cmd_config(void)
{
    uint8_t i;
    for (i = 0; i < sizeof outputs_last_cfg; i++)
        outputs_last_cfg[i] = EP1OUTBUF[1 + i];
    outputs_cmd_0f++;
    send_config(EP1OUTBUF);
    return 1;
}
