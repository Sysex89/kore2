/*
 * See leds.h. Written from fw-A's fw/common/outputs.c at 19e6921 (stock v8's
 * LED writer 0x0AFA, power-up config 0x0A45, animation 0x0EA7 with its table
 * at 0x0FB8 and its speed set in 0x0E95; FIRMWARE_NOTES 10.15). What is new
 * is what decides the LEDs after the animation: the host's CCs and the
 * panel's state.
 */
#include "leds.h"
#include "i2c.h"
#include "map.h"
#include "panel.h"
#include "umidi.h"

#define I2C_IO_WR 0x48     /* 0x24: takes the touch config */
#define I2C_LED_LO_WR 0x4A /* 0x25: LED 0..15 */
#define I2C_LED_HI_WR 0x4C /* 0x26: LED 16..31 */
#define REG_LED 0x20
#define REG_CFG 0x10

/* The two writes' bytes: 20, LED 0..15, then 20, LED 16..31. */
static __xdata uint8_t frame[34];
#define AT(i) ((uint8_t)((i) < 16 ? (i) + 1 : (i) + 2))

static __xdata uint8_t host_val[LED_N]; /* the host's brightness per LED, 0..63 */
static __xdata uint8_t owned[4];        /* LEDs the host has set */
static __xdata uint8_t seen_btn[3], seen_touch; /* the panel's state the frame was made from */
static __xdata uint8_t changed;         /* the frame must be made again */
static __xdata uint8_t pend;            /* banks to write: b0 0x25, b1 0x26 */
static __xdata uint8_t tries[2];
static __xdata uint8_t cfg[10];
static __xdata uint16_t phase;
static __xdata uint8_t step, anim_done;

/* The animation's ten steps, four LEDs each (0xFF = none), v8 0x0FB8: the
 * knob columns (softkey, ring, ring, softkey), then the buttons, the wheel's
 * LED (25) and the backlight (30). */
static const __code uint8_t anim_leds[10][4] = {
    {8, 10, 9, 11},         {12, 14, 13, 15},       {0, 2, 1, 3},   {4, 6, 5, 7},          {0xFF, 0xFF, 18, 23},
    {30, 16, 20, 21},       {0xFF, 0xFF, 22, 19},   {26, 27, 24, 17}, {25, 0xFF, 0xFF, 0xFF}, {31, 28, 29, 0xFF},
};

static uint8_t write(uint8_t addr8, volatile __xdata uint8_t *buf, uint8_t len)
{
    uint8_t st = i2c_write(addr8, buf, len);
    DBGL.writes++;
    DBGL.write_last = st;
    if (st != I2C_OK) {
        DBGL.write_bad = addr8;
        if (DBGL.write_errors != 0xFF)
            DBGL.write_errors++;
    }
    return st;
}

/* Bank b's write; 1 if it went through. Either way the debug block shows
 * what was written. */
static uint8_t send_bank(uint8_t b)
{
    uint8_t i, o = b ? 17 : 0, st;
    st = write(b ? I2C_LED_HI_WR : I2C_LED_LO_WR, frame + o, 17);
    for (i = 0; i < 16; i++)
        DBGL.led[(uint8_t)(b * 16 + i)] = frame[(uint8_t)(o + 1 + i)];
    return st == I2C_OK;
}

void leds_debug_boot(void)
{
    uint8_t i;
    for (i = 0; i < LEDS_DEBUG_LEN; i++)
        FX2_XBUF(LEDS_DEBUG_ADDR)[i] = 0;
    DBGL.boot_cfg = 0xFF;
    DBG.version = LEDS_DEBUG_VERSION;
}

/* Stock sends 10, seven 6e and two bytes nothing initialised; M4 sends what
 * NI's host sends with the default sensitivity (FIRMWARE_NOTES 5.2), and so
 * does this. */
void leds_boot_config(void)
{
    uint8_t i;
    cfg[0] = REG_CFG;
    for (i = 1; i < 9; i++)
        cfg[i] = 0x6E;
    cfg[9] = 0x02;
    DBGL.boot_cfg = write(I2C_IO_WR, cfg, 10);
}

void leds_init(void)
{
    uint8_t i;
    for (i = 0; i < sizeof frame; i++)
        frame[i] = 0;
    frame[0] = REG_LED;
    frame[17] = REG_LED;
    for (i = 0; i < LED_N; i++)
        host_val[i] = 0;
    for (i = 0; i < 4; i++)
        owned[i] = 0;
    changed = 0;
    pend = 0;
    tries[0] = 0;
    tries[1] = 0;
    phase = 0;
    anim_done = 0;
    /* v8 0x0E95: IO byte 2 bit 4 (S5) down at the start halves the speed */
    step = (DBGP.boot_io[2] & 0x10) ? 1 : 2;
    if (step == 1)
        DBGL.flags |= LEDS_ANIM_SLOW;
}

