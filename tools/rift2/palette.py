#!/usr/bin/env python3
"""Contrast of every RIFT 2 theme role, computed in the space the panel uses.

    python tools/rift2/palette.py            print the table
    python tools/rift2/palette.py --check    exit 1 if a pairing is under its floor

The values are read out of R2Gfx.h, not copied here, so the table cannot drift
from the firmware. A colour is taken through RGB565 and back before its luminance
is measured: quantising to 5-6-5 moves luminance enough to cross a threshold, and
the classic palette shipped one pairing at 2.16:1 that looked like a colour choice.
"Compute, do not judge" is that project's rule; this is the tool for it.

Floors: 4.5:1 for text, 3.0:1 for a shape that carries meaning with no text in it.

The red theme is held to 2.5:1 for everything, and that is physics rather than
leniency: pure red against black is 5.25:1 and nothing in one channel can exceed
it. It is for dark-adapted eyes with the panel the only light in view, where the
complaint is too much light, not too little contrast. What the check still catches
there is the failure the first version had - a role or a hue landing near black.
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "examples", "companion_radio", "ui-rift2", "R2Gfx.h")
ROLES = ["bg", "panel", "ink", "ink2", "ink3", "line", "accent", "on_accent", "hi",
         "sel_bg", "sel_ink", "ok", "warn", "on_warn"]
NAMES = ["night", "day", "red"]

def rgb(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))

def red_filter(c):
    # Gfx::map() in R2Gfx.h, restated: roles pass, anything with green or blue in
    # it is lifted into the top third of the red channel
    if (c & 0x07FF) == 0:
        return c
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    lum = (r * 54 * 2 + g * 183 + b * 19 * 2) >> 8
    return (21 + (lum * 10) // 63) << 11

def lum(c):
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = rgb(c)
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)

def contrast(a, b):
    la, lb = lum(a), lum(b)
    if la < lb: la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)

def themes():
    src = open(SRC, encoding="utf-8").read()
    body = src[src.index("static const Theme THEMES"):]
    body = body[:body.index("};")]
    out = []
    for block in re.findall(r"\{([^{}]*THEME_[A-Z]+\s*)\}", body):
        vals = [int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]{4}", block)]
        assert len(vals) == len(ROLES), block
        out.append(dict(zip(ROLES, vals)))
    assert len(out) == 3
    return out

# (foreground role, background role, floor, what it is)
PAIRS = [
    ("ink", "bg", 4.5, "body text"),
    ("ink2", "bg", 4.5, "secondary text"),
    ("ink3", "bg", 4.5, "labels and meta"),
    ("hi", "bg", 4.5, "emphasised text"),
    ("ok", "bg", 4.5, "delivered, live"),
    ("warn", "bg", 4.5, "warning text"),
    ("on_accent", "accent", 4.5, "text on an amber fill"),
    ("sel_ink", "sel_bg", 4.5, "text on the focused row"),
    ("bg", "ok", 4.5, "text on the LIVE block"),
    ("on_warn", "warn", 4.5, "text on a warning fill"),
    ("bg", "ink", 4.5, "text on a toast"),
    ("ink", "panel", 4.5, "text on a raised band"),
    ("sel_bg", "bg", 3.0, "the focused row against the field"),
    ("ink2", "bg", 3.0, "bars and marks"),
]
# Identity colours from RiftLogic.h: four channels and eight more for names. Each
# must be text on both fields, which is what confines them to one band of lightness.
IDENTITY = [0x73E0, 0x0429, 0x631E, 0xD170, 0x039C, 0xB81F, 0x63EC, 0xE00B, 0xB1BC, 0x9334, 0x2BD7, 0xD814]

def main():
    check = "--check" in sys.argv
    bad = 0
    for name, t in zip(NAMES, themes()):
        f = red_filter if name == "red" else (lambda c: c)
        print("\n%s" % name.upper())
        for role in ROLES:
            c = f(t[role])
            print("  %-10s 0x%04X  #%02X%02X%02X" % ((role, c) + rgb(c)))
        print("  pairings")
        for fg, bg, floor, what in PAIRS:
            if name == "red": floor = 2.5
            r = contrast(f(t[fg]), f(t[bg]))
            flag = "" if r >= floor else "   <-- under %.1f" % floor
            if r < floor: bad += 1
            print("    %-10s on %-9s %5.2f:1  %s%s" % (fg, bg, r, what, flag))
        worst = min(contrast(f(c), f(t["bg"])) for c in IDENTITY)
        # In the red theme hue is gone by design; identity there is the name itself.
        floor = 2.5 if name == "red" else 4.5
        flag = "" if worst >= floor else "   <-- under %.1f" % floor
        if worst < floor: bad += 1
        print("    identity colours, worst on bg  %5.2f:1%s" % (worst, flag))
    if check and bad:
        print("\n%d pairing(s) under their floor" % bad)
        sys.exit(1)

if __name__ == "__main__":
    main()
