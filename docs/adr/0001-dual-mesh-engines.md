# ADR 0001: Two mesh engines in the A/B slots, one RIFT 2 face

- **Status:** Accepted for hardware qualification; qualified on one T-Deck on 2026-12-13 (see Hardware qualification).
- **Date:** 2026-12-12
- **Scope:** RIFT 2 on the original LilyGO T-Deck (ESP32-S3, 16 MB flash, 8 MB OPI PSRAM, SX1262)
- **Repositories:** KrakenSaten/RIFT (MeshCore fork) and KrakenSaten/UMSHNO (UMSH)

## Context

RIFT should let its owner choose MeshCore or UMSHNO in its own settings, with no
computer, keeping each protocol's identity, keys, contacts, history and radio
settings apart, and look like one product either way. A restart on switching is
acceptable; running both at once is not wanted.

### What the source says

| # | Finding | Where |
|---|---|---|
| F1 | RIFT is a MeshCore fork on Arduino-ESP32 2.0.17 (ESP-IDF 4.4.7) under PlatformIO. RIFT 2's screens sit behind `R2Model.h`, a link-time seam of 82 free functions with two implementations (device, desk simulator), no vtable | `examples/companion_radio/ui-rift2/R2Model.h`, `design/rift2/ARCHITECTURE.md` |
| F2 | The seam is MeshCore-shaped: hop-hash routes and their size, adverts near/flood, discovery, repeater and room login, an advert-path cache. About half of it has no UMSH meaning | `R2Model.h` |
| F3 | UMSHNO's T-Deck firmware is bare-metal Rust: esp-hal 1.2 (a fork pinned at `6477a7b`), embassy, esp-radio with BLE and Wi-Fi coexistence, and its own interface (`umsh-ux-communicator`, ~42k lines) behind its own model trait (`model::Node`) | `firmware-esp32/firmware/tdeck/Cargo.toml`, `firmware-esp32/firmware/esp32-tracker/src/communicator.rs` |
| F4 | Every RIFT device runs the Arduino core's `default_16MB.csv`: `otadata`, two 6.25 MB app slots, 3.4 MB SPIFFS, 64 KB coredump. The MeshCore engine is 1.82 MB, so `app1` is unused | `boards/t-deck.json`, measured |
| F5 | The second-stage bootloader is the Arduino core's IDF 4.4.7 build with `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`; the Arduino core confirms its own start in `initArduino()` | `framework-arduinoespressif32/tools/sdk/esp32s3/sdkconfig` |
| F6 | `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y`: a MeshCore crash writes the `coredump` row at 0xFF0000. UMSHNO's own T-Deck table keeps `umsh` (identity, frame counters, entropy seed, bonds) at **exactly 0xFF0000**, and `chat` at 0xDF0000, inside RIFT's SPIFFS | same; `firmware-esp32/partitions-umsh-communicator.csv` |
| F7 | MeshCore's private identity lives in SPIFFS. Moving or resizing SPIFFS loses it | `ui-rift/RiftMsgLog.h` notes, `MyMesh` |
| F8 | UMSHNO finds `umsh` and `chat` by label, MD5-checks the table, never starts the second core, keeps PHY calibration in RAM, its panic capture in RTC RAM behind a magic, and uses no NVS. It writes nothing outside its two partitions | `crates/umsh-bsp-esp32/src/flash_store.rs`, `panic_capture.rs` |
| F9 | UMSHNO's security state is runtime-specific: TRNG harvests only while an RF driver proves the radio live, ChaCha12 generators reseeded from a pool, and power-cut-safe journals for identity, device-node counters, entropy seed and BLE bonds | `esp32-tracker/src/entropy.rs`, `journals.rs` |
| F10 | The pinned `esp-bootloader-esp-idf` can read and write `otadata` (`Ota::set_current_app_partition`, `set_current_ota_state`) | darconeous/esp-hal@6477a7b `esp-bootloader-esp-idf/src/ota.rs` |
| F11 | Compiled for Xtensa with no exceptions or RTTI, RIFT 2's presentation layer has **no static constructors** and needs only 13 C library functions, 2 libgcc helpers and sized `delete` besides the seam | experiment: `tools/rift-dual/build-umsh-kit.sh` |
| F12 | The SX1262 and the ST7789 share one SPI bus; the keyboard is an ESP32-C3 at I2C 0x55 which UMSHNO reads in LilyGO's stock key mode as well as with its own C3 firmware | `variants/lilygo_tdeck/platformio.ini`, `crates/umsh-tdeck-peripherals/src/keyboard.rs` |
| F13 | Both RIFT flash paths already reset the boot choice to `app0`: PlatformIO writes `boot_app0.bin`, and `tools/rift-flash.py` erases `otadata` | `tools/rift-flash.py` |

