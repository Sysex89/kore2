#!/usr/bin/env python3
"""
Runs the real M1 image (build/m1.ihx) in SDCC's 8051 simulator, ucsim (s51),
and plays a host's enumeration requests at it. ucsim is a plain 8051, not an
FX2: there is no USB core, so the FX2 registers are ordinary XDATA here. The
script stands in for the core: it writes a SETUP packet into SETUPDAT, raises
SUDAV, lets usb_poll() run once, and reads back EP0BUF, EP0BCL and EP0CS.

What it proves that tests/test_usb.c (gcc) cannot: SDCC's code for the same C
(code-space reads, the 16-bit counters, the debug block at 0x3E00) behaves.
It also runs the 1.5 s DISCON wait on the simulated Timer 0.

Usage: python3 -I tests/sim_m1.py build/m1.ihx build/m1/m1.rst
"""
import os
import re
import select
import shutil
import subprocess
import sys
import time

IHX, RST = sys.argv[1], sys.argv[2]
S51 = shutil.which("s51") or shutil.which("sdcc-s51")
if not S51:
    sys.exit("s51 (ucsim, part of the sdcc package) not found")

# Stop right before and right after main's call to usb_poll().
with open(RST) as f:
    for line in f:
        m = re.match(r"\s*([0-9A-F]{6}) 12 [0-9A-F]{2} [0-9A-F]{2} .*lcall\s+_usb_poll", line)
        if m:
            BEFORE = int(m.group(1), 16)
            AFTER = BEFORE + 3
            break
    else:
        sys.exit("no 'lcall _usb_poll' in " + RST)
