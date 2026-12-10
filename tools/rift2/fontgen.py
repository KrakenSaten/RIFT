#!/usr/bin/env python3
"""Generate RIFT 2 font and icon tables (R2FontData.h) from Inter.

    .venv/Scripts/python.exe tools/rift2/fontgen.py [--font PATH] [--preview out.png]

RIFT 2 draws anti-aliased text straight into the RGB565 frame buffer, so a glyph
is a 4-bit coverage map rather than a 1-bit cell. This script rasterises Inter
(SIL Open Font License 1.1, see design/rift2/FONT-LICENSE.md) at the handful of
sizes the design uses and writes them as C tables. The output is committed: the
firmware build does not need Python, Pillow or the font file.

The glyph index is one display byte. 0x20-0x7E is ASCII, 0xA0-0xFF is Latin-1
and 0x80-0x9F is Windows-1252, so the whole of Western European text is one
byte a character and wrapping can count bytes. The control range carries the
symbols the UI and the emoji fallback table use - see SYMBOLS below, which must
agree with R2Text.h.

Weights are synthesised: only Inter Regular is assumed to be installed. Each
glyph is drawn at SS times the size with a stroke of `bold` pixels (at 1x) and
box-filtered down, which gives a medium or bold that a 1x stroke cannot (its
smallest step is two whole pixels).
"""
import argparse, os, sys
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "examples", "companion_radio", "ui-rift2", "R2FontData.h")

# display byte -> code point, for the control range. Keep in step with R2Text.h.
SYMBOLS = {
    0x01: 0x25CF,  # filled circle
    0x02: 0x25CB,  # ring
    0x03: 0x2665,  # heart
    0x04: 0x25C6,  # diamond
    0x05: 0x25A0,  # filled square
    0x06: 0x2605,  # star
    0x07: 0x2606,  # hollow star
    0x08: 0x25B2,  # up triangle
    0x0B: 0x25BC,  # down triangle
    0x0C: 0x00D7,  # cross (the multiplication sign; Inter has no U+2715)
    0x0E: 'note',  # beamed notes, drawn here: Inter has none
    0x0F: 0x263C,  # sun
    0x10: 0x2713,  # check
    0x11: 0x26A0,  # warning
    0x12: 0x232B,  # backspace key
    0x13: 0x21B5,  # enter key
    0x14: 0x2423,  # space key
    0x15: 0x2026,  # ellipsis (also at 0x85)
    0x16: 0x25A1,  # hollow square: the "cannot draw this" glyph
    0x17: 0x2022,  # bullet
    0x18: 0x2191, 0x19: 0x2193, 0x1A: 0x2192, 0x1B: 0x2190,   # arrows, CP437 order
    0x1C: 0x25B6,  # right triangle
    0x1D: 0x25C0,  # left triangle
    0x1E: 0x2194,  # left-right arrow
    0x1F: 0x2195,  # up-down arrow
}

def codepoint(b):
    if b in SYMBOLS:
        return SYMBOLS[b]
    if 0x20 <= b <= 0x7E:
        return b
    if 0x80 <= b <= 0x9F:
        try:
            return ord(bytes([b]).decode("cp1252"))
        except UnicodeDecodeError:
            return None
    if b >= 0xA0:
        return b
    return None

# name, px, supersample, embolden (px at 1x), first byte, last byte, tabular digits
FONTS = [
    ("SM", 10, 8, 0.30, 0x01, 0xFF),
    ("MD", 12, 8, 0.22, 0x01, 0xFF),
    ("BD", 12, 8, 0.62, 0x01, 0xFF),
    ("LG", 16, 8, 0.70, 0x01, 0xFF),
    ("XL", 30, 4, 1.10, 0x20, 0x7E),
]

def draw_note(d, ox, oy, px, ss):
    """Two beamed notes in a px-high em box whose baseline is oy."""
    u = px * ss / 12.0
    def r(x0, y0, x1, y1): d.rectangle([ox + x0 * u, oy - y1 * u, ox + x1 * u, oy - y0 * u], fill=255)
    def e(x0, y0, x1, y1): d.ellipse([ox + x0 * u, oy - y1 * u, ox + x1 * u, oy - y0 * u], fill=255)
    r(3.0, 1.2, 4.0, 8.6); r(8.0, 1.8, 9.0, 9.2)
    d.polygon([(ox + 3.0 * u, oy - 8.6 * u), (ox + 9.0 * u, oy - 9.2 * u),
               (ox + 9.0 * u, oy - 7.4 * u), (ox + 3.0 * u, oy - 6.8 * u)], fill=255)
    e(0.8, 0.0, 4.0, 2.4); e(5.8, 0.6, 9.0, 3.0)
    return 10.0 * u