## Options

**1. One image, both protocols as back ends.** Link UMSHNO's Rust crates into the
Arduino firmware as a static library and pick a back end at boot.
*Challenged assumption:* "one binary is simpler". It is not here. UMSHNO's
guarantees (F9) are properties of its esp-hal runtime, not of its protocol crates:
the RF-gated entropy harvest, the journals' flash primitive, the embassy timers and
radio driver. A unified image has to re-host all of them on FreeRTOS and
ESP-IDF 4.4 - a second, untested integration of UMSHNO that UMSHNO does not
maintain, in exactly the code the brief says must not lose its guarantees. Both
stacks' statics share one internal RAM that MeshCore already fills to 67% (see Measurements), and both stacks' secrets share one address space. It saves nothing the
brief asks for: a restart was acceptable anyway.

**2. Two images, each with its own interface.** Cheapest: UMSHNO's own T-Deck image
in `app1`. It would work - UMSHNO finds its storage by label (F8) - but switching
would land in a different product, which the brief rules out, and making it look
like RIFT means re-drawing RIFT in Rust: two presentation layers to keep in step.

**3. A common runtime with reusable protocol libraries.** Port one protocol to the
other's runtime (MeshCore to esp-hal, or UMSH to Arduino). Either is a rewrite of
a protocol stack or of its platform layer, and an unwanted fork of one upstream.
It is a plausible end state for a future product line, not a foundation to build
now.

**4. A launcher or custom bootloader.** A third image or a replaced second-stage
bootloader that offers the choice at power-on. It adds the one component whose
failure bricks the device, to do what `otadata` already does, with rollback
(F5, F10).

**5. Chosen: two native engines in the A/B slots, one RIFT 2 face.** Each protocol
runs in its own project's own runtime, unchanged; RIFT 2's presentation layer is
built into both, behind the seam it already has.

| | 1 unified | 2 separate UIs | 3 common runtime | 4 launcher | **5 chosen** |
|---|---|---|---|---|---|
| Reliability | one crash takes both | each independent | rewrite risk | bootloader risk | each independent; loader rollback |
| Security | UMSH guarantees re-hosted; shared address space | native | rewrite risk | native | native; separated by layout and by one engine running at a time, not by hardware (see Security) |
| Maintainability | new UMSHNO platform port | two UIs | protocol rewrite | third image | one UI, two thin model adapters |
| Resources | both stacks' RAM always | minimal | minimal | +1 image | +178 KB flash, +28 KB internal RAM in the UMSHNO image |
| UX | seamless | two products | seamless | boot menu | one product; ~seconds to restart |

## Decision

Option 5.

```
 app0 (ota_0)  MeshCore engine   RIFT 2 + MyMesh/MeshCore, Arduino/IDF 4.4    data: nvs, spiffs
 app1 (ota_1)  UMSHNO engine     RIFT 2 + UMSHNO, esp-hal/embassy (Rust)        data: chat, r2cfg, umsh
                     \                   /
                      R2Model.h  (seam)       R2ModelDevice.cpp | R2ModelUmsh.cpp + r2_umsh_abi.h
 otadata       which engine boots - the only state the two share
```

1. **The slot is the protocol.** `app0` holds the MeshCore engine, `app1` the UMSHNO
   engine. The bootloader's `otadata` record chooses: two sectors, each one
   sequence-numbered, CRC'd record. A new choice goes into the sector that does not
   hold the current one, so a power cut while it is written leaves the old choice.
   Not every write is like that: the bootloader marks a newly chosen image
   PENDING_VERIFY in place, and MeshCore confirms itself in place (see *Pre-merge
   audit* for what that leaves). No new shared record exists to drift, corrupt or
   be misread.
