#!/usr/bin/env python3
"""
Runs the real B4 image (build/b4.ihx) in SDCC's 8051 simulator, ucsim (s51),
as sim_b3.py runs B3: tests/usbsim.py plays the USB core, the script the
panel, and I2C is stubbed at the entries of i2c_read() and i2c_write(). The
LCD's bus runs as it is (SFR writes ucsim does not model as a display), so
what the display shows is tests/test_screen.c's job under gcc; this checks
SDCC's code for the rest:

  1. the DIN rings in the FX2LP's data RAM at 0xE000 (din.rst), and the
     image within its split;
  2. the display's init on the real timer 0: about 8 overflows, then ready,
     the RAM cleared (8 x 132 bytes) and the idle view drawn;
  3. fw-B's SysEx through real USB-MIDI packets: text, a page of pixels (147
     packed bytes, over two passes), contrast, clear, back to the view; a
     foreign SysEx counted;
  4. a control on the view, and how long the passes take.

Time: as in sim_b2.py, N clocks here are N / 72 microseconds on the unit.

Usage: python3 -I tests/sim_b4.py build/b4.ihx build/b4/b4.rst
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
    with open(os.path.join(BUILD, "b4.map")) as f:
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


def le16(a):
    b = mem(a, 2)
    return b[0] | b[1] << 8


def writes_since(i):
    return [e for e in log[i:] if e[0] == "w"]


dev.stop(I2C_RD, "rd")
dev.stop(I2C_WR, "wr")
dev.stop(ISR_END, "isr0")
set_sfr(IOA, 0x03)
SCR = DBG + 0x100

# ---- 1. the rings, the split ----
with open(os.path.join(BUILD, "din.rst")) as f:
    rst = f.read()
report(re.search(r"_rx_ring\s*=\s*0xe000", rst) and re.search(r"_tx_ring\s*=\s*0xe100", rst),
       "the DIN rings at 0xE000 and 0xE100, out of the 16 KB")
with open(os.path.join(BUILD, "b4.map")) as f:
    mp = f.read()
cs = re.search(r"^CONST\s+([0-9A-F]{8})\s+([0-9A-F]{8})", mp, re.M)
xs = re.search(r"^XSEG\s+([0-9A-F]{8})\s+([0-9A-F]{8})", mp, re.M)
code_end, x0, xn = int(cs.group(1), 16) + int(cs.group(2), 16), int(xs.group(1), 16), int(xs.group(2), 16)
report(code_end <= x0 and x0 + xn <= 0x3E00, f"code ends at {code_end:#06x}, XDATA {x0:#06x}..{x0 + xn:#06x}, the debug block at 0x3E00")

# ---- 2. the start and the display's init ----
dev.stop(dev.loop_top, "loop_top")
while run("rearm", "loop_top") != "loop_top":
    pass
cmd(f"clear {dev.loop_top:#x}")
setx(USBCS, [0x82])
setx(EP2CS, [EMPTY])
setx(EP6CS, [0])
dev.auto_take = True
ok, d = setup([0x80, 6, 0, 1, 0, 0, 64, 0])
report(ok and d[12:14] == bytes([0x04, 0xB0]), f"bcdDevice {d[13]:02x}{d[12]:02x}")
ok, _ = setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok, "SET_CONFIGURATION 1")
dev.host_send(bytes.fromhex("04 F0 7D 4B 04 32 03 F7"))  # a clear, sent during the init: it must wait
c0, passes = clocks(), 0
while not mem(SCR + 7, 1)[0] & 1 and passes < 20000:
    one_pass()
    passes += 1
took = (clocks() - c0) / 72000
st = mem(SCR, 0x20)
report(st[7] & 1 and 7 <= st[0x16] <= 10, f"display ready after {passes} passes, {st[0x16]} overflows of timer 0")
report(st[0x16] * 32.8 > 2 * 98, f"the init's waits: {st[0x16]} overflows, {st[0x16] * 32.8:.0f} ms on the unit (two waits of at least 98 ms; ucsim's timer runs 3x faster against the code, {took:.0f} ms of code time here)")
report(st[0] == 0 and st[0x0C + 2] == 0, "the SysEx sent during the init was not taken before it")
lcd0 = st[8] | st[9] << 8
report(lcd0 == 8 * 132, f"the RAM cleared: {lcd0} data bytes (8 x 132)")
for _ in range(12):
    one_pass()
st = mem(SCR, 0x20)
report(st[0] == 1 and st[0x0E] == 1 and st[7] & 2, "the clear sent during the init, done after it; the host has the display")

# ---- 3. the host ----
def sysex(payload):
    b = bytes([0xF0]) + payload + bytes([0xF7])
    ev = b""
    for i in range(0, len(b), 3):
        part = b[i:i + 3]
        last = i + 3 >= len(b)
        cin = (0x04 + len(part)) if last else 0x04
        ev += bytes([cin]) + part + bytes(3 - len(part))
    for i in range(0, len(ev), 64):
        dev.host_send(ev[i:i + 64])

def packed(data):
    out = b""
    for i in range(0, len(data), 7):
        g = data[i:i + 7]
        out += bytes([sum(((v >> 7) & 1) << j for j, v in enumerate(g))]) + bytes(v & 0x7F for v in g)
    return out

lcd_before = le16(SCR + 8)
sysex(bytes([0x7D, 0x4B, 0x32, 0x02, 2, 0, 0]) + b"HELLO")
one_pass()
report(le16(SCR + 8) - lcd_before == 5 * 6 and mem(SCR + 0x0D, 1)[0] == 1, f"small text: {le16(SCR + 8) - lcd_before} bytes on the bus (5 x 6)")
page = bytes((i * 37 + 11) & 0xFF for i in range(128))
pk = packed(page)
report(len(pk) == 147, f"a page packs to {len(pk)} bytes")
lcd_before = le16(SCR + 8)
sysex(bytes([0x7D, 0x4B, 0x32, 0x01, 6, 0]) + pk)
c0 = clocks()
one_pass()
t1 = clocks() - c0
one_pass()
report(le16(SCR + 8) - lcd_before == 128 and mem(SCR + 0x0C, 1)[0] == 1, f"a page of pixels: {le16(SCR + 8) - lcd_before} bytes")
report(t1 / 72 < 6000, f"the pass with 32 of its events: {t1 / 72:.0f} us")
sysex(bytes([0x7D, 0x4B, 0x32, 0x04, 20]))
sysex(bytes([0x7E, 0x7F, 0x09, 0x01]))
one_pass()
st = mem(SCR, 0x20)
report(st[0x12] == 20 and st[0x0F] == 1 and st[4] == 1, f"contrast {st[0x12]}; a foreign SysEx counted ({st[4]})")
sysex(bytes([0x7D, 0x4B, 0x32, 0x05]))
one_pass()
pages0 = le16(SCR + 0x0A)
draw_t = []
for _ in range(10):
    c0 = clocks()
    one_pass()
    draw_t.append((clocks() - c0) / 72)
print("  passes drawing the view's pages, us:", " ".join(f"{t:.0f}" for t in draw_t))
# draw_page alone: the firmware keeps its longest in TH0 steps; here a step is
# 256 machine cycles of 12 clocks, so 3072 / 72 = 42.7 us on the unit's clock
pm = mem(SCR + 0x15, 1)[0]
# A draw of n.x steps reads as n or n + 1 depending on TH0's phase at its start,
# which moves whenever code before it in the pass changes length (the encoder
# poll, 2026-11-16, moved 35 to 36 with draw_page unchanged): so the bound is
# on the lower edge, pm - 1 steps. On the unit B4 read 12 of its 128 us steps.
report((pm - 1) * 42.7 < 1500 and pm * 42.7 < 1600,
       f"the longest page draw: {pm} steps, between {(pm - 1) * 42.7:.0f} and {pm * 42.7:.0f} us on the unit")
report(not mem(SCR + 7, 1)[0] & 2 and le16(SCR + 0x0A) - pages0 == 7, f"back to the view: {le16(SCR + 0x0A) - pages0} pages drawn (8 less the first)")

# ---- 4. a control on the view ----
blocks[A_IO] = bytes([0, 0x40, 0, 0, 0, 0, 0])  # Play
irq_io()
longest = 0
for _ in range(8):
    c0 = clocks()
    one_pass()
    longest = max(longest, clocks() - c0)
st = mem(SCR, 0x20)
report(st[0x13] == 86 and st[0x14] == 127, f"the view shows CC {st[0x13]} at {st[0x14]} (Play)")
report(longest / 72 < 4000, f"the longest pass while it draws: {longest / 72:.0f} us (M5's bench allows no drawing pass over 4.0 ms)")
dbg = bytes(mem(DBG, 8))
report(dbg[:4] == b"K2B4" and dbg[4] == 5, f"debug block: {dbg[:4]!r}, layout {dbg[4]}")

dev.close()
print(f"sim_b4: {report.fails} failed")
sys.exit(1 if report.fails else 0)