p = subprocess.Popen([S51, "-t", "8052", "-q", IHX], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
def read_quiet(ms=150, need=None, limit=60.0):
    """ucsim prints no prompt on a pipe: read until the output goes quiet, or until `need` arrives."""
    buf = b""; t_end = time.time() + limit
    while time.time() < t_end:
        r, _, _ = select.select([p.stdout], [], [], ms / 1000)
        if r:
            ch = os.read(p.stdout.fileno(), 65536)
            if not ch: break
            buf += ch
        elif need is None or need in buf:
            break
    return buf.decode(errors="replace")
read_quiet(300)
def cmd(c):
    p.stdin.write((c + "\n").encode()); p.stdin.flush()
    return read_quiet(need=b"Stop at" if c == "run" else None)
def mem(a, n):
    out = cmd(f"dump xram {a:#x} {a+n-1:#x}")
    m = {}
    for line in out.splitlines():
        r = re.match(r"^0x([0-9a-f]{4})\s+((?:[0-9a-f]{2} ?)+)", line)
        if r:
            for i, x in enumerate(r.group(2).split()): m[int(r.group(1), 16) + i] = int(x, 16)
    return [m[a + i] for i in range(n)]
def setx(a, data): cmd(f"set memory xram {a:#x} " + " ".join(f"{x:#x}" for x in data))

reqs = [
    ("GET_DESCRIPTOR device 64",   [0x80,6,0,1,0,0,64,0], 18),
    ("GET_DESCRIPTOR device 8",    [0x80,6,0,1,0,0,8,0], 8),
    ("GET_DESCRIPTOR config 9",    [0x80,6,0,2,0,0,9,0], 9),
    ("GET_DESCRIPTOR config 255",  [0x80,6,0,2,0,0,255,0], 55),
    ("GET_DESCRIPTOR qualifier",   [0x80,6,0,6,0,0,10,0], 10),
    ("GET_DESCRIPTOR other-speed", [0x80,6,0,7,0,0,255,0], 32),
    ("GET_DESCRIPTOR string 0",    [0x80,6,0,3,0,0,255,0], 4),
    ("GET_DESCRIPTOR string 2",    [0x80,6,2,3,9,4,255,0], 36),
    ("GET_DESCRIPTOR string 5",    [0x80,6,5,3,9,4,255,0], 34),
    ("GET_DESCRIPTOR string 6",    [0x80,6,6,3,9,4,255,0], 'stall'),
    ("SET_CONFIGURATION 1",        [0x00,9,1,0,0,0,0,0], 0),
    ("GET_CONFIGURATION",          [0x80,8,0,0,0,0,1,0], 1),
    ("SET_INTERFACE alt 1",        [0x01,11,1,0,0,0,0,0], 0),
    ("GET_INTERFACE",              [0x81,10,0,0,0,0,1,0], 1),
    ("GET_STATUS device",          [0x80,0,0,0,0,0,2,0], 2),
    ("vendor 0x40/0x01",           [0x40,1,0,0,0,0,0,0], 'stall'),
]
cmd(f"break {BEFORE:#x}"); cmd("run")        # runs usb_renumerate, including the 1.5 s Timer 0 wait
setx(0xe680, [0x82])                  # HSM | RENUM: the host granted high speed
cmd(f"break {AFTER:#x}")
fails = 0
for name, s, exp in reqs:
    setx(0xe6a0, [0]); setx(0xe68b, [0xee]); setx(0xe6b8, s); setx(0xe65d, [1])
    cmd("run")                        # stops after the call: usb_poll returned
    buf = mem(0xe740, 56); bcl = mem(0xe68b, 1)[0]; cs = mem(0xe6a0, 1)[0]; irq = mem(0xe65d, 1)[0]
    if exp == 'stall':
        ok = (cs & 0x81) == 0x81 and bcl == 0xee
        print(f"{'ok  ' if ok else 'FAIL'} {name}: stalled (EP0CS {cs:02x})")
    else:
        sent = 0 if bcl == 0xee else bcl
        ok = (cs & 0x81) == 0x80 and sent == exp
        print(f"{'ok  ' if ok else 'FAIL'} {name}: EP0CS {cs:02x}, {sent} bytes {bytes(buf[:min(sent, 20)]).hex(' ')}{' ...' if sent > 20 else ''}")
    fails += not ok
    cmd("run")                        # back round the main loop, before the call
d = mem(0x3e00, 0x92)
print("debug block 0x3e00:", bytes(d[:16]).hex(' '))
print(f"  magic {bytes(d[:4]).decode()} boots {d[4]} flags {d[5]:02x} config {d[6]} alt {d[7]} setups {d[8]|d[9]<<8} stalls {d[10]|d[11]<<8} resets {d[12]} ring {d[13]} version {d[15]} stalled-mask {d[0x90]|d[0x91]<<8:04x}")
print("  trace slot 0:", bytes(d[16:24]).hex(' '), " slot 15:", bytes(d[16+15*8:24+15*8]).hex(' '))
cs = mem(0xe600, 1)[0]; usbcs = mem(0xe680, 1)[0]
print(f"  CPUCS {cs:02x} USBCS {usbcs:02x}")
p.stdin.write(b"quit\n"); p.stdin.flush(); p.wait(timeout=10)
want_mask = sum(1 << i for i, r in enumerate(reqs) if r[2] == 'stall')
checks = [(bytes(d[:4]) == b"K2M1", "magic"), (d[4] == 1, "boots 1"), (d[5] == 0x07, "flags: high speed, configured, reconnected"),
          (d[6] == 1 and d[7] == 1, "config 1, alt 1"), ((d[8] | d[9] << 8) == len(reqs), "setup count"),
          ((d[10] | d[11] << 8) == bin(want_mask).count("1"), "stall count"), ((d[0x90] | d[0x91] << 8) == want_mask, "stalled mask"),
          (bytes(d[16:24]) == bytes(reqs[0][1]), "trace slot 0 = first request"), (cs == 0x0A, "CPUCS = 24 MHz, CLKOUT"),
          (usbcs & 0x0A == 0x02, "RENUM set, DISCON released")]
for ok, what in checks:
    if not ok:
        print("FAIL debug block:", what)
        fails += 1
print("FAIL" if fails else f"sim: {len(reqs)} requests and {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
