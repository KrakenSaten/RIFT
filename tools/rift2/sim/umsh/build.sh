#!/usr/bin/env bash
# RIFT 2 on a UMSHNO engine, on a desk: the real screens over R2ModelUmsh.cpp and
# R2HostUmsh.cpp, with a fake engine under r2_umsh_abi.h.
#   tools/rift2/sim/umsh/build.sh             scenes -> tools/rift2/sim/out-umsh/*.png
#   tools/rift2/sim/umsh/build.sh --selftest  checks only
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../../../..
UI=$ROOT/examples/companion_radio/ui-rift2
KIT=$UI/umsh
CXX=${CXX:-g++}
PY=${PY:-python}
mkdir -p ../build ../out-umsh
SRCS="$(ls $UI/R2*.cpp | grep -v R2ModelDevice.cpp) $KIT/R2ModelUmsh.cpp $KIT/R2HostUmsh.cpp"
"$CXX" -std=c++17 -O1 -g0 -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter \
  -DRIFT_UMSH -DMAX_GROUP_CHANNELS=40 -DRIFT_VERSION='"2.0.0-umshno"' \
  -I "$KIT/shim" -I "$KIT" -I "$UI" -I "$ROOT/src" \
  $SRCS umsh_sim.cpp -o ../build/rift2umsh.exe
if [ "${1:-}" = "--selftest" ]; then
  ../build/rift2umsh.exe --selftest
  exit $?
fi
rm -f ../out-umsh/*.rgb565 ../out-umsh/*.png
../build/rift2umsh.exe ../out-umsh
"$PY" ../topng.py ../out-umsh
