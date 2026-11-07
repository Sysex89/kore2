"""
M6 in SDCC's 8051 simulator (ucsim, s51 -t 8052): what M6 adds to M5, the
MIDI UART. M5's own parts are sim_m5.py's.

ucsim models an 8052's UART0 and timer 2 at the same SFR addresses as the
FX2's, so the image runs as it is. Its UART is wired to a FIFO for input,
which the test writes into while the image runs, and a file for output
(s51 -S in=...,out=...). The I2C routines are patched to return at once
(status 0), so the startup animation and the splash run without stops.
ucsim's INT0 and INT1 are bits of Port D, which the splash drives, so input
interrupts come and go; their reads return nothing (AUTO_MSG is off, so no
input reports).

  1. the UART set up as stock's uart_init: SCON0 50, T2CON 34, RCAP2 ffe8,
     ES0 and EA on, PS0 high priority; the UART vector goes to the ISR;
  2. three bytes into the FIFO come out as report 06 00 <n> <bytes>, in order;
  3. 07 00 05 f0 7d 4b 32 f7 replies 07 00 05 and the five bytes leave;
  4. 06 00 with nothing waiting replies 06 00 00;
  5. the debug block's MIDI fields.

Usage: sim_m6.py build/m6.ihx build/m6
"""
import os
import re
import shutil
import sys
import tempfile
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call  # noqa: E402

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "m6.rst")