2. **The partition table is a superset of the one every device has.** `nvs`,
   `otadata`, `app0`, `spiffs` and `coredump` keep their offsets and sizes byte for
   byte; `app1` shrinks to 4.25 MB and the space after it becomes `chat` (1.93 MB),
   `r2cfg` (8 KB: RIFT 2's display settings on the UMSHNO engine, two sectors with
   one CRC'd, sequence-numbered record, so a power cut keeps the previous one)
   and `umsh` (64 KB), directly beneath SPIFFS and away from the coredump row
   (F6). `variants/lilygo_tdeck/partitions_rift_dual.csv`, held to all of that by
   `tools/rift-dual/check_partitions.py`.
3. **Switching** is Settings → Network → Mesh protocol: a menu, then a confirmation
   whose default is *Stay*. The engine saves what it holds (MeshCore: pending
   contacts, the message log), asks the loader to verify and select the other
   image (`esp_ota_set_boot_partition`, which refuses a missing or damaged image
   and changes nothing), puts the SX1262 to sleep, and restarts.
4. **Rollback is the safety net.** The loader marks a newly chosen image
   *pending verify*. The UMSHNO engine confirms itself only once it is healthy (its
   storage mounted, radio up, interface drawn); one that crashes or hangs before
   that is abandoned at the next reset and the loader returns to MeshCore, which
   then says so in the Network row.
5. **One face.** RIFT 2's presentation layer compiles into the UMSHNO image from a
   pinned RIFT revision (`ui-rift2/umsh/`), over a C ABI of 35 engine functions and
   9 interface entry points (`r2_umsh_abi.h`). No secret crosses it: a channel is
   an index and a fingerprint, a peer its public key. The seam reports what each
   protocol has (`meshCaps()`), and screens hide MeshCore-only features on UMSHNO
   rather than approximate them.

### Consequences

- Each upstream stays independently updateable: MeshCore changes reach `app0`
  through RIFT as today; UMSHNO changes reach `app1` through UMSHNO's own build,
  which pins the RIFT revision whose interface it links.
- Updating one engine never touches the other's slot or data.
- Exclusive radio ownership is structural: only one engine runs, and each resets
  the SX1262 as it starts.
- A switch costs a restart: MeshCore's boot is measured at 5.1 s; UMSHNO's is
  not yet measured.
- Two features exist only on one side: RADAR uses the 2.4 GHz radios that the
  UMSHNO engine gives to BLE and its Wi-Fi bridge, and UMSH has no MeshCore-style
  route map. Both are hidden on UMSHNO, and MESH says why.
- The UMSHNO image grows by the presentation layer (measured below) and loses
  UMSHNO's own communicator interface, unless both are kept selectable.

## Security and persistence

| Concern | How it is handled |
|---|---|
| Identity and keys | Each engine keeps its own: MeshCore in SPIFFS (untouched by the migration), UMSHNO in `umsh`. Neither engine has code that reads the other's data partitions |
| Frame counters, entropy, replay protection | UMSHNO's own journals and RF-gated entropy, unchanged, in its own runtime (F9). Nothing in RIFT touches them, and they cannot reach RIFT 2: the ABI carries no secret |
| Cross-protocol contamination | Separate address spaces in time (one engine runs at once), separate partitions, no shared NVS (F8), no RTC-retained state in the MeshCore engine |
| What the partitions are not | **Not a hardware security boundary.** Partitions are a layout convention: the ESP32-S3 enforces no per-partition access control, flash encryption and secure boot are off, and whichever engine runs can read and write all 16 MB - including the other engine's keys. The separation holds because each engine's code only opens its own partitions (reviewed, not enforced), because only one runs at a time, and because both images come from these two repositories. A compromised or malicious image in either slot can read the other protocol's secrets. Hardware-backed separation would need flash encryption with per-engine keys outside flash (e.g. the HMAC/DS peripheral), which neither engine has today |
| Coredump over counters | `umsh` is not at 0xFF0000 in this layout (F6); the checker enforces it |
| Unintended transmissions | Before restarting, the MeshCore engine puts the SX1262 to sleep; the next engine resets it before configuring it. Queued MeshCore packets are dropped, not sent under UMSHNO |
| Accidental identity regeneration | A switch writes only `otadata`. Neither engine erases anything to switch. A first UMSHNO start on empty `umsh` creates an identity - once, as on any new UMSHNO device |
| Private key export | Unchanged: RIFT strips MeshCore's import and export; UMSHNO's policies are its own |
| Regulation | Each engine keeps its own radio settings and regional limits; UMSHNO's region database is UMSHNO's. The confirmation does not change any radio parameter |

## Migration and recovery

**From a stock RIFT device:** flash the dual build. Its merged image writes the
bootloader, the new table and `app0`; it does not reach SPIFFS, so MeshCore keeps
its identity, contacts, channels, history and `/rift.cfg`. The UMSHNO engine goes
into `app1`, and `chat`, `r2cfg` and `umsh` - previously the unused tail of `app1`, holding
stale bytes - should be erased once before UMSHNO's first start. That erase is the
one destructive step, it touches nothing that ever held user data, and it is the
owner's to approve: `tools/rift-dual/install.py --erase-umsh-data` performs it, and
only when asked (`--erase-all` erases the whole chip instead, for a first install
over anything else). Installation and recovery: `tools/rift-dual/INSTALL.md`.

**From a standalone UMSHNO T-Deck:** its identity is at 0xFF0000 and its chats at
0xDF0000. Flashing the dual layout would leave that identity in what becomes the
coredump row, and the chats inside SPIFFS. A copy tool (read `umsh`, write it to
0xC80000 before the table changes) is required before such a device is moved, per
UMSHNO's own rule that persisted state is sacred. Not built in this milestone.

**Back to plain RIFT:** flashing `LilyGo_TDeck_rift` (stock table) leaves MeshCore
exactly as it was; UMSHNO's data then sits in the unused part of `app1`, harmless
and recoverable by flashing the dual build again.

**If UMSHNO will not start:** the loader returns to MeshCore at the next reset (4
above). **If neither engine boots:** both RIFT flash paths select `app0` (F13), and
ROM download mode (trackball held while pressing reset) is always available.

## Measurements (2026-12-12)

| | Flash (image) | Static DRAM | IRAM |
|---|---|---|---|
| `LilyGo_TDeck_rift`, before this work | 1,818,192 B | 219,116 B (66.9% of 327,680) | 90,118 B |
| `LilyGo_TDeck_rift`, after (no selector shown: stock table) | 1,820,176 B | 219,292 B | 90,118 B |
| `LilyGo_TDeck_rift_dual` (MeshCore engine) | 1,821,424 B | 219,292 B | 90,118 B |
| `LilyGo_TDeck_rift_dual`, 2026-12-13 (checked switch, radio seam) | 1,822,512 B | 219,684 B | - |
| RIFT 2 kit for UMSHNO, bare-metal link | 178 KB (88,682 text + 89,176 rodata) | 28,008 B (232 data + 27,776 bss); +25 KB PSRAM message log, +150 KB PSRAM canvas | - |
| UMSHNO `firmware-tdeck`, unmodified (`main`) | 3,943,472 B | 187,852 B (34,580 data + 153,272 bss) | 19,820 B (+51,036 Wi-Fi) |
| UMSHNO `build-tdeck-rift` (RIFT 2 interface, `rift-dual` + `rift-ui`) | 2,658,784 B, 59.7% of `app1` | 212,868 B (+25,016) | 20,064 B (+51,036 Wi-Fi) |
| UMSHNO `build-tdeck-rift`, 2026-12-13 (logs in PSRAM, r2cfg, radio menu) | 2,664,976 B, 59.8% of `app1` | 192,180 B (32,420 data + 159,760 bss) | 20,044 B (+51,036 Wi-Fi) |

UMSHNO figures: KrakenSaten/UMSHNO#28, Xtensa Rust 1.98.1.0. The RIFT image is
smaller than UMSHNO's own because RIFT 2 replaces the communicator interface and
its art. Its stack check passes, but the margin left after `device_task` start-up
falls from 36,904 B to 11,648 B: RIFT 2's 27 KB of statics come out of the main
stack. That is the first thing to recover before this is lived with.

Recovered on 2026-12-13 (Xtensa Rust 1.97.0.0, the CI pin): 21 KB of the 27 KB were
two weak function-local statics in RIFT 1 headers, the air log (12,440 B) and the
event log (8,716 B), which the UMSHNO engine now builds in PSRAM as it does the
message log. The kit's zeroed internal RAM is 7,064 B, the main stack 76,464 B, and
27,824 B remain after `device_task`'s construction (UMSHNO's own interface: 32,424 B;
before the recovery, with this toolchain: 7,136 B).

