#!/usr/bin/env bash
# Instrument modulators round 1 (core/source/instrMods.h, M8-gap item 3): builds and runs synth-open/tools/mods_test.cpp, the host test of
# the note and velocity tracking, the Exp up / Exp down / Drunk LFO curves and the project.mtff instr.N.mods line. Host only.
# Usage: mods_sim.sh [WORKTREE]
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
wt=$(cd "${1:-$HERE/../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/mods.XXXXXX"); trap 'rm -rf "$T"' EXIT
c++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$wt/synth-open" -I "$wt/synth-open/tools/plug_stub" "$wt/synth-open/tools/mods_test.cpp" -o "$T/mods_test" ||
  { echo "BUILD FAIL mods_test"; echo "RESULT: RED"; exit 1; }
"$T/mods_test"
