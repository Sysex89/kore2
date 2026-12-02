#!/usr/bin/env python3
"""
Runs the real EE image (build/eedump.ihx) in ucsim (s51). ucsim has no I2C
controller, so both I2C entry points are stubbed, as sim_m3.py stubs
i2c_read(): the script stops at the function's entry, plays the EEPROM (a
24C64 at 0x51 holding a C2 image; every other address NACKs), writes the
bytes into the buffer the firmware asked for, sets the return value and
resumes at the function's `ret`. tests/test_eedump.c checks the controller
sequence inside the two functions under gcc.

What this adds to the gcc test: SDCC's code for the dump loop, the address
arithmetic into the 8 KB buffer, the status block as the bench will read it,
and the sum over XDATA.

Usage: python3 -I tests/sim_eedump.py build/eedump.ihx build/eedump
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ucsim import Sim, find_call

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "eedump.rst")


def symbol(name):
    with open(os.path.join(BUILD, "eedump.map")) as f:
        for line in f:
            m = re.match(r"\s*(?:\w:)?\s*([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"{name} not in the map")


def first_ret_after(rst, label):
    seen = False
    with open(rst) as f:
        for line in f:
            if re.search(r"\b" + re.escape(label) + r":", line):
                seen = True
            elif seen:
                m = re.match(r"\s*([0-9A-F]{6}) 22\s", line)
                if m:
                    return int(m.group(1), 16)
    raise SystemExit(f"no ret after {label} in {rst}")


I2C_RST = os.path.join(BUILD, "i2c.rst")
READ_ENTRY, READ_RET = symbol("_i2c_read"), first_ret_after(I2C_RST, "_i2c_read")
READ_BUF = symbol("_i2c_read_PARM_2")  # buf (2 bytes), then len
AT_ENTRY, AT_RET = symbol("_i2c_read_at"), first_ret_after(I2C_RST, "_i2c_read_at")
AT_ABYTES, AT_ADDR, AT_BUF, AT_LEN = (symbol("_i2c_read_at_PARM_%d" % i) for i in (2, 3, 4, 5))
DONE = find_call(RST, "eedump_run") + 3  # back in main: the idle loop
STATUS, BUF_ADDR, BUF_LEN = 0x3E00, 0x1800, 0x2000
DPL = 0x82

# the part: a 24C64 at 0x51 with a C2 image, 0xFF after it
eeprom = bytearray([0xFF] * 0x2000)
eeprom[0:8] = bytes([0xC2, 0xCC, 0x17, 0x12, 0x47, 0x08, 0x00, 0x00])
off = 8
for ln, addr in ((0x0900, 0x0000), (0x0040, 0x1400)):
    eeprom[off:off + 4] = bytes([ln >> 8, ln & 0xFF, addr >> 8, addr & 0xFF])
    off += 4
    for i in range(ln):
        eeprom[off + i] = (0x33 + i * 5) & 0xFF
    off += ln
eeprom[off:off + 5] = bytes([0x80, 0x01, 0xE6, 0x00, 0x00])

sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx
calls = []


def sfr(a):
    out = cmd(f"dump sfr {a:#x} {a:#x}")
    for line in out.splitlines():
        m = re.match(rf"^{a:#04x}\s+\S+:\s+0b[01]+ 0x([0-9a-f]{{2}})", line) or re.match(rf"^{a:#04x}\s+([0-9a-f]{{2}})\b", line)
        if m:
            return int(m.group(1), 16)
    raise SystemExit(f"cannot read SFR {a:#x}: {out!r}")


def set_sfr(a, v):
    cmd(f"set memory sfr {a:#x} {v:#x}")


def iram(a, n):
    out = cmd(f"dump iram {a:#x} {a + n - 1:#x}")
    vals = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{2})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()):
                vals[int(r.group(1), 16) + i] = int(x, 16)
    return [vals[a + i] for i in range(n)]


def serve(addr7, abytes, addr, buf, n):
    """The part's answer: 0 with the bytes, or 2 (NACK)."""
    if addr7 != 0x51:
        return 2
    data = bytes(eeprom[(addr + i) & 0x1FFF] for i in range(n))
    for i in range(0, n, 32):
        setx(buf + i, list(data[i:i + 32]))
    return 0


