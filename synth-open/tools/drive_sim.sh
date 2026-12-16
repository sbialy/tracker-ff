#!/bin/bash
# Drive mode shapers (core/libs/Audio/drive_shape.h, M8 gap fill G4): builds and runs drive_shape_test.cpp (host clang). The mtff key is
# in mods_sim.sh, the real audio path and the row are synth-open/tools/ui_shot/drive_sim_ui.sh.
#   bash synth-open/tools/drive_sim.sh [out dir]
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/drive_sim_$$}
mkdir -p "$OUT"
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -I "$ROOT/core/libs/Audio" "$ROOT/synth-open/tools/drive_shape_test.cpp" -o "$OUT/drive_shape_test"
"$OUT/drive_shape_test"
