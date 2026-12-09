#!/usr/bin/env python3
"""Joins rtl/*.v into one source for ISE: CLOCK.v (CLOCK first, the ROMs last).
   Needs the project's async_fifo beside it, as GFX3D_TOP does."""
import os, re

HERE = os.path.dirname(os.path.abspath(__file__))
RTL = os.path.join(HERE, "..", "rtl")
ORDER = ["clock_top.v", "w7_rx.v", "w7_ctrl.v", "w7_text.v", "w7_out.v", "w7_pix.v", "w7_roms.v"]

HEAD = """`timescale 1ns/1ps
`default_nettype none

// ============================================================================
// CLOCK.v -- the Windows 7 style clock for the Spartan-6 board, in one file:
//   CLOCK (top, GFX3D_TOP's ports), w7_rx, w7_ctrl, w7_text, w7_dec, w7_out,
//   w7_canvas, w7_pix, w7_blend, w7_dly, w7_cordic, w7_hand and the ROMs
//   (Open Sans glyphs, metrics, strings, quarter sine).
// Also needs async_fifo, as GFX3D_TOP. Made by tools/make_clock_v.py from rtl/.
// ============================================================================
"""

def body(fn):
    s = open(os.path.join(RTL, fn)).read()
    s = re.sub(r"^`timescale[^\n]*\n", "", s, flags=re.M)
    s = re.sub(r"^`default_nettype[^\n]*\n", "", s, flags=re.M)
    return s.strip("\n") + "\n"

def main():
    out = os.path.normpath(os.path.join(HERE, "..", "CLOCK.v"))
    parts = [HEAD] + ["\n" + body(fn) for fn in ORDER] + ["\n`default_nettype wire\n"]
    text = "".join(parts).replace("\r\n", "\n")
    with open(out, "w", newline="\n") as f:
        f.write(text)
    mods = re.findall(r"^module\s+(\w+)", text, flags=re.M)
    print(f"{out}: {len(text.splitlines())} lines, modules: {', '.join(mods)}")

if __name__ == "__main__":
    main()
