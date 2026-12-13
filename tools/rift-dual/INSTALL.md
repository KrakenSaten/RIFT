# Installing and recovering RIFT 2 dual mesh on a T-Deck

Two engines, one device: MeshCore in `app0`, UMSHNO in `app1`, chosen on the
device under **SYSTEM → NETWORK → Mesh protocol**. The layout and the reasons
for it are in `docs/adr/0001-dual-mesh-engines.md`.

## What you need

| | Where it comes from |
|---|---|
| MeshCore engine, bootloader, table | `pio run -e LilyGo_TDeck_rift_dual` here: `.pio/build/LilyGo_TDeck_rift_dual/{firmware,bootloader,partitions}.bin` |
| UMSHNO engine | `make build-tdeck-rift` in KrakenSaten/UMSHNO (`feat/rift-dual-engine`), with `firmware-esp32/vendor/rift` at the RIFT revision it pins: `firmware-esp32/target/xtensa-esp32s3-none-elf/release/firmware-tdeck-rift.bin` |
| esptool | PlatformIO's, found through `PLATFORMIO_CORE_DIR` (`C:/dev/.platformio` on the bench machine: the path must be ASCII) |

## First install

Erases everything on the device, once. Needed when the device held anything
else where `chat`, `r2cfg` and `umsh` now are - a standalone UMSHNO T-Deck
(whose identity sits at 0xFF0000, this table's coredump row) or an unknown
history. A stock RIFT device can keep MeshCore's identity with
`--erase-umsh-data` instead of `--erase-all`.

```
PLATFORMIO_CORE_DIR=C:/dev/.platformio python tools/rift-dual/install.py \
    --port COM9 --umshno path/to/firmware-tdeck-rift.bin --erase-all
```

The tool refuses before touching the device unless the table is the dual
table, each image passes esptool's checksum and SHA-256 check and fits its
slot, and the `app1` image names itself `umshno-rift`. It then erases
`otadata` (so the device boots MeshCore whatever happens next), writes
bootloader, table, `app0` and `app1` in 64 KB pieces, retrying, and verifies
every region against its file. Measured on the bench: 105 s including the
chip erase.

The first MeshCore start formats SPIFFS and creates MeshCore's identity; the
first UMSHNO start formats `chat` and creates UMSHNO's identity in `umsh`.
Neither happens again on a switch.

## Updating one engine

Run the same command without `--erase-*`. Identities, contacts, messages,
counters and settings stay where they are; `otadata` is erased, so the
device comes back up in MeshCore.

## Recovery

| Symptom | Do |
|---|---|
| UMSHNO crashes or hangs before it confirms itself | Nothing: the loader returns to MeshCore at the next reset, and NETWORK says "UMSHNO failed". Reset with the side button if it hangs. |
| Neither engine starts, or the image is unknown | `install.py --port COMx --recover`: bootloader, table and MeshCore only, `otadata` erased. |
| The port does not answer at all | ROM download mode: hold the trackball pressed while pressing reset, then run `--recover` again. ROM download mode cannot be overwritten by any of this. |
| A write failed part way | Run the same command again before power-cycling; it starts each region over. |
| You chose UMSHNO and MeshCore came back | The device was reset in UMSHNO's first seconds, while the loader or UMSHNO wrote `otadata`: power, the reset button, or a PC opening the serial port with DTR/RTS toggled. NETWORK says "UMSHNO failed" when the loader rolled the start back, and nothing when the reset tore the loader's own write. Either way both engines' data is intact: choose UMSHNO again. |
| UMSHNO logs "otadata sector N is damaged", or says "A damaged boot record was replaced" | A write to `otadata` was interrupted. The loader passes a damaged sector over and follows the other; UMSHNO replaces the damaged one with its next record (confirming itself, or choosing MeshCore) and never writes over the choice in force. Nothing to do. |
| UMSHNO says "Boot record could not be read" | The switch was refused before anything stopped; UMSHNO keeps running. If it persists, erase `otadata` (below): MeshCore starts. |
| An engine that has run before now crashes or hangs at every start | A confirmed engine is not rolled back, and there is no boot-time key yet. Erase `otadata` to start MeshCore, keeping every engine's data: `python -m esptool --chip esp32s3 -p COMx erase_region 0xe000 0x2000` (from ROM download mode if the port does not answer). If MeshCore is the one crashing, `install.py --recover` rewrites it, data kept. |

## Qualification builds (bench only, never installed for use)

- MeshCore: `PLATFORMIO_BUILD_FLAGS=-DRIFT_TEST_INPUT pio run -e LilyGo_TDeck_rift_dual`
  adds `CMD_RIFT_TEST_KEYS` (0xF1) on the USB companion link: keys pressed as typed.
- UMSHNO: `RIFT_FEATURES=rift-dual,rift-ui,rift-qual make build-tdeck-rift` adds the debug log on USB,
  keys (`ESC R K key`), a panel dump (`ESC R S`) and a memory report (`ESC R M`: least main
  stack left since the last report and since boot, internal heap, the node key's first bytes),
  outside ULCP's frames. Open the port with DTR and RTS low: toggling them resets the chip.

Both reach only what the device's own keys reach. Release images have neither.
