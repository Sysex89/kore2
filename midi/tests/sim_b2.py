#!/usr/bin/env python3
"""
Runs the real B2 image (build/b2.ihx) in SDCC's 8051 simulator, ucsim (s51),
as a USB-MIDI host (tests/usbsim.py plays the USB core) with the script
playing the panel, as fw/tests/sim_m3.py does for fw-A:

  - an interrupt is raised by setting IE0 or IE1 in TCON, as the pin's
    falling edge would; PC3 (IOC bit 3) says which block INT0 means;
  - I2C is stubbed at the entry of i2c_read(): ucsim has no I2C controller,
    so the script stops there, writes the block for the requested address
    into the buffer, returns 0 and resumes at a `ret`. tests/test_panel.c
    checks the controller sequence inside i2c_read() under gcc. One read is
    let through to the real code against a controller that never answers, to
    see SDCC's bounded wait give up.

What this adds to the gcc tests: SDCC's code for all of it (the 32-bit knob
arithmetic above all), the interrupt vectors in the image, the ISRs entered
by the 8051 core, timer 0 as the debounce clock, and the time a main-loop
pass takes.

  1. the vectors, and stock's port and interrupt setup with the boot read;
  2. a button: CC 127 at once, CC 0 after the debounce;
  3. a touch and the wheel;
  4. the encoder blocks of captures/knob1.txt: the relative CCs add up to
     what the reference model (analysis/knob_model.py) decodes, and the
     longest pass is timed;
  5. the rear jacks;
  6. a dead I2C bus: the read gives up, is counted, and the loop goes on;
  7. the host's events to Controls are dropped, and the debug block.

Time: ucsim's 8052 takes 12 clocks per machine cycle and the FX2 4, so a
span of N clocks here is N / 72 microseconds on the unit at 24 MHz. Timer 0
counts once per machine cycle here and once per three on the unit, so here
the 20 ms debounce is over three times sooner against the code.

Usage: python3 -I tests/sim_b2.py build/b2.ihx build/b2/b2.rst
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # -I leaves the script's directory off the path
sys.path.insert(0, os.path.join(HERE, "..", "..", "analysis"))
from usbsim import Device, Report, EP2CS, EP6CS, EMPTY, USBCS  # noqa: E402
import knob_model  # noqa: E402

IHX, RST = sys.argv[1], sys.argv[2]
BUILD = os.path.dirname(RST)
CAPTURES = os.path.join(HERE, "..", "..", "captures")


def symbol(name):
    with open(os.path.join(BUILD, "b2.map")) as f:
        for line in f:
            m = re.search(r"\b([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no {name} in the map")


def first_ret_after(rst, label, opcode="22"):
    """Address of the first ret (22) or reti (32) after label in an .rst listing."""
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


I2C_ENTRY = symbol("_i2c_read")
I2C_RET = first_ret_after(os.path.join(BUILD, "i2c.rst"), "_i2c_read")
PARM_BUF, PARM_LEN = symbol("_i2c_read_PARM_2"), symbol("_i2c_read_PARM_3")
ISR_END = {0: first_ret_after(os.path.join(BUILD, "panel.rst"), "_panel_isr0", "32"),
           1: first_ret_after(os.path.join(BUILD, "panel.rst"), "_panel_isr1", "32")}
TCON, IOA, IOC, IOE, IE, DPL, TL0, TH0, TMOD = 0x88, 0x80, 0xA0, 0xB1, 0xA8, 0x82, 0x8A, 0x8C, 0x89
DBG = 0x3E00
A_ERP, A_IO, A_ANALOG = 0x47, 0x49, 0x4F

dev = Device(IHX, RST)
cmd, mem, setx = dev.cmd, dev.mem, dev.setx
report = Report()


def capture_blocks(name, limit):
    out = []
    with open(os.path.join(CAPTURES, name)) as f:
        for line in f:
            p = line.split()
            if len(p) >= 18 and p[0].isdigit() and p[1] == "02":
                out.append(bytes(int(x, 16) for x in p[2:18]))
                if len(out) == limit:
                    break
    return out


N_BLOCKS = int(os.environ.get("SIM_B2_BLOCKS", "80"))  # fewer for a quick look at the timing
PAIRS = [(7, 5), (12, 14), (15, 13), (0, 2), (3, 1), (8, 10), (11, 9), (4, 6)]


caps = capture_blocks("knob1.txt", N_BLOCKS)
# the panel: what each PSoC returns, by 8-bit read address; the encoder PSoC
# holds knob1.txt's first block from the start (the firmware reads it there)
blocks = {A_ERP: caps[0], A_IO: bytes(7), A_ANALOG: bytes(9)}
reads = []       # (address, length, IOE) of each stubbed read
real_i2c = False  # let the next read through to the real code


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


def rom(a, n):
    out = cmd(f"dump rom {a:#x} {a + n - 1:#x}")
    vals = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{4})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()):
                vals[int(r.group(1), 16) + i] = int(x, 16)
    return [vals[a + i] for i in range(n)]


def clocks():
    m = re.search(r"Total time since last reset=.*\((\d+) clks\)", cmd("state"))
    if not m:
        raise SystemExit("no clock count in ucsim's state")
    return int(m.group(1))


def le16(a):
    b = mem(a, 2)
    return b[0] | b[1] << 8


def i2c_stub():
    """At the entry of i2c_read(): serve the block and return as the code would."""
    global real_i2c
    if real_i2c:
        real_i2c = False
        cmd("step")  # off the breakpoint, into the real code
        return
    addr8 = sfr(DPL)
    p = iram(PARM_BUF, 3)
    buf, n = p[0] | p[1] << 8, p[2]
    reads.append((addr8, n, sfr(IOE)))
    data = blocks.get(addr8, b"")[:n]
    if data:
        setx(buf, list(data))
    set_sfr(DPL, 0 if addr8 in blocks else 2)  # 0 ok, 2 NACK
    cmd(f"pc {I2C_RET:#x}")


def run(*names):
    """dev.run_until, serving every I2C read on the way."""
    while True:
        name = dev.run_until("i2c", *names)
        if name != "i2c":
            return name
        i2c_stub()


def one_pass():
    run("loop_end")


def irq(which, pc3=None):
    """Raises INT0 or INT1 as the pin's edge would and runs the handler to its reti."""
    if pc3 is not None:
        set_sfr(IOC, 0x08 if pc3 else 0x00)
    set_sfr(TCON, sfr(TCON) | (0x02 if which == 0 else 0x08))
    name = run(f"isr{which}")
    cmd("step")  # the reti: back where the interrupt hit
    return name


