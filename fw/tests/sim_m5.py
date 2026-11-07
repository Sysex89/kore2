#!/usr/bin/env python3
"""
Runs the real M5 image (build/m5.ihx) in ucsim (s51): the LCD reset and the
bus pins, the splash's init sequence and its timing, the cleared RAM, the
backlight write once the startup animation ends, a whole frame as sent
against the frame buffer it was drawn in, command 08, and the debug block.

The bus is logged on the simulated 8051 itself: after one lcd_write() has
been single-stepped to check the pins, its first bytes are patched to jump to
a stub in unused code space (ucsim has 64 KB of it). The stub appends (A0,
byte, splash_ticks' low byte) to XDATA at 0x8000 (ucsim has 64 KB of that
too) and jumps back into lcd_write, so the pins still move. Stopping at every
byte would cost half a second each. tests/test_lcd.c checks the byte stream
in full under gcc.

I2C is stubbed at the entries of i2c_read() and i2c_write() as in sim_m4.py;
i2c_write is patched to return at once until the animation ends.

ucsim is a plain 8051: timer 0 counts 12-clock machine cycles, where the
FX2's counts CLKOUT / 12 and its instructions take 4 clocks a cycle. So one
TH0 step here is 256 machine cycles, about 43 us of FX2 time, not 128 us.
Port D is ucsim's P3, whose bits 2 and 3 are its INT0/INT1 pins: data on the
bus raises interrupts here that the FX2 would not. The script serves the
reads they cause and does not count them.

Usage: python3 -I tests/sim_m5.py build/m5.ihx build/m5
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "m5.rst")


def symbol(name):
    with open(os.path.join(BUILD, "m5.map")) as f:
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
LCD_WR, LCD_PARM = symbol("_lcd_write"), symbol("_lcd_write_PARM_2")
LCD_RET = first_ret_after(os.path.join(BUILD, "lcd.rst"), "_lcd_write")
DRAW = symbol("_splash_item")  # a frame's items; the first call starts the first frame


def jump_target(rst, pattern):
    """Address of the label a matching jump goes to (pattern captures the label)."""
    with open(rst) as f:
        text = f.read()
    m = re.search(r"\]\s+\d+\s+" + pattern, text)
    if not m:
        raise SystemExit(f"no '{pattern}' in {rst}")
    t = re.search(r"^\s*([0-9A-F]{6})\s+\d+\s+" + re.escape(m.group(1)) + r":", text, re.M)
    if not t:
        raise SystemExit(f"no label {m.group(1)} in {rst}")
    return int(t.group(1), 16)


TICK = jump_target(os.path.join(BUILD, "splash.rst"), r"jbc\s+_TF0,(\d+\$)")  # splash_tick saw an overflow
FB, STATE, FRAMES, TICKS = symbol("_gfx_fb"), symbol("_splash_state"), symbol("_splash_frames"), symbol("_splash_ticks")

USBCS, EP1OUTBC, EP1INBC, EP1OUTCS, EP1INCS = 0xE680, 0xE68D, 0xE68F, 0xE6A1, 0xE6A2
EP1OUTBUF, EP1INBUF = 0xE780, 0xE7C0
DPL, IOC, IOD, OEC, OED, TMOD, TCON = 0x82, 0xA0, 0xB0, 0xB4, 0xB5, 0x89, 0x88
BUSY, UNTOUCHED = 0x02, 0xEE
SPLASH_IDLE, SPLASH_SEND, SPLASH_HOST, SPLASH_DRAW = 4, 5, 6, 7
CONTRAST = 45
STUB, LOGP, LOG = 0x7000, 0x7FFE, 0x8000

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


def setrom(a, data):
    for i in range(0, len(data), 16):
        cmd(f"set memory rom {a + i:#x} " + " ".join(f"{b:#x}" for b in data[i:i + 16]))


def le16x(a):
    b = mem(a, 2)
    return b[0] | b[1] << 8


writes = []


def go():
    """Runs to the next stop that is not an I2C stub; returns its address."""
    while True:
        out = cmd("run")
        m = re.search(r"Stop at (?:0x)?([0-9a-fA-F]+)", out)
        pc = int(m.group(1), 16) if m else -1
        if pc not in (RD_ENTRY, WR_ENTRY):
            return pc
        st = 0
        if pc == WR_ENTRY:
            p = iram(WR_PARM, 3)
            buf, n = p[0] | p[1] << 8, p[2]
            writes.append((sfr(DPL), bytes(mem(buf, n)) if n else b""))
        cmd(f"set memory sfr {DPL:#x} {st:#x}")
        cmd(f"pc {I2C_RET:#x}")


def run_to(addr):
    cmd(f"break {addr:#x}")
    pc = go()
    cmd(f"clear {addr:#x}")
    return pc


def log_reset():
    setx(LOGP, [LOG & 0xFF, LOG >> 8])


def log_read():
    """The bus bytes logged since log_reset: [(a0, byte, ticks_lo)]."""
    end = le16x(LOGP)
    raw = mem(LOG, end - LOG) if end > LOG else []
    return [(raw[i], raw[i + 1], raw[i + 2]) for i in range(0, len(raw) - 2, 3)]


fails = 0


def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


# ---- power-up: reset, port directions, timer ----
for a in (RD_ENTRY, WR_ENTRY):
    cmd(f"break {a:#x}")
pc = run_to(LOOP_TOP)
report(pc == LOOP_TOP and sfr(OEC) == 0xF7 and sfr(OED) == 0xFF, f"port directions OEC {sfr(OEC):02x} OED {sfr(OED):02x} (stock: f7 ff)")
ioc = sfr(IOC)
report(ioc & 0x16 == 0x16, f"after the reset pulse PC1, PC2, PC4 are high (IOC {ioc:02x})")
report(sfr(TMOD) & 0x0F == 0x01 and sfr(TCON) & 0x10, f"timer 0 runs in 16-bit mode (TMOD {sfr(TMOD):02x}, TCON {sfr(TCON):02x})")
report(writes[:1] == [(0x48, bytes([0x10] + [0x6E] * 8 + [0x02]))], "the power-up config write as in M4")
setx(USBCS, [0x82])
setx(EP1OUTCS, [BUSY]); setx(EP1INCS, [0])

# ---- the first lcd_write, single-stepped: PC1 low, Port D driven, PC1 high, PC0 = A0 ----
run_to(LCD_WR)
want_type, want_byte = (1 if sfr(DPL) else 0), iram(LCD_PARM, 1)[0]
trace, pc, steps, returned = [], LCD_WR, 0, False
while steps < 300:  # an interrupt may come in between (ucsim's INT0 is a bit of Port D): skip its steps
    was = pc
    out = cmd("step")
    steps += 1
    m = re.search(r"Stop at 0x([0-9a-fA-F]+)", out)
    pc = int(m.group(1), 16) if m else -1
    if LCD_WR <= was <= LCD_RET:
        trace.append((sfr(IOC), sfr(IOD)))
        if was == LCD_RET:
            returned = True
            break
low = [i for i, (c, d) in enumerate(trace) if not c & 0x02]
ok = bool(low) and low == list(range(low[0], low[-1] + 1)) and trace[low[-1]][1] == want_byte and \
     all(c & 1 == want_type for c, _ in trace[low[0]:low[-1] + 1]) and trace[-1][0] & 0x02 and \
     trace[low[0]][1] != want_byte  # Port D changes only once PC1 is low
report(ok and (want_type, want_byte) == (0, 0xE2) and returned,
       f"lcd_write E2: PC1 goes low, then Port D = {want_byte:02x} with PC0 = {want_type}, then PC1 high, in {len(trace)} instructions")

# ---- the logger ----
orig = rom(LCD_WR, 4)
if orig[:3] != [0xE5, 0x82, 0x60]:
    raise SystemExit(f"lcd_write does not start with mov a,dpl / jz: {bytes(orig).hex(' ')}")
ZERO, NONZERO = LCD_WR + 4 + orig[3], LCD_WR + 4  # jz's target (type 0), its fall-through
stub = [0xC0, 0x83, 0xC0, 0x04, 0xC0, 0x05, 0xC0, 0x06, 0xC0, 0x07,  # push dph, r4..r7
        0xAF, 0x82,  # mov r7,dpl (the type)
        0x90, LOGP >> 8, LOGP & 0xFF, 0xE0, 0xFE, 0xA3, 0xE0, 0xF5, 0x83, 0x8E, 0x82,  # dptr = *LOGP
        0xEF, 0xF0, 0xA3,  # type
        0xE5, LCD_PARM, 0xF0, 0xA3,  # the byte
        0xAE, 0x82, 0xAD, 0x83, 0x90, TICKS >> 8, TICKS & 0xFF, 0xE0, 0xFC, 0x8E, 0x82, 0x8D, 0x83, 0xEC, 0xF0,
        0xA3,  # splash_ticks' low byte
        0xAE, 0x82, 0xAD, 0x83, 0x90, LOGP >> 8, LOGP & 0xFF, 0xEE, 0xF0, 0xA3, 0xED, 0xF0,  # *LOGP = dptr
        0x8F, 0x82,  # mov dpl,r7
        0xD0, 0x07, 0xD0, 0x06, 0xD0, 0x05, 0xD0, 0x04, 0xD0, 0x83,  # pop
        0xE5, 0x82, 0x70, 0x03,  # mov a,dpl / jnz +3: lcd_write's own first two instructions
        0x02, ZERO >> 8, ZERO & 0xFF, 0x02, NONZERO >> 8, NONZERO & 0xFF]
setrom(STUB, stub)
setrom(LCD_WR, [0x02, STUB >> 8, STUB & 0xFF])  # ljmp STUB
log_reset()

# ---- the init sequence and its waits, the animation fast-forwarded meanwhile ----
orig_wr = rom(WR_ENTRY, 4)
setrom(WR_ENTRY, [0x75, 0x82, 0x00, 0x22])  # mov dpl,#0 / ret
cmd(f"break {ANIM_END:#x}")
cmd(f"break {DRAW:#x}")
anim_done = False
while True:
    pc = go()
    if pc == ANIM_END:
        setrom(WR_ENTRY, orig_wr)
        cmd(f"clear {ANIM_END:#x}")
        writes.clear()
        anim_done = True
        continue
    break
report(pc == DRAW, f"the first frame is drawn ({pc:#x})")
lg = [(0xE2 << 0, 0, 0)]  # placeholder for the stepped E2, below
lg = [(0, 0xE2, 0)] + log_read()
INIT = [0xE2, 0xA1, 0xC8, 0xA2, 0x2C, 0x2E, 0x2F, 0x27, 0x81, CONTRAST, 0xA6, 0x88, 0xEF]
init = [b for a, b, _ in lg[:len(INIT)]]
report(init == INIT and not any(a for a, _, _ in lg[:len(INIT)]),
       "init: E2 A1 C8 A2 2C, 2E, 2F 27 81 2d A6 88 EF, all commands" if init == INIT else f"init: {bytes(init).hex(' ')}")
t_2c, t_2e, t_2f = lg[4][2], lg[5][2], lg[6][2]
report((t_2e - t_2c) & 0xFF >= 4 and (t_2f - t_2e) & 0xFF >= 4,
       f"waits: 2C at tick {t_2c}, 2E at {t_2e}, 2F at {t_2f} (4 ticks, 131 ms, at least between them)")
rest, ok = lg[len(INIT):], True
for p in range(8):
    page = rest[p * 135:(p + 1) * 135]
    ok &= [(a, b) for a, b, _ in page[:3]] == [(0, 0xB0 | p), (0, 0x10), (0, 0x00)] and \
          all((a, b) == (1, 0) for a, b, _ in page[3:]) and len(page) == 135
report(ok and len(rest) == 8 * 135 + 1 and rest[-1][:2] == (0, 0xAF),
       f"clear: 8 pages of 132 zero bytes from column 0, then display on (AF); {len(rest)} bytes")

# ---- to the end of the animation, then the backlight ----
cmd(f"clear {DRAW:#x}")
if not anim_done:
    pc = go()
    report(pc == ANIM_END, f"the animation ends ({pc:#x})")
    setrom(WR_ENTRY, orig_wr)
    cmd(f"clear {ANIM_END:#x}")
    writes.clear()
for _ in range(3):
    run_to(LOOP_END)
want = bytes([0x20] + [0] * 14 + [0x3F, 0])
report(writes == [(0x4C, want)],
       f"backlight: one write to 0x26, LED 30 at 3f ({' | '.join(f'{a:02x}: ' + d.hex(' ') for a, d in writes) or 'none'})")

# ---- a whole frame, drawn over several passes: the buffer as drawn, then the bytes sent ----
run_to(DRAW)
passes = 0
while mem(STATE, 1)[0] != SPLASH_SEND and passes < 2000:  # at LOOP_END, before this pass's splash_tick
    run_to(LOOP_END)
    passes += 1
fb = bytes(mem(FB, 1024))
log_reset()
cmd(f"break {DRAW:#x}")
go()
cmd(f"clear {DRAW:#x}")
lg = log_read()
ok = len(lg) == 8 * 131
for p in range(8):
    page = lg[p * 131:(p + 1) * 131]
    ok &= [(a, b) for a, b, _ in page[:3]] == [(0, 0xB0 | p), (0, 0x10), (0, 0x04)] and \
          all(a == 1 for a, _, _ in page[3:]) and bytes(b for _, b, _ in page[3:]) == fb[p * 128:(p + 1) * 128]
report(passes >= 2, f"the frame is drawn over {passes} main-loop passes")
report(ok and any(fb),
       f"frame {le16x(FRAMES)}: 8 pages of B<p> 10 04 (column 4) and the 128 bytes drawn "
       f"({sum(bin(x).count('1') for x in fb)} pixels lit, {len(lg)} bytes)")

# ---- command 08 ----
while mem(STATE, 1)[0] != SPLASH_IDLE:
    run_to(LOOP_END)
cmd(f"break {LOOP_END:#x}")


def command(pkt):
    """Hands the clone one OUT packet and runs the pass that handles it."""
    log_reset()
    setx(EP1OUTBUF, list(pkt)); setx(EP1OUTBC, [len(pkt)]); setx(EP1OUTCS, [0])
    setx(EP1INBUF, [0x55] * 64); setx(EP1INBC, [UNTOUCHED]); setx(EP1INCS, [0])
    go()
    outbc, inbc, inbuf = mem(EP1OUTBC, 1)[0], mem(EP1INBC, 1)[0], bytes(mem(EP1INBUF, 64))
    setx(EP1OUTCS, [BUSY]); setx(EP1OUTBC, [UNTOUCHED])
    return outbc == 0, inbc, inbuf, [(a, b) for a, b, _ in log_read()]


ok, inbc, inbuf, lg = command(bytes([0x08, 0x00, 0x03, 0xB3, 0x10, 0x04]))
report(ok and lg == [(0, 0xB3), (0, 0x10), (0, 0x04)] and inbc == 1 and inbuf[0] == 0x08 and not any(inbuf[1:]),
       f"08 00 03 b3 10 04: three commands on the bus ({lg}), reply {inbc} byte")
report(mem(STATE, 1)[0] == SPLASH_HOST, "the host's 08 ends the splash")
ok, inbc, inbuf, lg = command(bytes([0x08, 0x01, 0x04, 0x81, 0x42, 0x24, 0x18]))
report(ok and lg == [(1, 0x81), (1, 0x42), (1, 0x24), (1, 0x18)] and inbc == 1, "08 01 04: four data bytes on the bus")
cmd(f"clear {LOOP_END:#x}")
log_reset()
t0 = le16x(TICKS)
cmd(f"break {TICK:#x}")
for _ in range(4):
    go()
cmd(f"clear {TICK:#x}")
lg = log_read()
report(lg == [] and (le16x(TICKS) - t0) & 0xFFFF >= 3, f"{(le16x(TICKS) - t0) & 0xFFFF} ticks later the splash has written nothing ({len(lg)} bytes)")

# ---- debug block ----
d = mem(0x3E00, 0x124)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:16]).hex(' '), "| lcd", bytes(d[0x114:0x124]).hex(' '))
draw_ms, send_ms = d[0x122] * 256 * 4 / 24000, d[0x123] * 256 * 4 / 24000
print(f"     longest drawing pass {d[0x122]} TH0 steps here, longest page send {d[0x123]}: about {draw_ms:.1f} ms and "
      f"{send_ms:.1f} ms of FX2 time if its cycle counts match ucsim's")
checks = [
    (bytes(d[:4]) == b"K2M5", "magic K2M5"), (d[0x0F] == 5, "layout version 5"),
    (d[0xDD] == 1 and d[0xDF] == 0, f"animation ended, no write errors ({d[0xDD]}, {d[0xDF]})"),
    ((le16(0x114), le16(0x116)) == (2, 7), f"08s {le16(0x114)}, bus bytes {le16(0x116)} (expected 2, 7)"),
    ((d[0x118], d[0x119]) == (1, 4), f"last 08: type {d[0x118]}, n {d[0x119]}"),
    (d[0x11A] == SPLASH_HOST, f"splash state {d[0x11A]} (the host's)"),
    (le16(0x11C) >= 2, f"splash frames {le16(0x11C)} (two were sent before the host's 08)"),
    (le16(0x11E) >= 8, f"ticks {le16(0x11E)}"),
    (d[0x120] == 0, f"backlight status {d[0x120]:02x}"),
    (d[0x121] == CONTRAST, f"contrast {d[0x121]}"),
    (0 < d[0x122] and 0 < d[0x123], f"draw and send times measured ({d[0x122]}, {d[0x123]})"),
    # a pass ends after the item that reaches the budget (8 steps here, 2048 cycles); no item
    # costs more than about 9,000 cycles (MILESTONES M5), so no pass should pass about 44 steps
    (d[0x122] <= 44, f"longest drawing pass {d[0x122]} steps, about {draw_ms:.1f} ms of FX2 time (at most 44 steps)"),
]
for ok, what in checks:
    print(f"{'ok  ' if ok else 'FAIL'} debug block: {what}")
    fails += not ok
sim.close()
print("FAIL" if fails else f"sim m5: LCD pins, init, clear, backlight, a whole frame and 08 OK, {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
