#!/usr/bin/env python3
"""
Runs the real B1 image (build/b1.ihx) in SDCC's 8051 simulator, ucsim (s51),
as a USB-MIDI host (tests/usbsim.py plays the USB core) with ucsim's UART0
wired to the script: a FIFO for MIDI IN, which the script writes into while
the image runs, and a file for MIDI OUT, read at the end (s51 -S in=,out=, as
fw/tests/sim_m6.py). ucsim models an 8052's UART0 and timer 2 at the FX2's
SFR addresses, so the image runs as it is.

ucsim's 8052 takes 12 clocks per machine cycle where the FX2 takes 4, so here
the UART is about 3 times faster against the code than on the unit: a byte
takes about 640 machine cycles instead of 1,920. That makes this the harder
case for keeping up. ucsim also leaves RB8 at 0 in mode 1, where the FX2
latches the stop bit, so here every byte counts as a framing error.

  1. the UART vector, and the UART set up as stock's (fw-A's M6);
  2. Controls (cable 0) still echoes;
  3. DIN IN: notes with running status, a real-time byte and B0's SysEx come
     to the host as cable 1 events;
  4. DIN OUT: a note and a real-time byte; then a 512-byte packet of SysEx
     (384 bytes on the wire, three times the send ring) and a note behind it:
     EP2 is held until the ring has room, and every byte leaves in order;
  5. the debug block, including the DIN part.

Usage: python3 -I tests/sim_b1.py build/b1.ihx build/b1/b1.rst
"""
import os
import re
import shutil
import sys
import tempfile
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from usbsim import Device, Report  # noqa: E402

IHX, RST = sys.argv[1], sys.argv[2]
BUILD = os.path.dirname(RST)


def symbol(name):
    with open(os.path.join(BUILD, "b1.map")) as f:
        for line in f:
            m = re.search(r"\b([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no {name} in the map")


def isr_dry():
    """The address of `mov _tx_busy,#0x00` inside din_isr: the send ring ran dry."""
    in_isr = False
    with open(os.path.join(BUILD, "din.rst")) as f:
        for line in f:
            if re.search(r"^\s*\S*\s*\d+\s+_din_isr:", line) or "_din_isr:" in line:
                in_isr = True
            m = re.match(r"\s*([0-9A-F]{6}) (?:[0-9A-F]{2} )+\s*\[\d+\]\s+\d+\s+mov\s+_tx_busy,#0x00", line)
            if in_isr and m:
                return int(m.group(1), 16)
    raise SystemExit("no `mov _tx_busy,#0x00` in din_isr")


tmp = tempfile.mkdtemp(prefix="sim_b1_")
RX, TX = os.path.join(tmp, "rx"), os.path.join(tmp, "tx")
os.mkfifo(RX)
writer = []
opener = threading.Thread(target=lambda: writer.append(os.open(RX, os.O_WRONLY)))
opener.start()  # s51 opens the FIFO's other end when it starts
dev = Device(IHX, RST, ("-S", f"in={RX},out={TX}"))
opener.join(10)
if not writer:
    raise SystemExit("s51 did not open the UART's input FIFO")
cmd, mem, setx = dev.cmd, dev.mem, dev.setx
report = Report()


def sfr(a):
    out = cmd(f"dump sfr {a:#x} {a:#x}")
    for line in out.splitlines():
        m = re.match(rf"^{a:#04x}\s+\S+:\s+0b[01]+ 0x([0-9a-f]{{2}})", line) or re.match(rf"^{a:#04x}\s+([0-9a-f]{{2}})\b", line)
        if m:
            return int(m.group(1), 16)
    raise SystemExit(f"cannot read SFR {a:#x}: {out!r}")


def rom(a, n):
    out = cmd(f"dump rom {a:#x} {a + n - 1:#x}")
    vals = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{4})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()):
                vals[int(r.group(1), 16) + i] = int(x, 16)
    return [vals[a + i] for i in range(n)]


def le16(a):
    m = mem(a, 2)
    return m[0] | m[1] << 8


# ---- 1. the UART ----
ISR = symbol("_din_isr")
vec = rom(0x23, 3)
report(vec == [0x02, ISR >> 8, ISR & 0xFF], f"the UART vector 0x23 jumps to din_isr ({bytes(vec).hex(' ')})")
dev.boot()
regs = {n: sfr(a) for n, a in (("SCON0", 0x98), ("T2CON", 0xC8), ("RCAP2L", 0xCA), ("RCAP2H", 0xCB), ("IE", 0xA8), ("IP", 0xB8))}
report(regs["SCON0"] & 0xFC == 0x50 and regs["T2CON"] == 0x34 and (regs["RCAP2H"], regs["RCAP2L"]) == (0xFF, 0xE8),
       f"SCON0 {regs['SCON0']:02x}, T2CON {regs['T2CON']:02x}, RCAP2 {regs['RCAP2H']:02x}{regs['RCAP2L']:02x} "
       "(stock and fw-A: 50, 34, ffe8)")
report(regs["IE"] == 0x90 and regs["IP"] & 0x10, f"IE {regs['IE']:02x} (ES0 and EA only), IP {regs['IP']:02x} (PS0)")

ok, d = dev.setup([0x80, 6, 0, 1, 0, 0, 64, 0])
report(ok and d[12:14] == bytes([0x01, 0xB0]), f"bcdDevice {d[13]:02x}{d[12]:02x}")
ok, _ = dev.setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok, "SET_CONFIGURATION 1")