uint8_t leds_host(void)
{
    uint8_t i, cc;
    if (umidi_rx[1] == (0xB0 | MAP_CHANNEL)) {
        cc = umidi_rx[2] & 0x7F;
        for (i = 0; i < LED_N; i++)
            if (map_led_cc[i] == cc) {
                host_val[i] = (uint8_t)((umidi_rx[3] & 0x7F) >> 1);
                owned[i >> 3] |= (uint8_t)(1 << (i & 7));
                DBGL.owned[i >> 3] = owned[i >> 3];
                DBGL.from_host++;
                changed = 1;
                return 1;
            }
    }
    if (DBGL.ignored != 0xFF)
        DBGL.ignored++;
    return 0;
}

/* v8 0x0EA7, as M4: for step i, t = phase - 16 i, folded back above 64 and
 * 0 below 0, so a triangle 0 -> 64 -> 0 over 128 phase units, each step 16
 * units after the one before. Both banks every pass; once no LED is lit (and
 * the phase has left 0) it is over. The peak, 64, is one above the 6-bit
 * range; stock sends it too. */
static void anim_tick(void)
{
    uint8_t i, j, led, lit = 0;
    int16_t t;
    for (i = 0; i < 10; i++) {
        t = (int16_t)(phase - (uint16_t)i * 16);
        if (t > 64)
            t = 128 - t;
        if (t < 0)
            t = 0;
        if (t > 0)
            lit = 1;
        for (j = 0; j < 4; j++) {
            led = anim_leds[i][j];
            if (led != 0xFF)
                frame[AT(led)] = (uint8_t)t;
        }
    }
    send_bank(0);
    send_bank(1);
    DBGL.anim_passes++;
    if (!lit && phase != 0) {
        anim_done = 1;
        DBGL.flags |= LEDS_ANIM_DONE;
        changed = 1; /* the panel's or the host's LEDs from now on */
    }
    phase += step;
}

/* What LED i shows now. */
static uint8_t level(uint8_t i)
{
    uint8_t src;
    if (owned[i >> 3] & (uint8_t)(1 << (i & 7)))
        return host_val[i];
    src = map_led_local[i];
    if (src == LOCAL_ON)
        return LED_MAX;
    if (src & LOCAL_TOUCH)
        return (panel_touch & (uint8_t)(1 << (src & 7))) ? LED_MAX : 0;
    return (panel_btn[src >> 3] & (uint8_t)(1 << (src & 7))) ? LED_MAX : 0;
}

void leds_poll(void)
{
    uint8_t i, v, b;
    if (!anim_done) {
        anim_tick();
        return;
    }
    if (panel_btn[0] != seen_btn[0] || panel_btn[1] != seen_btn[1] || panel_btn[2] != seen_btn[2] ||
        panel_touch != seen_touch) {
        for (i = 0; i < 3; i++)
            seen_btn[i] = panel_btn[i];
        seen_touch = panel_touch;
        changed = 1;
    }
    if (changed) {
        changed = 0;
        for (i = 0; i < LED_N; i++) {
            v = level(i);
            if (v != frame[AT(i)]) {
                frame[AT(i)] = v;
                b = (uint8_t)(i >> 4);
                pend |= (uint8_t)(1 << b);
                tries[b] = 0;
            }
        }
    }
    if (!pend)
        return;
    b = (pend & 1) ? 0 : 1;
    if (send_bank(b)) {
        pend &= (uint8_t)~(1 << b);
        tries[b] = 0;
    } else if (++tries[b] >= LEDS_WRITE_TRIES) {
        /* given up: the PSoC holds what it held, so the frame no longer
         * says what it shows. A value no LED takes makes the next change
         * of any kind (even the host sending the same value) rewrite the
         * whole bank. */
        for (i = 0; i < 16; i++)
            frame[(uint8_t)((b ? 18 : 1) + i)] = 0xFF;
        pend &= (uint8_t)~(1 << b);
        tries[b] = 0;
    }
}

#ifdef FWB_SCREEN
void leds_release(void)
{
    uint8_t i;
    for (i = 0; i < 4; i++) {
        owned[i] = 0;
        DBGL.owned[i] = 0;
    }
    changed = 1;
}
#endif