def raster(font, ch, px, ss, bold):
    """-> (image L at 1x or None, ox, oy, advance). oy is rows above the baseline."""
    big = px * ss
    W, H = big * 4, big * 3
    ox, oy = big, big * 2
    im = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(im)
    sw = int(round(bold * ss))
    if ch == 'note':
        adv = draw_note(d, ox, oy, px, ss)
    else:
        d.text((ox, oy), ch, font=font, fill=255, anchor="ls", stroke_width=sw, stroke_fill=255)
        adv = font.getlength(ch)
    small = im.reduce(ss)
    bb = small.getbbox()
    adv1 = int(round(adv / ss + bold * 1.2))
    if bb is None:
        return None, 0, 0, adv1
    # trim rows/columns that quantise to nothing
    q = small.crop(bb).point(lambda v: min(15, (v + 8) // 17))
    qb = q.getbbox()
    if qb is None:
        return None, 0, 0, adv1
    q = q.crop(qb)
    x0, y0 = bb[0] + qb[0], bb[1] + qb[1]
    return q, x0 - px, (px * 2) - y0, adv1

def build_font(path, name, px, ss, bold, first, last):
    font = ImageFont.truetype(path, px * ss)
    asc, desc = font.getmetrics()
    glyphs, bits = [], bytearray()
    digit_adv = 0
    cache = {}
    for b in range(first, last + 1):
        cp = codepoint(b)
        if cp is None:
            cache[b] = (None, 0, 0, 0)
            continue
        ch = cp if isinstance(cp, str) else chr(cp)
        cache[b] = raster(font, ch, px, ss, bold)
        if 0x30 <= b <= 0x39:
            digit_adv = max(digit_adv, cache[b][3])
    for b in range(first, last + 1):
        im, ox, oy, adv = cache[b]
        if 0x30 <= b <= 0x39 and im is not None:
            # tabular figures: one advance, the glyph centred in it
            ox += (digit_adv - adv) // 2
            adv = digit_adv
        off = len(bits)
        if im is None:
            glyphs.append((off, 0, 0, 0, 0, adv))
            continue
        w, h = im.size
        data = list(im.getdata())
        for i in range(0, len(data), 2):
            hi = data[i]
            lo = data[i + 1] if i + 1 < len(data) else 0
            bits.append((hi << 4) | lo)
        glyphs.append((off, w, h, ox, oy, adv))
    line = int(round((asc + desc) / ss))
    return dict(name=name, px=px, first=first, last=last, glyphs=glyphs, bits=bits,
                ascent=int(round(asc / ss)), descent=int(round(desc / ss)), line=line)

# ---- icons: drawn here, so the set is one family at one weight ----------------
ICON_SS = 8

def icon(w, h, fn):
    im = Image.new("L", (w * ICON_SS, h * ICON_SS), 0)
    d = ImageDraw.Draw(im)
    s = ICON_SS
    class G:
        def rect(self, x0, y0, x1, y1): d.rectangle([x0 * s, y0 * s, x1 * s - 1, y1 * s - 1], fill=255)
        def frame(self, x0, y0, x1, y1, t=1.0):
            self.rect(x0, y0, x1, y0 + t); self.rect(x0, y1 - t, x1, y1)
            self.rect(x0, y0, x0 + t, y1); self.rect(x1 - t, y0, x1, y1)
        def disc(self, cx, cy, r): d.ellipse([(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s], fill=255)
        def ring(self, cx, cy, r, t=1.0):
            d.ellipse([(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s], outline=255, width=int(t * s))
        def arc(self, cx, cy, r, a0, a1, t=1.0):
            d.arc([(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s], a0, a1, fill=255, width=int(t * s))
        def line(self, pts, t=1.0): d.line([(x * s, y * s) for x, y in pts], fill=255, width=int(t * s), joint="curve")
        def poly(self, pts): d.polygon([(x * s, y * s) for x, y in pts], fill=255)
        def cut(self, x0, y0, x1, y1): d.rectangle([x0 * s, y0 * s, x1 * s - 1, y1 * s - 1], fill=0)
        def cutline(self, pts, t=1.0): d.line([(x * s, y * s) for x, y in pts], fill=0, width=int(t * s))
    fn(G())
    return im.reduce(ICON_SS).point(lambda v: min(15, (v + 8) // 17))

def ic_person(g):  g.disc(6, 3.6, 2.4); g.poly([(1.5, 12), (2.2, 8.4), (4.2, 7.2), (7.8, 7.2), (9.8, 8.4), (10.5, 12)])
def ic_room(g):
    g.disc(4.2, 4.0, 2.0); g.poly([(0.6, 11.5), (1.2, 8.3), (2.8, 7.2), (5.6, 7.2), (7.2, 8.3), (7.8, 11.5)])
    g.disc(8.6, 3.2, 1.7); g.poly([(8.2, 6.0), (10.2, 6.0), (11.4, 7.0), (11.8, 10.0), (8.9, 10.0), (8.4, 7.6), (7.0, 6.4)])
def ic_repeater(g):
    g.line([(6, 4.2), (2.6, 12)], 1.1); g.line([(6, 4.2), (9.4, 12)], 1.1); g.line([(3.9, 9), (8.1, 9)], 1.0)
    g.disc(6, 3.4, 1.3); g.arc(6, 3.4, 4.2, 200, 250, 1.0); g.arc(6, 3.4, 4.2, 290, 340, 1.0)
def ic_sensor(g):
    g.arc(6, 7.2, 5.2, 180, 360, 1.2); g.line([(6, 7.2), (8.8, 3.8)], 1.2); g.disc(6, 7.2, 1.1); g.rect(1, 9.6, 11, 10.7)
def ic_wifi(g):
    g.arc(6, 10, 8.4, 225, 315, 1.3); g.arc(6, 10, 5.4, 225, 315, 1.3); g.arc(6, 10, 2.6, 225, 315, 1.3); g.disc(6, 9.6, 1.0)
def ic_bt(g):
    g.line([(2.8, 3.6), (8.6, 8.6), (5.8, 11.4), (5.8, 0.6), (8.6, 3.4), (2.8, 8.4)], 1.1)
def ic_mute(g):
    g.poly([(1, 4.4), (3.4, 4.4), (6.4, 1.8), (6.4, 10.2), (3.4, 7.6), (1, 7.6)])
    g.line([(8, 4.2), (11.4, 7.8)], 1.2); g.line([(11.4, 4.2), (8, 7.8)], 1.2)
def ic_sound(g):
    g.poly([(1, 4.4), (3.4, 4.4), (6.4, 1.8), (6.4, 10.2), (3.4, 7.6), (1, 7.6)])
    g.arc(6.4, 6, 2.6, 300, 60, 1.1); g.arc(6.4, 6, 4.8, 305, 55, 1.1)
def ic_gps(g):
    g.poly([(6, 12), (2.3, 6.4), (2.0, 4.6), (2.9, 2.6), (4.6, 1.3), (6, 1.0), (7.4, 1.3), (9.1, 2.6), (10, 4.6), (9.7, 6.4)])
    g.cut(4.6, 3.3, 7.4, 6.1)
def ic_lock(g):
    g.rect(2.2, 5.4, 9.8, 11.4); g.arc(6, 5.4, 2.9, 180, 360, 1.2); g.rect(3.1, 4.4, 4.3, 5.6); g.rect(7.7, 4.4, 8.9, 5.6)
def ic_draft(g):
    g.poly([(1.2, 10.8), (1.9, 8.0), (8.3, 1.6), (10.4, 3.7), (4.0, 10.1)]); g.cutline([(7.2, 2.9), (9.2, 4.9)], 0.8)
def ic_search(g): g.ring(5, 5, 3.9, 1.3); g.line([(7.9, 7.9), (11.2, 11.2)], 1.6)
def ic_tx(g):     g.poly([(6, 1.2), (10.6, 6.6), (7.3, 6.6), (7.3, 11), (4.7, 11), (4.7, 6.6), (1.4, 6.6)])
def ic_rx(g):     g.poly([(6, 10.8), (10.6, 5.4), (7.3, 5.4), (7.3, 1), (4.7, 1), (4.7, 5.4), (1.4, 5.4)])
def ic_bolt(g):   g.poly([(4.2, 0), (0.4, 5.6), (2.8, 5.6), (1.8, 10), (5.6, 4.2), (3.2, 4.2)])
def ic_hash(g):
    g.line([(4.4, 1.4), (3.2, 10.6)], 1.3); g.line([(8.6, 1.4), (7.4, 10.6)], 1.3)
    g.rect(1.4, 3.7, 10.8, 4.9); g.rect(1.0, 7.1, 10.4, 8.3)
def ic_pin(g):    g.poly([(6, 0.8), (7.6, 4.2), (11.2, 4.6), (8.5, 7.1), (9.2, 10.8), (6, 8.9), (2.8, 10.8), (3.5, 7.1), (0.8, 4.6), (4.4, 4.2)])
def ic_clock(g):  g.ring(6, 6, 5.0, 1.2); g.line([(6, 3.0), (6, 6.2), (8.2, 7.6)], 1.2)
def ic_route(g):
    g.disc(2.2, 9.8, 1.7); g.disc(9.8, 2.2, 1.7); g.line([(2.2, 9.8), (6, 9.8), (6, 2.2), (9.8, 2.2)], 1.1)
def ic_gear(g):
    g.ring(6, 6, 3.6, 1.6)
    for a in range(0, 360, 45):
        import math
        x, y = 6 + 5.1 * math.cos(math.radians(a)), 6 + 5.1 * math.sin(math.radians(a))
        g.disc(x, y, 1.0)
def ic_home(g):   g.poly([(6, 1), (11.4, 6), (9.8, 6), (9.8, 11), (7.2, 11), (7.2, 7.6), (4.8, 7.6), (4.8, 11), (2.2, 11), (2.2, 6), (0.6, 6)])
def ic_cmd(g):    g.frame(0.8, 2.2, 11.2, 9.8, 1.1); g.line([(3, 4.6), (4.9, 6), (3, 7.4)], 1.0); g.rect(6, 7, 9, 8)

ICONS = [("PERSON", 12, 12, ic_person), ("ROOM", 12, 12, ic_room), ("REPEATER", 12, 12, ic_repeater),
         ("SENSOR", 12, 12, ic_sensor), ("WIFI", 12, 12, ic_wifi), ("BT", 12, 12, ic_bt),
         ("MUTE", 12, 12, ic_mute), ("SOUND", 12, 12, ic_sound), ("GPS", 12, 12, ic_gps),
         ("LOCK", 12, 12, ic_lock), ("DRAFT", 12, 12, ic_draft), ("SEARCH", 12, 12, ic_search),
         ("TX", 12, 12, ic_tx), ("RX", 12, 12, ic_rx), ("BOLT", 6, 10, ic_bolt), ("HASH", 12, 12, ic_hash),
         ("STAR", 12, 12, ic_pin), ("CLOCK", 12, 12, ic_clock), ("ROUTE", 12, 12, ic_route),
         ("GEAR", 12, 12, ic_gear), ("HOME", 12, 12, ic_home), ("CMD", 12, 12, ic_cmd)]

def pack(im):
    data = list(im.getdata())
    out = bytearray()
    for i in range(0, len(data), 2):
        out.append((data[i] << 4) | (data[i + 1] if i + 1 < len(data) else 0))
    return out

def emit(fonts, icons, path):
    """Declarations in the header, the tables themselves in one .cpp.

    A table defined `static const` in a header is a separate copy in every file
    that includes it - and nine screens include this one. The first build of
    RIFT 2 carried the fonts nine times over, 300KB of flash, before this was
    split.
    """
    H = ["// GENERATED by tools/rift2/fontgen.py - do not edit.",
         "// Glyphs rasterised from Inter (c) The Inter Project Authors, SIL OFL 1.1.",
         "#pragma once", "#include <stdint.h>", "",
         "struct R2Glyph { uint16_t off; uint8_t w, h; int8_t ox, oy; uint8_t adv; };",
         "struct R2Font  { const uint8_t* bits; const R2Glyph* glyphs; uint8_t first, last;",
         "                 uint8_t px, ascent, descent, line; };",
         "struct R2Icon  { const uint8_t* bits; uint8_t w, h; };", ""]
    C = ["// GENERATED by tools/rift2/fontgen.py - do not edit.",
         "// Glyphs rasterised from Inter (c) The Inter Project Authors, SIL OFL 1.1.",
         '#include "R2FontData.h"', ""]
    total = 0
    for f in fonts:
        n = f["name"]
        total += len(f["bits"]) + 7 * len(f["glyphs"])
        H.append("extern const R2Font R2_FONT_%s;" % n)
        C.append("static const uint8_t R2_BITS_%s[] = {" % n)
        b = f["bits"]
        for i in range(0, len(b), 24):
            C.append("  " + ",".join(str(x) for x in b[i:i + 24]) + ",")
        C.append("};")
        C.append("static const R2Glyph R2_GLYPHS_%s[] = {" % n)
        for i in range(0, len(f["glyphs"]), 4):
            C.append("  " + " ".join("{%d,%d,%d,%d,%d,%d}," % g for g in f["glyphs"][i:i + 4]))
        C.append("};")
        C.append("extern const R2Font R2_FONT_%s = { R2_BITS_%s, R2_GLYPHS_%s, %d, %d, %d, %d, %d, %d };" %
                 (n, n, n, f["first"], f["last"], f["px"], f["ascent"], f["descent"], f["line"]))
        C.append("")
    H.append("")
    for name, w, h, im in icons:
        b = pack(im)
        total += len(b)
        H.append("extern const R2Icon R2_IC_%s;" % name)
        C.append("static const uint8_t R2_ICBITS_%s[] = {%s};" % (name, ",".join(str(x) for x in b)))
        C.append("extern const R2Icon R2_IC_%s = { R2_ICBITS_%s, %d, %d };" % (name, name, w, h))
    H.append("")
    H.append("// %d bytes of tables, in R2FontData.cpp" % total)
    with open(path, "w", newline="\n") as fh:
        fh.write("\n".join(H) + "\n")
    with open(os.path.splitext(path)[0] + ".cpp", "w", newline="\n") as fh:
        fh.write("\n".join(C) + "\n")
    return total

def preview(fonts, icons, path):
    W, H = 640, 420
    im = Image.new("RGB", (W, H), (0, 0, 0))
    px = im.load()
    def text(f, x, y, s, col=(255, 255, 255)):
        for c in s.encode("cp1252", "replace"):
            if c < f["first"] or c > f["last"]: continue
            off, w, h, ox, oy, adv = f["glyphs"][c - f["first"]]
            for j in range(h):
                for i in range(w):
                    k = j * w + i
                    v = f["bits"][off + k // 2]
                    a = (v >> 4) if k % 2 == 0 else (v & 15)
                    if a:
                        X, Y = x + ox + i, y - oy + j
                        if 0 <= X < W and 0 <= Y < H:
                            px[X, Y] = tuple(col[t] * a // 15 for t in range(3))
            x += adv
        return x
    y = 14
    sample = "Sitter på hassleråsen nå.. skrudd opp i tårn  0123456789  ÆØÅ æøå  The quick brown fox, #public @TJ"
    for f in fonts:
        text(f, 4, y + f["ascent"], f["name"] + "  " + sample)
        y += f["line"] + 6
        if f["first"] <= 1:
            text(f, 4, y + f["ascent"], "".join(chr(b) for b in range(1, 32) if b in SYMBOLS).encode("latin1").decode("latin1"))
            y += f["line"] + 6
    x = 4
    for name, w, h, icn in icons:
        d = list(icn.get_flattened_data()) if hasattr(icn, "get_flattened_data") else list(icn.getdata())
        for j in range(h):
            for i in range(w):
                a = d[j * w + i]
                if a: px[x + i, y + j] = (a * 17, a * 17, a * 17)
        x += w + 6
    im.resize((W * 2, H * 2), Image.NEAREST).save(path)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--font", default="C:/Windows/Fonts/Inter_Regular.ttf")
    ap.add_argument("--preview")
    ap.add_argument("--out", default=OUT)
    a = ap.parse_args()
    fonts = [build_font(a.font, *f) for f in FONTS]
    icons = [(n, w, h, icon(w, h, fn)) for n, w, h, fn in ICONS]
    total = emit(fonts, icons, a.out)
    print("wrote %s: %d bytes of tables" % (os.path.normpath(a.out), total))
    for f in fonts:
        print("  %s %dpx ascent %d descent %d line %d" % (f["name"], f["px"], f["ascent"], f["descent"], f["line"]))
    if a.preview:
        preview(fonts, icons, a.preview)

if __name__ == "__main__":
    main()
