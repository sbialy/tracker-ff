#!/bin/bash
# alias_guest_test.sh [OUT]   (engine id alias, design T-I3) host tooling, never part of an image
# The plus_synth harness guest (closed libPolySynth under Unicorn, build.sh with -DFF_ALIAS_GUEST) over a logging card: how the lib lists, queries
# and reads a .patch. Settles the choice of the in place rewrite in core/synth/AliasFs.h (no 8 KiB buffer). TOOLCHAIN and PY as for build.sh and run.py.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-$HERE/../../../build/alias-guest-test}"
PY="${PY:-$HOME/prj/poly/build/pyenv/bin/python}"
mkdir -p "$OUT"
EXTRA_DEFS=-DFF_ALIAS_GUEST bash "$HERE/build.sh" "$OUT/harness" > "$OUT/build.log" 2>&1 \
    || { tail -30 "$OUT/build.log"; echo "alias_guest_test: harness build failed"; exit 1; }
"$PY" -I "$HERE/alias_guest_test.py" "$OUT/harness/harness.elf" "$OUT/harness/harness.nm"
