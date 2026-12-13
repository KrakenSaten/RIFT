#!/usr/bin/env python3
"""Hold the dual-mesh partition table to its promises.

    python tools/rift-dual/check_partitions.py [--umsh PATH_TO_UMSHNO_COPY]

The migration from a stock RIFT device is a partition-table rewrite and nothing
else. That is only non-destructive if every row that holds something on an
existing device keeps its offset and size exactly, and if the rows UMSHNO gains
come out of space nothing reads. This checks both, plus the layout rules the ESP
bootloader and the two engines depend on. Exit status is the number of failures.

With --umsh it also checks that UMSHNO's copy of the table (which its image build
embeds) describes the same flash, row for row: the two engines must agree on the
layout, or one writes where the other keeps something.
"""

import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DUAL = os.path.join(HERE, "..", "..", "variants", "lilygo_tdeck", "partitions_rift_dual.csv")

FLASH = 16 * 1024 * 1024

# The Arduino core's default_16MB.csv, which every RIFT device has been flashed
# with (boards/t-deck.json). Copied rather than read from ~/.platformio so the
# check means the same thing in CI and on a desk.
STOCK = {
    "nvs":      ("data", "nvs",      0x9000,   0x5000),
    "otadata":  ("data", "ota",      0xE000,   0x2000),
    "app0":     ("app",  "ota_0",    0x10000,  0x640000),
    "app1":     ("app",  "ota_1",    0x650000, 0x640000),
    "spiffs":   ("data", "spiffs",   0xC90000, 0x360000),
    "coredump": ("data", "coredump", 0xFF0000, 0x10000),
}

# Rows that hold user state or the MeshCore engine on an existing device.
KEPT = ("nvs", "otadata", "app0", "spiffs", "coredump")


def parse(path):
    rows = {}
    order = []
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            cols = [c.strip() for c in line.split(",")]
            name, typ, sub, off, size = cols[:5]
            rows[name] = (typ, sub, int(off, 0), int(size, 0))
            order.append(name)
    return rows, order


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--umsh", help="UMSHNO's copy of the dual table")
    args = ap.parse_args()

    fails = []

    def check(ok, what):
        print(("  ok    " if ok else "  FAIL  ") + what)
        if not ok:
            fails.append(what)

    rows, order = parse(DUAL)
    print("partitions_rift_dual.csv")

    # 1. Nothing an existing device holds moves.
    for name in KEPT:
        check(rows.get(name) == STOCK[name], "%s is exactly as default_16MB.csv has it" % name)

    # 2. The engines' rows exist, with the types each engine looks up.
    check(rows.get("app1", ("",))[0:2] == ("app", "ota_1"), "app1 is the second OTA slot")
    for label in ("umsh", "chat", "r2cfg"):
        check(label in rows and rows[label][0] == "data", "%s exists as a data partition (found by label)" % label)

    # 3. UMSHNO's rows come only out of the old app1 - space no engine reads.
    s_typ, s_sub, s_off, s_size = STOCK["app1"]
    for name in ("app1", "chat", "r2cfg", "umsh"):
        if name in rows:
            _, _, off, size = rows[name]
            check(off >= s_off and off + size <= s_off + s_size,
                  "%s lies inside the old app1 (0x%X..0x%X)" % (name, s_off, s_off + s_size))

    # 4. The layout rules.
    spans = sorted((r[2], r[2] + r[3], n) for n, r in rows.items())
    for (a0, a1, an), (b0, b1, bn) in zip(spans, spans[1:]):
        check(a1 <= b0, "%s and %s do not overlap" % (an, bn))
    check(spans[0][0] >= 0x9000, "nothing below 0x9000 (bootloader and the table itself)")
    check(spans[-1][1] <= FLASH, "everything inside 16 MB")
    for name, (typ, _, off, size) in rows.items():
        align = 0x10000 if typ == "app" else 0x1000
        check(off % align == 0 and size % 0x1000 == 0, "%s aligned (0x%X)" % (name, align))

    # 5. The hazard the layout exists to avoid: UMSHNO's standalone T-Deck table
    #    keeps its identity and counters at 0xFF0000, where this table has the
    #    coredump row the Arduino core writes on a crash.
    if "umsh" in rows:
        u0 = rows["umsh"][2]
        u1 = u0 + rows["umsh"][3]
        c0 = rows["coredump"][2]
        c1 = c0 + rows["coredump"][3]
        check(u1 <= c0 or u0 >= c1, "umsh does not share flash with coredump")

    # The UMSHNO engine keeps RIFT 2's settings in two sectors of r2cfg.
    if "r2cfg" in rows:
        check(rows["r2cfg"][3] >= 0x2000, "r2cfg holds two sectors")

    # 6. Headroom: the image sizes measured for this milestone must fit.
    #    MeshCore engine 1,818,192 B (LilyGo_TDeck_rift, 2026-12-12).
    check(rows["app0"][3] >= 2 * 1818192, "app0 holds twice today's MeshCore engine")

    if args.umsh:
        print(os.path.basename(args.umsh))
        theirs, _ = parse(args.umsh)
        check(set(theirs) == set(rows), "same partitions by name")
        for name in rows:
            check(theirs.get(name, (None,))[2:] == rows[name][2:], "%s at the same offset and size" % name)

    print("%d failure%s" % (len(fails), "" if len(fails) == 1 else "s"))
    return len(fails)


if __name__ == "__main__":
    sys.exit(main())
