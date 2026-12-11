#!/usr/bin/env bash
# Build the RIFT 2 desk simulator and render its scenes to PNG.
#   tools/rift2/sim/build.sh [scene-prefix]
# Needs a host C++17 compiler (g++ on PATH, or MSYS2 ucrt64 on Windows) and the
# project venv for Pillow. Output: tools/rift2/sim/out/*.png at 2x.
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../../..
UI=$ROOT/examples/companion_radio/ui-rift2
CXX=${CXX:-g++}
if ! command -v "$CXX" >/dev/null 2>&1 && [ -x /c/msys64/ucrt64/bin/g++.exe ]; then
  export PATH="/c/msys64/ucrt64/bin:$PATH"
fi
PY=${PY:-$ROOT/.venv/Scripts/python.exe}
[ -x "$PY" ] || PY=/c/dev/RIFT/.venv/Scripts/python.exe
[ -x "$PY" ] || PY=python
mkdir -p out build
SRCS=$(ls $UI/R2*.cpp | grep -v R2ModelDevice.cpp)
"$CXX" -std=c++17 -O1 -g0 -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter \
  -DRIFT_SIM -DMAX_GROUP_CHANNELS=40 \
  -I shim -I "$UI" -I "$ROOT/src" -I "$ROOT/test/mocks" \
  $SRCS *.cpp -o build/rift2sim.exe
# --selftest drives the UI through scripted keys and checks what it did; it draws
# nothing to disk and needs no Python, so it is what CI runs.
if [ "${1:-}" = "--selftest" ]; then
  ./build/rift2sim.exe --selftest
  exit $?
fi
rm -f out/*.rgb565
./build/rift2sim.exe "${1:-}" out
"$PY" topng.py out
