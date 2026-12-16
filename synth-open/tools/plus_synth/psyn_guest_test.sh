#!/bin/bash
# psyn_guest_test.sh PSYN [OUT]   (round poly-psyn-host-210, tracker-ff 2.1.0) host tooling, never part of an image
# The CE .psyn host of Tracker+ and Mini (core/synth/engines/PsynSynthVoice.cpp) built into the plus_synth harness guest with the unmodified
# closed libPolySynth (build.sh, -DFF_PSYN_GUEST) and driven under Unicorn by psyn_guest_test.py: a third-party .psyn (PSYN, e.g. OXIDE.psyn
# built from the MIT SDK source) is scanned, attached, played, its patch saved and loaded again, and bad, truncated, wrong-version,
# oversized and factory files must be refused with no fault. SKIP (exit 0) without a PSYN file. TOOLCHAIN and PY as for build.sh and run.py.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
PSYN="${1:-}"
OUT="${2:-$HERE/../../../build/psyn-guest-test}"
PY="${PY:-$HOME/prj/poly/build/pyenv/bin/python}"
[ -n "$PSYN" ] && [ -f "$PSYN" ] || { echo "psyn_guest_test: SKIP (no .psyn given)"; exit 0; }
mkdir -p "$OUT"
EXTRA_SRC=core/synth/engines/PsynSynthVoice.cpp EXTRA_DEFS=-DFF_PSYN_GUEST bash "$HERE/build.sh" "$OUT/harness" > "$OUT/build.log" 2>&1 \
    || { tail -30 "$OUT/build.log"; echo "psyn_guest_test: harness build failed"; exit 1; }
"$PY" -I "$HERE/psyn_guest_test.py" "$OUT/harness/harness.elf" "$OUT/harness/harness.nm" "$PSYN" "$OUT"