Those figures come from the stack check, which cannot see calls through a vtable,
and RIFT 2's screens are C++ objects. So the stack was then measured on the device
(2026-12-13, UMSHNO `rift-qual` build, which has 2,992 B less main stack than the
release image because of its debug log): UMSHNO's `memory_probe` paints the main
stack at boot, and the interface task reads back how much was never written.

| Main stack, `rift-qual` build: 73,440 B | Least left free |
|---|---|
| Through bring-up, `device_task` construction included (once, at boot) | 24,480 B |
| From the interface's start onwards: every tab, menu, thread, a 100-character draft, the air and event logs, diagnostics, theme changes saved to `r2cfg`, SYSTEM and the switch dialog | 41,292 B |
| The same, most of the time (the 41,292 B recurs every minute or two whatever is on screen, which points to UMSHNO's node rather than RIFT 2) | 50,000 B |

Both leave far more than the 4 KB the stack check keeps for interrupts. The deepest
frames that keep running are UMSHNO's own and unchanged (`device_task` 19 KB per
poll, `node_dev_sync` 12.5 KB, the MAC's `insert_identity` 11.6 KB when a new peer
is heard). The last could not be reached without a UMSH peer on the air; it is the
same code with the same depth as in UMSHNO's own image, which has 4.6 KB more stack.

