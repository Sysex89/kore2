#!/usr/bin/env python3
"""
Runs the real M3 image (build/m3.ihx) in ucsim (s51): EP0 to configure it,
AUTO_MSG on, then the panel's interrupts and the reports they cause, then
commands 02, 03, 04. The script plays the USB core as sim_m2.py does, and
plays the panel too:

  - an interrupt is raised by setting IE0 or IE1 in TCON, as the pin's
    falling edge would; PC3 (IOC bit 3) says which block INT0 means;
  - I2C is stubbed at the entry of i2c_read(): ucsim has no I2C controller,
    so the script stops there, writes the block for the requested address
    into the buffer, returns 0 and resumes at a `ret` (nothing is on the
    stack yet but the return address). tests/test_inputs.c checks the
    controller sequence inside i2c_read() under gcc.

What this adds to the gcc test: SDCC's code for all of it, the interrupt
vectors in the image, the ISRs entered by the 8051 core, and the debug block
as the bench will read it.

Usage: python3 -I tests/sim_m3.py build/m3.ihx build/m3
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "m3.rst")


def symbol(name):
    with open(os.path.join(BUILD, "m3.map")) as f:
        for line in f:
            m = re.match(r"\s*(?:\w:)?\s*([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"{name} not in the map")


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


LOOP_TOP = find_call(RST, "usb_poll")
LOOP_END = find_call(RST, "ep1_poll") + 3
I2C_ENTRY = symbol("_i2c_read")
I2C_RET = first_ret_after(os.path.join(BUILD, "i2c.rst"), "_i2c_read")
PARM_BUF, PARM_LEN = symbol("_i2c_read_PARM_2"), symbol("_i2c_read_PARM_3")
ISR_END = {0: first_ret_after(os.path.join(BUILD, "inputs.rst"), "_inputs_isr0", "32"),
           1: first_ret_after(os.path.join(BUILD, "inputs.rst"), "_inputs_isr1", "32")}

USBCS, EP0BCL, EP1OUTBC, EP1INBC, EP0CS, EP1OUTCS, EP1INCS = 0xE680, 0xE68B, 0xE68D, 0xE68F, 0xE6A0, 0xE6A1, 0xE6A2
USBIRQ, SETUPDAT, EP1OUTBUF, EP1INBUF = 0xE65D, 0xE6B8, 0xE780, 0xE7C0
TCON, IOC, IOE, DPL = 0x88, 0xA0, 0xB1, 0x82
BUSY, UNTOUCHED = 0x02, 0xEE

# the panel: what each PSoC returns, by 8-bit read address
BLOCKS = {0x47: bytes(range(0x40, 0x50)), 0x49: bytes(range(0x10, 0x17)), 0x4F: bytes(range(0x70, 0x79))}
reads = []

sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx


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


def go():
    """Runs to the next stop that is not the I2C stub; returns its address."""
    while True:
        out = cmd("run")
        m = re.search(r"Stop at (?:0x)?([0-9a-fA-F]+)", out)
        pc = int(m.group(1), 16) if m else -1
        if pc != I2C_ENTRY:
            return pc
        addr8 = sfr(DPL)
        p = iram(PARM_BUF, 3)
        buf, n = p[0] | p[1] << 8, p[2]
        data = BLOCKS.get(addr8, b"")[:n]
        reads.append((addr8, n, sfr(IOE)))
        if data:
            setx(buf, list(data))
        set_sfr(DPL, 0 if addr8 in BLOCKS else 2)  # 0 ok, 2 NACK
        cmd(f"pc {I2C_RET:#x}")


fails = 0
def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


cmd(f"break {I2C_ENTRY:#x}")
cmd(f"break {ISR_END[0]:#x}")
cmd(f"break {ISR_END[1]:#x}")
cmd(f"break {LOOP_TOP:#x}")
pc = go()   # usb_renumerate, ep1_init, inputs_init with its boot read of 0x24
report(pc == LOOP_TOP and [r[:2] for r in reads] == [(0x49, 7)], f"boot: one read of 0x24 x7 before the loop ({reads})")
setx(USBCS, [0x82])
setx(EP1OUTCS, [BUSY]); setx(EP1INCS, [0])
cmd(f"break {LOOP_END:#x}")

for name, s in [("SET_CONFIGURATION 1", [0x00, 9, 1, 0, 0, 0, 0, 0]), ("SET_INTERFACE alt 1", [0x01, 11, 1, 0, 0, 0, 0, 0])]:
    setx(EP0CS, [0]); setx(EP0BCL, [UNTOUCHED]); setx(SETUPDAT, s); setx(USBIRQ, [1])
    go()
    cs = mem(EP0CS, 1)[0]
    report((cs & 0x81) == 0x80, f"{name}: EP0CS {cs:02x}")
    setx(USBIRQ, [0])
    go()


def one_pass(pkt=None, in_busy=False):
    """One main-loop pass. Returns (out re-armed, IN byte count or None, IN buffer)."""
    if pkt is not None:
        setx(EP1OUTBUF, list(pkt)); setx(EP1OUTBC, [len(pkt)]); setx(EP1OUTCS, [0])
    setx(EP1INBUF, [0x55] * 64); setx(EP1INBC, [UNTOUCHED])
    setx(EP1INCS, [BUSY if in_busy else 0])
    go()  # to the end of the pass
    outbc = mem(EP1OUTBC, 1)[0]; inbc = mem(EP1INBC, 1)[0]; inbuf = bytes(mem(EP1INBUF, 64))
    go()  # back to the top
    if pkt is not None and outbc == 0:
        setx(EP1OUTCS, [BUSY]); setx(EP1OUTBC, [UNTOUCHED])
    return outbc == 0, (None if inbc == UNTOUCHED else inbc), inbuf


def irq(which, pc3=None):
    """Raises INT0 or INT1 as the pin's edge would and runs the handler to its reti."""
    if pc3 is not None:
        set_sfr(IOC, 0x08 if pc3 else 0x00)
    set_sfr(TCON, sfr(TCON) | (0x02 if which == 0 else 0x08))
    pc = go()
    if pc != ISR_END[which]:
        report(False, f"INT{which}: the handler did not run (stopped at {pc:#x})")
    cmd("step")  # the reti: back where the interrupt hit


