/* Unit tests for the FX2 boot-image parser (kore2_c2.c). No device, no libusb. */
#include "kore2_fx2.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t ee[0x2000];
static size_t pos;

static void start(uint16_t vid, uint16_t pid, uint16_t did, uint8_t config)
{
    memset(ee, 0xFF, sizeof ee); /* an erased EEPROM */
    const uint8_t h[8] = {0xC2, (uint8_t)vid, (uint8_t)(vid >> 8), (uint8_t)pid, (uint8_t)(pid >> 8), (uint8_t)did,
                          (uint8_t)(did >> 8), config};
    memcpy(ee, h, 8);
    pos = 8;
}

/* A record of n bytes to addr, each byte seed + its index. */
static void rec(unsigned n, unsigned addr, uint8_t seed)
{
    ee[pos++] = (uint8_t)(n >> 8);
    ee[pos++] = (uint8_t)n;
    ee[pos++] = (uint8_t)(addr >> 8);
    ee[pos++] = (uint8_t)addr;
    for (unsigned i = 0; i < n; i++)
        ee[pos++] = (uint8_t)(seed + i);
}

static void last(void)
{
    const uint8_t r[5] = {0x80, 0x01, 0xE6, 0x00, 0x00};
    memcpy(ee + pos, r, 5);
    pos += 5;
}

static k2_image im;
static k2_c2_info info;
static char err[200];

static int parse(size_t len)
{
    err[0] = 0;
    return k2_c2_parse(ee, len, &im, &info, err, sizeof err);
}

int main(void)
{
    /* ---- a good image, shaped like the KORE 2's: vectors, code, a table high up, one byte at 0x2000 ---- */
    start(0x0000, 0x0000, 0x0000, 0x40);
    rec(6, 0x0000, 0x10);
    rec(1, 0x000B, 0x20);
    rec(300, 0x0053, 0x30);
    rec(127, 0x1F00, 0x40);
    rec(1, 0x2000, 0x01);
    last();
    CHECK(parse(sizeof ee) == 0);
    CHECK(info.vid == 0 && info.pid == 0 && info.did == 0 && info.config == 0x40);
    CHECK(info.records == 5 && info.end == pos);
    CHECK(im.bytes == 6 + 1 + 300 + 127 + 1 && im.lo == 0 && im.hi == 0x2001);
    CHECK(im.data[0] == 0x10 && im.data[5] == 0x15 && im.set[5] && !im.set[6]);
    CHECK(im.data[0x0B] == 0x20 && im.set[0x0B] && !im.set[0x0C]);
    CHECK(im.data[0x53 + 299] == (uint8_t)(0x30 + 299) && !im.set[0x53 + 300]);
    CHECK(im.data[0x1F00] == 0x40 && im.data[0x2000] == 0x01 && im.set[0x2000]);
    unsigned set = 0;
    for (unsigned a = 0; a < K2_RAM_SIZE; a++)
        set += im.set[a];
    CHECK(set == im.bytes);
    /* the same cut right after the last record parses too; the 0xFF behind it is not read */
    CHECK(parse(pos) == 0 && info.end == pos);
    /* the header's IDs are passed through as stored, LSB first */
    ee[1] = 0xCC, ee[2] = 0x17, ee[3] = 0x12, ee[4] = 0x47, ee[5] = 0x08, ee[6] = 0x00, ee[7] = 0x41;
    CHECK(parse(sizeof ee) == 0 && info.vid == 0x17CC && info.pid == 0x4712 && info.did == 0x0008 && info.config == 0x41);
    /* a record that ends exactly at the top of RAM */
    start(0, 0, 0, 0);
    rec(16, 0x3FF0, 0x50);
    last();
    CHECK(parse(sizeof ee) == 0 && im.hi == 0x4000 && im.data[0x3FFF] == 0x5F);
    /* k2_image_has finds an id string in it, as for an Intel HEX image */
    start(0, 0, 0, 0);
    rec(4, 0x0000, 0);
    memcpy(ee + pos, "\x00\x06\x01\x00KORE2\x00", 10);
    pos += 10;
    last();
    CHECK(parse(sizeof ee) == 0 && k2_image_has(&im, "KORE2") && !k2_image_has(&im, "KORE"));

    /* ---- what is refused, each with a reason ---- */
    start(0, 0, 0, 0);
    rec(4, 0, 0);
    last();
    ee[0] = 0xC0; /* IDs only: no firmware in it */
    CHECK(parse(sizeof ee) == -1 && strstr(err, "c0"));
    ee[0] = 0xFF; /* an erased part */
    CHECK(parse(sizeof ee) == -1 && strstr(err, "ff"));
    ee[0] = 0xC2;
    CHECK(parse(12) == -1 && strstr(err, "short"));

    start(0, 0, 0, 0); /* no last record: the walk runs into the erased bytes */
    rec(4, 0, 0);
    CHECK(parse(sizeof ee) == -1);
    CHECK(parse(pos) == -1 && strstr(err, "no last record"));

    start(0, 0, 0, 0); /* a record cut off by the end of the data */
    rec(64, 0x100, 0);
    last();
    CHECK(parse(8 + 4 + 32) == -1 && strstr(err, "past the end"));

    start(0, 0, 0, 0); /* a last record that is not CPUCS = 00 */
    rec(4, 0, 0);
    last();
    ee[pos - 1] = 0x01; /* would leave the 8051 in reset */
    CHECK(parse(sizeof ee) == -1 && strstr(err, "CPUCS"));
    ee[pos - 1] = 0x00;
    ee[pos - 2] = 0x01; /* 0xE601 */
    CHECK(parse(sizeof ee) == -1 && strstr(err, "CPUCS"));
    ee[pos - 2] = 0x00;
    ee[pos - 4] = 0x02; /* two bytes */
    CHECK(parse(sizeof ee) == -1);

    start(0, 0, 0, 0); /* a data record outside RAM: a register, the top of RAM crossed, the whole space */
    rec(1, 0xE600, 0x01);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "outside"));
    start(0, 0, 0, 0);
    rec(17, 0x3FF0, 0);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "outside"));
    start(0, 0, 0, 0);
    rec(2, 0xFFFF, 0);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "outside"));

    start(0, 0, 0, 0); /* an address loaded twice */
    rec(8, 0x100, 0);
    rec(8, 0x107, 0);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "second time"));

    start(0, 0, 0, 0); /* an empty record, and an image with nothing but the last record */
    rec(0, 0x100, 0);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "empty"));
    start(0, 0, 0, 0);
    last();
    CHECK(parse(sizeof ee) == -1 && strstr(err, "no data"));

    /* a failed parse leaves no reason to use the image: err is set, and NULL err is allowed */
    start(0, 0, 0, 0);
    rec(1, 0xE600, 0);
    last();
    CHECK(k2_c2_parse(ee, sizeof ee, &im, NULL, NULL, 0) == -1);

    printf("test_c2: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
