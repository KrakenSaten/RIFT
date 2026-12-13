#!/usr/bin/env python3
"""Install RIFT's dual-mesh layout on a T-Deck: MeshCore in app0, UMSHNO in app1.

    PLATFORMIO_CORE_DIR=C:/dev/.platformio python tools/rift-dual/install.py \\
        --port COM9 --umshno path/to/firmware-tdeck-rift.bin [--erase-all]

    python tools/rift-dual/install.py --port COM9 --recover     # MeshCore only, boots app0

What it writes, in this order, each region verified against its file afterwards:

    0x0       the Arduino core's second-stage bootloader (IDF 4.4.7), from the build
    0x8000    the partition table, partitions_rift_dual.csv as built
    0xE000    otadata, erased: the bootloader then takes app0 (MeshCore)
    0x10000   app0, the LilyGo_TDeck_rift_dual image
    0x650000  app1, the UMSHNO engine (`make build-tdeck-rift` in UMSHNO)

Nothing else. nvs and spiffs (MeshCore's identity, contacts, history) and chat and
umsh (UMSHNO's) are left alone, unless --erase-all is given, which erases the whole
chip first, or --erase-umsh-data, which erases only `chat`, `r2cfg` and `umsh`. A device that
held anything else in those places before - a stock RIFT's unused app1 tail, or a
standalone UMSHNO's own layout - needs one of the two on its first install; the
ADR's Migration section says which.

Refuses before touching the device unless every image is an ESP image whose
checksum and SHA-256 check out (esptool image_info), each fits its slot, the table
built is the dual table with every offset this tool writes to, and the app1 image
names itself `umshno-rift` (or `firmware-tdeck`, UMSHNO's stock image, with
--allow-stock-umshno).

--recover writes the bootloader, the table and app0 and erases otadata: the device
boots MeshCore whatever app1 holds. If even that cannot connect, ROM download mode
is always there: hold the trackball down while pressing reset, then run again.

Long writes drop the T-Deck's native USB part way through (see tools/rift-flash.py),
so every region is written in 64 KB pieces, retried, and halved if a piece fails.
"""

import argparse
import glob
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import time

CHIP = "esp32s3"
LAYOUT = {           # name: (offset, size) in partitions_rift_dual.csv
    "nvs": (0x9000, 0x5000),
    "otadata": (0xE000, 0x2000),
    "app0": (0x10000, 0x640000),
    "app1": (0x650000, 0x440000),
    "chat": (0xA90000, 0x1EE000),
    "r2cfg": (0xC7E000, 0x2000),
    "umsh": (0xC80000, 0x10000),
    "spiffs": (0xC90000, 0x360000),
    "coredump": (0xFF0000, 0x10000),
}
BOOTLOADER_AT = 0x0
TABLE_AT = 0x8000
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, ".pio", "build", "LilyGo_TDeck_rift_dual")


def fail(msg):
    sys.exit("install: " + msg)


def esptool():
    core = os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")
    hits = glob.glob(os.path.join(core, "packages", "tool-esptoolpy*", "esptool.py"))
    if not hits:
        fail("no esptool under %s; set PLATFORMIO_CORE_DIR" % core)
    return [sys.executable, hits[0]]


def gen_part():
    core = os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")
    hits = glob.glob(os.path.join(core, "packages", "framework-arduinoespressif32", "tools", "gen_esp32part.py"))
    return hits[0] if hits else None


def app_desc(image):
    """project_name and version from an image's esp_app_desc_t (after the 24-byte
    image header and the first segment's 8-byte header)."""
    desc = image[0x20:0x20 + 256]
    if len(desc) < 80 or struct.unpack("<I", desc[0:4])[0] != 0xABCD5432:
        return None, None
    version = desc[16:48].split(b"\0")[0].decode("ascii", "replace")
    project = desc[48:80].split(b"\0")[0].decode("ascii", "replace")
    return project, version