def go():
    while True:
        out = cmd("run")
        m = re.search(r"Stop at (?:0x)?([0-9a-fA-F]+)", out)
        pc = int(m.group(1), 16) if m else -1
        if pc == READ_ENTRY:  # i2c_read(addr8 in DPL, buf, len): the probes
            addr8 = sfr(DPL)
            p = iram(READ_BUF, 3)
            buf, n = p[0] | p[1] << 8, p[2]
            calls.append(("read", addr8 >> 1, n))
            set_sfr(DPL, serve(addr8 >> 1, 0, 0, buf, n) if n == 1 else 2)
            cmd(f"pc {READ_RET:#x}")
        elif pc == AT_ENTRY:  # i2c_read_at(addr7 in DPL, abytes, addr, buf, len)
            addr7 = sfr(DPL)
            abytes = iram(AT_ABYTES, 1)[0]
            a = iram(AT_ADDR, 2)
            addr = a[0] | a[1] << 8
            b = iram(AT_BUF, 2)
            buf = b[0] | b[1] << 8
            n = iram(AT_LEN, 1)[0]
            calls.append(("at", addr7, abytes, addr, buf, n))
            set_sfr(DPL, serve(addr7, abytes, addr, buf, n))
            cmd(f"pc {AT_RET:#x}")
        else:
            return pc


fails = 0
def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


cmd(f"break {READ_ENTRY:#x}")
cmd(f"break {AT_ENTRY:#x}")
cmd(f"break {DONE:#x}")
setx(0xE67A, [0x00])  # I2CTL: plain XDATA here, so give it the FX2's reset value
pc = go()
report(pc == DONE, f"eedump_run returned to main (stopped at {pc:#x})")

probes = [c for c in calls if c[0] == "read"]
ats = [c for c in calls if c[0] == "at"]
report([c[1] for c in probes] == list(range(0x50, 0x58)) and all(c[2] == 1 for c in probes),
       f"probes: one 1-byte read of each of 0x50..0x57 ({len(probes)})")
report(len(ats) == 65 and all(c[1] == 0x51 and c[2] == 2 for c in ats), f"{len(ats)} addressed reads, all 0x51 with 2 address bytes")
report([(c[3], c[4], c[5]) for c in ats[:64]] == [(o, BUF_ADDR + o, 128) for o in range(0, BUF_LEN, 128)],
       "64 chunks of 128 bytes, EEPROM offset = buffer offset")
report(ats[64][3:] == (0x2000, STATUS + 0x14, 32), f"the size probe: 32 bytes at 0x2000 into the status block ({ats[64][3:]})")

st = mem(STATUS, 0x38)
magic = bytes(st[0:4])
report(magic == b"K2EE" and st[4] == 1 and st[5] == 1, f"status: magic {magic!r} version {st[4]} boots {st[5]}")
report(st[6] == 3, f"state {st[6]} (3 = done)")
report(st[7] == 0x51 and st[8] == 0x02 and st[9] == 2, f"chip {st[7]:02x} ack map {st[8]:02x} address bytes {st[9]}")
done = st[0x0A] | st[0x0B] << 8
errors = st[0x0C] | st[0x0D] << 8
report(done == BUF_LEN and errors == 0 and st[0x0E] == 0, f"done {done:#x} errors {errors} last {st[0x0E]}")
report(st[0x0F] == 1 and bytes(st[0x14:0x34]) == bytes(eeprom[0:32]), f"wrap {st[0x0F]} (1 = same bytes at 0x2000)")
total = sum(eeprom) & 0xFFFF
got = st[0x10] | st[0x11] << 8
report(got == total, f"sum {got:04x} (wanted {total:04x})")
report(st[0x12] == 0 and st[0x13] == 1, f"i2ctl {st[0x12]:02x} retries_max {st[0x13]}")
report((st[0x34] | st[0x35] << 8) == BUF_ADDR and (st[0x36] | st[0x37] << 8) == BUF_LEN, "buffer address and length recorded")

buf = bytes(mem(BUF_ADDR, BUF_LEN))
first_diff = next((i for i in range(BUF_LEN) if buf[i] != eeprom[i]), None)
report(first_diff is None, f"buffer = the part's 8 KB" + ("" if first_diff is None else f" (differs at {first_diff:#x})"))

sim.close()
print(f"sim_eedump: {'all ok' if not fails else f'{fails} FAILED'}")
sys.exit(1 if fails else 0)
