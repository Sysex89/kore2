#!/usr/bin/env python3
"""
Runs the real SM image (build/safemode.ihx) in ucsim (s51). ucsim is a plain
8051 with no USB core, so USBCS and CPUCS are ordinary XDATA here: the script
sets them as stock leaves them, stops the image right before its wait off the
bus and again when it reaches the idle loop, and reads what it wrote.

What this adds to tests/test_safemode.c (gcc): SDCC's code for the same C,
its startup, the 1.5 s wait on the simulated Timer 0, the status block at its
fixed address as the bench will peek it, and a restart.

Usage: python3 -I tests/sim_safemode.py build/safemode.ihx build/safemode
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ucsim import Sim, find_call

IHX, BUILD = sys.argv[1], sys.argv[2]
RST = os.path.join(BUILD, "safemode.rst")
WAIT = find_call(RST, "delay_ms")      # in safemode_run: off the bus, about to wait
IDLE = find_call(RST, "safemode_idle")  # in main: safemode_run has returned
CPUCS, REVID, USBCS, STATUS = 0xE600, 0xE60A, 0xE680, 0x3E00

sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx
fails = 0


def report(ok, what):
    global fails
    print(("ok   " if ok else "FAIL ") + what)
    fails += not ok


def page():
    """The register page, without the two registers the image may write."""
    p = mem(0xE600, 0x100)
    p[CPUCS - 0xE600] = p[USBCS - 0xE600] = 0
    return p


# as stock v8 leaves the chip: 24 MHz, high speed, RENUM set; the rest of the page a pattern
setx(0xE600, [(a * 7 + 3) & 0xFF for a in range(0x100)])
setx(CPUCS, [0x0A])
setx(USBCS, [0x82])
setx(REVID, [0x01])
page0 = page()

cmd(f"break {WAIT:#x}")
cmd("run")
d = mem(STATUS, 0x14)
report(mem(USBCS, 1)[0] == 0x08, f"before the wait: USBCS {mem(USBCS, 1)[0]:02x} (DISCON set, RENUM clear)")
report(mem(CPUCS, 1)[0] == 0x0A, f"before the wait: CPUCS {mem(CPUCS, 1)[0]:02x} (24 MHz)")
report(bytes(d[:4]) == b"K2SM" and d[4] == 1 and d[5] == 1 and d[6] == 1,
       f"block before the wait: {bytes(d[:4]).decode(errors='replace')} version {d[4]} boots {d[5]} state {d[6]} (off the bus)")
report(d[7] == 0x01 and d[8] == 0x0A and d[9] == 0x82 and d[10] == 0x08,
       f"what it found: revid {d[7]:02x} CPUCS {d[8]:02x} USBCS {d[9]:02x}; read back off the bus {d[10]:02x}")

cmd(f"break {IDLE:#x}")
cmd("run")  # the 1.5 s wait on Timer 0
d = mem(STATUS, 0x14)
report(mem(USBCS, 1)[0] == 0x00, f"after the wait: USBCS {mem(USBCS, 1)[0]:02x} (on the bus, RENUM clear)")
report(d[6] == 2 and d[11] == 0x00 and d[5] == 1, f"block: state {d[6]} (handed back), read back {d[11]:02x}, boots {d[5]}")

# the idle loop: the host has enumerated the core's device at high speed
setx(USBCS, [0x80])
for _ in range(5):
    cmd("run")  # once round the loop, back at the call
d = mem(STATUS, 0x14)
spin = d[16] | d[17] << 8 | d[18] << 16 | d[19] << 24
report(spin == 5 and d[12] == 0x80, f"idle loop: spin {spin} after 5 turns, USBCS now {d[12]:02x}")
report(mem(USBCS, 1)[0] == 0x80, "the idle loop leaves USBCS alone")
report(page() == page0, "no register on the page written but CPUCS and USBCS")

# a restart, as the bench's peek causes: boots counts, it goes off the bus again
cmd("reset")
cmd(f"break {WAIT:#x}")
cmd("run")
report(mem(USBCS, 1)[0] == 0x08, f"restart, before the wait: USBCS {mem(USBCS, 1)[0]:02x}")
cmd("run")  # to the idle loop (its breakpoint is still set)
d = mem(STATUS, 0x14)
spin = d[16] | d[17] << 8 | d[18] << 16 | d[19] << 24
report(d[5] == 2 and d[6] == 2 and d[9] == 0x80 and spin == 0,
       f"restart: boots {d[5]}, state {d[6]}, found USBCS {d[9]:02x}, spin {spin}")
report(mem(USBCS, 1)[0] == 0x00, f"restart, after the wait: USBCS {mem(USBCS, 1)[0]:02x}")
report(page() == page0, "still nothing else written")
sim.close()
print("FAIL" if fails else "sim: SM image OK")
sys.exit(1 if fails else 0)
