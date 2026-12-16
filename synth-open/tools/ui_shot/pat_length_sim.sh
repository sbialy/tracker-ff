#!/bin/bash
# pat_length_sim.sh
#
# Default length for new patterns (analogueegg 900289aa, reimplemented as the project.mtff key pat.length, not in the .mt padding): Project Settings > Default
# pattern length 1..128, 32 steps as before. Real file manager, real sequencer, real project.mtff load and save, plain ui_shot, host only.
#   P1  a project without the key: a pattern with no file is 32 steps, the save writes no pat.length line, no project.mtff at all for this setting
#   P2  Default pattern length 16: a pattern with no file is 16 steps on every track, a pattern that already has a length keeps it, the save writes
#       "pat.length 16", and setting 32 again takes the line out
#   P3  the next power up reads the key: the length is 16 again and a missing pattern is 16 steps (a project open without the key goes back to 32)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/pat_length_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "pat_length_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
sd="$WORK/sd"; rm -rf "$sd"; mkdir -p "$sd"
run() {   # run SCRIPT -> $WORK/out.txt (the poke lines and the stdout of the script)
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "$1" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; }
}
lens() { grep '^rawlen' "$WORK/out.txt" | sed -n "${1}p" | awk '{ for (i = 8; i <= NF; i++) c[$i]++; n = 0; s = ""; for (k in c) { n++; s = k } print (n == 1) ? s + 1 : "mixed" }'; }
mtffline() { grep '^pat.length' "$sd/Workspace/project.mtff" 2>/dev/null || echo none; }
run "wait 500; pattern 40; rawlen; poke projsave"
check "P1 no key: a pattern with no file is 32 steps on every track" 32 "$(lens 1)"
check "P1 the save writes no pat.length" none "$(mtffline)"
run "wait 500; pattern 3; plen 24; pattern 40; patdeflen 16; pattern 41; rawlen; pattern 3; rawlen; poke projsave"
check "P2 Default pattern length 16: a pattern with no file is 16 steps" 16 "$(lens 1)"
check "P2 a pattern that has a length keeps it (24)" 24 "$(lens 2)"
check "P2 the save writes pat.length 16" "pat.length 16" "$(mtffline)"
run "wait 800; pattern 42; rawlen"
check "P3 the next power up reads the key: a missing pattern is 16 steps" 16 "$(lens 1)"
run "wait 500; patdeflen 32; pattern 43; rawlen; poke projsave"
check "P2 32 again: a missing pattern is 32 steps" 32 "$(lens 1)"
check "P2 and the key is gone from project.mtff" none "$(mtffline)"
errs=$(cat "$WORK"/*.txt 2>/dev/null | grep -c "AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report" 0 "$errs"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
