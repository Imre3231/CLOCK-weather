#!/usr/bin/env python3
"""Vectors for tb_pix: frame constants, the text canvas, the expected frame (model)."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "model"))
import numpy as np
import w7model as M

def main(out, wide, hms, date, hour12=1, monday=0):
    clk = M.Clock()
    clk.boot()
    clk.packet(M.make_packet(*date, *hms, wide=wide, hour12=hour12, monday=monday))
    k = clk.consts()
    order = ["wide", "show_hands", "show_cal", "cxf", "ax", "ay", "bx", "rule_x0", "rule_x1", "rule_y",
             "box_x0", "box_x1", "box_y0", "box_y1"]
    with open(os.path.join(out, "consts.hex"), "w") as f:
        for n in order:
            f.write(f"{k[n] & 0xFFFF:04X}\n")
        for v in k["hv"]:
            f.write(f"{v & 0xFFFF:04X}\n")
    with open(os.path.join(out, "canvas.hex"), "w") as f:
        f.write("\n".join(f"{v:02X}" for v in clk.canvas) + "\n")
    fb = clk.fb.reshape(-1, 3)
    with open(os.path.join(out, "expect.hex"), "w") as f:
        f.write("\n".join(f"{(r << 16) | (g << 8) | b:06X}" for r, g, b in fb) + "\n")
    clk.image().save(os.path.join(out, "expect.png"))

if __name__ == "__main__":
    out = sys.argv[1]; wide = int(sys.argv[2])
    os.makedirs(out, exist_ok=True)
    main(out, wide, (8, 38, 2), (12, 11, 11), monday=1 - wide)     # 4:3 Monday first, 16:9 Sunday
    print("vectors in", out)