def check_image(tool, path, slot, want_projects):
    image = open(path, "rb").read()
    off, size = LAYOUT[slot]
    if not image or image[0] != 0xE9:
        fail("%s is not an ESP image" % path)
    if len(image) > size:
        fail("%s is %d bytes, %s holds %d" % (path, len(image), slot, size))
    out = subprocess.run(tool + ["--chip", CHIP, "image_info", "--version", "2", path],
                         capture_output=True, text=True)
    text = out.stdout + out.stderr
    if out.returncode != 0 or "invalid" in text.lower() or "(valid)" not in text:
        print(text)
        fail("%s: esptool does not find its checksum and hash valid" % path)
    project, version = app_desc(image)
    if want_projects is not None and project not in want_projects:
        fail("%s names itself %r, expected one of %s" % (path, project, ", ".join(want_projects)))
    print("  %-8s 0x%06X  %9d bytes  %5.1f%% of %s  %s %s  sha256 %s" % (
        slot, off, len(image), 100.0 * len(image) / size, slot, project, version,
        hashlib.sha256(image).hexdigest()[:16]))
    return image


def check_table(path):
    tool = gen_part()
    if tool is None:
        fail("gen_esp32part.py not found to read %s" % path)
    out = subprocess.run([sys.executable, tool, path], capture_output=True, text=True)
    if out.returncode != 0:
        fail("%s does not parse: %s" % (path, out.stderr.strip()))
    rows = {}
    for line in out.stdout.splitlines():
        if line.startswith("#") or not line.strip():
            continue
        name, _type, _sub, off, size = [f.strip() for f in line.split(",")[:5]]
        size = int(size[:-1]) * (1024 if size.endswith("K") else 1048576) if size[-1] in "KM" else int(size, 0)
        rows[name] = (int(off, 0), size)
    for name, want in LAYOUT.items():
        if rows.get(name) != want:
            fail("%s: %s is %s, the dual layout has %s" % (path, name, rows.get(name), want))
    print("  table    0x%06X  the dual layout, every row where this tool expects it" % TABLE_AT)


def call(cmd, quiet=False, attempts=4):
    """One esptool run, retried: opening the T-Deck's port fails now and then with a
    transient PermissionError that a retry a few seconds later does not repeat."""
    for attempt in range(attempts):
        if subprocess.call(cmd, stdout=subprocess.DEVNULL if quiet else None) == 0:
            return True
        if attempt + 1 < attempts:
            time.sleep(3)
    return False


