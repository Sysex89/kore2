#!/usr/bin/env python3
"""Path B's size check: would a fw-B image fit in the boot EEPROM U101?

U101 is a 24C64: 8,192 bytes. Under the design of docs/FIRMWARE_NOTES.md
10.25 it would hold two things:

  the starter       a C2 boot image, the only part the FX2's boot ROM loads:
                    it reads the main firmware over I2C, checks it, unpacks it
                    into RAM and starts it, or enters safe mode. Not written
                    yet; budgeted at STARTER bytes, its C2 header and records
                    included (10.25 estimates about 0.5 KB).
  the main firmware a header of MAIN_HEADER bytes (length, checksum,
                    version), then the image compressed.

So the main firmware gets ROOM bytes, compressed.

The compression here is an estimate, not the format: greedy LZSS with a 2 KB
window and matches of 3 to 18 bytes, a flag bit per item, 8 bits a literal
and 15 a match. A decoder for that is about a hundred bytes of 8051 code. The
starter's real format is still to choose; a stronger one leaves more room.

Usage: python3 -I stored/budget.py STORED.ihx [OTHER.ihx ...]
Prints one line per image. The exit status is 1 when the first image does
not fit; the others are printed for comparison.
"""
import sys

EEPROM = 8192
STARTER = 512
MAIN_HEADER = 8
ROOM = EEPROM - STARTER - MAIN_HEADER

WINDOW, MIN_MATCH, MAX_MATCH = 2048, 3, 18


def ihx_bytes(path):
    """The bytes an Intel HEX file loads, as one run from its lowest to its
    highest address (a gap would be stored as filler)."""
    mem = {}
    with open(path) as f:
        for n, line in enumerate(f, 1):
            line = line.strip()
            if not line:
                continue
            if not line.startswith(':'):
                sys.exit(f"{path}:{n}: not an Intel HEX line")
            rec = bytes.fromhex(line[1:])
            if sum(rec) & 0xFF:
                sys.exit(f"{path}:{n}: bad checksum")
            count, addr, kind = rec[0], rec[1] << 8 | rec[2], rec[3]
            if kind == 0:
                for i in range(count):
                    mem[addr + i] = rec[4 + i]
            elif kind == 1:
                break
    if not mem:
        sys.exit(f"{path}: no data")
    lo, hi = min(mem), max(mem) + 1
    return bytes(mem.get(a, 0xFF) for a in range(lo, hi)), len(mem)


def lzss_size(data):
    """Bytes of the greedy LZSS estimate above."""
    heads = {}  # 3-byte prefix -> positions, newest last
    bits = i = 0
    n = len(data)
    while i < n:
        best = 0
        key = data[i:i + MIN_MATCH]
        if len(key) == MIN_MATCH:
            for j in reversed(heads.get(key, ())):
                if i - j > WINDOW:
                    break
                k = MIN_MATCH
                while k < MAX_MATCH and i + k < n and data[j + k] == data[i + k]:
                    k += 1
                if k > best:
                    best = k
                    if k == MAX_MATCH:
                        break
        step = best if best >= MIN_MATCH else 1
        bits += 16 if best >= MIN_MATCH else 9
        for p in range(i, min(i + step, n - MIN_MATCH + 1)):
            heads.setdefault(data[p:p + MIN_MATCH], []).append(p)
        i += step
    return (bits + 7) // 8


def main(paths):
    if not paths:
        sys.exit(__doc__)
    print(f"U101 {EEPROM:,} bytes: starter {STARTER} (estimate), main header {MAIN_HEADER}, "
          f"so {ROOM:,} for the main firmware, compressed")
    status = 0
    for k, path in enumerate(paths):
        run, loaded = ihx_bytes(path)
        packed = lzss_size(run)
        left = ROOM - packed
        verdict = f"fits, {left:,} to spare" if left >= 0 else f"over by {-left:,}"
        print(f"  {path}: {loaded:,} bytes of code, LZSS estimate {packed:,}: {verdict}")
        if k == 0 and left < 0:
            status = 1
    return status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