# ---- 2. Controls still echoes ----
note0 = bytes.fromhex("09 90 3C 7F")
dev.host_send(note0)
dev.run_to_end()
dev.host_take()
report(b"".join(dev.in_got) == note0, f"Controls echo: {b''.join(dev.in_got).hex(' ')}")

# ---- 3. DIN IN ----
din_in = bytes.fromhex("90 3C 7F F8 3D 40 F0 7D 01 02 03 04 05 F7")
expect = bytes.fromhex("19 90 3C 7F 1F F8 00 00 19 90 3D 40 14 F0 7D 01 14 02 03 04 16 05 F7 00")
dev.in_got.clear()
dev.loop_end_break(False)  # run free; stop only when a packet goes to the host
dev.auto_take = True
os.write(writer[0], din_in)
packets = 0
while len(b"".join(dev.in_got)) < len(expect) and packets < 20:
    dev.run_until("commit")
    packets += 1
got = b"".join(dev.in_got)
report(got == expect, f"DIN IN {din_in.hex(' ')}: {packets} packet(s), {got.hex(' ')}")

# ---- 4. DIN OUT ----
DRY = isr_dry()
dev.stop(DRY, "dry")
dev.host_send(bytes.fromhex("19 90 40 50 1F F8 00 00"))
dev.run_until("dry")
small = bytes.fromhex("90 40 50 F8")

sysex = bytes([0xF0]) + bytes((i * 5) & 0x7F for i in range(382)) + bytes([0xF7])  # 384 bytes, 128 events
big = b"".join(bytes([0x14 if i + 3 < len(sysex) else 0x17]) + sysex[i:i + 3] for i in range(0, len(sysex), 3))
assert len(big) == 512
tail = bytes.fromhex("18 80 40 00")
TX_BYTES = symbol("_din_tx_bytes")
sent0 = le16(TX_BYTES)
r0 = dev.rearms
dev.host_send(big)
dev.host_send(tail)
dev.run_until("rearm")
sent_at_rearm = le16(TX_BYTES) - sent0
report(sent_at_rearm >= len(sysex) - 128,
       f"the 512-byte packet was held until {sent_at_rearm} of its {len(sysex)} bytes had left (the ring holds 127)")
dry_early = 0
while True:
    name = dev.run_until("dry", "rearm")
    if name == "dry":
        if dev.rearms - r0 >= 2:
            break
        dry_early += 1
report(dev.rearms - r0 == 2, f"EP2 given back once per packet ({dev.rearms - r0})")
print(f"     (the send ring ran dry {dry_early} time(s) before the end)")

# ---- 5. the debug block ----
dev.run_to_end()
dev.run_to_end()  # debug_state and din_debug run after LOOP_END: one more pass copies the last counters
d = mem(0x3E00, 0x80)
g = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:0x18]).hex(" "))
print("            0x3e60:", bytes(d[0x60:0x80]).hex(" "))
n_tx = len(small) + len(sysex) + 3
checks = [
    (bytes(d[:4]) == b"K2B1" and d[4] == 2, "magic K2B1, layout 2"),
    (d[6] == 3, f"flags {d[6]:02x}: high speed, configured"),
    (g(0x60) == len(din_in) and g(0x62) == 6, f"DIN IN: {g(0x60)} bytes, {g(0x62)} events (expected {len(din_in)}, 6)"),
    (g(0x64) == n_tx and g(0x66) == 2 + 128 + 1, f"DIN OUT: {g(0x64)} bytes, {g(0x66)} events (expected {n_tx}, 131)"),
    (g(0x68) > 0, f"DIN OUT waited for room {g(0x68)} times"),
    (d[0x6A] == 0 and d[0x6B] == 0 and d[0x6C] == 0, f"dropped {d[0x6A]}, stray {d[0x6B]}, cut {d[0x6C]}"),
    # ucsim leaves RB8 at 0 in mode 1, so here every byte counts as a framing
    # error; on the unit RB8 latches the stop bit (SCON0 read 54 after M6's
    # loop, FIRMWARE_NOTES 10.22), and a good byte counts nothing
    (d[0x6D] == len(din_in), f"framing errors {d[0x6D]}: every byte, as ucsim does not latch the stop bit in RB8"),
    (d[0x6F] == 0, f"no_port {d[0x6F]}"),
    (bytes(d[0x70 + (i + len(din_in)) % 8] for i in range(8)) == din_in[-8:], "the last 8 bytes in"),
    (bytes(d[0x78 + (i + n_tx) % 8] for i in range(8)) == (sysex + bytes.fromhex("80 40 00"))[-8:], "the last 8 bytes out"),
    (g(0x10) == 1 + 2 + 128 + 1 and g(0x14) == 1 + 6, f"USB events from the host {g(0x10)}, to it {g(0x14)}"),
]
for ok, what in checks:
    report(ok, f"debug block: {what}")

os.close(writer[0])
dev.close()
with open(TX, "rb") as f:
    tx = f.read()
want = small + sysex + bytes.fromhex("80 40 00")
report(tx == want, f"MIDI OUT (ucsim's UART file): {len(tx)} bytes, {'as sent' if tx == want else tx[:24].hex(' ')}")
shutil.rmtree(tmp, ignore_errors=True)
print(f"sim_b1: {'all passed' if not report.fails else f'{report.fails} FAILED'}")
sys.exit(1 if report.fails else 0)
