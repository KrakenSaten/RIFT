#!/usr/bin/env bash
# Every dual-mesh check that runs without a device, in the order a failure is
# cheapest to read. Exit status is non-zero if any fails.
#
#   tools/rift-dual/test.sh
#
# 1. the partition table keeps every byte an existing device holds where it is
# 2. the freestanding printf formats like the host's, and the kit's SHA-256 is SHA-256
# 3. the UMSHNO kit links bare-metal with nothing beyond its ABI   (needs PlatformIO's Xtensa toolchain)
# 4. RIFT 2 on MeshCore: the simulator self-test, with the network checks
# 5. RIFT 2 on UMSHNO: the same screens over the fake engine
#
# None of this is a hardware test. What only hardware can show is listed in
# docs/adr/0001-dual-mesh-engines.md.
set -uo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
CC=${CC:-gcc}
mkdir -p build
fail=0
step() { echo; echo "== $1"; }

step "partition table"
python check_partitions.py || fail=1

step "freestanding libc"
"$CC" -std=c11 -O1 -Wall -Wextra -Wno-format -fno-builtin -o build/test_r2_libc test_r2_libc.c && ./build/test_r2_libc || fail=1
"$CXX" -std=c++17 -O2 -Wall -Wextra -o build/test_sha256 test_sha256.cpp && ./build/test_sha256 || fail=1

step "UMSHNO kit, bare-metal link"
if [ -x "${XTENSA_BIN:-${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/toolchain-xtensa-esp32s3/bin}/xtensa-esp32s3-elf-gcc" ] \
   || [ -x "${XTENSA_BIN:-${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/toolchain-xtensa-esp32s3/bin}/xtensa-esp32s3-elf-gcc.exe" ]; then
  bash build-umsh-kit.sh || fail=1
else
  echo "skipped: no Xtensa toolchain (build any RIFT environment once to install it)"
fi

step "RIFT 2 on MeshCore (simulator)"
bash ../rift2/sim/build.sh --selftest || fail=1

step "RIFT 2 on UMSHNO (simulator, fake engine)"
bash ../rift2/sim/umsh/build.sh --selftest || fail=1

echo
[ $fail -eq 0 ] && echo "dual mesh: all checks passed" || echo "dual mesh: FAILED"
exit $fail
