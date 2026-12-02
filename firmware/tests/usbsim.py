"""
A USB-MIDI host for fw-B's images in ucsim (s51), shared by sim_b0.py and
sim_b1.py. ucsim is a plain 8051 with no USB core, so the FX2 registers are
ordinary XDATA and this module plays the core:
  EP0   writes a SETUP packet into SETUPDAT, raises SUDAV, and reads EP0BUF,
        EP0BCL and EP0CS after a main-loop pass (as fw/tests/sim_m1.py did, tag research-2026-12).
  EP2   (host to device) holds a queue of packets. The firmware gives a buffer
        back by writing EP2BCL; a breakpoint right after each such write lets
        the script do what the core does at that moment: load the next packet
        (EP2FIFOBUF, EP2BCH/L, EMPTY clear) or set EMPTY.
  EP6   (device to host) has two buffers: a breakpoint after each EP6BCL write
        collects the packet, and FULL is set while both wait for the host.
The breakpoints are found in SDCC's listings (.rst), so they follow the code.
"""
import os
import re

from ucsim import Sim, find_call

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


class Device:
    def __init__(self, ihx, rst, sim_args=()):
        rstdir = os.path.dirname(rst)
        self.rearm_at = after_writes(os.path.join(rstdir, "umidi.rst"), EP2BCL) + \
            after_writes(os.path.join(rstdir, "usb.rst"), EP2BCL)
        self.commit_at = after_writes(os.path.join(rstdir, "umidi.rst"), EP6BCL)
        assert len(self.rearm_at) >= 3 and len(self.commit_at) == 1, (self.rearm_at, self.commit_at)
        self.loop_top = find_call(rst, "usb_poll")
        self.loop_end = find_call(rst, "umidi_flush") + 3
        self.sim = Sim(ihx, sim_args)
        self.cmd, self.mem, self.setx = self.sim.cmd, self.sim.mem, self.sim.setx
        self.out_queue = []  # host packets waiting for EP2
        self.in_got = []     # IN packets the firmware committed, in order
        self.in_waiting = 0  # of them, still in the two EP6 buffers
        self.rearms = 0
        self.auto_take = False  # the host takes each IN packet as it is committed
        self.extra_stops = {}   # address -> name, more breakpoints a script sets (stop())
        for a in self.rearm_at + self.commit_at + [self.loop_end]:
            self.cmd(f"break {a:#x}")
        self.loop_end_on = True

    def boot(self):
        """Runs usb_renumerate (1.5 s on the simulated Timer 0) and the inits, to the main loop."""
        self.cmd(f"break {self.loop_top:#x}")
        out = self.cmd("run")
        while not re.findall(r"\nF 0x0*%x\b" % self.loop_top, out):  # usb_ep_init's re-arms stop on the way
            self.rearms += 1
            out = self.cmd("run")
        self.cmd(f"clear {self.loop_top:#x}")
        self.setx(USBCS, [0x82])  # HSM | RENUM: the host granted high speed
        self.setx(EP2CS, [EMPTY])
        self.setx(EP6CS, [0])

    def ep2_load(self):
        if self.out_queue:
            p = self.out_queue.pop(0)
            if p:
                self.setx(EP2FIFOBUF, list(p))
            self.setx(EP2BCH, [len(p) >> 8])
            self.setx(EP2BCL, [len(p) & 0xFF])
            self.setx(EP2CS, [0])
        else:
            self.setx(EP2CS, [EMPTY])

    def host_send(self, p):
        self.out_queue.append(bytes(p))
        if self.mem(EP2CS, 1)[0] & EMPTY:
            self.ep2_load()

    def host_take(self):
        """The host reads every IN packet waiting."""
        self.in_waiting = 0
        self.setx(EP6CS, [0])

    def loop_end_break(self, on):
        """With it off, run_until() runs through main-loop passes without stopping."""
        if on != self.loop_end_on:
            self.cmd(f"{'break' if on else 'clear'} {self.loop_end:#x}")
            self.loop_end_on = on

    def stop(self, addr, name):
        """A breakpoint of the script's own, reported by run_until() as `name`."""
        self.cmd(f"break {addr:#x}")
        self.extra_stops[addr] = name

    def run_until(self, *names, limit=500):
        """Runs, playing the core at each of its breakpoints, until a stop in
        `names` ('rearm', 'commit', 'loop_end', or a stop() name). Returns it."""
        for _ in range(limit):
            out = self.cmd("run")
            m = re.findall(r"\nF 0x([0-9a-f]+)", out)
            pc = int(m[-1], 16) if m else None
            if pc in self.rearm_at:
                self.rearms += 1
                self.ep2_load()
                name = "rearm"
            elif pc in self.commit_at:
                n = self.mem(EP6BCL, 1)[0]
                self.in_got.append(bytes(self.mem(EP6FIFOBUF, n)) if n <= 64 else b"?" * n)
                self.in_waiting += 1
                if self.auto_take:
                    self.host_take()
                elif self.in_waiting >= 2:
                    self.setx(EP6CS, [FULL])
                name = "commit"
            elif pc == self.loop_end:
                name = "loop_end"
            elif pc in self.extra_stops:
                name = self.extra_stops[pc]
            else:
                raise SystemExit(f"stopped at {pc}: {out[-400:]}")
            if name in names:
                return name
        raise SystemExit(f"no {names} in {limit} stops")

    def run_to_end(self):
        """Runs to the end of the main-loop pass."""
        self.loop_end_break(True)
        self.run_until("loop_end")

    def setup(self, s):
        """One SETUP through one pass. Returns (acknowledged, bytes of the last EP0 packet)."""
        self.setx(EP0CS, [0])
        self.setx(EP0BCL, [UNTOUCHED])
        self.setx(SETUPDAT, s)
        self.setx(USBIRQ, [1])
        self.run_to_end()
        self.setx(USBIRQ, [0])  # the core clears SUDAV when firmware writes 1 to it; ucsim's memory does not
        cs = self.mem(EP0CS, 1)[0]
        bcl = self.mem(EP0BCL, 1)[0]
        sent = 0 if bcl == UNTOUCHED else bcl
        return (cs & 0x81) == 0x80, bytes(self.mem(EP0BUF, sent)) if sent else b""

    def close(self):
        self.sim.close()


class Report:
    def __init__(self):
        self.fails = 0

    def __call__(self, ok, text):
        print(f"{'ok  ' if ok else 'FAIL'} {text}")
        self.fails += not ok