`app1` at 4.25 MB holds the UMSHNO engine with 40% to spare, and would also
hold UMSHNO's own unmodified image (3.9 MB) - which matters for the stock-image
case the selector accepts.

## Hardware qualification (2026-12-13)

One original T-Deck (ESP32-S3 v0.2, 16 MB quad flash, 8 MB PSRAM), erased once and
installed with `tools/rift-dual/install.py`. Switches were driven through the real
screens with bench-only key input (`RIFT_TEST_INPUT`, `rift-qual`); the release
images lack it. What the earlier list of risks came to:

1. **An esp-hal image boots from `app1` under the IDF 4.4.7 bootloader**: yes, one
   DROM and one IROM segment, chip revision v0.0-v0.99, `esp_app_desc` found.
2. **`esp_ota_set_boot_partition()` accepts the espflash image**, and refuses one
   with a flipped byte ("The UMSHNO image failed its check", MeshCore keeps running).
3. **Rollback**: a UMSHNO start interrupted before it confirmed left `ota_1`
   ABORTED, MeshCore booted and said "MeshCore (UMSHNO failed)"; choosing UMSHNO
   again then worked. A UMSHNO panic before confirming also came back to MeshCore.
   With `app0` damaged the bootloader started UMSHNO, which refused to switch to it
   ("MeshCore image failed its check").
4. **Keyboard C3 and touch after a switch**: both found by UMSHNO on every start
   (stock keyboard firmware, touch at 0x5D); MeshCore's input after a return was
   used for every following step. Physical key and touch presses were not made.
5. **Times**: Restart pressed to UMSHNO confirmed about 3.3 s; UMSHNO to MeshCore
   reset about 1.3 s after Restart; MeshCore answers a screen request within 3.4 s
   of a reset.
6. **Leftover state**: the Arduino restart leaves the second core clocked, which
   made esp-storage refuse every UMSHNO flash write; UMSHNO now puts it back where
   a cold boot leaves it. Nothing else carried over was seen to matter.

Three round trips, each engine keeping its own name, radio and display settings
(MeshCore: RIFTQ-MC, night, screen always on; UMSHNO: RIFTQ-UM, day, screen sleeps)
across switches, plain restarts and reinstalls. MeshCore's screen has since been set
back to sleep when idle. On the second day three more round trips, through
two more reinstalls that kept the data: each engine's public key read back after
every switch was the same (MeshCore's over its companion link, UMSHNO's from the
bench report; both public). Real LoRa reception on MeshCore
(the public channel of the local mesh). The UMSHNO engine started with its radio on
UMSH's North American profile; it now starts on MeshCore EU/UK narrow and its radio
is chosen from SYSTEM.

7. **A reset while an engine confirms itself loses the choice of that engine.**
   Seen once: a reset within about 100 ms of UMSHNO's interface coming up, when it
   confirms itself, left `otadata` with only MeshCore's old record, and MeshCore
   booted with nothing to say UMSHNO had been chosen. UMSHNO then rewrote its record
   in place to confirm it (erase, then write). It no longer does: since the
   pre-merge audit it confirms with a new record in the other sector, so a reset
   there leaves its pending record, which the bootloader rolls back with "UMSHNO
   failed" on SYSTEM. The in-place writes that remain are ESP-IDF's (see *Pre-merge
   audit*).
8. **What reset the device there was the PC.** Opening and closing the T-Deck's
   USB serial port with the usual DTR/RTS handling resets the chip through the
   USB-Serial-JTAG peripheral (seen under UMSHNO). Tools that only open the port
   should leave DTR and RTS low; `install.py` resets on purpose.

