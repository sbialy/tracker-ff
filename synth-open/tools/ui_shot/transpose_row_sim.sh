#!/bin/bash
# transpose_row_sim.sh
#
# Project Settings > Transpose (-48..48 semitones, project.mtff tsp.project): the row's own action sets the live transpose and the save writes the key.
# Real file manager, real project.mtff load and save, plain ui_shot, host only.
#   T1  no row set: the transpose is 0 and the save writes no tsp.project line
#   T2  Transpose -7: the live value is -7 and the save writes "tsp.project -7"
#   T3  the next power up reads the key: the transpose is -7 again
#   T4  Transpose 0 again: the line is gone from project.mtff
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/transpose_row_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "transpose_row_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
sd="$WORK/sd"; rm -rf "$sd"; mkdir -p "$sd"
run() {   # run SCRIPT -> $WORK/out.txt (the poke lines and the stdout of the script)
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "$1" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; }
}
mtffline() { grep '^tsp.project' "$sd/Workspace/project.mtff" 2>/dev/null || echo none; }
live() { grep '^transpose ' "$WORK/out.txt" | tail -1 | cut -d' ' -f2; }
run "wait 500; transpose; poke projsave"
check "T1 no row set: the transpose is 0" 0 "$(live)"
check "T1 the save writes no tsp.project" none "$(mtffline)"
run "wait 500; transpose -7; transpose; poke projsave"
check "T2 Transpose -7: the live value" -7 "$(live)"
check "T2 the save writes tsp.project -7" "tsp.project -7" "$(mtffline)"
run "wait 800; transpose"
check "T3 the next power up reads the key" -7 "$(live)"
run "wait 500; transpose 0; transpose; poke projsave"
check "T4 Transpose 0: the live value" 0 "$(live)"
check "T4 and the key is gone from project.mtff" none "$(mtffline)"
errs=$(cat "$WORK"/*.txt 2>/dev/null | grep -c "AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report" 0 "$errs"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
