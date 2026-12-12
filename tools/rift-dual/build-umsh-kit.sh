#!/usr/bin/env bash
# Build RIFT 2's UMSHNO kit for the ESP32-S3 the way a UMSHNO engine does - no
# newlib, no ESP-IDF, no C++ runtime - and link it whole against an engine that
# does nothing, so a dependency the ABI does not declare fails here and not in a
# Rust build on the other side.
#
#   tools/rift-dual/build-umsh-kit.sh            build, link, report
#
# Output in tools/rift-dual/build/: libr2umsh.a (what the engine links), and the
# kit's size by section. Needs PlatformIO's toolchain-xtensa-esp32s3 (any build of
# a RIFT environment installs it) or XTENSA_BIN pointing at another.
#
# The flags here are the contract: ui-rift2/umsh/README.md repeats them for the
# engine's build script, and must change with them.
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../..
UI=$ROOT/examples/companion_radio/ui-rift2
KIT=$UI/umsh
PIO=${PLATFORMIO_CORE_DIR:-$HOME/.platformio}
BIN=${XTENSA_BIN:-$PIO/packages/toolchain-xtensa-esp32s3/bin}
CXX=$BIN/xtensa-esp32s3-elf-g++
CC=$BIN/xtensa-esp32s3-elf-gcc
AR=$BIN/xtensa-esp32s3-elf-ar
NM=$BIN/xtensa-esp32s3-elf-nm
SIZE=$BIN/xtensa-esp32s3-elf-size
OUT=build/xtensa
rm -rf "$OUT" && mkdir -p "$OUT"

COMMON="-Os -mlongcalls -ffunction-sections -fdata-sections -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter"
DEFS="-DRIFT_UMSH -DMAX_GROUP_CHANNELS=40 -DRIFT_VERSION=\"2.0.0-umshno\""
CXXFLAGS="-std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit $COMMON"
# src/ last, and only for header-only helpers (UTF8Helpers.h): the shim directory
# shadows the MeshCore headers that would pull the mesh in.
INC="-I $KIT/shim -I $UI -I $ROOT/src"

SRCS="$(ls $UI/R2*.cpp | grep -v -e R2ModelDevice.cpp) $KIT/R2ModelUmsh.cpp $KIT/R2HostUmsh.cpp"
for f in $SRCS; do
  "$CXX" $CXXFLAGS $DEFS $INC -c "$f" -o "$OUT/$(basename "$f" .cpp).o"
done
"$CC" -std=c11 $COMMON -fno-builtin -fno-tree-loop-distribute-patterns -c "$KIT/r2_libc.c" -o "$OUT/r2_libc.o"
"$AR" rcs "$OUT/libr2umsh.a" "$OUT"/*.o

# No start-up code, no C library, no C++ library: only the kit, libgcc, and the
# do-nothing engine. --gc-sections from the r2h_* entry points, as the real image
# reaches them.
"$CC" -std=c11 -Os -mlongcalls -c r2u_stub.c -o "$OUT/r2u_stub.o"
ENTRY=""
for s in r2h_begin r2h_frame r2h_key r2h_tap r2h_drag r2h_tick r2h_incoming_channel r2h_incoming_direct r2h_delivered; do
  ENTRY="$ENTRY -Wl,-u,$s"
done
"$CC" -nostdlib -nostartfiles -mlongcalls -Wl,--gc-sections -Wl,-e,r2h_begin $ENTRY \
  -o "$OUT/kit-closure.elf" "$OUT/r2u_stub.o" "$OUT/libr2umsh.a" -lgcc

# No static constructors may survive: nothing in a Rust image would run them.
if "$NM" "$OUT/kit-closure.elf" | grep -q -e "_GLOBAL__sub_I" -e "__cxa_guard" -e "__cxa_atexit"; then
  echo "FAIL: the kit needs C++ start-up support a bare-metal engine does not have"
  "$NM" "$OUT/kit-closure.elf" | grep -e "_GLOBAL__sub_I" -e "__cxa_guard" -e "__cxa_atexit"
  exit 1
fi
echo "closure: linked with no C library, no C++ runtime and no undefined symbols"
"$SIZE" -A "$OUT/kit-closure.elf" | awk '$2 > 0 && ($1 ~ /^\.(text|rodata|data|bss|literal)/ || $1 == "Total")'
echo "r2u_* functions the kit calls: $("$NM" -u "$OUT/libr2umsh.a" | awk '{print $2}' | grep '^r2u_' | sort -u | wc -l)"