## Owner acceptance and responsiveness (2026-12-13)

The owner ran eight manual checks on the device and all passed: MeshCore's start
and HOME; the physical keyboard, trackball and touch screen; network settings;
switching to UMSHNO; UMSHNO's interface and navigation; UMSHNO's radio settings;
switching back to MeshCore; and each engine staying chosen across a power cycle.
The architecture was accepted. One finding was not: "UMSHNO feels slow and laggy.
MeshCore feels fine."

Measured with both engines' bench builds, the same key sequences on each, each key
entering the engine's own input path (MeshCore's UI loop; UMSHNO's input gate and
interface channel). Latency is from a key reaching the firmware to the end of the
transfer of the first frame drawn after it; mean / worst, in ms:

| Scenario | MeshCore | UMSHNO before | UMSHNO after |
|---|---|---|---|
| Tabs (6 keys, 0.6 s apart) | 48.1 / 55.9 | not reported | 33.5 / 43.3 |
| SYSTEM list, 24 steps 0.35 s apart | 35.5 / 55.8 | 829 / 1040 | 29.8 / 43.2 |
| Same, 40 steps 60 ms apart | 36.0 / 55.8 | not reported | 27.8 / 42.7 |
| Typing 25 characters, then erasing them | 21.7 / 57.7 | 877 / 1008 | 15.6 / 30.4 |
| Command menu | 40.1 / 59.7 | 501 / 831 | 31.9 / 48.0 |

"Not reported": the bench lost that report line, not a measurement of zero.

- **The cause** was UMSHNO's interface task, not drawing: it drew a frame when the
  previous one's wait ran out, or when forced, and input only marked RIFT 2 dirty.
  RIFT 2 asks for its next frame up to a second away on a still screen (MeshCore's
  loop draws a key in the turn that reads it), so a key showed 0-1 s later. UMSHNO
  now draws in the turn that hands RIFT 2 its input, sending only changed rows, and
  defers a settings save to after that frame (UMSHNO `586b718`).
- **Equal on both**: rendering a frame (12-18 ms, the same RIFT 2 code); the CPU at
  240 MHz while the panel is lit (UMSHNO drops to 80 MHz only when it is dark).
- **Already better on UMSHNO**: the panel at 80 MHz against MeshCore's 40 MHz, so a
  whole screen goes in about 20 ms against MeshCore's 40 ms. The trackball is read
  by interrupt on both.
- **Matched**: UMSHNO read the keyboard every 30 ms, MeshCore's T-Deck build every
  20 ms; under RIFT 2 UMSHNO now reads it every 20 ms too (its own image keeps 30).
- **Left as it is**: UMSHNO copies changed rows twice before the bus (byte-swapped
  canvas to frame, about 3-5 ms for a large change after the copy went word-wide;
  frame to a stripe buffer), and its SPI DMA buffer is 256 bytes, so a whole screen
  takes about 20 ms where 80 MHz alone would take 15.4 ms. Both are inside
  UMSHNO's display driver, shared with its own image, and neither is now what a
  key waits for.
- **Not measured**: the bench keys start at each engine's input path, so the
  keyboard's poll interval (up to 20 ms on both) comes on top for a real key. Whether UMSHNO now feels as smooth as MeshCore is the
  owner's call, on the device.
- **Owner's evaluation** of the fixed release images on the device (UMSHNO
  `0eb0561`): UMSHNO now feels the same as MeshCore.

## Pre-merge audit (2026-12-13)

An independent pre-merge audit (Fabel 5.2) reviewed RIFT `c04401b9`, UMSHNO
`0eb0561c` and the RIFT pin `7e25085`, found no code-level merge blocker, and
confirmed two defects, both corrected before merge:

- **U-1, a damaged `otadata` record stopped UMSHNO from switching back.** The pinned
  `esp-bootloader-esp-idf` reads both sectors for every operation and gives up when
  either is neither erased nor CRC-valid - what an interrupted erase or write
  leaves. The bootloader passes such a sector over, but UMSHNO could then neither
  confirm itself nor choose MeshCore, and only a USB reinstall brought MeshCore
  back. UMSHNO now reads `otadata` itself (`umsh_tdeck_peripherals::otadata`, host
  tested): each sector is erased, invalid or valid; the choice is the bootloader's
  (the valid, not aborted or invalid record with the highest sequence); and every
  write is one whole record, numbered above every valid one, into the sector that
  does not hold that choice, then read back. The choice in force is never erased or
  rewritten, so an interrupted write - including one replacing a damaged sector -
  leaves it as it was, and the next write goes to the same sector again. The switch
  reads and plans its record before it stops the radio, so an unreadable `otadata`
  refuses the switch ("Boot record could not be read") with the radio running; a
  write that does not read back restarts into UMSHNO, whose choice still stands. A
  damaged sector is logged, and replacing one while confirming says so on the panel.
