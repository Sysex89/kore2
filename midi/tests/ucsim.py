"""
Drives SDCC's 8051 simulator, ucsim (s51), for the image tests (sim_m1.py,
sim_m2.py). ucsim is a plain 8051, not an FX2: there is no USB core, so the
FX2 registers are ordinary XDATA and the test scripts play the core by hand.

ucsim prints no prompt on a pipe, so commands are sent one at a time and
output is read until it goes quiet (or, after `run`, until "Stop at").
"""
import os
import re
import select
import shutil
import subprocess
import time


def find_call(rst, func):
    """Address of the first `lcall _func` in an SDCC .rst listing."""
    with open(rst) as f:
        for line in f:
            m = re.match(r"\s*([0-9A-F]{6}) 12 [0-9A-F]{2} [0-9A-F]{2} .*lcall\s+_" + func + r"\b", line)
            if m:
                return int(m.group(1), 16)
    raise SystemExit(f"no 'lcall _{func}' in {rst}")


class Sim:
    def __init__(self, ihx, args=()):
        """args: more s51 options, e.g. ("-S", "in=fifo,out=file") for UART0 (sim_m6.py)."""
        s51 = shutil.which("s51") or shutil.which("sdcc-s51")
        if not s51:
            raise SystemExit("s51 (ucsim, part of the sdcc package) not found")
        self.p = subprocess.Popen([s51, "-t", "8052", "-q", *args, ihx], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT)
        self._read(300)

    def _read(self, ms=150, need=None, limit=60.0):
        buf = b""
        t_end = time.time() + limit
        while time.time() < t_end:
            r, _, _ = select.select([self.p.stdout], [], [], ms / 1000)
            if r:
                ch = os.read(self.p.stdout.fileno(), 65536)
                if not ch:
                    break
                buf += ch
            elif need is None or need in buf:
                break
        return buf.decode(errors="replace")

    def cmd(self, c):
        self.p.stdin.write((c + "\n").encode())
        self.p.stdin.flush()
        return self._read(need=b"Stop at" if c == "run" else None)

    def mem(self, a, n):
        out = self.cmd(f"dump xram {a:#x} {a + n - 1:#x}")
        m = {}
        for line in out.splitlines():
            r = re.match(r"^0x([0-9a-f]{4})\s+((?:[0-9a-f]{2} ?)+)", line)
            if r:
                for i, x in enumerate(r.group(2).split()):
                    m[int(r.group(1), 16) + i] = int(x, 16)
        return [m[a + i] for i in range(n)]

    def setx(self, a, data):
        self.cmd(f"set memory xram {a:#x} " + " ".join(f"{x:#x}" for x in data))

    def close(self):
        self.p.stdin.write(b"quit\n")
        self.p.stdin.flush()
        self.p.wait(timeout=10)