def events():
    """The events of the IN packets since the last call, as 4-byte tuples."""
    data = b"".join(dev.in_got)
    dev.in_got.clear()
    dev.host_take()
    return [tuple(data[i:i + 4]) for i in range(0, len(data), 4)]


# ---- 1. vectors and the start ----
for vec, name in ((0x03, "_panel_isr0"), (0x13, "_panel_isr1"), (0x23, "_din_isr")):
    v = rom(vec, 3)
    a = symbol(name)
    report(v == [0x02, a >> 8, a & 0xFF], f"vector {vec:#04x} jumps to {name[1:]} ({bytes(v).hex(' ')})")

dev.stop(I2C_ENTRY, "i2c")
dev.stop(ISR_END[0], "isr0")
dev.stop(ISR_END[1], "isr1")
set_sfr(IOA, 0x03)  # both interrupt pins high: nothing waiting
blocks[A_IO] = bytes([0, 0, 0, 0, 0x80, 0, 0])  # the wheel's counter is not 0 at the start
dev.stop(dev.loop_top, "loop_top")
while run("rearm", "loop_top") != "loop_top":  # usb_renumerate (1.5 s on the simulated timer 0), usb_ep_init's re-arms, the inits
    pass
cmd(f"clear {dev.loop_top:#x}")
setx(USBCS, [0x82])
setx(EP2CS, [EMPTY])
setx(EP6CS, [0])
dev.auto_take = True
report([r[:2] for r in reads] == [(A_IO, 7), (A_ERP, 16)],
       f"the start: one read of the IO block and one of the encoder block before the loop ({[(hex(a), n) for a, n, _ in reads]})")
oe = [sfr(a) for a in (0xB2, 0xB3, 0xB4, 0xB5, 0xB6)]
report(oe == [0x08, 0xFF, 0xF7, 0xFF, 0xFF], f"port directions OEA..OEE {bytes(oe).hex(' ')} (stock: 08 ff f7 ff ff)")
ie, tcon, tmod = sfr(IE), sfr(TCON), sfr(TMOD)
report(ie == 0x95 and tcon & 0x15 == 0x15 and tmod & 0x0F == 0x01,
       f"IE {ie:02x} (EA, ES0, EX1, EX0), TCON {tcon:02x} (TR0, IT1, IT0), TMOD {tmod:02x} (timer 0, 16 bits)")
report(mem(0xE670, 1)[0] & 0x03 == 0x03, "PORTACFG: PA0 and PA1 are INT0# and INT1#")

ok, d = dev.setup([0x80, 6, 0, 1, 0, 0, 64, 0])
report(ok and d[12:14] == bytes([0x02, 0xB0]), f"bcdDevice {d[13]:02x}{d[12]:02x}")
ok, _ = dev.setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok, "SET_CONFIGURATION 1")
one_pass()
report(events() == [], "at rest: nothing sent")

