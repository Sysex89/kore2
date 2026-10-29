/* LCD update protocol as NI's service uses it (FIRMWARE_NOTES.md 5.5). */
#include "kore2.h"
#include <string.h>

void k2_lcd_setup(k2_lcd *l, k2_send_fn send, k2_delay_fn delay, void *ctx)
{
    memset(l, 0, sizeof *l);
    l->send = send;
    l->delay = delay;
    l->ctx = ctx;
}

static int lcd_cmd(k2_lcd *l, const uint8_t *c, size_t n)
{
    uint8_t pkt[8];
    size_t len = k2_cmd_lcd(pkt, 0, c, n);
    return l->send(l->ctx, pkt, len);
}
static int lcd_cmd1(k2_lcd *l, uint8_t c) { return lcd_cmd(l, &c, 1); }

int k2_lcd_init(k2_lcd *l, int contrast, int inverted)
{
    static const uint8_t seq1[] = {0xE2, 0xA1, 0xC8, 0xA2, 0x2C};
    int rc = 0;
    for (size_t i = 0; i < sizeof seq1 && rc >= 0; i++)
        rc = lcd_cmd1(l, seq1[i]);
    if (rc < 0) return rc;
    l->delay(l->ctx, 100);
    if ((rc = lcd_cmd1(l, 0x2E)) < 0) return rc;
    l->delay(l->ctx, 100);
    static const uint8_t seq2[] = {0x2F, 0x27};
    for (size_t i = 0; i < sizeof seq2 && rc >= 0; i++)
        rc = lcd_cmd1(l, seq2[i]);
    if (rc < 0) return rc;
    uint8_t vol[2] = {0x81, (uint8_t)(contrast < 0 ? 0 : contrast > 63 ? 63 : contrast)};
    if ((rc = lcd_cmd(l, vol, 2)) < 0) return rc;
    static const uint8_t seq3[] = {0xA6, 0x88, 0xEF, 0xAF};
    for (size_t i = 0; i < sizeof seq3 && rc >= 0; i++)
        rc = lcd_cmd1(l, i == 0 && inverted ? 0xA7 : seq3[i]);
    l->shadow_valid = 0;
    return rc;
}

int k2_lcd_blit(k2_lcd *l, const uint8_t *fb)
{
    for (int page = 0; page < K2_LCD_PAGES; page++) {
        for (int chunk = 0; chunk < K2_LCD_W / 32; chunk++) {
            int x = chunk * 32, off = page * K2_LCD_W + x;
            if (l->shadow_valid && !memcmp(l->shadow + off, fb + off, 32))
                continue;
            int col = x + 4; /* controller RAM column 4 is the first visible one */
            uint8_t page_cmd = (uint8_t)(0xB0 | page);
            uint8_t colcmd[2] = {(uint8_t)(0x10 | ((col >> 4) & 0x0F)), (uint8_t)(col & 0x0F)};
            uint8_t pkt[3 + 32];
            int rc = lcd_cmd(l, &page_cmd, 1);
            if (rc < 0) return rc;
            if ((rc = lcd_cmd(l, colcmd, 2)) < 0) return rc;
            size_t n = k2_cmd_lcd(pkt, 1, fb + off, 32);
            if ((rc = l->send(l->ctx, pkt, n)) < 0) return rc;
            memcpy(l->shadow + off, fb + off, 32);
        }
    }
    l->shadow_valid = 1;
    return 0;
}
