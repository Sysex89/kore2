/* Intel HEX into a 16 KB FX2 RAM image. Pure: no USB, unit-tested. */
#include "kore2_fx2.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hexval(const char *s, int n, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else return -1;
        v = v * 16 + d;
    }
    *out = v;
    return 0;
}

static int fail(char *err, size_t errlen, const char *fmt, ...)
{
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

int k2_ihex_parse(const char *text, size_t len, k2_image *im, char *err, size_t errlen)
{
    memset(im, 0, sizeof *im);
    im->lo = K2_RAM_SIZE;
    int ln = 0, eof = 0;
    size_t pos = 0;
    while (pos < len && !eof) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n')
            pos++;
        size_t n = pos - start;
        const char *line = text + start;
        pos++; /* past the newline */
        ln++;
        while (n && (line[n - 1] == '\r' || line[n - 1] == ' '))
            n--;
        if (!n)
            continue;
        unsigned rlen, addr, type, sum, v;
        if (line[0] != ':' || n < 11 || hexval(line + 1, 2, &rlen) || hexval(line + 3, 4, &addr) ||
            hexval(line + 7, 2, &type) || n != 11 + 2 * (size_t)rlen)
            return fail(err, errlen, "line %d: malformed record", ln);
        sum = rlen + (addr >> 8) + (addr & 0xff) + type;
        uint8_t b[256];
        for (unsigned i = 0; i < rlen; i++) {
            if (hexval(line + 9 + 2 * i, 2, &v))
                return fail(err, errlen, "line %d: bad hex", ln);
            b[i] = (uint8_t)v;
            sum += v;
        }
        if (hexval(line + 9 + 2 * rlen, 2, &v) || ((sum + v) & 0xff))
            return fail(err, errlen, "line %d: checksum error", ln);
        if (type == 1) {
            eof = 1;
            break;
        }
        if (type != 0)
            return fail(err, errlen, "line %d: record type %u not supported (RAM image only)", ln, type);
        if (addr + rlen > K2_RAM_SIZE)
            return fail(err, errlen, "line %d: data at 0x%04x..0x%04x is outside RAM (0x0000..0x3FFF)", ln, addr,
                        addr + rlen - 1);
        for (unsigned i = 0; i < rlen; i++) {
            if (im->set[addr + i])
                return fail(err, errlen, "line %d: address 0x%04x written twice", ln, addr + i);
            im->data[addr + i] = b[i];
            im->set[addr + i] = 1;
            im->bytes++;
            if (addr + i < im->lo) im->lo = addr + i;
            if (addr + i + 1 > im->hi) im->hi = addr + i + 1;
        }
    }
    if (!eof)
        return fail(err, errlen, "no end-of-file record");
    if (!im->bytes)
        return fail(err, errlen, "no data");
    return 0;
}

int k2_ihex_load(const char *path, k2_image *im, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return fail(err, errlen, "cannot open %s", path);
    /* Largest sensible file: 16 KB of data in 16-byte records is about 45 KB of text. */
    enum { MAX = 1 << 20 };
    char *buf = malloc(MAX);
    if (!buf) {
        fclose(f);
        return fail(err, errlen, "out of memory");
    }
    size_t n = fread(buf, 1, MAX, f);
    int toobig = n == MAX;
    fclose(f);
    if (toobig) {
        free(buf);
        return fail(err, errlen, "%s: larger than 1 MB, not a RAM image", path);
    }
    char why[160];
    int rc = k2_ihex_parse(buf, n, im, why, sizeof why);
    free(buf);
    if (rc)
        return fail(err, errlen, "%s: %s", path, why);
    return 0;
}

int k2_image_has(const k2_image *im, const char *s)
{
    size_t n = strlen(s) + 1; /* include the NUL so a prefix does not match */
    for (unsigned a = im->lo; a + n <= im->hi; a++) {
        size_t i = 0;
        while (i < n && im->set[a + i] && im->data[a + i] == (uint8_t)s[i])
            i++;
        if (i == n)
            return 1;
    }
    return 0;
}
