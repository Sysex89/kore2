#!/usr/bin/env python3
"""Reference model of the NI service's knob (endless pot) handling, reconstructed
by reading NIHardwareService.exe (x86) and cross-checked against the Linux
decode_erp. NOT validated against hardware. See FIRMWARE_NOTES.md 5.3.

Raw input per knob: two bytes (a, b), the two 90-degree-shifted tapers.
"""
H, L = 268, -7                 # high / low peak (Knob ctor 0x4015e0)
R = H - L                      # 275
M = (H + L) // 2 if (H + L) >= 0 else -((-(H + L)) // 2)   # 130 (truncate toward zero)

def decode(a, b):
    """Knob::decode (0x401250). Returns fraction of a turn in [0,1)."""
    weight_b = abs(M - a) - (R / 2 - 100) / 2
    weight_b = max(0.0, min(100.0, weight_b))
    weight_a = 100.0 - weight_b
    if a < M:
        pos_b = (b - L) + 1.5 * R
        if pos_b >= 2 * R:
            pos_b -= 2 * R
    else:
        pos_b = (H - b) + R / 2
    if b > M:
        pos_a = a - L
    else:
        pos_a = (H - a) + R
    return (pos_a * weight_a + pos_b * weight_b) / (100.0 * 2 * R)

class Filter:
    """Plausibility filter (0x401020). Returns True if (a,b) should be used,
    False if the last accepted pair should be used instead."""
    BASE = 9                    # Controller vtable slot 33 (0x4411c0): mov al, 9
    TICK = 10                   # int(1000.0 / 100.0) added per processed sample
    def __init__(self, flag_2c=False):
        self.pa = self.pb = 0           # +0x48/+0x49 pending (last received)
        self.aa = self.ab = 0           # +0x4a/+0x4b accepted
        self.count = 0                  # +0x4c
        self.da = self.db = 0           # +0x50/+0x54 trend vs pending
        self.la = self.lb = 0           # +0x58/+0x5c direction of last accepted move
        self.flag = flag_2c             # +0x2c
    def check(self, a, b):
        if self.pa == 0 and self.pb == 0:
            self.pa = self.aa = a
            self.pb = self.ab = b
            return False
        self.count += self.TICK
        s = abs(a - self.aa) + abs(b - self.ab)
        if s == 0:
            return False
        t = self.BASE
        if self.count < 5000: t -= 1
        if self.count < 1000: t -= 1
        if self.count < 10000:
            if (a > self.aa and self.la == 1) or (a < self.aa and self.la == -1): t -= 1
            if (b > self.ab and self.lb == 1) or (b < self.ab and self.lb == -1): t -= 1
        # geometry check around the 110..150 band
        flag = None
        if a < 110:
            if b > 150: flag = 1
            elif b < 110: flag = 0
        elif a > 150:
            if b > 150: flag = 0
            elif b < 110: flag = 1
        if flag is not None:
            up_a, dn_a = a > self.aa, a < self.aa
            up_b, dn_b = b > self.ab, b < self.ab
            same = (up_a and up_b) or (dn_a and dn_b)
            opp = (up_a and dn_b) or (dn_a and up_b)
            if same:
                t += 3 if flag == 0 else -1
            elif opp:
                t += 3 if flag == 1 else -1
        if a in (0, 0xFF): self.da = 0; t -= 1
        if b in (0, 0xFF): self.db = 0; t -= 1
        if a > self.pa: t -= self.da; self.da = 1
        elif a < self.pa: t += self.da; self.da = -1
        if b > self.pb: t -= self.db; self.db = 1
        elif b < self.pb: t += self.db; self.db = -1
        if self.flag: t -= 3
        if s >= t:
            if a > self.aa: self.la = 1
            elif a < self.aa: self.la = -1
            if b > self.ab: self.lb = 1
            elif b < self.ab: self.lb = -1
            self.aa = self.pa = a
            self.ab = self.pb = b
            self.count = 0
            return True
        self.pa, self.pb = a, b
        return False

def tri(x):
    x %= 2 * R
    return L + x if x <= R else H - (x - R)

def taper_pair(theta):
    """Synthetic tapers for a turn position theta in [0, 2R)."""
    return round(tri(theta)), round(tri(theta + R / 2))

if __name__ == "__main__":
    # 1. decode reproduces the turn position on clean synthetic signals
    worst = 0.0
    for i in range(0, 550):
        a, b = taper_pair(float(i))
        err = abs(decode(a, b) - i / 550.0)
        err = min(err, 1 - err)
        worst = max(worst, err)
    print(f"decode vs synthetic turn position: worst error {worst*360:.2f} degrees")
    assert worst * 360 < 6.0
    # 2. filter: a stationary knob with +-2 counts of noise reports nothing
    f = Filter(); n = 0
    a, b = taper_pair(100.0)
    f.check(a, b)
    import random; random.seed(1)
    for _ in range(2000):
        n += f.check(a + random.choice((-2, -1, 0, 1, 2)), b + random.choice((-2, -1, 0, 1, 2)))
    print("noise-only samples accepted (of 2000):", n)
    assert n < 40
    # 3. filter: a slow genuine turn is tracked
    f = Filter(); acc = 0
    for i in range(0, 275, 1):
        a, b = taper_pair(float(i)); acc += f.check(a, b)
    print("accepted samples during a half-turn, one step per sample:", acc)
    assert acc > 20
    print("ok")