# ---- 2. a button ----
blocks[A_IO] = bytes([0, 0, 0x08, 0, 0x80, 0, 0])  # S1
irq(0, pc3=1)
e = sfr(IOE)
report(e & 0x80, f"INT0 with PC3 high: PE7 raised (IOE {e:02x})")
one_pass()
ev = events()
report(ev == [(0x0B, 0xB0, 102, 127)], f"S1 pressed: {ev}")
report(reads[-1][0] == A_IO and reads[-1][2] & 0x80 and not sfr(IOE) & 0x80, "PE7 high while the IO block is read, low after")
blocks[A_IO] = bytes([0, 0, 0, 0, 0x80, 0, 0])
irq(0, pc3=1)
one_pass()
t0 = sfr(TH0)
ev, passes = events(), 0
report(ev == [], f"S1 released: nothing in that pass ({ev})")
while not ev and passes < 3000:
    one_pass()
    passes += 1
    ev = events()
waited = (sfr(TH0) - t0) & 0xFF
report(ev == [(0x0B, 0xB0, 102, 0)] and passes > 20, f"the release came {passes} passes later: {ev}")
report(156 <= waited <= 170, f"after {waited} steps of TH0 (20 ms is 156)")

# ---- 3. a touch, the wheel ----
blocks[A_IO] = bytes([0, 0, 0, 0x40, 0x7F, 0, 0])  # knob 1 touched, the wheel one click right
irq(0, pc3=1)
one_pass()
ev = events()
report(ev == [(0x0B, 0xB0, 24, 127), (0x0B, 0xB0, 15, 65)], f"knob 1 touched and the wheel one click right: {ev}")
blocks[A_IO] = bytes([0, 0, 0, 0, 0x82, 0, 0])
irq(0, pc3=1)
one_pass()
ev = events()
report(ev == [(0x0B, 0xB0, 24, 0), (0x0B, 0xB0, 15, 61)], f"released, and three clicks left: {ev}")


# ---- 4. knob 1's capture ----


class RefKnob:
    """libkore2's k2_knob_update on analysis/knob_model.py's filter and decode."""

    def __init__(self):
        self.f = knob_model.Filter()
        self.have, self.last, self.turns, self.ref = False, 0.0, 0, 0.0

    def update(self, a, b):
        if not self.f.check(a, b):
            a, b = self.f.aa, self.f.ab
        pos = knob_model.decode(a, b)
        if not self.have:
            self.have, self.last, self.ref = True, pos, pos
            return 0
        d = pos - self.last
        if d > 0.5:
            self.turns -= 1
        elif d < -0.5:
            self.turns += 1
        self.last = pos
        x = (self.turns + pos - self.ref) * 400
        steps = int(abs(x) + 0.5) * (1 if x >= 0 else -1)
        steps = max(-200, min(200, steps))
        self.ref += steps / 400
        return -steps


ref = [RefKnob() for _ in range(8)]
for k, (ia, ib) in enumerate(PAIRS):  # the read at the start: every knob's first sample
    ref[k].update(caps[0][ia], caps[0][ib])
want, have, n_cc = [0] * 8, [0] * 8, 0
took = []  # clocks of the pass that handled each block
bad = []
for blk in caps:
    blocks[A_ERP] = blk
    irq(1)
    c0 = clocks()
    one_pass()
    took.append(clocks() - c0)
    one_pass()  # anything over a pass's share
    for k, (ia, ib) in enumerate(PAIRS):
        want[k] += ref[k].update(blk[ia], blk[ib])
    for e in events():
        if e[0] == 0x0B and e[1] == 0xB0 and 16 <= e[2] < 24 and e[3] != 64:
            have[e[2] - 16] += e[3] - 64
            n_cc += 1
        else:
            bad.append(e)
report(len(caps) == N_BLOCKS and not bad, f"{len(caps)} encoder blocks of knob1.txt gave {n_cc} relative CCs and nothing else {bad[:3]}")
report(all(abs(h - w) <= 1 for h, w in zip(have, want)) and (abs(have[0]) > 50 or N_BLOCKS < 80),
       f"steps per knob {have}, the reference model {want}")
# The first block equals the one read at the start, which was every knob's first sample. A knob that turned costs about
# 450 us, one whose bytes only jittered about 160 us, and one whose bytes are as they were 37 us (profiled).
# The I2C read itself is stubbed here: on the unit 16 bytes at 100 kHz add about 1.7 ms to such a pass.
later = sorted(took[1:])
report(later[-1] / 72 < 2500, f"the passes with the later blocks: median {later[len(later) // 2] / 72:.0f} us, longest {later[-1] / 72:.0f} us")
idle0 = clocks()
for _ in range(20):
    one_pass()
