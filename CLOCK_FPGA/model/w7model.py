#!/usr/bin/env python3
"""Bit-exact model of CLOCK (the Windows 7 style clock renderer).

Integer arithmetic only, as the RTL does it: coordinates in 1/64 pixel (Q.6),
CORDIC radius and angle (full circle = 61440, one minute = 1024), alphas
0..256, blends c + (((C - c) * a) >> 8) per 8-bit channel. Python's >> on
negative numbers is the RTL's >>> (floor).
"""
import json, math, os
import numpy as np

W, H = 640, 480
HERE = os.path.dirname(os.path.abspath(__file__))

# ---------------------------------------------------------------- colours (24-bit RGB)
COL = dict(
    BG_T=0xFFFFFF, BG_B=0xE9EEF3, SHADOW=0x000000,
    BZ_LT=0xF7F8FA, BZ_DK=0xA7AEB7, BZ_EDGE=0x6E7681, BZ_IN=0x9097A0,
    FACE_T=0xF7F8FA, FACE_B=0xD5E1E8, GLASS=0xFFFFFF,
    DOT=0xAEB8C1, MARK=0x3B4E59, HAND=0x2F434E, SEC=0x26292C, CAP=0x1F313A, CAP_HL=0x788C96,
    TODAY_FT=0xE4F0FD, TODAY_FB=0xC9DFFA, TODAY_EDGE=0x6C9BD6, RULE=0xDCE2E8,
)
# text colour index -> colour
TPAL = [0x1E1E1E, 0x8E8E8E, 0x1D5DB0, 0x3A4651, 0x282828, 0xC41E1E, 0x1E1E1E, 0x1E1E1E]
T_TEXT, T_GREY, T_TODAY, T_TIME, T_ARROW, T_WARN = range(6)
TXA = [(c * 256 + 7) // 15 for c in range(16)]                    # 4-bit coverage -> alpha

# ---------------------------------------------------------------- dial geometry (Q.6)
CY = 212
R64, RF64 = 170 * 64, 160 * 64
ATAN = [round(math.atan(2.0 ** -i) / (2 * math.pi) * 61440) for i in range(14)]
INV_K = 39797                                                     # 1 / CORDIC gain, Q.16
QSIN = [round(32767 * math.sin(2 * math.pi * j / 4096)) for j in range(1024)]   # quarter-wave ROM


def sin_rom(i):
    """sin(2 pi i / 4096) in Q1.15 from the quarter-wave ROM, as the RTL reads it."""
    q, j = (i >> 10) & 3, i & 1023
    v = QSIN[j] if not q & 1 else (32767 if j == 0 else QSIN[1024 - j])
    return -v if q & 2 else v


SIN = [sin_rom(i) for i in range(4096)]

RD, RHO2, INV2RHO = 9165, 112 * 112, 293                          # minute dots: ring, radius^2, 1/(2 radius)
RCM, HLM, HWM = 9011, 666, 109                                    # hour marks: centre radius, half length, half width
def _slope(L, hw0, hw1):
    return round((hw1 - hw0) / L * 65536)
HANDS = [  # length, tail, half-width at the centre, taper slope (Q.16), colour
    (5325, 0, 218, _slope(5325, 218, 128), "HAND"),
    (8192, 0, 179, _slope(8192, 179, 96), "HAND"),
    (9216, 2458, 54, 0, "SEC"),
]
SH_OX, SH_OY = 141, 205                                           # hand shadow offset (2.2, 3.2) px
DS_OX, DS_OY, R_SH = 128, 256, 177 * 64                           # drop shadow offset (2, 4) px, outer radius
GL_X, GL_Y, GL_R = 88 * 64, 200 * 64, 15872                       # glass circle centre (-88, -200) px, radius
R_CAP = 416                                                       # cap radius 6.5 px

# ---------------------------------------------------------------- layout per mode (frame-buffer pixels)
LAYOUT = [
    dict(cxf=336, fset=0, ax=4, ay=135, pitch=20, c0=2, rmarg=4, hdr=13, cx=72, alx=3, arx=141,
         wd=36, rule=41, row0=56, rowp=19, top0=44, bw=140,
         bx=336 - 128, dial=(154, 518), cal_w=160),
    dict(cxf=320, fset=1, ax=18, ay=123, pitch=21, c0=3, rmarg=3, hdr=15, cx=76, alx=4, arx=149,
         wd=41, rule=47, row0=64, rowp=22, top0=50, bw=147,
         bx=320 - 128, dial=(183, 457), cal_w=160),
]
BY, TIME_BASE, MSG_BASE = 394, 37, 30
DIAL_Y = (32, 395)
MONTHS = ["January", "February", "March", "April", "May", "June", "July", "August", "September",
          "October", "November", "December"]
WDAYS = ["Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"]
# Hungarian (flags bit 4): header "2012. november"; codes 3, 4, 5 are the header font's a, o, u acute
ACUTE = {"\x03": "\u00e1", "\x04": "\u00f3", "\x05": "\u00fa"}
MONTHS_HU = ["janu\x03r", "febru\x03r", "m\x03rcius", "\x03prilis", "m\x03jus", "j\x05nius", "j\x05lius",
             "augusztus", "szeptember", "okt\x04ber", "november", "december"]
WDAYS_HU = ["V", "H", "K", "Sze", "Cs", "P", "Szo"]
MSG_WAIT = "Waiting for the time from the PIC32"
MSG_SDRAM = "SDRAM test failed"
MSG_SDRAM_HU = "SDRAM-teszt hiba"


def rgb(c):
    return np.array([(c >> 16) & 255, (c >> 8) & 255, c & 255], np.int64)


def lerp(a, b, t):
    """a, b: (..., 3) or (3,) int; t: alpha 0..256 broadcast over channels."""
    return a + (((b - a) * t[..., None]) >> 8)


def blend(c, col, a):
    return c + (((col - c) * a[..., None]) >> 8)


def cov(d):                                                       # signed distance (Q.6) -> alpha 0..256
    return np.clip(32 - d, 0, 64) * 4


# ---------------------------------------------------------------- fonts
class Fonts:
    def __init__(self, path=os.path.join(HERE, "fonts.json")):
        j = json.load(open(path))
        self.data = j["data"]
        self.f = {}
        for f in j["fonts"]:
            self.f[(f["set"], f["font"])] = (f["height"], f["baseline"], {int(k): v for k, v in f["glyphs"].items()})

    def width(self, s, fi, text):
        return sum(self.f[(s, fi)][2][ord(c)]["adv"] for c in text)

    def pixels(self, s, fi, ch):
        h, b, g = self.f[(s, fi)]
        e = g[ord(ch)]
        n = e["iw"] * h
        out = []
        for i in range(n):
            w = self.data[e["off"] + (i >> 2)]
            out.append((w >> (12 - 4 * (i & 3))) & 15)
        return e, np.array(out, np.int64).reshape(h, e["iw"]) if n else np.zeros((h, 0), np.int64)


def cordic(x, y, angle=True):
    """Vectoring CORDIC on int64 arrays: magnitude (Q.6) and angle atan2(y, x) in 0..61439."""
    neg = x < 0
    x = np.where(neg, -x, x); y = np.where(neg, -y, y)
    z = np.where(neg, 30720, 0)
    for i in range(14):
        pos = y >= 0
        x, y, z = (np.where(pos, x + (y >> i), x - (y >> i)),
                   np.where(pos, y - (x >> i), y + (x >> i)),
                   np.where(pos, z + ATAN[i], z - ATAN[i]))
    r = (x * INV_K) >> 16
    return r, np.where(z < 0, z + 61440, z)


# ---------------------------------------------------------------- the renderer
class Clock:
    def __init__(self, fonts=None):
        self.fonts = fonts or Fonts()
        self.canvas = np.zeros(65536, np.int64)                   # {colour[6:4], coverage[3:0]}
        self.fb = np.zeros((H, W, 3), np.int64)
        self.t = None                                             # shown time and date (None: waiting)
        self.flags = 0
        self.post_fail = 0
        self.need_full = True

    # ---- per-frame setup
    def hand_vectors(self, t):
        h, m, s = t["hour"], t["minute"], t["second"]
        out = []
        for a in ((h % 12) * 3600 + m * 60 + s, (m * 60 + s) * 12, s * 720):
            i = ((a * 6214) >> 16) & 4095
            sn, cs = SIN[i], SIN[(i + 1024) & 4095]
            du = (SH_OX * sn - SH_OY * cs) >> 15
            dv = (SH_OX * cs + SH_OY * sn) >> 15
            out.append((sn, cs, du, dv))
        return out

    def draw_text(self, region, s, fi, colour, align, ref_x, base_y, text):
        base_addr, rows = (0x0000, 192) if region == 0 else (0xC000, 64)
        h, b, g = self.fonts.f[(s, fi)]
        w = self.fonts.width(s, fi, text)
        pen = ref_x if align == "L" else ref_x - w if align == "R" else ref_x - (w >> 1)
        for ch in text:
            e, px = self.fonts.pixels(s, fi, ch)
            for r in range(h):
                yy = base_y - b + r
                for c in range(e["iw"]):
                    xx = pen + e["ix"] + c
                    a = px[r, c]
                    if a and 0 <= xx < 256 and 0 <= yy < rows:
                        k = base_addr + (yy << 8) + xx
                        if a > (self.canvas[k] & 15):
                            self.canvas[k] = (colour << 4) | a
            pen += e["adv"]

    def compose_calendar(self, t, L, s, monday, hu):
        self.canvas[0x0000:0xC000] = 0
        if t is None:
            return
        yy = t["year"]
        hdr = (f"20{yy // 10}{yy % 10}. {MONTHS_HU[t['month'] - 1]}" if hu else
               f"{MONTHS[t['month'] - 1]}, 20{yy // 10}{yy % 10}")
        self.draw_text(0, s, 1, T_TEXT, "C", L["cx"], L["hdr"], hdr)
        self.draw_text(0, s, 1, T_ARROW, "L", L["alx"], L["hdr"], "\x01")
        self.draw_text(0, s, 1, T_ARROW, "R", L["arx"], L["hdr"], "\x02")
        for i in range(7):                                        # Hungarian names centred: Sze, Szo
            ref = L["c0"] + (i + 1) * L["pitch"] - L["rmarg"]
            if hu:
                self.draw_text(0, s, 0, T_TEXT, "C", ref - (7 if s else 6), L["wd"], WDAYS_HU[(i + monday) % 7])
            else:
                self.draw_text(0, s, 0, T_TEXT, "R", ref, L["wd"], WDAYS[(i + monday) % 7])
        lead, md, pd = t["lead"], t["mdays"], t["pdays"]
        for c in range(42):
            if c < lead:
                n, col = pd - lead + 1 + c, T_GREY
            elif c < lead + md:
                n = c - lead + 1
                col = T_TODAY if n == t["day"] else T_TEXT
            else:
                n, col = c - lead - md + 1, T_GREY
            row, cc = divmod(c, 7)
            self.draw_text(0, s, 0, col, "R", L["c0"] + (cc + 1) * L["pitch"] - L["rmarg"],
                           L["row0"] + row * L["rowp"], str(n))

    def compose_time(self, t, s, hour12, hu=0):
        self.canvas[0xC000:0x10000] = 0
        if self.post_fail:
            self.draw_text(1, s, 1, T_WARN, "C", 128, MSG_BASE, MSG_SDRAM_HU if hu else MSG_SDRAM)
        elif t is None:
            self.draw_text(1, s, 1, T_GREY, "C", 128, MSG_BASE, MSG_WAIT)
        else:
            h = t["hour"]
            if hour12:
                hh = h - 12 if h > 12 else 12 if h == 0 else h
                txt = f"{hh}:{t['minute']:02d}:{t['second']:02d} " + ("AM" if h < 12 else "PM")
            else:
                txt = f"{h:02d}:{t['minute']:02d}:{t['second']:02d}"
            self.draw_text(1, s, 2, T_TIME, "C", 128, TIME_BASE, txt)

    def consts(self):
        """Frame constants as the RTL's control hands them to the pixel pipeline."""
        wide = (self.flags >> 1) & 1
        L, t = LAYOUT[wide], self.t
        k = dict(wide=wide, show_hands=int(t is not None), show_cal=int(t is not None), cxf=L["cxf"],
                 ax=L["ax"], ay=L["ay"], bx=L["bx"], rule_y=L["ay"] + L["rule"],
                 rule_x0=L["ax"] + L["c0"] + 1, rule_x1=L["ax"] + L["c0"] + L["bw"] - 1,
                 box_x0=0, box_x1=0, box_y0=0, box_y1=0, hv=[0] * 12)
        if t is not None:
            row, col = divmod(t["lead"] + t["day"] - 1, 7)
            k["box_x0"] = L["ax"] + L["c0"] + col * L["pitch"]; k["box_x1"] = k["box_x0"] + L["pitch"] - 1
            k["box_y0"] = L["ay"] + L["top0"] + row * L["rowp"]; k["box_y1"] = k["box_y0"] + L["rowp"] - 2
            k["hv"] = [v for hand in self.hand_vectors(t) for v in hand]
        return k

    # ---- pixels
    def shade(self, xs, ys):
        """RGB (N, 3) for pixel coordinates xs, ys (int arrays)."""
        wide = (self.flags >> 1) & 1
        L = LAYOUT[wide]
        t = self.t
        xs = xs.astype(np.int64); ys = ys.astype(np.int64)
        C = {k: rgb(v) for k, v in COL.items()}

        X0 = ((xs - L["cxf"]) << 6) + 32
        X = (X0 * 87381) >> 16 if wide else X0
        Y = ((ys - CY) << 6) + 32
        r, th = cordic(-Y, X)
        rs, _ = cordic(X - DS_OX, Y - DS_OY)
        rg, _ = cordic(X + GL_X, Y + GL_Y)

        # background
        c = lerp(C["BG_T"], C["BG_B"], np.minimum((ys * 137) >> 8, 256))

        # calendar rule and today box
        ax, ay = L["ax"], L["ay"]
        rule = (ys == ay + L["rule"]) & (xs >= ax + L["c0"] + 1) & (xs <= ax + L["c0"] + L["bw"] - 1)
        if t is not None:
            c = np.where(rule[:, None], C["RULE"], c)
            idx = t["lead"] + t["day"] - 1
            row, col = divmod(idx, 7)
            bx0 = ax + L["c0"] + col * L["pitch"]; bx1 = bx0 + L["pitch"] - 1
            by0 = ay + L["top0"] + row * L["rowp"]; by1 = by0 + L["rowp"] - 2
            inb = (xs >= bx0) & (xs <= bx1) & (ys >= by0) & (ys <= by1)
            edge = (xs == bx0) | (xs == bx1) | (ys == by0) | (ys == by1)
            fill = lerp(C["TODAY_FT"], C["TODAY_FB"], np.minimum((ys - by0) * 14, 256))
            c = np.where((inb & edge)[:, None], C["TODAY_EDGE"], np.where(inb[:, None], fill, c))

        # drop shadow
        u = np.clip(R_SH - rs, 0, 576)
        c = blend(c, C["SHADOW"], (((u * u) >> 2) * 2848) >> 22)

        # bezel
        tb = np.clip(128 + ((Y * 848 + X * 385) >> 16), 0, 256)
        bez = lerp(C["BZ_LT"], C["BZ_DK"], tb)
        e = np.abs(r - RF64 - 224)
        hl = (np.clip(256 - ((e * 77) >> 6), 0, 256) * 154) >> 8
        bez = lerp(bez, C["BZ_LT"], hl)
        c = blend(c, bez, cov(r - R64))
        c = blend(c, C["BZ_EDGE"], (cov(np.abs(r - R64 + 51) - 51) * 230) >> 8)
        c = blend(c, C["BZ_IN"], cov(np.abs(r - RF64 - 38) - 38))

        # face with the glass highlight
        tf = np.clip(((Y + RF64) * 819) >> 16, 0, 256)
        face = lerp(C["FACE_T"], C["FACE_B"], tf)
        ga = (np.clip(((GL_R - rg) * 57) >> 8, 0, 256) * 141) >> 8
        face = lerp(face, C["GLASS"], ga)
        a_face = cov(r - RF64)
        c = blend(c, face, a_face)

        # minute dots and hour marks
        tick = th >> 10; f = th & 1023
        up = f >= 512
        nt = np.where(up, tick + 1, tick); nt = np.where(nt == 60, 0, nt)
        df = np.where(up, f - 1024, f)
        hour = (nt % 5) == 0
        rk = (np.minimum(r, 16383) * 1716) >> 8
        dp = (rk * df) >> 16
        drc = np.clip(r - RD, -255, 255); dpc = np.clip(dp, -255, 255)
        sq = drc * drc + dpc * dpc
        dd = ((sq - RHO2) * INV2RHO) >> 16
        c = blend(c, C["DOT"], np.where(hour, 0, cov(dd)))
        dm = np.maximum(np.abs(dp) - HWM, np.abs(r - RCM) - HLM)
        c = blend(c, C["MARK"], np.where(hour, cov(dm), 0))

        # hands, their shadows, the cap
        if t is not None:
            hv = self.hand_vectors(t)
            sh = np.zeros_like(r)
            ds_all = []
            for (sn, cs, du, dv), (Lh, T, hw0, sl, _) in zip(hv, HANDS):
                uu = (X * sn - Y * cs) >> 15
                vv = (X * cs + Y * sn) >> 15
                for k, (u_, v_) in enumerate(((uu, vv), (uu - du, vv - dv))):
                    hw = hw0 + ((np.clip(u_, 0, Lh) * sl) >> 16)
                    d = np.maximum(np.abs(v_) - hw, np.maximum(u_ - Lh, -u_ - T))
                    if k == 0:
                        ds_all.append(d)
                    else:
                        sh = np.maximum(sh, np.clip(32 - ((d * 85) >> 8), 0, 64))
            a_sh = (((sh * 51) >> 6) * a_face) >> 8
            c = blend(c, C["SHADOW"], a_sh)
            for d, (_, _, _, _, colname) in zip(ds_all, HANDS):
                c = blend(c, C[colname], cov(d))
        q = np.minimum((X + 128) ** 2 + (Y + 128) ** 2, 131071)
        tc = (np.clip(256 - ((q * 202) >> 16), 0, 256) * 154) >> 8
        capc = lerp(C["CAP"], C["CAP_HL"], tc)
        c = blend(c, capc, cov(r - R_CAP))

        # text canvas
        inA = (xs >= ax) & (xs < ax + 256) & (ys >= ay) & (ys < ay + 192)
        inB = (xs >= L["bx"]) & (xs < L["bx"] + 256) & (ys >= BY) & (ys < BY + 64)
        addr = np.where(inA, ((ys - ay) << 8) + (xs - ax),
                        np.where(inB, 0xC000 + ((ys - BY) << 8) + (xs - L["bx"]), -1))
        ent = np.where(addr >= 0, self.canvas[np.maximum(addr, 0)], 0)
        a_tx = np.array(TXA, np.int64)[ent & 15]
        tcol = np.array([rgb(v) for v in TPAL])[(ent >> 4) & 7]
        c = blend(c, tcol, a_tx)
        return c

    def render_rect(self, x0, x1, y0, y1):
        ys, xs = np.mgrid[y0:y1 + 1, x0:x1 + 1]
        self.fb[y0:y1 + 1, x0:x1 + 1] = self.shade(xs.ravel(), ys.ravel()).reshape(y1 - y0 + 1, x1 - x0 + 1, 3)

    # ---- frame control, as the RTL's scheduler
    def frame(self, t, flags, cal_dirty, full):
        self.t, self.flags = t, flags
        wide, hour12, monday, hu = (flags >> 1) & 1, (flags >> 2) & 1, (flags >> 3) & 1, (flags >> 4) & 1
        L = LAYOUT[wide]
        if full or cal_dirty:
            self.compose_calendar(t, L, L["fset"], monday, hu)
        self.compose_time(t, L["fset"], hour12, hu)
        rects = []
        if full:
            rects.append((0, W - 1, 0, H - 1))
        else:
            rects.append((L["dial"][0], L["dial"][1], DIAL_Y[0], DIAL_Y[1]))
            rects.append((L["bx"], L["bx"] + 255, BY, BY + 63))
            if cal_dirty:
                rects.append((L["ax"], L["ax"] + L["cal_w"] - 1, L["ay"], L["ay"] + 191))
        for rc in rects:
            self.render_rect(*rc)
        return rects

    def boot(self, post_fail=0):
        self.post_fail = post_fail
        return self.frame(None, 0, True, True)

    def packet(self, p):
        """p: dict with flags and the time fields, as clock_link.h. Returns the rects drawn."""
        if not (p["flags"] & 1):                                  # RUN = 0: draw nothing, full frame later
            self.need_full = True
            return []
        keys = ("hour", "minute", "second", "day", "month", "year", "weekday", "lead", "mdays", "pdays")
        t = {k: p[k] for k in keys}
        full = self.need_full or self.t is None or (p["flags"] & 0x1E) != (self.flags & 0x1E)
        cal = full or any(t[k] != self.t[k] for k in ("day", "month", "year", "weekday", "lead", "mdays", "pdays"))
        if not full and not cal and all(t[k] == self.t[k] for k in keys):
            return []
        self.need_full = False
        return self.frame(t, p["flags"], cal, full)

    def blit(self, x0, y0, w, h, rgb):
        """A rectangle packet: rgb is h x w x 3; written over whatever the frame holds."""
        assert 1 <= w and 1 <= h and x0 + w <= W and y0 + h <= H
        self.fb[y0:y0 + h, x0:x0 + w] = np.asarray(rgb, np.int64).reshape(h, w, 3)

    def image(self):
        from PIL import Image
        return Image.fromarray(self.fb.astype(np.uint8))


def blit_bytes(x0, y0, w, h, rgb):
    """The PIC's rectangle packet: sync A5 5A C3 3B, x0, y0, w, h (16-bit, high byte first),
    check (bytes 4..12 sum to 0), then R, G, B of each pixel, row by row."""
    b = [0xA5, 0x5A, 0xC3, 0x3B, x0 >> 8, x0 & 255, y0 >> 8, y0 & 255, w >> 8, w & 255, h >> 8, h & 255]
    b.append((-sum(b[4:])) & 255)
    return b + [int(v) for v in np.asarray(rgb, np.int64).reshape(-1)]


def make_packet(year, month, day, hour, minute, second, wide=0, hour12=1, monday=0, run=1, hu=0):
    """The PIC's packet fields (clock_link.c), from a date."""
    import datetime
    d = datetime.date(2000 + year, month, day)
    wd = (d.weekday() + 1) % 7
    first = (datetime.date(2000 + year, month, 1).weekday() + 1) % 7
    lead = (first + 7 - monday) % 7 or 7
    nxt = datetime.date(2000 + year + (month == 12), month % 12 + 1, 1)
    mdays = (nxt - datetime.date(2000 + year, month, 1)).days
    pdays = (datetime.date(2000 + year, month, 1) - datetime.timedelta(days=1)).day
    flags = run | (wide << 1) | (hour12 << 2) | (monday << 3) | (hu << 4)
    return dict(flags=flags, hour=hour, minute=minute, second=second, day=day, month=month, year=year,
                weekday=wd, lead=lead, mdays=mdays, pdays=pdays)


if __name__ == "__main__":                                       # previews in the current folder
    clk = Clock()
    clk.boot()
    clk.image().save("model_wait.png")
    for wide in (0, 1):
        for hu in (0, 1):
            clk.packet(make_packet(12, 11, 11, 8, 38, 2, wide=wide, monday=1, hu=hu, hour12=1 - hu))
            clk.image().save(f"model_{'169' if wide else '43'}{'_hu' if hu else ''}.png")
    print("ok")
