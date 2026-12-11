#!/usr/bin/env python3
"""Contact sheets of the simulator's PNGs: nine to a page, for reviewing a round."""
import glob, os, sys
from PIL import Image, ImageDraw

def main(d, names):
    files = sorted(glob.glob(os.path.join(d, "*.png")))
    files = [f for f in files if not os.path.basename(f).startswith("sheet")]
    if names:
        files = [f for f in files if any(os.path.basename(f).startswith(n) for n in names)]
    per, tw, th, cap = 9, 320, 240, 12
    for page in range(0, len(files), per):
        chunk = files[page:page + per]
        im = Image.new("RGB", (tw * 3 + 8, (th + cap + 4) * 3), (40, 40, 48))
        dr = ImageDraw.Draw(im)
        for i, f in enumerate(chunk):
            x, y = (i % 3) * (tw + 4), (i // 3) * (th + cap + 4)
            im.paste(Image.open(f).resize((tw, th), Image.NEAREST), (x, y + cap))
            dr.text((x + 2, y), os.path.basename(f)[:-4], fill=(255, 255, 255))
        out = os.path.join(d, "sheet%d.png" % (page // per))
        im.save(out)
        print(out)

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "out", sys.argv[2:])
