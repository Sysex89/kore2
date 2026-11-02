#!/usr/bin/env python3
"""
Runs the real M2 image (build/m2.ihx) in ucsim (s51) and plays a host at it:
a few EP0 requests to configure it, then EP1 commands. The script stands in
for the FX2's USB core (tests/ucsim.py): for EP1 it writes the command into
EP1OUTBUF, clears the BUSY bits the core would clear, lets one main-loop pass
run, and reads EP1INBUF, EP1INBC and EP1OUTBC back.

What it adds to tests/test_ep1.c (gcc): SDCC's code for the dispatcher, the
main loop's order (EP0, then EP1, then the debug block), and the debug block
at 0x3E00 as the bench will read it.

Usage: python3 -I tests/sim_m2.py build/m2.ihx build/m2/m2.rst
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call

IHX, RST = sys.argv[1], sys.argv[2]
# One main-loop pass runs from just before usb_poll() to just after ep1_poll().
LOOP_TOP = find_call(RST, "usb_poll")
LOOP_END = find_call(RST, "ep1_poll") + 3
sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx

USBCS, EP0BCL, EP1OUTBC, EP1INBC, EP0CS, EP1OUTCS, EP1INCS = 0xE680, 0xE68B, 0xE68D, 0xE68F, 0xE6A0, 0xE6A1, 0xE6A2
USBIRQ, SETUPDAT, EP0BUF, EP1OUTBUF, EP1INBUF = 0xE65D, 0xE6B8, 0xE740, 0xE780, 0xE7C0
BUSY, UNTOUCHED = 0x02, 0xEE

V8_INFO = bytes.fromhex("01 08 00 02 08 03 20 00 00 00 00 00 01 01 02")

cmd(f"break {LOOP_TOP:#x}"); cmd("run")   # usb_renumerate (1.5 s on the simulated Timer 0) and ep1_init
setx(USBCS, [0x82])                       # HSM | RENUM: the host granted high speed
setx(EP1OUTCS, [BUSY]); setx(EP1INCS, [0])  # the core: OUT armed and empty, IN free
cmd(f"break {LOOP_END:#x}")

fails = 0
def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok

def one_pass():
    cmd("run")   # stops after ep1_poll
    cmd("run")   # and back at the top of the loop

# ---- EP0: configure, as a host does before it uses EP1 ----
setups = [
    ("GET_DESCRIPTOR device", [0x80, 6, 0, 1, 0, 0, 18, 0], 18),
    ("SET_CONFIGURATION 1",   [0x00, 9, 1, 0, 0, 0, 0, 0], 0),
    ("SET_INTERFACE alt 1",   [0x01, 11, 1, 0, 0, 0, 0, 0], 0),
]
for name, s, exp in setups:
    setx(EP0CS, [0]); setx(EP0BCL, [UNTOUCHED]); setx(SETUPDAT, s); setx(USBIRQ, [1])
    cmd("run")
    cs = mem(EP0CS, 1)[0]; bcl = mem(EP0BCL, 1)[0]; buf = bytes(mem(EP0BUF, 18))
    sent = 0 if bcl == UNTOUCHED else bcl
    ok = (cs & 0x81) == 0x80 and sent == exp and mem(EP1OUTBC, 1)[0] != UNTOUCHED
    if name.startswith("GET_DESCRIPTOR"):
        ok = ok and buf[12:14] == b"\x02\xa0"
        name += f" (bcdDevice {buf[13]:02x}.{buf[12]:02x})"
    report(ok, f"{name}: EP0CS {cs:02x}, {sent} bytes")
    setx(USBIRQ, [0])  # the core clears SUDAV when firmware writes 1 to it; ucsim's memory does not
    cmd("run")

# ---- EP1 ----
def ep1(pkt, in_busy=False):
    """One command through one loop pass. Returns (handled, reply bytes or None)."""
    setx(EP1OUTBUF, list(pkt) or [0]); setx(EP1OUTBC, [len(pkt)])
    setx(EP1INBUF, [0x55] * 64); setx(EP1INBC, [UNTOUCHED])
    setx(EP1OUTCS, [0]); setx(EP1INCS, [BUSY if in_busy else 0])
    cmd("run")
    outbc = mem(EP1OUTBC, 1)[0]; inbc = mem(EP1INBC, 1)[0]; inbuf = bytes(mem(EP1INBUF, 64))
    cmd("run")
    handled = outbc == 0
    if handled:
        setx(EP1OUTCS, [BUSY])                # the core: OUT armed again
    reply = None if inbc == UNTOUCHED else inbuf[:inbc]
    zeroed = all(b == 0 for b in inbuf[(inbc if reply is not None else 1):])
    return handled, reply, zeroed, inbuf

cases = [
    ("01 GET_DEVICE_INFO",      bytes([0x01]), V8_INFO),
    ("05 WRITE_IO (ack)",       bytes([0x05, 0x12, 0x34, 0x56]), b"\x05"),
    ("0b AUTO_MSG ff 02 05",    bytes([0x0b, 0xff, 0x02, 0x05]), b"\x0b"),
    ("09 AUDIO_PARAMS",         bytes([0x09, 0, 0, 0]), None),
    ("0c DIMM_LEDS (until M4)", bytes([0x0c] + [0x10] * 32), None),
    ("08 LCD (until M5)",       bytes([0x08, 0x00, 0x01, 0xe2]), None),
    ("ff (stock's default)",    bytes([0xff]), None),
    ("0b AUTO_MSG off",         bytes([0x0b, 0, 0, 0]), b"\x0b"),
]
n_cmds = n_replies = 0
for name, pkt, exp in cases:
    handled, reply, zeroed, inbuf = ep1(pkt)
    n_cmds += handled; n_replies += reply is not None
    ok = handled and reply == exp and zeroed and inbuf[0] == pkt[0]
    report(ok, f"{name}: " + ("no reply" if reply is None else f"{len(reply)} bytes {reply.hex(' ')}")
           + ("" if zeroed else ", IN NOT ZEROED"))

# a reply the host has not taken yet blocks the next command, which then runs once IN is free
handled, reply, _, inbuf = ep1(bytes([0x01]), in_busy=True)
report(not handled and reply is None and inbuf[0] == 0x55, "01 while IN is busy: waits")
setx(EP1INCS, [0]); setx(EP1INBC, [UNTOUCHED])
cmd("run"); outbc = mem(EP1OUTBC, 1)[0]; inbc = mem(EP1INBC, 1)[0]; inbuf = bytes(mem(EP1INBUF, 15)); cmd("run")
setx(EP1OUTCS, [BUSY])
report(outbc == 0 and inbc == 15 and inbuf == V8_INFO, "... and is answered once IN is free")
n_cmds += 1; n_replies += 1

# ---- debug block ----
d = mem(0x3E00, 0xBA)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:16]).hex(' '), "| ep1", bytes(d[0x92:0x9A]).hex(' '))
cpucs = mem(0xE600, 1)[0]; usbcs = mem(USBCS, 1)[0]
last = (d[0x0E] - 1) & 7
checks = [
    (bytes(d[:4]) == b"K2M2", "magic K2M2"), (d[4] == 1, "boots 1"), (d[5] == 0x07, "flags: high speed, configured, reconnected"),
    (d[6] == 1 and d[7] == 1, "config 1, alt 1"), (le16(8) == len(setups) and le16(10) == 0, "setups counted, none stalled"),
    (d[0x0F] == 2, "layout version 2"),
    (le16(0x92) == n_cmds, f"EP1 commands {le16(0x92)} (expected {n_cmds})"),
    (le16(0x94) == n_replies, f"EP1 replies {le16(0x94)} (expected {n_replies})"),
    (d[0x96:0x99] == [0, 0, 0], "AUTO_MSG flags off"),
    (d[0x9A + last * 4:0x9A + last * 4 + 2] == [1, 0x01], "EP1 trace: last entry is the 1-byte 01"),
    (d[0x9A + 2 * 4:0x9A + 2 * 4 + 4] == [4, 0x0b, 0xff, 0x02], "EP1 trace slot 2 = 0b ff 02"),
    (cpucs == 0x0A, "CPUCS = 24 MHz, CLKOUT"), (usbcs & 0x0A == 0x02, "RENUM set, DISCON released"),
]
for ok, what in checks:
    if not ok:
        print("FAIL debug block:", what)
        fails += 1
sim.close()
print("FAIL" if fails else f"sim m2: {len(setups)} requests, {len(cases) + 2} EP1 steps and {len(checks)} debug-block checks OK")
sys.exit(1 if fails else 0)
