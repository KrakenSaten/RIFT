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
| You chose UMSHNO and MeshCore came back, with no "UMSHNO failed" | The device was reset while UMSHNO confirmed itself, in its first seconds: power, the reset button, or a PC opening the serial port with DTR/RTS toggled. Choose UMSHNO again. |

## Qualification builds (bench only, never installed for use)

- MeshCore: `PLATFORMIO_BUILD_FLAGS=-DRIFT_TEST_INPUT pio run -e LilyGo_TDeck_rift_dual`
  adds `CMD_RIFT_TEST_KEYS` (0xF1) on the USB companion link: keys pressed as typed.
- UMSHNO: `RIFT_FEATURES=rift-dual,rift-ui,rift-qual make build-tdeck-rift` adds the debug log on USB,
  keys (`ESC R K key`), a panel dump (`ESC R S`) and a memory report (`ESC R M`: least main
  stack left since the last report and since boot, internal heap, the node key's first bytes),
  outside ULCP's frames. Open the port with DTR and RTS low: toggling them resets the chip.

Both reach only what the device's own keys reach. Release images have neither.
