#!/usr/bin/env python3
"""Vectors for tb_clock: the PIC's packet bytes in steps, and the model's frame after each step.
   steps.hex: per step {bytes low, bytes high, compare, us between its packets}; pkts.hex: the bytes;
   exp_<step>.hex: 640 x 480 RGB.
   A step's packets are time packets (dicts) or rectangles: ("rect", x0, y0, w, h, seed),
   ("cut", ..., data bytes sent) or ("badsum", ...)."""
import os, sys
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "model"))
import w7model as M

SEQ = [0]

def pkt_bytes(p, bad=False):
    b = [0xA5, 0x5A, 0xC3, 0x3C, p["flags"], p["hour"], p["minute"], p["second"], p["day"], p["month"],
         p["year"], p["weekday"], p["lead"], p["mdays"], p["pdays"], SEQ[0] & 255]
    SEQ[0] += 1
    b.append((-sum(b[4:])) & 255)
    if bad:
        b[16] ^= 0x40
    return b

def P(y, mo, d, h, mi, s, **kw):
    return M.make_packet(y, mo, d, h, mi, s, **kw)

def pattern(w, h, seed):
    """Pixels of a test rectangle: gradients and stripes, no byte 0xA5 (so no sync inside)."""
    y, x = np.mgrid[0:h, 0:w]
    r = (x * 255 // max(w - 1, 1) + seed * 37) % 256
    g = (y * 255 // max(h - 1, 1) + seed * 91) % 256
    b = ((x // 8 + y // 8 + seed) % 2) * 160 + 40
    rgb = np.stack([r, g, b], -1)
    return np.where(rgb == 0xA5, 0xA4, rgb)

def rect(x0, y0, w, h, seed):
    return ("rect", x0, y0, w, h, seed)

def page(seed):
    """A full screen in bands of 40 rows, as the PIC sends a forecast page."""
    return [rect(0, y, 640, 40, seed + y) for y in range(0, 480, 40)]

def steps(fail):
    M = dict(monday=1)                                   # the PIC's defaults: 4:3, 12-hour, Monday
    W = dict(wide=1)
    W24 = dict(wide=1, hour12=0, monday=1)
    HU = dict(hu=1, hour12=0, monday=1)
    HUW = dict(hu=1, hour12=0, monday=1, wide=1)
    if fail:
        return [("boot", [], 1),
                ("first", [P(26, 12, 5, 5, 0, 0, **M)], 1),
                ("tick", [P(26, 12, 5, 5, 0, 1, **M)], 1)]
    return [("boot",     [], 1),
            ("first",    [P(12, 11, 11, 8, 38, 2, **M)], 1),
            ("tick",     [P(12, 11, 11, 8, 38, 3, **M)], 1),
            ("midnight", [P(12, 11, 12, 0, 0, 0, **M)], 1),
            ("same",     [P(12, 11, 12, 0, 0, 0, **M)], 1),
            ("wide",     [P(12, 11, 12, 0, 0, 1, **W)], 1),
            ("24h_mon",  [P(12, 11, 12, 0, 0, 2, **W24)], 1),
            ("run0",     [P(12, 11, 12, 0, 0, 3, run=0, **W24)], 1),
            ("run1",     [P(12, 11, 12, 0, 0, 4, **W24)], 1),
            ("hour",     [P(12, 11, 12, 12, 59, 59, **W24)], 1),
            ("badsum",   [(P(12, 11, 12, 13, 0, 0, **W24), "bad")], 1),
            ("burst",    [P(12, 11, 12, 13, 0, 1, **W24), P(12, 11, 30, 13, 0, 2, **W24),
                          P(12, 12, 1, 13, 0, 3, **W24)], 1),
            ("abort",    [P(12, 12, 1, 13, 0, 4), P(12, 12, 1, 13, 0, 5, run=0)], 0),     # while composing
            ("back",     [P(12, 12, 1, 13, 0, 6)], 1),
            ("abort2",   [P(12, 12, 1, 13, 0, 7, **W), P(12, 12, 1, 13, 0, 8, run=0, **W)], 0, 9000),
            ("back2",    [P(12, 12, 1, 13, 0, 9, **W)], 1),
            ("june",     [P(25, 6, 1, 23, 59, 59)], 1),
            ("leap",     [P(24, 2, 29, 9, 5, 7, **W)], 1),
            ("hu",       [P(26, 12, 9, 6, 51, 0, **HU)], 1),
            ("hu_tick",  [P(26, 12, 9, 6, 51, 1, **HU)], 1),
            ("panel",    [rect(4, 332, 150, 145, 1)], 1),
            ("full_rect", [P(26, 12, 9, 6, 51, 2, **HUW), rect(458, 40, 182, 400, 2)], 1),   # waits for the frame
            ("run0",     [P(26, 12, 9, 6, 51, 3, run=0, **HUW)], 1),
            ("page",     page(3), 1),
            ("back",     [P(26, 12, 9, 6, 51, 18, **HU)], 1),
            ("cut",      [("cut", 600, 10, 20, 10, 4, 100)], 1),                   # given up
            ("after_cut", [P(26, 12, 9, 6, 51, 19, **HU)], 1),
            ("bad_rect", [("badsum", 300, 200, 10, 10, 5)], 1),
            ("edges",    [rect(0, 0, 1, 1, 6), rect(639, 479, 1, 1, 7), rect(0, 240, 640, 1, 8)], 1)]

def main(out, fail):
    os.makedirs(out, exist_ok=True)
    clk = M.Clock()
    clk.boot(post_fail=fail)
    allb, st = [], []
    for i, (name, pk, cmp, *gap) in enumerate(steps(fail)):
        n = 0
        for p in pk:
            if isinstance(p, tuple) and p[0] in ("rect", "cut", "badsum"):
                kind, x0, y0, w, h, seed = p[:6]
                rgb = pattern(w, h, seed)
                b = M.blit_bytes(x0, y0, w, h, rgb)
                if kind == "badsum":
                    b[12] ^= 0x01
                elif kind == "cut":                      # the first bytes only; whole pixels written
                    b = b[:13 + p[6]]
                    k = p[6] // 3
                    flat = clk.fb[y0:y0 + h, x0:x0 + w].reshape(-1, 3)
                    flat[:k] = rgb.reshape(-1, 3)[:k]
                    clk.fb[y0:y0 + h, x0:x0 + w] = flat.reshape(h, w, 3)
                else:
                    clk.blit(x0, y0, w, h, rgb)
                allb += b; n += len(b)
                continue
            bad = isinstance(p, tuple)
            p = p[0] if bad else p
            b = pkt_bytes(p, bad)
            allb += b; n += len(b)
            if not bad:
                clk.packet(p)
        st += [n & 0xFFFF, n >> 16, cmp, gap[0] if gap else 0]
        if cmp:
            with open(os.path.join(out, f"exp_{i}.hex"), "w") as f:
                fb = clk.fb.reshape(-1, 3)
                f.write("\n".join(f"{(r << 16) | (g << 8) | b:06X}" for r, g, b in fb) + "\n")
        clk.image().save(os.path.join(out, f"step_{i:02d}_{name}.png"))
    with open(os.path.join(out, "pkts.hex"), "w") as f:
        f.write("\n".join(f"{v:02X}" for v in allb) + "\n")
    with open(os.path.join(out, "steps.hex"), "w") as f:
        f.write("\n".join(f"{v:04X}" for v in st) + "\n")
    print(f"{len(st) // 4} steps, {len(allb)} bytes in {out}")

if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0)