def chunks(data, at, kb, workdir):
    step = max(4096, kb * 1024 // 4096 * 4096)
    pieces = []
    for i in range(0, len(data), step):
        p = os.path.join(workdir, "0x%06X.bin" % (at + i))
        open(p, "wb").write(data[i:i + step])
        pieces.append((at + i, p))
    return pieces


def write_region(base, name, data, at, workdir, kb=64):
    """Write data at `at` in pieces of about kb KB; one esptool run per piece, each
    retried, the size halved and the region started over if a piece will not go."""
    while True:
        pieces = chunks(data, at, kb, workdir)
        print("writing %s: %d bytes at 0x%X in %d pieces" % (name, len(data), at, len(pieces)))
        ok = True
        for addr, path in pieces:
            if not call(base + ["write_flash", hex(addr), path], quiet=True):
                ok = False
                break
        if ok:
            return
        if kb <= 16:
            fail("%s would not write even at 16 KB pieces; the region is partly written - "
                 "run again (or --recover) before power-cycling" % name)
        kb //= 2
        print("  a piece failed: the whole region again at %d KB" % kb)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", required=True)
    ap.add_argument("--meshcore", default=os.path.join(BUILD, "firmware.bin"))
    ap.add_argument("--bootloader", default=os.path.join(BUILD, "bootloader.bin"))
    ap.add_argument("--table", default=os.path.join(BUILD, "partitions.bin"))
    ap.add_argument("--umshno", help="the UMSHNO engine's app image (firmware-tdeck-rift.bin)")
    ap.add_argument("--recover", action="store_true",
                    help="bootloader, table and app0 only, otadata erased: boots MeshCore")
    ap.add_argument("--erase-all", action="store_true", help="erase the whole chip first")
    ap.add_argument("--erase-umsh-data", action="store_true", help="erase chat, r2cfg and umsh only")
    ap.add_argument("--allow-stock-umshno", action="store_true")
    ap.add_argument("--dry-run", action="store_true", help="check the files, touch nothing")
    args = ap.parse_args()
    if not args.recover and not args.umshno:
        fail("--umshno is required unless --recover")

    tool = esptool()
    print("checking what will be written")
    check_table(args.table)
    boot = open(args.bootloader, "rb").read()
    if not boot or boot[0] != 0xE9:
        fail("%s is not a bootloader image" % args.bootloader)
    print("  boot     0x%06X  %9d bytes" % (BOOTLOADER_AT, len(boot)))
    meshcore = check_image(tool, args.meshcore, "app0", None)
    umshno = None
    if not args.recover:
        want = ["umshno-rift"] + (["firmware-tdeck"] if args.allow_stock_umshno else [])
        umshno = check_image(tool, args.umshno, "app1", want)
    if args.dry_run:
        print("dry run: nothing written")
        return

    base = tool + ["--chip", CHIP, "--port", args.port, "-b", "921600", "--before", "default_reset",
                   "--after", "no_reset"]
    started = time.time()
    with tempfile.TemporaryDirectory() as work:
        try:
            if args.erase_all:
                print("erasing the whole chip")
                if not call(base + ["erase_flash"]):
                    fail("erase_flash failed")
            elif args.erase_umsh_data:
                for name in ("chat", "r2cfg", "umsh"):
                    off, size = LAYOUT[name]
                    print("erasing %s at 0x%X" % (name, off))
                    if not call(base + ["erase_region", hex(off), hex(size)]):
                        fail("could not erase %s" % name)
            off, size = LAYOUT["otadata"]
            # First, so that a run cut short anywhere below leaves a device that
            # boots app0 - or nothing, which ROM download mode always recovers.
            if not call(base + ["erase_region", hex(off), hex(size)]):
                fail("could not erase otadata")
            write_region(base, "bootloader", boot, BOOTLOADER_AT, work)
            write_region(base, "table", open(args.table, "rb").read(), TABLE_AT, work)
            write_region(base, "app0 (MeshCore)", meshcore, LAYOUT["app0"][0], work)
            regions = [(BOOTLOADER_AT, args.bootloader), (TABLE_AT, args.table),
                       (LAYOUT["app0"][0], args.meshcore)]
            if umshno is not None:
                write_region(base, "app1 (UMSHNO)", umshno, LAYOUT["app1"][0], work)
                regions.append((LAYOUT["app1"][0], args.umshno))
            print("verifying every region against its file")
            cmd = base + ["verify_flash"]
            for at, path in regions:
                cmd += [hex(at), path]
            if not call(cmd):
                fail("VERIFY FAILED: flash does not match what was written; run again")
            # Again, last: a run that fails part way lets the chip boot whatever is in
            # flash meanwhile, and an engine that starts writes otadata (the IDF
            # bootloader itself records ota_0 when it finds the record empty).
            off, size = LAYOUT["otadata"]
            dump = os.path.join(work, "otadata.bin")
            if not (call(base + ["erase_region", hex(off), hex(size)])
                    and call(base + ["read_flash", hex(off), hex(size), dump], quiet=True)
                    and open(dump, "rb").read() == bytes([0xFF]) * size):
                fail("otadata is not empty after the install; run again (or --recover)")
            print("verified. otadata is empty, so MeshCore (app0) boots. %.0f s" % (time.time() - started))
        finally:
            subprocess.call(tool + ["--chip", CHIP, "--port", args.port, "--before", "no_reset",
                                    "--after", "hard_reset", "read_mac"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


if __name__ == "__main__":
    main()
