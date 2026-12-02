/* Unit tests for the Intel HEX parser (kore2_ihex.c). No device, no libusb. */
#include "kore2_fx2.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Appends one record with a correct checksum; the tests corrupt it on purpose where needed. */
static void rec(char *out, unsigned len, unsigned addr, unsigned type, const unsigned char *d)
{
    char *p = out + strlen(out);
    unsigned sum = len + (addr >> 8) + (addr & 0xff) + type;
    p += sprintf(p, ":%02X%04X%02X", len, addr, type);
    for (unsigned i = 0; i < len; i++) {
        p += sprintf(p, "%02X", d[i]);
        sum += d[i];
    }
    sprintf(p, "%02X\n", (0x100 - (sum & 0xff)) & 0xff);
}

static int parse(const char *t, k2_image *im, char *err)
{
    err[0] = 0;
    return k2_ihex_parse(t, strlen(t), im, err, 160);
}

static k2_image im;

int main(void)
{
    char t[4096], err[160];
    const unsigned char code[4] = {0x02, 0x00, 0x4c, 0x00}, id[6] = {'K', '2', 'M', '0', 0, 0x11};

    /* a good image: two records, CRLF line ends, then EOF */
    t[0] = 0;
    rec(t, 4, 0x0000, 0, code);
    rec(t, 6, 0x0100, 0, id);
    rec(t, 0, 0, 1, NULL);
    char crlf[4096];
    size_t j = 0;
    for (size_t i = 0; t[i]; i++) {
        if (t[i] == '\n') crlf[j++] = '\r';
        crlf[j++] = t[i];
    }
    crlf[j] = 0;
    CHECK(parse(crlf, &im, err) == 0);
    CHECK(im.bytes == 10 && im.lo == 0 && im.hi == 0x106);
    CHECK(im.data[0] == 0x02 && im.set[3] && !im.set[4] && im.data[0x105] == 0x11);
    CHECK(k2_image_has(&im, "K2M0"));
    CHECK(!k2_image_has(&im, "K2M")); /* the NUL is part of the match */
    CHECK(!k2_image_has(&im, "K2M1"));

    /* bad checksum */
    t[0] = 0;
    rec(t, 4, 0, 0, code);
    rec(t, 0, 0, 1, NULL);
    t[strlen(":04000000") + 8] ^= 1; /* flip a bit in the checksum byte's last digit */
    CHECK(parse(t, &im, err) != 0 && strstr(err, "checksum"));

    /* malformed: length field says 5, four bytes given */
    CHECK(parse(":0500000002004C00AD\n:00000001FF\n", &im, err) != 0 && strstr(err, "malformed"));
    CHECK(parse("02004C00\n", &im, err) != 0 && strstr(err, "line 1: malformed"));

    /* missing EOF */
    t[0] = 0;
    rec(t, 4, 0, 0, code);
    CHECK(parse(t, &im, err) != 0 && strstr(err, "end-of-file"));

    /* EOF only: no data */
    CHECK(parse(":00000001FF\n", &im, err) != 0 && strstr(err, "no data"));

    /* data past 0x3FFF */
    t[0] = 0;
    rec(t, 4, 0x3FFE, 0, code);
    rec(t, 0, 0, 1, NULL);
    CHECK(parse(t, &im, err) != 0 && strstr(err, "outside RAM"));

    /* the same address twice */
    t[0] = 0;
    rec(t, 4, 0, 0, code);
    rec(t, 4, 2, 0, code);
    rec(t, 0, 0, 1, NULL);
    CHECK(parse(t, &im, err) != 0 && strstr(err, "line 2: address 0x0002 written twice"));

    /* extended linear address (type 4) is refused */
    t[0] = 0;
    rec(t, 2, 0, 4, (const unsigned char *)"\0\1");
    rec(t, 0, 0, 1, NULL);
    CHECK(parse(t, &im, err) != 0 && strstr(err, "record type 4"));

    /* anything after EOF is ignored, as SDCC's packihx output ends with EOF */
    t[0] = 0;
    rec(t, 4, 0, 0, code);
    rec(t, 0, 0, 1, NULL);
    strcat(t, "garbage\n");
    CHECK(parse(t, &im, err) == 0 && im.bytes == 4);

    /* the real firmware image, if it has been built (make -C ../firmware) */
    if (k2_ihex_load("../firmware/build/b4.ihx", &im, err, sizeof err) == 0) {
        CHECK(im.lo == 0 && im.data[0] == 0x02);
        CHECK(k2_image_has(&im, "KORE2-FW-B B4 usb-midi display"));
        printf("b4.ihx: %u bytes in 0x%04x..0x%04x\n", im.bytes, im.lo, im.hi - 1);
    } else
        printf("skipped: %s\n", err);
    CHECK(k2_ihex_load("/nonexistent.ihx", &im, err, sizeof err) != 0 && strstr(err, "cannot open"));

    if (fails) {
        printf("%d ihex test(s) failed\n", fails);
        return 1;
    }
    printf("ihex tests passed\n");
    return 0;
}
