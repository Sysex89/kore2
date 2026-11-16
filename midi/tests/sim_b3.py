#!/usr/bin/env python3
"""
Runs the real B3 image (build/b3.ihx) in SDCC's 8051 simulator, ucsim (s51),
as sim_b2.py runs B2: tests/usbsim.py plays the USB core, the script the
panel, and I2C is stubbed at the entries of i2c_read() and i2c_write()
(ucsim has no I2C controller): a read gets its block, a write is logged with
its bytes, and both return 0 at a `ret`. tests/test_leds.c checks the write's
controller sequence under gcc.

What this adds to the gcc tests: SDCC's code for the LEDs, above all the
animation's signed 16-bit arithmetic and the time the passes take.

  1. the start: the touch config is the first transfer, before the boot read;
  2. NI's startup sweep, pass by pass, against M4's arithmetic, and its end;
  3. a held button lights its LED, and goes dark after the debounce;
  4. the host's CCs: Play's LED, a ring at half, all 32 in one packet (two
     writes), and the time of that pass;
  5. the debug block, layout 4.

Time: as in sim_b2.py, N clocks here are N / 72 microseconds on the unit.
The stubbed writes take no time here; on the unit a 17-byte write at
100 kHz adds about 1.6 ms [computed].

Usage: python3 -I tests/sim_b3.py build/b3.ihx build/b3/b3.rst
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # -I leaves the script's directory off the path
from usbsim import Device, Report, EP2CS, EP6CS, EMPTY, USBCS  # noqa: E402

IHX, RST = sys.argv[1], sys.argv[2]
BUILD = os.path.dirname(RST)


def symbol(name):
    with open(os.path.join(BUILD, "b3.map")) as f:
        for line in f:
            m = re.search(r"\b([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no {name} in the map")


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


I2C_RD, I2C_WR = symbol("_i2c_read"), symbol("_i2c_write")
RD_RET = first_ret_after(os.path.join(BUILD, "i2c.rst"), "_i2c_read")
WR_RET = first_ret_after(os.path.join(BUILD, "i2c.rst"), "_i2c_write")
RD_BUF, RD_LEN = symbol("_i2c_read_PARM_2"), symbol("_i2c_read_PARM_3")
WR_BUF, WR_LEN = symbol("_i2c_write_PARM_2"), symbol("_i2c_write_PARM_3")
ISR_END = first_ret_after(os.path.join(BUILD, "panel.rst"), "_panel_isr0", "32")
TCON, IOA, IOC, DPL = 0x88, 0x80, 0xA0, 0x82
DBG = 0x3E00
A_IO = 0x49
W_CFG, W_LO, W_HI = 0x48, 0x4A, 0x4C

dev = Device(IHX, RST)
cmd, mem, setx = dev.cmd, dev.mem, dev.setx
report = Report()

blocks = {0x47: bytes(16), A_IO: bytes(7), 0x4F: bytes(9)}
log = []            # ("r", addr8, n) or ("w", addr8, bytes)
leds = [None] * 32  # what the LED PSoCs hold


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


def clocks():
    m = re.search(r"Total time since last reset=.*\((\d+) clks\)", cmd("state"))
    if not m:
        raise SystemExit("no clock count in ucsim's state")
    return int(m.group(1))


def stub(name):
    addr8 = sfr(DPL)
    if name == "rd":
        p = iram(RD_BUF, 2)
        buf, n = p[0] | p[1] << 8, iram(RD_LEN, 1)[0]
        log.append(("r", addr8, n))
        data = blocks.get(addr8, b"")[:n]
        if data:
            setx(buf, list(data))
        set_sfr(DPL, 0 if data else 2)
        cmd(f"pc {RD_RET:#x}")
    else:
        p = iram(WR_BUF, 2)
        buf, n = p[0] | p[1] << 8, iram(WR_LEN, 1)[0]
        data = bytes(mem(buf, n)) if n else b""
        log.append(("w", addr8, data))
        if addr8 in (W_LO, W_HI) and n == 17 and data[0] == 0x20:
            o = 0 if addr8 == W_LO else 16
            leds[o:o + 16] = list(data[1:])
        set_sfr(DPL, 0)
        cmd(f"pc {WR_RET:#x}")


def run(*names):
    while True:
        name = dev.run_until("rd", "wr", *names)
        if name not in ("rd", "wr"):
            return name
        stub(name)


def one_pass():
    run("loop_end")


def irq_io():
    set_sfr(IOC, 0x08)
    set_sfr(TCON, sfr(TCON) | 0x02)
    run("isr0")
    cmd("step")


def setup(pkt):
    """dev.setup(), with the pass run through run(), so the I2C stubs serve it."""
    from usbsim import EP0CS, EP0BCL, SETUPDAT, USBIRQ, EP0BUF, UNTOUCHED
    setx(EP0CS, [0])
    setx(EP0BCL, [UNTOUCHED])
    setx(SETUPDAT, pkt)
    setx(USBIRQ, [1])
    dev.loop_end_break(True)
    run("loop_end")
    setx(USBIRQ, [0])
    cs, bcl = mem(EP0CS, 1)[0], mem(EP0BCL, 1)[0]
    sent = 0 if bcl == UNTOUCHED else bcl
    return (cs & 0x81) == 0x80, bytes(mem(EP0BUF, sent)) if sent else b""


def writes_since(i):
    return [e for e in log[i:] if e[0] == "w"]


dev.stop(I2C_RD, "rd")
dev.stop(I2C_WR, "wr")
dev.stop(ISR_END, "isr0")
set_sfr(IOA, 0x03)

# ---- 1. the start ----
dev.stop(dev.loop_top, "loop_top")
while run("rearm", "loop_top") != "loop_top":
    pass
cmd(f"clear {dev.loop_top:#x}")
setx(USBCS, [0x82])
setx(EP2CS, [EMPTY])
setx(EP6CS, [0])
dev.auto_take = True
report(len(log) == 3 and log[0] == ("w", W_CFG, bytes([0x10] + [0x6E] * 8 + [0x02])) and log[1] == ("r", A_IO, 7) and log[2] == ("r", 0x47, 16),
       f"the start: the touch config, then the IO block and the encoder block ({[(e[0], hex(e[1])) for e in log]})")
ok, d = setup([0x80, 6, 0, 1, 0, 0, 64, 0])
report(ok and d[12:14] == bytes([0x03, 0xB0]), f"bcdDevice {d[13]:02x}{d[12]:02x}")
ok, _ = setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok, "SET_CONFIGURATION 1")

# ---- 2. the sweep ----
STEPS = [(8, 10, 9, 11), (12, 14, 13, 15), (0, 2, 1, 3), (4, 6, 5, 7), (None, None, 18, 23),
         (30, 16, 20, 21), (None, None, 22, 19), (26, 27, 24, 17), (25, None, None, None), (31, 28, 29, None)]


def ref(phase, i):
    t = phase - 16 * i
    if t > 64:
        t = 128 - t
    return max(t, 0)


passes = sum(1 for e in log if e[0] == "w" and e[1] == W_HI)  # the setup passes drew frames too
bad, shape, longest = 0, 0, 0
while not mem(DBG + 0xD8, 1)[0] & 1 and passes < 400:
    i0, c0 = len(log), clocks()
    one_pass()
    longest = max(longest, clocks() - c0)
    w = writes_since(i0)
    if [(e[1], len(e[2])) for e in w] != [(W_LO, 17), (W_HI, 17)]:
        shape += 1
    phase = passes * 2  # the phase this pass drew
    for i, s in enumerate(STEPS):
        for led in s:
            if led is not None and leds[led] != ref(phase, i):
                bad += 1
    passes += 1
report(passes == 137, f"the sweep took {passes} passes (137 on the unit under M4)")
report(bad == 0 and shape == 0, f"every frame as M4's arithmetic: {bad} wrong LEDs, {shape} passes not two writes")
report(longest / 72 < 1500, f"a sweep pass at most {longest / 72:.0f} us here, plus two 17-byte writes (about 3.2 ms) on the unit")
i0 = len(log)
one_pass()
w = writes_since(i0)
report(len(w) == 1 and w[0][1] == W_HI and leds == [63 if i in (25, 30) else 0 for i in range(32)],
       "after it: one write, the wheel's LED and the backlight lit")

# ---- 3. a held button ----
blocks[A_IO] = bytes([0, 0x40, 0, 0, 0, 0, 0])  # Play
irq_io()
one_pass()
report(leds[21] == 63, f"Play held: its LED at {leds[21]}")
blocks[A_IO] = bytes(7)
irq_io()
n = 0
while leds[21] and n < 3000:
    one_pass()
    n += 1
report(leds[21] == 0 and n > 20, f"Play let go: dark {n} passes later (the debounce)")
dev.host_take()
dev.in_got.clear()

# ---- 4. the host ----
dev.host_send(bytes.fromhex("0B B0 56 7F 0B B0 10 40"))  # CC 86 127 (Play), CC 16 64 (knob 1's ring)
one_pass()
one_pass()
report(leds[21] == 63 and leds[10] == 32, f"from the host: Play's LED {leds[21]}, knob 1's ring {leds[10]}")
blocks[A_IO] = bytes([0, 0x40, 0, 0, 0, 0, 0])
irq_io()
one_pass()
blocks[A_IO] = bytes(7)
irq_io()
for _ in range(200):
    one_pass()
report(leds[21] == 63, f"Play pressed and let go under the host: {leds[21]}")
pkt = b"".join(bytes([0x0B, 0xB0, cc, 80]) for cc in
               (104, 22, 18, 108, 105, 23, 19, 109, 102, 20, 16, 106, 103, 21, 17, 107,
                116, 88, 118, 87, 117, 86, 119, 85, 114, 15, 110, 112, 113, 115, 89, 111))
dev.host_send(pkt)
i0, c0 = len(log), clocks()
one_pass()
took = clocks() - c0
one_pass()
w = writes_since(i0)
report(leds == [40] * 32 and len(w) == 2, f"32 LEDs in one packet: {len(w)} writes, all at 40: {leds == [40] * 32}")
report(took / 72 < 4000, f"the pass that took the 32 CCs: {took / 72:.0f} us here, plus one write on the unit")

# ---- 5. the debug block ----
dbg = bytes(mem(DBG, 0x100))
u16 = lambda o: dbg[o] | dbg[o + 1] << 8  # noqa: E731
report(dbg[:4] == b"K2B3" and dbg[4] == 4, f"debug block: {dbg[:4]!r}, layout {dbg[4]}")
nw = sum(1 for e in log if e[0] == "w")
report(u16(0xD0) == nw and dbg[0xD2] == 0 and dbg[0xD5] == 0 and u16(0xD6) == 137 and dbg[0xD8] == 0x01,
       f"LEDs: {u16(0xD0)} writes ({nw} seen), {dbg[0xD2]} failed, config {dbg[0xD5]}, sweep {u16(0xD6)}, flags {dbg[0xD8]:02x}")
report(u16(0xDA) == 34 and dbg[0xDC:0xE0] == b"\xff" * 4 and list(dbg[0xE0:0x100]) == leds,
       f"from the host {u16(0xDA)}, owned {dbg[0xDC:0xE0].hex()}, the LEDs as written")

dev.close()
print(f"sim_b3: {report.fails} failed")
sys.exit(1 if report.fails else 0)