def symbol(name):
    with open(os.path.join(BUILD, "m6.map")) as f:
        for line in f:
            m = re.search(r"\b([0-9A-F]{8})\s+" + re.escape(name) + r"\s", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no {name} in the map")


LOOP_END = find_call(RST, "ep1_poll") + 3  # back in main, after the pass's EP1 work
BOOTED = symbol("_debug_inputs_boot")      # after every init, EA on
REPORT, ISR = symbol("_midi_report"), symbol("_midi_isr")
I2C = [symbol("_i2c_read"), symbol("_i2c_write")]
EP1OUTBC, EP1INBC, EP1OUTCS, EP1INCS = 0xE68D, 0xE68F, 0xE6A1, 0xE6A2
EP1OUTBUF, EP1INBUF = 0xE780, 0xE7C0
BUSY, UNTOUCHED = 0x02, 0xEE

tmp = tempfile.mkdtemp(prefix="sim_m6_")
RX, TX = os.path.join(tmp, "rx"), os.path.join(tmp, "tx")
os.mkfifo(RX)
writer = []
opener = threading.Thread(target=lambda: writer.append(os.open(RX, os.O_WRONLY)))
opener.start()  # s51 opens the FIFO's other end when it starts
sim = Sim(IHX, ("-S", f"in={RX},out={TX}"))
opener.join(10)
if not writer:
    raise SystemExit("s51 did not open the UART's input FIFO")
cmd, mem, setx = sim.cmd, sim.mem, sim.setx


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


def go():
    out = cmd("run")
    m = re.search(r"Stop at (?:0x)?([0-9a-fA-F]+)", out)
    return int(m.group(1), 16) if m else -1


def run_to(addr):
    cmd(f"break {addr:#x}")
    pc = go()
    cmd(f"clear {addr:#x}")
    return pc


fails = 0


def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


for a in I2C:
    cmd(f"set memory rom {a:#x} 0x75 0x82 0x00 0x22")  # mov dpl,#0 / ret: done, status 0

# ---- 1. the UART's setup ----
vec = rom(0x23, 3)
report(vec == [0x02, ISR >> 8, ISR & 0xFF], f"the UART vector 0x23 jumps to midi_isr ({bytes(vec).hex(' ')})")
pc = run_to(BOOTED)
regs = {n: sfr(a) for n, a in (("SCON0", 0x98), ("T2CON", 0xC8), ("RCAP2L", 0xCA), ("RCAP2H", 0xCB), ("IE", 0xA8), ("IP", 0xB8))}
report(pc == BOOTED and regs["SCON0"] & 0xFC == 0x50 and regs["T2CON"] == 0x34 and
       (regs["RCAP2H"], regs["RCAP2L"]) == (0xFF, 0xE8),
       f"SCON0 {regs['SCON0']:02x}, T2CON {regs['T2CON']:02x}, RCAP2 {regs['RCAP2H']:02x}{regs['RCAP2L']:02x} "
       "(stock: 50, 34, ffe8)")
report(regs["IE"] & 0x90 == 0x90 and regs["IP"] & 0x10,
       f"IE {regs['IE']:02x} (ES0 and EA on), IP {regs['IP']:02x} (PS0: the UART at high priority)")

# play the USB core: EP1 IN free, OUT armed and empty
setx(EP1OUTCS, [BUSY])
setx(EP1INCS, [0])
setx(EP1INBC, [UNTOUCHED])

# ---- 2. MIDI in: three bytes, then the reports that carry them ----
sent_in = bytes([0x90, 0x3C, 0x64])
os.write(writer[0], sent_in)
got, reports, ok, passes = b"", 0, True, 0
cmd(f"break {REPORT:#x}")
while len(got) < len(sent_in) and passes < 50:
    passes += 1
    if go() != REPORT:
        continue
    run_to(LOOP_END)
    inbc, buf = mem(EP1INBC, 1)[0], bytes(mem(EP1INBUF, 64))
    ok &= buf[0] == 0x06 and buf[1] == 0x00 and inbc == 3 + buf[2]
    got += buf[3:3 + buf[2]]
    reports += 1
    setx(EP1INBC, [UNTOUCHED])
cmd(f"clear {REPORT:#x}")
report(ok and got == sent_in,
       f"three bytes in: {reports} report(s) 06 00 <n> <bytes>, carrying {got.hex(' ')} (sent {sent_in.hex(' ')})")


def command(pkt):
    """Hands the clone one OUT packet and runs passes until it is handled."""
    setx(EP1OUTBUF, list(pkt))
    setx(EP1OUTBC, [len(pkt)])
    setx(EP1OUTCS, [0])
    setx(EP1INBUF, [0x55] * 64)
    setx(EP1INBC, [UNTOUCHED])
    for _ in range(5):
        run_to(LOOP_END)
        if mem(EP1OUTBC, 1)[0] == 0:
            break
    outbc, inbc, inbuf = mem(EP1OUTBC, 1)[0], mem(EP1INBC, 1)[0], bytes(mem(EP1INBUF, 64))
    setx(EP1OUTCS, [BUSY])
    setx(EP1OUTBC, [UNTOUCHED])
    setx(EP1INBC, [UNTOUCHED])
    return outbc == 0, inbc, inbuf


# ---- 3. MIDI out: 07 with a SysEx for nobody (manufacturer 7d, non-commercial) ----
out_bytes = bytes([0xF0, 0x7D, 0x4B, 0x32, 0xF7])
ok, inbc, inbuf = command(bytes([0x07, 0x00, len(out_bytes)]) + out_bytes)
report(ok and inbc == 3 and inbuf[:3] == bytes([0x07, 0x00, 0x05]) and not any(inbuf[3:]),
       f"07 00 05 f0 7d 4b 32 f7: reply {inbuf[:inbc].hex(' ') if inbc != UNTOUCHED else 'none'}, zero tail")
for _ in range(20):  # let the last byte leave
    run_to(LOOP_END)

# ---- 4. 06 with nothing waiting ----
ok, inbc, inbuf = command(bytes([0x06, 0x00]))
report(ok and inbc == 3 and inbuf[:3] == bytes([0x06, 0x00, 0x00]), f"06 00, nothing waiting: {inbuf[:3].hex(' ')}, length {inbc}")

# ---- 5. the debug block (debug_state copies the counters after LOOP_END: one more pass) ----
run_to(LOOP_END)
d = mem(0x3E00, 0x134)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:16]).hex(' '), "| midi", bytes(d[0x124:0x134]).hex(' '))
checks = [
    (bytes(d[:4]) == b"K2M6", "magic K2M6"), (d[0x0F] == 6, f"layout version {d[0x0F]}"),
    (le16(0x124) == 3, f"MIDI bytes received {le16(0x124)}"),
    (le16(0x126) == 5, f"MIDI bytes sent {le16(0x126)}"),
    (le16(0x128) == reports + 1, f"reports 06 {le16(0x128)} ({reports} unsolicited and one reply)"),
    (d[0x12A] == 0 and d[0x12B] == 0, f"dropped {d[0x12A]}, sends that gave up {d[0x12B]}"),
    (d[0x12C] == d[0x12D] == 3, f"ring indices {d[0x12C]}/{d[0x12D]}"),
    (d[0x12E] & 0xFC == 0x50 and d[0x12F] == 0x34 and (d[0x130], d[0x131]) == (0xFF, 0xE8),
     f"SCON0 {d[0x12E]:02x} T2CON {d[0x12F]:02x} RCAP2 {d[0x130]:02x}{d[0x131]:02x}"),
    (d[0x132] & 0x90 == 0x90 and d[0x133] & 0x10, f"IE {d[0x132]:02x}, IP {d[0x133]:02x}"),
]
for ok, what in checks:
    print(f"{'ok  ' if ok else 'FAIL'} debug block: {what}")
    fails += not ok

os.close(writer[0])
sim.close()
with open(TX, "rb") as f:
    tx = f.read()
report(tx == out_bytes, f"MIDI out (ucsim's UART file): {tx.hex(' ')}")
shutil.rmtree(tmp, ignore_errors=True)
print("FAIL" if fails else f"sim m6: UART setup, MIDI in as 06, 07 out, 06 command OK, {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
