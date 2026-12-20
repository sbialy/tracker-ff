#!/usr/bin/env bash
# Host test of core/source/tableMaps.h against the old std::map tables (table_maps_test.cpp). Usage: table_maps_test.sh [WORKTREE]
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="${1:-$HERE/../..}"
C="$ROOT/core"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
# the -D drops the 32 bit struct size asserts of mtStructs.h, the host is 64 bit (as fxnames_test.sh)
c++ -std=gnu++20 -O1 -Wall -include cstdint -w "-Dstatic_assert(...)=" -DFEATURE_SYNTH -DFEATURE_SYNTH_OPEN -I "$C/include" -I "$C/config" -I "$C/source" \
  -I "$C/libs/ElapsedMillis" -I "$C/libs" -I "$C/libs/NewDisplay" -I "$C/interface" -I "$C/interface/core" -I "$ROOT/util/include" -I "$ROOT/util/3rdparty" \
  -I "$ROOT/synth/include" "$HERE/table_maps_test.cpp" -o "$T/test" || { echo "table_maps_test: FAIL (compile)"; exit 1; }
"$T/test"
