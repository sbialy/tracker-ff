#!/bin/bash
# Per track EQ kernel host checks (core/libs/Audio/track_eq.cpp, branch m8g-eq): folded biquad vs the Sample Editor band math, DC and
# centre gain, saturation, clamps, stereo pair source mapping, double buffer. The cycle price is synth-open/tools/eq_cycles/run_bench.sh.
#   bash synth-open/tools/eq_sim.sh [out dir]
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/eq_sim_$$}
mkdir -p "$OUT"
clang++ -std=c++20 -O2 -ffp-contract=off -Wall -Werror -I "$ROOT/core/libs/Audio" "$ROOT/synth-open/tools/eq_sim_test.cpp" "$ROOT/core/libs/Audio/track_eq.cpp" -o "$OUT/eq_sim"
"$OUT/eq_sim"