n_cmds = 0  # EP1 commands sent, for the debug block's count
ok, inbc, buf = one_pass(bytes([0x0b, 0x01, 0x0a, 0x05]))
n_cmds += 1
report(ok and inbc == 1 and buf[0] == 0x0b, "AUTO_MSG 01 0a 05 acknowledged")
ok, inbc, _ = one_pass()
report(inbc is None, "nothing pending: no report")

EXPECT = {0x04: (9, 0x49, 7), 0x02: (33, 0x47, 16), 0x03: (33, 0x4F, 9)}


def check_report(code, inbc, buf, what):
    n, addr8, k = EXPECT[code]
    data_ok = buf[1:1 + k] == BLOCKS[addr8]
    stale_ok = all(b == 0x55 for b in buf[1 + k:64])
    report(inbc == n and buf[0] == code and data_ok and stale_ok,
           f"{what}: {buf[0]:02x}, {inbc} bytes, data {'ok' if data_ok else 'WRONG'}, tail {'old bytes' if stale_ok else 'CHANGED'}")


for code, which, pc3, what in [(0x04, 0, 1, "INT0 with PC3 high"), (0x02, 1, None, "INT1"), (0x03, 0, 0, "INT0 with PC3 low")]:
    irq(which, pc3)
    if code == 0x04:
        e = sfr(IOE)
        report(e & 0x80, f"{what}: PE7 raised (IOE {e:02x})")
    ok, inbc, buf = one_pass()
    check_report(code, inbc, buf, f"{what} -> report")
    if code == 0x04:
        report(reads[-1][0] == 0x49 and reads[-1][2] & 0x80, f"PE7 high while the IO block is read (IOE {reads[-1][2]:02x})")
        e = sfr(IOE)
        report(not e & 0x80, f"after the IO report: PE7 lowered (IOE {e:02x})")

# all three at once go out one per pass, IO, encoders, analog
irq(0, 1); irq(1); irq(0, 0)
got = []
for _ in range(3):
    ok, inbc, buf = one_pass()
    got.append(buf[0] if inbc else None)
report(got == [0x04, 0x02, 0x03], f"three pending: sent in the order {['%02x' % g if g else '-' for g in got]}")

# a report waits while the host has not taken IN; a command waits behind a report
irq(0, 1)
ok, inbc, _ = one_pass(in_busy=True)
report(inbc is None, "IN busy: the report waits")
ok, inbc, buf = one_pass(bytes([0x01]))
report(not ok and inbc == 9 and buf[0] == 0x04, "report and command waiting: the report goes first")
setx(EP1OUTCS, [0])
ok, inbc, buf = one_pass()
n_cmds += 1
report(ok and inbc == 15 and buf[0] == 0x01, "... the command in the next pass")
setx(EP1OUTCS, [BUSY]); setx(EP1OUTBC, [UNTOUCHED])

# commands 02, 03, 04: zero-padded replies
for code in (0x02, 0x03, 0x04):
    ok, inbc, buf = one_pass(bytes([code]))
    n_cmds += 1
    n, addr8, k = EXPECT[code]
    report(ok and inbc == n and buf[0] == code and buf[1:1 + k] == BLOCKS[addr8] and all(b == 0 for b in buf[1 + k:]),
           f"cmd {code:02x}: {inbc} bytes, zero tail")

# ---- debug block ----
d = mem(0x3E00, 0xD8)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:16]).hex(' '), "| inputs", bytes(d[0xBA:0xD8]).hex(' '))
checks = [
    (bytes(d[:4]) == b"K2M3", "magic K2M3"), (d[0x0F] == 3, "layout version 3"),
    (d[5] == 0x07 and d[6] == 1 and d[7] == 1, "high speed, configured, alt 1"),
    (le16(0x92) == n_cmds, f"EP1 commands {le16(0x92)} (expected {n_cmds})"),
    (d[0x96:0x99] == [1, 0x0a, 5], "AUTO_MSG flags 01 0a 05"),
    # IO: single, of three, behind IN busy, cmd 04; analog and encoders: single, of three, command
    ((le16(0xBA), le16(0xBC), le16(0xBE)) == (4, 3, 3),
     f"reports IO/analog/encoders {le16(0xBA)}/{le16(0xBC)}/{le16(0xBE)} (expected 4/3/3)"),
    ((le16(0xC0), le16(0xC2), le16(0xC4)) == (3, 2, 2),
     f"interrupts INT0 IO/INT0 analog/INT1 {le16(0xC0)}/{le16(0xC2)}/{le16(0xC4)} (expected 3/2/2)"),
    (d[0xC6] == 0 and d[0xC7] == 0, "no I2C errors"),
    (d[0xCA] == 0, f"nothing pending at the end ({d[0xCA]:02x})"),
    (bytes(d[0xD0:0xD7]) == BLOCKS[0x49], "boot IO block in the debug block"),
    (d[0xCD] == 0x04, f"last report {d[0xCD]:02x}"),
]
for ok, what in checks:
    if not ok:
        print("FAIL debug block:", what)
        fails += 1
sim.close()
print("FAIL" if fails else f"sim m3: interrupts, reports and commands OK, {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
