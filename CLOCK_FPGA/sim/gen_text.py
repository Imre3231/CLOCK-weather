#!/usr/bin/env python3
"""Vectors for tb_text: canvas before, w7_text inputs, canvas after (model)."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "model"))
import numpy as np
import w7model as M

def save(d, pre, ins, post):
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "pre.hex"), "w") as f:
        f.write("\n".join(f"{v:02X}" for v in pre) + "\n")
    with open(os.path.join(d, "post.hex"), "w") as f:
        f.write("\n".join(f"{v:02X}" for v in post) + "\n")
    with open(os.path.join(d, "ins.hex"), "w") as f:
        f.write("\n".join(f"{v:02X}" for v in ins) + "\n")

def inputs(cal, flags, t, post_fail):
    wide, h12, mon, hu = (flags >> 1) & 1, (flags >> 2) & 1, (flags >> 3) & 1, (flags >> 4) & 1
    t = t or dict(hour=0, minute=0, second=0, day=1, month=1, year=0, lead=1, mdays=31, pdays=31)
    return [cal, wide, int(t is not None and "weekday" in t), post_fail, h12, mon,
            t["hour"], t["minute"], t["second"], t["day"], t["month"], t["year"], t["lead"], t["mdays"], t["pdays"],
            hu]

def main(out):
    rng = np.random.default_rng(7)
    rand = lambda: rng.integers(0, 128, 65536)
    cases = []
    # waiting and SDRAM screens
    for pf in (0, 1):
        c = M.Clock(); pre = rand(); c.canvas = pre.copy(); c.boot(post_fail=pf)
        cases.append((f"boot{pf}", pre, inputs(1, 0, None, pf), c.canvas.copy()))
    # SDRAM failed, Hungarian: the message in place of the time
    c = M.Clock(); c.boot(post_fail=1)
    p = M.make_packet(26, 12, 9, 6, 51, 0, hu=1, hour12=0, monday=1)
    pre = rand(); c.canvas = pre.copy(); c.packet(p)
    cases.append(("fail_hu", pre, inputs(1, p["flags"], c.t, 1), c.canvas.copy()))
    # full compositions
    dates = [((12, 11, 11, 8, 38, 2), dict()),
             ((26, 12, 5, 0, 0, 0), dict(wide=1, hour12=0, monday=1)),
             ((24, 2, 29, 12, 59, 59), dict(wide=1)),
             ((26, 2, 1, 23, 7, 9), dict(monday=1)),            # Monday start, lead 6
             ((25, 6, 1, 13, 45, 30), dict(hour12=0)),          # Sunday 1 June 2025: lead 7
             ((99, 9, 30, 9, 5, 0), dict(wide=1, monday=1)),
             ((26, 3, 9, 6, 51, 0), dict(hu=1, hour12=0, monday=1)),          # Hungarian: marcius
             ((26, 9, 30, 23, 59, 59), dict(hu=1, hour12=0, monday=1, wide=1)),  # szeptember, 16:9
             ((27, 1, 1, 0, 0, 0), dict(hu=1, hour12=0, monday=0)),           # januar, Sunday start
             ((26, 10, 25, 12, 0, 0), dict(hu=1, monday=1))]                  # oktober, 12-hour
    clocks = []
    for i, (d, kw) in enumerate(dates):
        c = M.Clock(); c.boot()
        p = M.make_packet(*d, **kw)
        pre = rand(); c.canvas = pre.copy(); c.packet(p)
        cases.append((f"full{i}", pre, inputs(1, p["flags"], c.t, 0), c.canvas.copy()))
        clocks.append((c, d, kw))
    # time only: the calendar region must stay as it was
    for i, (c, d, kw) in enumerate(clocks[:3]):
        y, mo, dd, h, mi, se = d
        p = M.make_packet(y, mo, dd, (h + 5) % 24, (mi + 17) % 60, (se + 31) % 60, **kw)
        pre = c.canvas.copy(); pre[0:0xC000] = rand()[0:0xC000]
        c.canvas = pre.copy(); rects = c.packet(p)
        assert len(rects) == 2, rects
        cases.append((f"time{i}", pre, inputs(0, p["flags"], c.t, 0), c.canvas.copy()))
    names = []
    for name, pre, ins, post in cases:
        save(os.path.join(out, name), pre, ins, post)
        names.append(name)
    with open(os.path.join(out, "cases.txt"), "w") as f:
        f.write("\n".join(names) + "\n")
    print(len(cases), "cases in", out)

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "v_text")
