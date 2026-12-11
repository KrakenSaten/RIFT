#!/usr/bin/env python3
"""Turn the simulator's raw RGB565 frames into PNGs (2x, nearest) and a sheet."""
import glob, os, struct, sys
from PIL import Image

W, H = 320, 240

def load(path):
    raw = open(path, "rb").read()
    px = struct.unpack("<%dH" % (W * H), raw)
    out = bytearray(W * H * 3)
    for i, v in enumerate(px):
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        out[i * 3] = (r << 3) | (r >> 2)
        out[i * 3 + 1] = (g << 2) | (g >> 4)
        out[i * 3 + 2] = (b << 3) | (b >> 2)
    return Image.frombytes("RGB", (W, H), bytes(out))

def main(d):
    names = []
    for p in sorted(glob.glob(os.path.join(d, "*.rgb565"))):
        im = load(p)
        name = os.path.splitext(os.path.basename(p))[0]
        im.resize((W * 2, H * 2), Image.NEAREST).save(os.path.join(d, name + ".png"))
        os.remove(p)
        names.append(name)
    print("%d png in %s" % (len(names), d))

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "out")
