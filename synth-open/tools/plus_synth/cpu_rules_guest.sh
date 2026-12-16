#!/bin/bash
# cpu_rules_guest.sh [OUT]: ABI 1.5 cpu_rules on the IMX plugin loader (Tracker+ and Mini): the plus_synth harness guest runs PlugSynthVoice.cpp's
# attach() on a fake engine with rules and reads what the Patch Vary reads (cpu_rules_guest.py). Real engines as extra rows when given:
# PLG_NEW (a btype.plg of ABI 1.5, the module rule is read) and PLG_OLD (ABI 1.4, the table answers); without them those rows are skipped.
# TOOLCHAIN and PY as for build.sh and run.py. Host tooling, a run_tests.sh leg.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-$HERE/../../../build/cpu-rules-guest}"
PY="${PY:-$HOME/prj/poly/build/pyenv/bin/python}"
mkdir -p "$OUT"
bash "$HERE/build.sh" "$OUT/harness" > "$OUT/build.log" 2>&1 || { tail -20 "$OUT/build.log"; echo "cpu_rules_guest: harness build failed"; exit 1; }
args=()
[ -n "${PLG_NEW:-}" ] && [ -f "$PLG_NEW" ] && args+=(--plg-new "$PLG_NEW")
[ -n "${PLG_OLD:-}" ] && [ -f "$PLG_OLD" ] && args+=(--plg-old "$PLG_OLD")
"$PY" -I "$HERE/cpu_rules_guest.py" "$OUT/harness/harness.elf" "$OUT/harness/harness.nm" "${args[@]}"
