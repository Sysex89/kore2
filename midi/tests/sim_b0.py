#!/usr/bin/env python3
"""
Runs the real B0 image (build/b0.ihx) in SDCC's 8051 simulator, ucsim (s51),
and plays a USB-MIDI host at it. ucsim has no USB core: tests/usbsim.py plays
it (EP0, EP2 OUT, EP6 IN), and is shared with sim_b1.py.

What it adds to tests/test_usb.c and test_umidi.c (gcc): SDCC's code for the
same C, the descriptors read from code space, the main loop's order, the
1.5 s DISCON wait on the simulated Timer 0, and the debug block at 0x3E00.

Usage: python3 -I tests/sim_b0.py build/b0.ihx build/b0/b0.rst
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's directory off the path
from usbsim import EMPTY, EP2CS, EP6CS, FIFORESET, FULL, USBCS, Device, Report  # noqa: E402

IHX, RST = sys.argv[1], sys.argv[2]
dev = Device(IHX, RST)
cmd, mem, setx, setup, run_to_end, host_send, host_take = (dev.cmd, dev.mem, dev.setx, dev.setup, dev.run_to_end,
                                                            dev.host_send, dev.host_take)
in_got = dev.in_got
report = Report()

setx(0xE60B, [0x03]); setx(0xE618, [0x15]); setx(0xE61A, [0x0D])  # what a previous firmware might leave (REVCTL, EP2/6FIFOCFG)
dev.boot()                                   # usb_renumerate (1.5 s on the simulated Timer 0) and usb_ep_init
report(dev.rearms == 2, f"boot: usb_ep_init gave EP2's two buffers to the host ({dev.rearms})")
report(mem(0xE612, 1)[0] == 0xA2 and mem(0xE614, 1)[0] == 0xE2, "EP2CFG A2 (OUT bulk 512 double), EP6CFG E2 (IN)")
report(mem(FIFORESET, 1)[0] == 0, "FIFORESET released")
report(mem(0xE60B, 1)[0] == 0 and mem(0xE618, 1)[0] == 0 and mem(0xE61A, 1)[0] == 0, "REVCTL, EP2FIFOCFG, EP6FIFOCFG set to 0")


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
r0 = dev.rearms
ok, _ = setup([0x00, 9, 1, 0, 0, 0, 0, 0])
report(ok and dev.rearms - r0 == 2, f"SET_CONFIGURATION 1: EP2 armed {dev.rearms - r0} times")
ok, _ = setup([0x01, 11, 0, 0, 1, 0, 0, 0])
report(ok and dev.rearms - r0 == 4, "SET_INTERFACE 1 alt 0: endpoints reset again")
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
r0 = dev.rearms
back = loop(p)
report(back == p and dev.rearms - r0 == 1 and mem(EP2CS, 1)[0] & EMPTY,
       f"3 events: {len(in_got)} IN packet(s) {back.hex(' ')}; EP2 given back once")

# padding: all-zero events are dropped
back = loop(events(10, 1) + bytes(8) + events(11, 1))
report(back == events(10, 1) + events(11, 1), "zero padding dropped")

# a full high-speed packet: 128 events, 32 per pass, 16 per IN packet
p = events(0, 128)
r0 = dev.rearms
back = loop(p, passes=4)
report(back == p and len(in_got) == 8 and all(len(x) == 64 for x in in_got) and dev.rearms - r0 == 1,
       f"512-byte packet: {len(back)} bytes back in {len(in_got)} IN packets over 4 passes; EP2 given back {dev.rearms - r0} time(s)")

# backpressure: the host stops reading IN
in_got.clear()
r0 = dev.rearms
host_send(events(20, 40))
run_to_end()               # 32 events: two IN packets, then both buffers wait (FULL)
run_to_end()               # nothing moves
stuck = len(in_got) == 2 and mem(EP6CS, 1)[0] & FULL and dev.rearms == r0
host_take(); run_to_end(); host_take()
back = b"".join(in_got)
report(stuck and back == events(20, 40) and dev.rearms - r0 == 1,
       f"backpressure: held at {2 if stuck else '?'} packets with EP2 kept, then all {len(back) // 4} events in order")

# ---- debug block ----
run_to_end()  # LOOP_END is before debug_state(): one more pass copies the last counters
d = mem(0x3E00, 0x80)
le16 = lambda o: d[o] | d[o + 1] << 8
print("debug block 0x3e00:", bytes(d[:0x18]).hex(" "))
expect_events = 3 + 2 + 128 + 40
checks = [
    (bytes(d[:4]) == b"K2B0", "magic K2B0"), (d[4] == 2 and d[5] == 1, "layout 2, boots 1"),
    (d[6] == 3, f"flags {d[6]:02x}: high speed, configured"),
    (le16(8) == n_setups and le16(0x0A) == 2, f"setups {le16(8)} (expected {n_setups}), stalls {le16(0x0A)} (expected 2)"),
    (d[0x18:0x1A] == [0x01, 11], "last stalled SETUP is the SET_INTERFACE alt 1"),
    (d[0x0C] == 3, f"endpoint resets {d[0x0C]} (boot, SET_CONFIGURATION, SET_INTERFACE)"),
    (le16(0x10) == expect_events and le16(0x14) == expect_events, f"events in {le16(0x10)}, out {le16(0x14)} (expected {expect_events})"),
    (le16(0x16) == 2, f"skipped {le16(0x16)}"),
    (not any(d[0x60:0x80]), "the DIN part (0x60..0x7F) is zero in B0"),
    (mem(0xE600, 1)[0] == 0x0A, "CPUCS = 24 MHz, CLKOUT"), (mem(USBCS, 1)[0] & 0x0A == 0x02, "RENUM set, DISCON released"),
]
for ok, what in checks:
    report(ok, f"debug block: {what}")
dev.close()
print(f"sim_b0: {'all passed' if not report.fails else f'{report.fails} FAILED'}")
sys.exit(1 if report.fails else 0)
