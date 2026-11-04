#!/usr/bin/env python3
"""
Runs the real M4 image (build/m4.ihx) in ucsim (s51): the power-up config
write, the first frames of the startup animation, the animation run to its
end, then commands 0c, 0f and 00, and the debug block. The script plays the
USB core and the panel as sim_m3.py does.

I2C is stubbed at the entry of i2c_read() and i2c_write(): the script stops
there, records the transfer (a write's bytes are read from XDATA), sets the
status and resumes at a `ret`. Stopping costs a few hundred milliseconds, so
once the first frames are checked, i2c_write's first bytes are patched to
`mov dpl,#0 / ret` and the animation runs to the instruction that ends it;
then the code is restored. tests/test_outputs.c checks the controller
sequence inside i2c_write() and every frame of the animation under gcc.

Usage: python3 -I tests/sim_m4.py build/m4.ihx build/m4
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "m4.rst")


def symbol(name):
    with open(os.path.join(BUILD, "m4.map")) as f:
        for line in f:
            m = re.match(r"\s*(?:\w:)?\s*([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"{name} not in the map")


def first_ret_after(rst, label, opcode="22"):
    seen = False
    with open(rst) as f:
        for line in f:
            if re.search(r"\b" + re.escape(label) + r":", line):
                seen = True
            elif seen:
                m = re.match(r"\s*([0-9A-F]{6}) " + opcode + r"\s", line)
                if m:
                    return int(m.group(1), 16)
    raise SystemExit(f"no {opcode} after {label} in {rst}")


def find_insn(rst, pattern):
    with open(rst) as f:
        for line in f:
            m = re.match(r"\s*([0-9A-F]{6}) [0-9A-F ]+\[\d+\]\s+\d+\s+" + pattern, line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no '{pattern}' in {rst}")


LOOP_TOP = find_call(RST, "usb_poll")
LOOP_END = find_call(RST, "ep1_poll") + 3
RD_ENTRY, WR_ENTRY = symbol("_i2c_read"), symbol("_i2c_write")
I2C_RET = first_ret_after(os.path.join(BUILD, "i2c.rst"), "_i2c_read")
RD_PARM, WR_PARM = symbol("_i2c_read_PARM_2"), symbol("_i2c_write_PARM_2")
ANIM_END = find_insn(os.path.join(BUILD, "outputs.rst"), r"mov\s+_outputs_anim_done,#0x01")

USBCS, EP0BCL, EP1OUTBC, EP1INBC, EP0CS, EP1OUTCS, EP1INCS = 0xE680, 0xE68B, 0xE68D, 0xE68F, 0xE6A0, 0xE6A1, 0xE6A2
USBIRQ, SETUPDAT, EP1OUTBUF, EP1INBUF = 0xE65D, 0xE6B8, 0xE780, 0xE7C0
DPL = 0x82
BUSY, UNTOUCHED = 0x02, 0xEE

IO_BLOCK = bytes(7)  # softkey bit 4 up: the animation runs at step 2
ANIM = [(8, 10, 9, 11), (12, 14, 13, 15), (0, 2, 1, 3), (4, 6, 5, 7), (18, 23), (30, 16, 20, 21), (22, 19),
        (26, 27, 24, 17), (25,), (31, 28, 29)]  # FIRMWARE_NOTES 4.3's table


def frame(phase):
    """The two LED writes of the animation pass at this phase (v8 0x0EA7)."""
    led = [0] * 32
    for i, leds in enumerate(ANIM):
        t = phase - 16 * i
        t = 128 - t if t > 64 else t
        for n in leds:
            led[n] = max(t, 0)
    return [(0x4A, bytes([0x20] + led[:16])), (0x4C, bytes([0x20] + led[16:]))]


writes, reads = [], []
fail_next = {}  # addr8 -> status for the next write to it

sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx


def sfr(a):
    out = cmd(f"dump sfr {a:#x} {a:#x}")
    for line in out.splitlines():
        m = re.match(rf"^{a:#04x}\s+\S+:\s+0b[01]+ 0x([0-9a-f]{{2}})", line) or re.match(rf"^{a:#04x}\s+([0-9a-f]{{2}})\b", line)
        if m:
            return int(m.group(1), 16)
    raise SystemExit(f"cannot read SFR {a:#x}: {out!r}")


def iram(a, n):
    out = cmd(f"dump iram {a:#x} {a + n - 1:#x}")
    vals = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{2})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()):
                vals[int(r.group(1), 16) + i] = int(x, 16)
    return [vals[a + i] for i in range(n)]


def rom(a, n):
    out = cmd(f"dump rom {a:#x} {a + n - 1:#x}")
    vals = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{4})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()):
                vals[int(r.group(1), 16) + i] = int(x, 16)
    return [vals[a + i] for i in range(n)]


def go():
    """Runs to the next stop that is not an I2C stub; returns its address."""
    while True:
        out = cmd("run")
        m = re.search(r"Stop at (?:0x)?([0-9a-fA-F]+)", out)
        pc = int(m.group(1), 16) if m else -1
        if pc not in (RD_ENTRY, WR_ENTRY):
            return pc
        addr8 = sfr(DPL)
        if pc == RD_ENTRY:
            p = iram(RD_PARM, 3)
            buf, n = p[0] | p[1] << 8, p[2]
            reads.append((addr8, n))
            if addr8 == 0x49:
                setx(buf, list(IO_BLOCK[:n]))
            st = 0
        else:
            p = iram(WR_PARM, 3)
            buf, n = p[0] | p[1] << 8, p[2]
            writes.append((addr8, bytes(mem(buf, n)) if n else b""))
            st = fail_next.pop(addr8, 0)
        cmd(f"set memory sfr {DPL:#x} {st:#x}")
        cmd(f"pc {I2C_RET:#x}")


fails = 0
def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


for a in (RD_ENTRY, WR_ENTRY, LOOP_TOP):
    cmd(f"break {a:#x}")
pc = go()  # usb_renumerate, ep1_init, inputs_init (config write, boot read), outputs_init
BOOT_CFG = bytes([0x10] + [0x6E] * 8 + [0x02])
report(pc == LOOP_TOP and writes == [(0x48, BOOT_CFG)] and reads == [(0x49, 7)],
       f"power-up: config to 0x24 ({writes[0][1].hex(' ') if writes else '-'}), then the boot read ({reads})")
setx(USBCS, [0x82])
setx(EP1OUTCS, [BUSY]); setx(EP1INCS, [0])
cmd(f"break {LOOP_END:#x}")
writes.clear()

passes = 0
for name, s in [("SET_CONFIGURATION 1", [0x00, 9, 1, 0, 0, 0, 0, 0]), ("SET_INTERFACE alt 1", [0x01, 11, 1, 0, 0, 0, 0, 0])]:
    setx(EP0CS, [0]); setx(EP0BCL, [UNTOUCHED]); setx(SETUPDAT, s); setx(USBIRQ, [1])
    go()
    cs = mem(EP0CS, 1)[0]
    report((cs & 0x81) == 0x80, f"{name}: EP0CS {cs:02x}")
    setx(USBIRQ, [0])
    go()
    passes += 1
for _ in range(2):  # two more passes with nothing to do
    go(); go()
    passes += 1
want = [w for p in range(passes) for w in frame(2 * p)]
report(writes == want, f"animation: the first {passes} passes send stock's frames (phases 0..{2 * (passes - 1)})")
if writes != want:
    for got, exp in zip(writes, want):
        print("   ", got[0], got[1].hex(' '), "| want", exp[1].hex(' '))

# ---- run the animation to its end at full speed ----
orig = rom(WR_ENTRY, 4)
cmd(f"set memory rom {WR_ENTRY:#x} 0x75 0x82 0x00 0x22")  # mov dpl,#0 / ret
for a in (WR_ENTRY, LOOP_TOP, LOOP_END):
    cmd(f"clear {a:#x}")
cmd(f"break {ANIM_END:#x}")
pc = go()
report(pc == ANIM_END, f"the animation ends (stopped at {pc:#x})")
cmd(f"clear {ANIM_END:#x}")
cmd(f"set memory rom {WR_ENTRY:#x} " + " ".join(f"{b:#x}" for b in orig))
report(rom(WR_ENTRY, 4) == orig, "i2c_write restored")
for a in (WR_ENTRY, LOOP_TOP):
    cmd(f"break {a:#x}")
go()  # to the top of the next pass
cmd(f"break {LOOP_END:#x}")
writes.clear()


def one_pass(pkt=None):
    """One main-loop pass. Returns (OUT re-armed, IN byte count or None, IN buffer)."""
    if pkt is not None:
        setx(EP1OUTBUF, list(pkt)); setx(EP1OUTBC, [len(pkt)]); setx(EP1OUTCS, [0])
    setx(EP1INBUF, [0x55] * 64); setx(EP1INBC, [UNTOUCHED]); setx(EP1INCS, [0])
    go()
    outbc = mem(EP1OUTBC, 1)[0]; inbc = mem(EP1INBC, 1)[0]; inbuf = bytes(mem(EP1INBUF, 64))
    go()
    if pkt is not None and outbc == 0:
        setx(EP1OUTCS, [BUSY]); setx(EP1OUTBC, [UNTOUCHED])
    return outbc == 0, (None if inbc == UNTOUCHED else inbc), inbuf


one_pass()
report(writes == [], f"after the end: no more LED writes ({len(writes)})")

n_cmds = 0
led = bytes(range(1, 33))
ok, inbc, buf = one_pass(bytes([0x0c]) + led)
n_cmds += 1
want = [(0x4A, bytes([0x20]) + led[:16]), (0x4C, bytes([0x20]) + led[16:])]
report(ok and inbc == 1 and buf[0] == 0x0c and not any(buf[1:]) and writes == want,
       f"0c: 20 + LED 0..15 to 0x25, 20 + LED 16..31 to 0x26, reply {inbc} byte")
writes.clear()

cfg = bytes([0x6E] * 8 + [2, 3, 3]) + bytes(21)  # NI's own config block (FIRMWARE_NOTES 5.2)
ok, inbc, buf = one_pass(bytes([0x0f]) + cfg)
n_cmds += 1
want = [(0x48, BOOT_CFG), (0x4E, bytes([0x10, 2, 3, 3]))]
report(ok and inbc == 1 and buf[0] == 0x0f and writes == want,
       f"0f: {' | '.join(w[1].hex(' ') for w in writes)}, reply {inbc} byte")
writes.clear()

fail_next[0x4A] = 2
ok, inbc, buf = one_pass(bytes([0x0c]) + bytes(32))
n_cmds += 1
report(ok and inbc == 1 and [w[0] for w in writes] == [0x4A, 0x4C], "0c with 0x25 NACKing: both writes tried, reply as usual")
writes.clear()

ok, inbc, buf = one_pass(bytes([0x00, 0xA0, 0x04, 0x00, 0x00]))
n_cmds += 1
report(ok and inbc is None and writes == [] and reads == [(0x49, 7)], "00 (raw I2C): no reply, no I2C")

# ---- debug block ----
d = mem(0x3E00, 0x114)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:16]).hex(' '), "| outputs", bytes(d[0xD8:0xE8]).hex(' '))
anim_passes = le16(0xD8)
checks = [
    (bytes(d[:4]) == b"K2M4", "magic K2M4"), (d[0x0F] == 4, "layout version 4"),
    (d[5] == 0x07 and d[6] == 1 and d[7] == 1, "high speed, configured, alt 1"),
    (le16(0x92) == n_cmds, f"EP1 commands {le16(0x92)} (expected {n_cmds})"),
    (anim_passes == 137 and d[0xDD] == 1 and d[0xDC] == 2, f"animation: {anim_passes} passes, done {d[0xDD]}, step {d[0xDC]} (expected 137, 1, 2)"),
    (le16(0xDA) == 274, f"animation phase {le16(0xDA)} (expected 274)"),
    (d[0xDE] == 0, f"power-up config status {d[0xDE]}"),
    # patched passes do not count as writes the stub saw, but the firmware counts them all
    (le16(0xE0) == 1 + 2 * 137 + 6, f"I2C writes {le16(0xE0)} (expected {1 + 2 * 137 + 6})"),
    (d[0xDF] == 1 and d[0xE3] == 0x4A and d[0xE2] == 0, f"write errors {d[0xDF]}, bad {d[0xE3]:02x}, last {d[0xE2]}"),
    ((le16(0xE4), le16(0xE6)) == (2, 1), f"0c/0f handled {le16(0xE4)}/{le16(0xE6)} (expected 2/1)"),
    (bytes(d[0xE8:0x108]) == bytes(32), "last 0c's LED bytes (the all-off one)"),
    (bytes(d[0x108:0x113]) == cfg[:11], "last 0f's config bytes"),
]
for ok, what in checks:
    print(f"{'ok  ' if ok else 'FAIL'} debug block: {what}")
    fails += not ok
sim.close()
print("FAIL" if fails else f"sim m4: power-up write, animation, 0c, 0f and 00 OK, {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