- **R-1, SYSTEM validated the whole UMSHNO image on every frame after a rollback.**
  `SystemView::build()` runs on every frame and key and called `protoFellBack()`,
  whose `esp_ota_get_last_invalid_partition()` hashes the whole aborted image (2.6
  MB) whenever an aborted record is there. The answer is now taken once
  (`R2FallbackMemo.h`) and asked again only after this engine writes `otadata`; the
  simulator self-test counts the questions.

**What still interrupts.** ESP-IDF's own writes rewrite a record in place: the
bootloader marking a newly chosen image PENDING_VERIFY (and ABORTED on the restart
after a failed start), and MeshCore confirming itself. A reset inside one of those
windows (tens of milliseconds, once per switch) loses that record, and the
bootloader follows the other sector's - the engine switched from, or `app0` when
there is none - so the device always starts an engine. When UMSHNO's confirm is
interrupted, the bootloader rolls it back at the next start, as for any start that
did not confirm. The bootloader is not changed (option 4).

**A confirmed engine that crashes at every start is not rolled back.** Rollback
covers an engine until it confirms itself; one that later fails on every start (a
fault in its own data, say) is started again and again. There is no boot-time key
to choose the other engine yet (X-1): the way out is USB, `install.py --recover`
or erasing `otadata` (`tools/rift-dual/INSTALL.md`), which keeps both engines' data.

**Deferred** to the next milestone, the first four before any public distribution:

| | Finding |
|---|---|
| U-3 | Direct conversations matched on the full public key, not its first bytes - **done 2026-12-14** (Communication essentials) |
| U-4 | UMSHNO's message history restored into RIFT 2's interface at start - **done 2026-12-14** |
| L-1 | Upstream and font licence notices the images require |
| I-1 | The installer validating a device's existing partition layout before writing |
| X-1 | A physical boot-time choice of engine, for recovery without USB |
| R-2 | MeshCore accepting an unsupported standalone UMSHNO image in `app1` |
| C-1 | More integration and installer coverage in CI |
| U-2 | The C ABI version checked at compile time, not only at start - **done 2026-12-14** |
| B-1 | Reproducible toolchains and build artifacts |

## Communication essentials (2026-12-14)

The owner's acceptance of M1 found three things missing on the T-Deck under UMSHNO:
announcing the device, direct messages, and contacts. They are now in RIFT 2's
own interface over ABI 3 (`ui-rift2/umsh/README.md`, "Version 3"). Everything
below reuses UMSHNO's own mechanisms; nothing of UMSH's wire format, storage
layout, cryptography or counters changed.

| | What UMSHNO already had | What RIFT 2 shows of it now |
|---|---|---|
| ADVERT | The device node's signed advertisement and its "introduction" (five flood hops with a trace), behind ULCP's `CMD_ANNOUNCE` and the tracker's Check in | SPACE: "Advert to nodes in range" (no flood) or "Advert across 5 hops". Queued is all the toast says at once; then "Advert transmitted", "Advert not transmitted" or "no word it went out" from the radio's own send ticket. Refused at once with the radio off. Nothing on a schedule of RIFT's: UMSHNO's own advertisement interval is untouched |
| Discovery | Every node heard from an advertisement or a message, kept in UMSHNO's store (`CommunicatorNode::known_nodes`, UMSHNO#29) | MESH lists them, contacts first, each with how long ago, hops, learned route, signal, and whether its identity was signed. MeshCore's MESH is not built into this engine, nor this into MeshCore |
| Contacts | Saved peers: `save_peer`, `forget_peer`, `inspect_peer` / `known_member` for an address or `umsh:n:` link | ENTER on a node: Message, Save as a contact or Forget (confirmed), Details and address. SPACE: "Add a contact by address". MESH's menu shows this device's own address |
| Direct messages | `direct_chat` and `send` with UMSHNO's routing, retries, forward secrecy and acknowledgments | From any node or contact; received from saved and unsaved nodes alike; delivery is UMSHNO's own outcome |

