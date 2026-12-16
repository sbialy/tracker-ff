#!/usr/bin/env bash
# m8g-modfx: the ModFX send DSP on the host (modfx_test.cpp over core/libs/Audio/modfx_core.h), plus the step FX ids 61 and 62 in the
# enum (the ids the M8-gap round assigned, older firmware reads them as no FX). Usage: modfx_sim.sh [WORKTREE]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "${1:-$HERE/../..}" && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
c++ -std=c++20 -O2 -I "$ROOT/core/libs/Audio" "$HERE/modfx_test.cpp" -o "$T/modfx_test"
"$T/modfx_test"
cat > "$T/ids.cpp" <<'CPP'
#include <cstdint>
#include "mtSequencer.h"
// the struct size asserts of the headers are for the target, the host build drops static_assert (as fxnames_test.sh does)
int main() { return (Sequencer::strFxConsts::FX_TYPE_NNA == 54 && Sequencer::strFxConsts::FX_TYPE_MODFX_SEND == 61 && Sequencer::strFxConsts::FX_TYPE_MODFX_TYPE == 62) ? 0 : 1; }
CPP
C="$ROOT/core"
if c++ -std=gnu++20 -w "-Dstatic_assert(...)=" -include cstdint -I "$C/include" -I "$C/config" -I "$C/source" -I "$C/libs" -I "$C/libs/ElapsedMillis" -I "$C/libs/NewDisplay" \
     -I "$C/interface" -I "$C/interface/core" -I "$C/AudioEngine" -I "$ROOT/util/include" -I "$ROOT/util/3rdparty" -I "$ROOT/synth/include" "$T/ids.cpp" -o "$T/ids" 2> "$T/ids.err" && "$T/ids"; then
  echo "modfx_sim: ids 61 62 PASS"
else
  head -5 "$T/ids.err"; echo "modfx_sim: ids FAIL"; exit 1
fi
echo "modfx_sim: PASS"
