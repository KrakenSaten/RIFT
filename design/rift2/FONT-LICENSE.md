# The typeface

RIFT 2's text is **Inter**, designed by Rasmus Andersson.

> Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter)

Inter is licensed under the **SIL Open Font License, Version 1.1**. The licence is
published, with an FAQ, at <https://openfontlicense.org>; the copy that ships with
the font is `LICENSE.txt` in <https://github.com/rsms/inter>.

## What is in this repository

Not the font. `examples/companion_radio/ui-rift2/R2FontData.cpp` holds bitmaps:
about 1,100 glyphs rasterised from Inter Regular at five pixel sizes, as 4-bit
coverage maps, by `tools/rift2/fontgen.py`. The medium and bold weights are
synthesised by that script (a fractional-pixel stroke at eight times the size,
filtered down); they are not Inter's own Medium or Bold.

The OFL permits this: the font may be used, embedded, modified and redistributed,
including inside other software, provided it is not sold by itself and that the
copyright notice and licence travel with it. This file is that notice for the
derived bitmaps. Inter has no Reserved Font Name.

**Before a release:** add the licence text itself beside this file as `OFL.txt`,
copied from the font's own distribution rather than retyped. It is not here yet
because this work was done without fetching anything from the network, and a
licence should not be reproduced from memory.

## Regenerating

```
.venv/Scripts/python.exe tools/rift2/fontgen.py --font path/to/Inter-Regular.ttf --preview fonts.png
```

Needs Pillow, which the project venv has. Any OFL or similarly licensed font with
Latin-1 coverage can be substituted; the sizes and weights are the `FONTS` table at
the top of the script. The symbols in the control range (arrows, the check, the
key caps in the legend) come from the same font; the twenty-two icons and the
beamed-notes glyph are drawn by the script itself and are part of RIFT, under its
MIT licence.
