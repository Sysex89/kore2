/* An FX2 "C2" boot image (what the boot EEPROM holds) into a 16 KB RAM image. Pure: no USB, unit-tested. */
#include "kore2_fx2.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CPUCS 0xE600
#define MAX_RECORDS 1024 /* the KORE 2's v8 has 16; this only stops a runaway */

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

int k2_c2_parse(const uint8_t *ee, size_t len, k2_image *im, k2_c2_info *info, char *err, size_t errlen)
{
    memset(im, 0, sizeof *im);
    im->lo = K2_RAM_SIZE;
    if (len < 8 + 5)
        return fail(err, errlen, "%zu bytes: too short for a boot image", len);
    if (ee[0] != 0xC2)
        return fail(err, errlen, "not a C2 boot image: the first byte is %02x", ee[0]);
    k2_c2_info in = {(uint16_t)(ee[1] | ee[2] << 8), (uint16_t)(ee[3] | ee[4] << 8), (uint16_t)(ee[5] | ee[6] << 8), ee[7],
                     0, 0};
    size_t off = 8;
    for (;;) {
        if (off + 4 > len)
            return fail(err, errlen, "the records run past the end (offset 0x%zx) with no last record", off);
        unsigned n = (unsigned)(ee[off] & 0x7F) << 8 | ee[off + 1], addr = (unsigned)ee[off + 2] << 8 | ee[off + 3];
        int last = ee[off] & 0x80;
        if (off + 4 + n > len)
            return fail(err, errlen, "record %u at offset 0x%zx (%u bytes to 0x%04x) runs past the end", in.records + 1,
                        off, n, addr);
        if (last) {
            if (n != 1 || addr != CPUCS || ee[off + 4] != 0x00)
                return fail(err, errlen, "the last record (offset 0x%zx: %u bytes to 0x%04x) does not write 00 to CPUCS", off,
                            n, addr);
            off += 5;
            break;
        }
        if (!n)
            return fail(err, errlen, "record %u at offset 0x%zx is empty", in.records + 1, off);
        if (addr + n > K2_RAM_SIZE)
            return fail(err, errlen, "record %u at offset 0x%zx loads %u bytes to 0x%04x, outside the 16 KB of RAM",
                        in.records + 1, off, n, addr);
        if (++in.records > MAX_RECORDS)
            return fail(err, errlen, "more than %d records", MAX_RECORDS);
        for (unsigned i = 0; i < n; i++) {
            if (im->set[addr + i])
                return fail(err, errlen, "record %u at offset 0x%zx loads 0x%04x a second time", in.records, off, addr + i);
            im->data[addr + i] = ee[off + 4 + i];
            im->set[addr + i] = 1;
        }
        im->bytes += n;
        if (addr < im->lo)
            im->lo = addr;
        if (addr + n > im->hi)
            im->hi = addr + n;
        off += 4 + n;
    }
    if (!im->bytes)
        return fail(err, errlen, "the image has no data records");
    in.end = (unsigned)off;
    if (info)
        *info = in;
    return 0;
}