Corrections, three of them deferred by the pre-merge audit:

- **U-3, whole keys.** `RIFT_CONV_PEER_LEN` is 32 in the UMSHNO build, so every
  conversation, unread mark and draft is keyed by the whole public key, and the
  model refuses a lookup by anything shorter rather than taking the first node
  sharing a prefix. Before, `sendDirect` resolved six bytes to "the first peer
  that starts with them". MeshCore keeps six bytes (its stored log carries them,
  and `R2ModelDevice.cpp` asserts it). The simulator holds two nodes sharing eight
  key bytes and checks they never meet.
- **Direct messages from unsaved nodes were dropped.** The engine looked up the
  sender's key through the *saved* peer of the chat, so a message from a node only
  heard (as the K230 was in RF qualification) never reached the panel. It now takes
  the chat's own member, saved or not.
- **Delivery.** A message is "sending" until UMSHNO reports the peer's
  acknowledgment (delivered, also after a flooded retry) or gives up on it ("no
  ack", for both Unconfirmed and Undelivered). RIFT 2 no longer puts a 30-second
  deadline of its own on it, and the send toast no longer claims a flood or a
  route the engine did not report. A late acknowledgment still turns "no ack" into
  delivered.
- **Nothing is cut.** UMSH carries up to 1600 bytes; the engine passed 511 and the
  history line holds 160. The whole text now crosses with its length and a long one
  is shown as marked consecutive lines "(1/3)". Messages still arriving in parts
  are shown once whole.
- **U-4, history.** At start the engine replays each conversation's newest
  messages from its own store (24 each, 120 in all), oldest first, with their
  unread marks and the delivery state of what was sent; a message still waiting
  is watched again. Reading a conversation on the panel marks it read in UMSHNO's
  store, so unread survives a restart correctly in both directions.
- **U-2, the ABI version at compile time.** The engine reads `R2U_ABI_VERSION`
  from the pinned header when it builds and asserts its own; two halves that
  disagree do not build.

Contacts and conversations are UMSHNO's, in its `chat` partition, so they outlast
restarts and switches to MeshCore and back; nothing of them reaches MeshCore's
storage, and RIFT 2's view on UMSHNO is RAM only.

### On the device (2026-12-14)

Installed on the bench T-Deck (COM9) with `install.py`, no erase but `otadata`, from
`C:\dev\rift-dual-release-2026-12-14`: MeshCore `d4d4129`, UMSHNO `99d2698` (pin
`d4d4129`); every region verified against its file. The owner switched to UMSHNO
and tested against DOORS K230 (umshnod) on the air:

| | Result |
|---|---|
| ADVERT T-Deck to K230 | PASS: the K230 heard and listed the T-Deck |
| ADVERT K230 to T-Deck, discovery | PASS: the K230 appeared in the T-Deck's MESH |
| Contact from a discovered node | PASS: saved; the address under Details matches the K230's own, character for character (whole key) |
| Direct message T-Deck to K230 | PASS: shown delivered (check mark, 2.3 s) only after the K230's acknowledgment; the K230 showed the message |

Not tried on the device, and not to be read as passed: a direct message from the
K230 shown on the T-Deck (banner, unread, reply); "no ack" when the peer does not
acknowledge; contacts and conversations after a restart and after a switch to
MeshCore and back; Public after this change; an advert refused with the radio off;
add-by-address; a message longer than one line; restored history on the device;
stack and heap measured on the device (`ESC R M`). The desk simulator covers each of
these against a fake engine only.

## What has not been verified

- UMSHNO traffic with an independent UMSH peer, and any transmission from either
  engine: no second UMSH device was on the bench, and nothing was sent on the
  public MeshCore channel. Left on 869.618 MHz for seven minutes, the UMSHNO
  engine reported nothing heard.
- Physical keyboard, trackball and touch input, display dimming and lock: they
  need a person at the device.
- UMSHNO frame-counter persistence across a switch is shown only by the switch
  going ahead (a failed flush now refuses it), not by reading the journal back.
- The depth of UMSHNO's peer insertion with RIFT 2's smaller main stack: it needs
  a UMSH peer on the air (see Measurements).

## Rejected and deferred

- Simultaneous operation, more protocols, feature parity: out of scope by brief.
- A boot-time key to force MeshCore: useful, cheap in the MeshCore engine, deferred
  until (3) is proven on hardware, since rollback already covers a UMSHNO crash.
- Migrating standalone UMSHNO devices: specified above, not built.
