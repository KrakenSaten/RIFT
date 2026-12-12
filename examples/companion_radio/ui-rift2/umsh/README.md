# RIFT 2 for a UMSHNO engine

This directory is how RIFT 2's screens run on UMSHNO. It is not built by any RIFT
firmware environment: the UMSHNO engine's image builds it, from a pinned RIFT
revision, in place of UMSHNO's own communicator interface. The decision behind it
is [ADR 0001](../../../../docs/adr/0001-dual-mesh-engines.md).

| File | What |
|---|---|
| `r2_umsh_abi.h` | The whole interface between RIFT 2 and the engine, in C. `r2u_*` the engine provides; `r2h_*` RIFT 2 provides |
| `R2ModelUmsh.cpp` | `R2Model.h` over `r2u_*`: the third implementation of the seam, beside the MeshCore device and the desk simulator |
| `R2HostUmsh.cpp` | `r2h_*`: what `UITask.cpp` is to the MeshCore engine - frames, the row diff, input and incoming messages - with the hardware left to the engine |
| `r2_libc.c` | The fourteen C library functions the screens use, weak, for an image with no C library |
| `shim/` | `Arduino.h` (time from the engine), a real SHA-256, and the two MeshCore header shims the service headers include |

## What the engine builds

All of `ui-rift2/R2*.cpp` except `R2ModelDevice.cpp`, plus `R2ModelUmsh.cpp` and
`R2HostUmsh.cpp`, with `xtensa-esp32s3-elf-g++`:

```
-std=gnu++17 -Os -mlongcalls -fno-exceptions -fno-rtti -fno-threadsafe-statics
-fno-use-cxa-atexit -ffunction-sections -fdata-sections
-DRIFT_UMSH -DMAX_GROUP_CHANNELS=40 -DRIFT_VERSION=\"<version>\"
-I ui-rift2/umsh/shim -I ui-rift2 -I src
```

and `r2_libc.c` with `xtensa-esp32s3-elf-gcc -std=c11 -Os -mlongcalls -fno-builtin
-fno-tree-loop-distribute-patterns`. `-I src` comes last and only reaches the
header-only `helpers/UTF8Helpers.h`; `shim/` shadows the MeshCore headers that
would pull the mesh in.

`tools/rift-dual/build-umsh-kit.sh` builds exactly that and links it whole against
an engine that does nothing, with no C library, no C++ runtime and no start-up
code. It fails if anything beyond `r2_umsh_abi.h` is needed, or if a static
constructor appears - a Rust image runs none. Measured on 2026-12-12: 88,662 B of
code, 89,176 B of read-only data (the fonts are most of it), 232 B of data and
27,776 B of zeroed internal RAM. The message log's 25 KB is allocated from PSRAM
here (on the MeshCore engine it stays internal, for its flash writes); the air log
(12 KB) and the event log (9 KB) are most of what remains.

## Rules the engine keeps

They are in the header, and they are the reason it is safe to link a second
project's code into an image that holds keys:

- **Nothing secret crosses.** A channel is an index and a fingerprint; a peer is
  its public key. RIFT 2 never holds a private key, a channel key, a frame counter
  or entropy, so it cannot leak or corrupt one.
- **UMSHNO's storage stays UMSHNO's.** Message history is the engine's, written
  as messages arrive; RIFT 2's message log is a view of it in RAM. RIFT's own
  display settings are one opaque record the engine keeps (`r2u_settings_*`), on flash in
  the dual table's `r2cfg` partition.
- **One task.** Every `r2h_*` call comes from the engine's interface task.
- **The ABI version is checked**, and a mismatch is a blank interface rather than
  a misread struct.

## On a desk

`tools/rift2/sim/umsh/build.sh` runs these same sources over a fake engine:
`--selftest` checks what RIFT 2 asks of the engine (that a line typed is the line
sent, on the channel it was typed in; that a direct message resolves six bytes to
the full key; that switching to MeshCore needs the confirmation; that MeshCore-only
rows are absent), and without it the screens render to `tools/rift2/sim/out-umsh/`.
None of that says anything about UMSHNO itself.
