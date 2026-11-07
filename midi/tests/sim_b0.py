#!/usr/bin/env python3
"""
Runs the real B0 image (build/b0.ihx) in SDCC's 8051 simulator, ucsim (s51),
and plays a USB-MIDI host at it. ucsim is a plain 8051 with no USB core, so the
FX2 registers are ordinary XDATA and this script plays the core:
  EP0   writes a SETUP packet into SETUPDAT, raises SUDAV, and reads EP0BUF,
        EP0BCL and EP0CS after a main-loop pass (as fw/tests/sim_m1.py).
  EP2   (host to device) holds a queue of packets. The firmware gives a buffer
        back by writing EP2BCL; a breakpoint right after each such write lets
        the script do what the core does at that moment: load the next packet
        (EP2FIFOBUF, EP2BCH/L, EMPTY clear) or set EMPTY.
  EP6   (device to host) has two buffers: a breakpoint after each EP6BCL write
        collects the packet, and FULL is set while both wait for the host.

What it adds to tests/test_usb.c and test_umidi.c (gcc): SDCC's code for the
same C, the descriptors read from code space, the main loop's order, the
1.5 s DISCON wait on the simulated Timer 0, and the debug block at 0x3E00.

Usage: python3 -I tests/sim_b0.py build/b0.ihx build/b0/b0.rst
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from ucsim import Sim, find_call

IHX, RST = sys.argv[1], sys.argv[2]
RSTDIR = os.path.dirname(RST)

USBCS, EP0BCL, EP0CS, USBIRQ, SETUPDAT, EP0BUF = 0xE680, 0xE68B, 0xE6A0, 0xE65D, 0xE6B8, 0xE740
EP2BCH, EP2BCL, EP6BCH, EP6BCL, EP2CS, EP6CS, FIFORESET = 0xE690, 0xE691, 0xE698, 0xE699, 0xE6A3, 0xE6A5, 0xE604
EP2FIFOBUF, EP6FIFOBUF = 0xF000, 0xF800
EMPTY, FULL, UNTOUCHED = 0x04, 0x08, 0xEE


def after_writes(rst, reg):
    """Addresses right after each `movx @dptr,a` that follows `mov dptr,#reg` in an SDCC listing."""
    out, armed = [], False
    with open(rst) as f:
        for line in f:
            m = re.match(r"\s*([0-9A-F]{6}) ((?:[0-9A-F]{2} )+)\s*\[\d+\]\s+\d+\s+(\S+)\s*(.*)", line)
            if not m:
                continue
            addr, nbytes, op, args = int(m.group(1), 16), len(m.group(2).split()), m.group(3), m.group(4)
            if op == "mov" and args.replace(" ", "").lower() == f"dptr,#{reg:#x}":
                armed = True
            elif armed and op == "movx" and args.replace(" ", "").lower() == "@dptr,a":
                out.append(addr + nbytes)
                armed = False
    return out


REARM = after_writes(os.path.join(RSTDIR, "umidi.rst"), EP2BCL) + after_writes(os.path.join(RSTDIR, "usb.rst"), EP2BCL)
COMMIT = after_writes(os.path.join(RSTDIR, "umidi.rst"), EP6BCL)
LOOP_TOP = find_call(RST, "usb_poll")
LOOP_END = find_call(RST, "umidi_flush") + 3
assert len(REARM) == 4 and len(COMMIT) == 1, (REARM, COMMIT)

sim = Sim(IHX)
cmd, mem, setx = sim.cmd, sim.mem, sim.setx
fails = 0


def report(ok, text):
    global fails
    print(f"{'ok  ' if ok else 'FAIL'} {text}")
    fails += not ok


# ---- the core's state, kept by the script ----
out_queue = []     # host packets waiting for EP2
in_got = []        # IN packets the firmware committed, in order
in_waiting = 0     # of them, still in the two EP6 buffers
rearms = 0


def ep2_load():
    if out_queue:
        p = out_queue.pop(0)
        if p:
            setx(EP2FIFOBUF, list(p))
        setx(EP2BCH, [len(p) >> 8]); setx(EP2BCL, [len(p) & 0xFF]); setx(EP2CS, [0])
    else:
        setx(EP2CS, [EMPTY])


def host_send(p):
    out_queue.append(bytes(p))
    if mem(EP2CS, 1)[0] & EMPTY:
        ep2_load()


def host_take():
    """The host reads every IN packet waiting."""
    global in_waiting
    in_waiting = 0
    setx(EP6CS, [0])


def run_to_end():
    """Runs to the end of the main-loop pass, playing the core at each breakpoint."""
    global rearms, in_waiting
    for _ in range(200):
        out = cmd("run")
        m = re.findall(r"\nF 0x([0-9a-f]+)", out)
        pc = int(m[-1], 16) if m else None
        if pc in REARM:
            rearms += 1
            ep2_load()
        elif pc in COMMIT:
            n = mem(EP6BCL, 1)[0]
            in_got.append(bytes(mem(EP6FIFOBUF, n)) if n <= 64 else b"?" * n)
            in_waiting += 1
            if in_waiting >= 2:
                setx(EP6CS, [FULL])
        elif pc == LOOP_END:
            return
        else:
            raise SystemExit(f"stopped at {pc}: {out[-400:]}")
    raise SystemExit("the pass never ended")


for a in REARM + COMMIT + [LOOP_END]:
    cmd(f"break {a:#x}")
cmd(f"break {LOOP_TOP:#x}")
setx(0xE60B, [0x03]); setx(0xE618, [0x15]); setx(0xE61A, [0x0D])  # what a previous firmware might leave (REVCTL, EP2/6FIFOCFG)
out = cmd("run")                             # usb_renumerate (1.5 s on the simulated Timer 0) and usb_ep_init
while not re.findall(r"\nF 0x0*%x\b" % LOOP_TOP, out):   # usb_ep_init's re-arms stop on the way
    rearms += 1
    out = cmd("run")
cmd(f"delete {len(REARM) + len(COMMIT) + 2}")  # the LOOP_TOP breakpoint (the last one set)
report(rearms == 2, f"boot: usb_ep_init gave EP2's two buffers to the host ({rearms})")
report(mem(0xE612, 1)[0] == 0xA2 and mem(0xE614, 1)[0] == 0xE2, "EP2CFG A2 (OUT bulk 512 double), EP6CFG E2 (IN)")
report(mem(FIFORESET, 1)[0] == 0, "FIFORESET released")
report(mem(0xE60B, 1)[0] == 0 and mem(0xE618, 1)[0] == 0 and mem(0xE61A, 1)[0] == 0, "REVCTL, EP2FIFOCFG, EP6FIFOCFG set to 0")
setx(USBCS, [0x82])                          # HSM | RENUM: the host granted high speed
setx(EP2CS, [EMPTY]); setx(EP6CS, [0])


def setup(s):
    """One SETUP through one pass. Returns (acknowledged, bytes of the last EP0 packet)."""
    setx(EP0CS, [0]); setx(EP0BCL, [UNTOUCHED]); setx(SETUPDAT, s); setx(USBIRQ, [1])
    run_to_end()
    setx(USBIRQ, [0])  # the core clears SUDAV when firmware writes 1 to it; ucsim's memory does not
    cs = mem(EP0CS, 1)[0]; bcl = mem(EP0BCL, 1)[0]
    sent = 0 if bcl == UNTOUCHED else bcl
    return (cs & 0x81) == 0x80, bytes(mem(EP0BUF, sent)) if sent else b""


ok, d = setup([0x80, 6, 0, 1, 0, 0, 64, 0])
report(ok and len(d) == 18 and d[8:14] == bytes.fromhex("0912 0100 00b0") and d[4] == 0,
       f"GET_DESCRIPTOR device: {d.hex(' ')}")
ok, d = setup([0x80, 6, 0, 2, 0, 0, 64, 0])
report(ok and len(d) == 64 and d[:9] == bytes.fromhex("09 02 85 00 02 01 00 80 c8") and d[9:18] == bytes.fromhex("09 04 00 00 00 01 01 00 00"),
       "GET_DESCRIPTOR config, first packet: config 133 B, interface 0 AudioControl")
ok, d = setup([0x80, 6, 0, 2, 0, 0, 255, 0])
report(ok and d == bytes.fromhex("25 01 02 03 07"), f"GET_DESCRIPTOR config 255: last packet {d.hex(' ')} (IN endpoint's jacks 3, 7)")
ok, d = setup([0x80, 6, 0, 6, 0, 0, 10, 0])
report(ok and len(d) == 10, "GET_DESCRIPTOR qualifier")
ok, d = setup([0x80, 6, 0, 7, 0, 0, 64, 0])
report(ok and d[1] == 7 and d[2] == 133, "GET_DESCRIPTOR other-speed")
ok, d = setup([0x80, 6, 2, 3, 9, 4, 255, 0])
report(ok and d[2::2].decode() == "KORE 2 MIDI", f"string 2: {d[2::2].decode(errors='replace')!r}")
ok, d = setup([0x80, 6, 3, 3, 9, 4, 255, 0])
report(ok and d[2::2].decode() == "Controls", "string 3: 'Controls'")
ok, _ = setup([0x80, 6, 5, 3, 9, 4, 255, 0])
report(not ok, "string 5: stalled")
r0 = rearms
ok, _ = setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok and rearms - r0 == 2, f"SET_CONFIGURATION 1: EP2 armed {rearms - r0} times")
ok, _ = setup([0x01, 11, 0, 0, 1, 0, 0, 0])
report(ok and rearms - r0 == 4, "SET_INTERFACE 1 alt 0: endpoints reset again")
ok, _ = setup([0x01, 11, 1, 0, 1, 0, 0, 0])
report(not ok, "SET_INTERFACE 1 alt 1: stalled")
n_setups = 11


def events(first, n):
    return b"".join(bytes([((i & 1) << 4) | 0x9, 0x90, i & 0x7F, 1 + (i >> 7)]) for i in range(first, first + n))


def loop(p, passes=1):
    in_got.clear()
    host_send(p)
    for _ in range(passes):
        run_to_end()
        host_take()
    return b"".join(in_got)


# three events, both cables
p = events(0, 3)
r0 = rearms
back = loop(p)
report(back == p and rearms - r0 == 1 and mem(EP2CS, 1)[0] & EMPTY,
       f"3 events: {len(in_got)} IN packet(s) {back.hex(' ')}; EP2 given back once")

# padding: all-zero events are dropped
back = loop(events(10, 1) + bytes(8) + events(11, 1))
report(back == events(10, 1) + events(11, 1), "zero padding dropped")

# a full high-speed packet: 128 events, 32 per pass, 16 per IN packet
p = events(0, 128)
r0 = rearms
back = loop(p, passes=4)
report(back == p and len(in_got) == 8 and all(len(x) == 64 for x in in_got) and rearms - r0 == 1,
       f"512-byte packet: {len(back)} bytes back in {len(in_got)} IN packets over 4 passes; EP2 given back {rearms - r0} time(s)")

# backpressure: the host stops reading IN
in_got.clear()
r0 = rearms
host_send(events(20, 40))
run_to_end()               # 32 events: two IN packets, then both buffers wait (FULL)
run_to_end()               # nothing moves
stuck = len(in_got) == 2 and mem(EP6CS, 1)[0] & FULL and rearms == r0
host_take(); run_to_end(); host_take()
back = b"".join(in_got)
report(stuck and back == events(20, 40) and rearms - r0 == 1,
       f"backpressure: held at {2 if stuck else '?'} packets with EP2 kept, then all {len(back) // 4} events in order")

# ---- debug block ----
run_to_end()  # LOOP_END is before debug_state(): one more pass copies the last counters
d = mem(0x3E00, 0x60)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:0x18]).hex(" "))
expect_events = 3 + 2 + 128 + 40
checks = [
    (bytes(d[:4]) == b"K2B0", "magic K2B0"), (d[4] == 1 and d[5] == 1, "version 1, boots 1"),
    (d[6] == 3, f"flags {d[6]:02x}: high speed, configured"),
    (le16(8) == n_setups and le16(0x0A) == 2, f"setups {le16(8)} (expected {n_setups}), stalls {le16(0x0A)} (expected 2)"),
    (d[0x18:0x1A] == [0x01, 11], "last stalled SETUP is the SET_INTERFACE alt 1"),
    (d[0x0C] == 3, f"endpoint resets {d[0x0C]} (boot, SET_CONFIGURATION, SET_INTERFACE)"),
    (le16(0x10) == expect_events and le16(0x14) == expect_events, f"events in {le16(0x10)}, out {le16(0x14)} (expected {expect_events})"),
    (le16(0x16) == 2, f"skipped {le16(0x16)}"),
    (mem(0xE600, 1)[0] == 0x0A, "CPUCS = 24 MHz, CLKOUT"), (mem(USBCS, 1)[0] & 0x0A == 0x02, "RENUM set, DISCON released"),
]
for ok, what in checks:
    report(ok, f"debug block: {what}")
sim.close()
print(f"sim_b0: {'all passed' if not fails else f'{fails} FAILED'}")
sys.exit(1 if fails else 0)
