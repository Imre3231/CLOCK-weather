#!/usr/bin/env python3
"""Fonts for the CLOCK renderer: 4 bpp anti-aliased Open Sans, two sets.

Set 0 (4:3) is rendered by FreeType at its pixel size. Set 1 (16:9) is drawn
at 8x, squeezed to 3/4 width and box-filtered, because a 16:9 monitor widens
the 640 px frame by 4/3. Fonts per set: 0 = calendar, 1 = header, 2 = time.
Codes 0x01 / 0x02 are the header's left / right arrows, 0x03-0x05 its a, o, u
with acute (Hungarian month names).

Glyph data: 4-bit coverage, row-major over the ink box, packed 4 pixels per
16-bit word (pixel 0 in bits 15:12); every glyph starts on a word.
"""
import json, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

OS = "/usr/share/fonts/truetype/google-fonts/ofl/opensans/OpenSans[wdth,wght].ttf"
ASCII = [chr(c) for c in range(0x20, 0x7F)]
TIME_CH = list(" 0123456789:AMP")
# Header font extras: the arrows, and a, o, u acute (Hungarian month names) as codes 3, 4, 5
ACUTE = {"\x03": "\u00e1", "\x04": "\u00f3", "\x05": "\u00fa"}
HDR = ASCII + ["\x01", "\x02"] + list(ACUTE)
# (pixel size, characters) per font, per set
SETS = [
    [(11, ASCII), (12, HDR), (30, TIME_CH)],     # 4:3
    [(13, ASCII), (14, HDR), (30, TIME_CH)],     # 16:9, squeezed
]
SS = 8                                                          # supersampling for set 1


def q4(v):
    return (v * 15 + 127) // 255


def arrow(size, right):
    """Triangle arrow glyph, coverage 0..255, drawn 8x and box-filtered."""
    h = max(5, round(size * 0.62)); w = max(3, round(h * 0.55))
    big = Image.new("L", (w * SS, h * SS), 0)
    d = ImageDraw.Draw(big)
    pts = [(0, 0), (w * SS, h * SS / 2), (0, h * SS)] if right else [(w * SS, 0), (0, h * SS / 2), (w * SS, h * SS)]
    d.polygon(pts, fill=255)
    return np.array(big.resize((w, h), Image.BOX)).astype(int), w, h


def render_font(size, chars, squeeze):
    """Returns height, baseline and per-char (advance, ink_x, ink_w, rows) with rows = 2D q4 array."""
    f = ImageFont.truetype(OS, size * (SS if squeeze else 1))
    f.set_variation_by_name(b"Regular")
    asc, desc = f.getmetrics()
    m = size * (SS if squeeze else 1)
    out = {}
    for ch in chars:
        if ch in "\x01\x02":
            continue
        real = ACUTE.get(ch, ch)
        adv = f.getlength(real)
        img = Image.new("L", (int(adv) + 3 * m, asc + desc + 2 * m), 0)
        ImageDraw.Draw(img).text((m, m + asc), real, font=f, fill=255, anchor="ls")
        if squeeze:                                             # to 3/4 width, 1/SS scale
            wb = img.width - img.width % SS; hb = img.height - img.height % SS
            img = img.crop((0, 0, wb, hb)).resize((wb * 3 // (4 * SS), hb // SS), Image.BOX)
            ox, oy = m * 3 / (4 * SS), (m + asc) / SS
            adv = adv * 3 / (4 * SS)
        else:
            ox, oy = m, m + asc
        out[ch] = (int(round(adv)), np.array(img).astype(int), ox, oy)
    # shared vertical crop: rows with ink in any glyph
    top, bot = 10**6, -1
    for adv, a, ox, oy in out.values():
        rows = np.where(q4(a).max(axis=1) > 0)[0]
        if len(rows):
            top = min(top, rows[0] - oy); bot = max(bot, rows[-1] - oy)
    top = int(np.floor(top)); bot = int(np.ceil(bot))
    height, baseline = bot - top + 1, -top
    glyphs = {}
    for ch, (adv, a, ox, oy) in out.items():
        oyi = int(round(oy)); oxi = int(round(ox))
        band = np.zeros((height, a.shape[1]), int)
        for r in range(height):
            sr = oyi + top + r
            if 0 <= sr < a.shape[0]:
                band[r] = a[sr]
        band = q4(band)
        cols = np.where(band.max(axis=0) > 0)[0]
        if len(cols) == 0:
            glyphs[ch] = (adv, 0, 0, np.zeros((height, 0), int))
        else:
            x0, x1 = cols[0], cols[-1]
            glyphs[ch] = (adv, int(x0 - oxi), int(x1 - x0 + 1), band[:, x0:x1 + 1])
    for code, right in (("\x01", False), ("\x02", True)):
        if code in chars:
            a, w, h = arrow(size, right)
            band = np.zeros((height, w), int)
            y0 = baseline - round(size * 0.36) - h // 2
            band[y0:y0 + h] = q4(a)
            glyphs[code] = (w + 1, 0, w, band)
    return height, baseline, glyphs


def build():
    fonts, data = [], []
    for s, specs in enumerate(SETS):
        for fi, (size, chars) in enumerate(specs):
            height, baseline, glyphs = render_font(size, chars, s == 1)
            table = {}
            for ch in chars:
                adv, ix, iw, px = glyphs[ch]
                flat = list(px.flatten())
                flat += [0] * (-len(flat) % 4)
                off = len(data)
                for i in range(0, len(flat), 4):
                    data.append(int((flat[i] << 12) | (flat[i + 1] << 8) | (flat[i + 2] << 4) | flat[i + 3]))
                table[ord(ch)] = dict(off=off, adv=int(adv), ix=int(ix), iw=int(iw))
            fonts.append(dict(set=s, font=fi, size=size, height=int(height), baseline=int(baseline), glyphs=table))
    return fonts, data


if __name__ == "__main__":
    fonts, data = build()
    json.dump(dict(fonts=fonts, data=data), open(sys.argv[1] if len(sys.argv) > 1 else "model/fonts.json", "w"))
    for f in fonts:
        g = f["glyphs"]; dig = sorted({g[ord(c)]["adv"] for c in "0123456789"})
        print(f"set {f['set']} font {f['font']} {f['size']:2d}px: height {f['height']} baseline {f['baseline']}"
              f" glyphs {len(g)} digit advance {dig}")
    print("data words", len(data))