idle = (clocks() - idle0) / 20
report(idle / 72 < 500, f"a pass at rest: {idle / 72:.0f} us")

# ---- 5. the rear jacks ----
blocks[A_ANALOG] = bytes([0, 0, 0, 0, 0x03, 0xE8, 0, 0, 0])
irq(0, pc3=0)
one_pass()
report(events() == [] and reads[-1][:2] == (A_ANALOG, 9), "INT0 with PC3 low: the analog block, the baseline, nothing sent")
blocks[A_ANALOG] = bytes([0x0F, 0xFF, 0, 0, 0x07, 0xD0, 0, 0, 0])
irq(0, pc3=0)
one_pass()
ev = events()
report(ev == [(0x0B, 0xB0, 64, 127), (0x0B, 0xB0, 11, 62)], f"FS 1 to the top and PEDAL 1 to 2000: {ev}")

# ---- 6. a dead I2C bus ----
setx(0xE678, [0x00])  # I2CS: DONE never comes
real_i2c = True
blocks[A_IO] = bytes([0x04, 0, 0, 0, 0x82, 0, 0])
irq(0, pc3=1)
c0 = clocks()
one_pass()
took = (clocks() - c0) / 72000
err, last, tmo = mem(DBG + 0x8C, 3)
report(events() == [] and err == 1 and last == 4 and tmo == 1, f"the read gave up: {err} error, status {last}, {tmo} timeout")
report(5 < took < 100, f"after {took:.0f} ms on the unit's clock")
report(mem(0xE678, 1)[0] == 0x40 and not sfr(IOE) & 0x80, "it left a STOP behind and PE7 low")
irq(0, pc3=1)
one_pass()
ev = events()
report(ev == [(0x0B, 0xB0, 110, 127)], f"the next read works: Control pressed {ev}")

# ---- 7. the host's events, the debug block ----
dev.host_send(bytes.fromhex("09 90 24 7F 0B B0 10 41"))
one_pass()
one_pass()
report(events() == [], "what the host sends to Controls is not echoed")
dbg = bytes(mem(DBG, 0xD0))
u16 = lambda o: dbg[o] | dbg[o + 1] << 8  # noqa: E731
report(dbg[:4] == b"K2B2" and dbg[4] == 3 and dbg[5] == 1 and dbg[6] == 0x03, f"debug block: {dbg[:4]!r}, layout {dbg[4]}, flags {dbg[6]:02x}")
n_io = sum(1 for r in reads if r[0] == A_IO)
report((u16(0x80), u16(0x82), u16(0x84)) == (6, 2, N_BLOCKS), f"interrupts: IO {u16(0x80)}, analog {u16(0x82)}, encoders {u16(0x84)}")
n_erp = sum(1 for r in reads if r[0] == A_ERP)
report((u16(0x86), u16(0x88), u16(0x8A)) == (n_io, 2, n_erp) and n_io == 6,
       f"blocks read: IO {u16(0x86)} (with the one at the start), analog {u16(0x88)}, encoders {u16(0x8A)} of {n_erp}")
report(u16(0xCB) == n_erp - N_BLOCKS and u16(0xCB) >= 1 and dbg[0xCD] == 0,
       f"encoder reads not from INT1: {u16(0xCB)} (the one at the start, then the 100 ms poll), {dbg[0xCD]} of them new")
report((u16(0x90), u16(0x92), u16(0x94), u16(0x96), u16(0x98)) == (3, 2, n_cc, 2, 2),
       f"events: buttons {u16(0x90)}, touch {u16(0x92)}, knob {u16(0x94)}, wheel {u16(0x96)}, jacks {u16(0x98)}")
report(u16(0x9E) == 2 and dbg[0x9A] == 0 and dbg[0xC1] == 0 and dbg[0xC2] == 0,
       f"from the host on Controls {u16(0x9E)}; unmapped {dbg[0x9A]}, cut {dbg[0xC1]}, bounces {dbg[0xC2]}")
report(dbg[0xA0:0xA7] == blocks[A_IO] and dbg[0xA8:0xB8] == caps[-1] and dbg[0xB8:0xC0] == blocks[A_ANALOG][:8],
       "the last IO, encoder and analog blocks")
report(dbg[0x8F] & 0x03 == 0x03 and dbg[0xC3] == 0x03 and dbg[0xC4:0xCB] == bytes([0, 0, 0, 0, 0x80, 0, 0]),
       f"pins at the start {dbg[0x8F]:02x}, baselines {dbg[0xC3]:02x}, the IO block at the start")
report(u16(0x14) == 3 + 2 + n_cc + 2 + 2 and u16(0x10) == 2, f"stream: {u16(0x14)} events to the host, {u16(0x10)} from it")

dev.close()
print(f"sim_b2: {report.fails} failed")
sys.exit(1 if report.fails else 0)
