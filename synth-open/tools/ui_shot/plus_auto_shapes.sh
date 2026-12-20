#!/bin/bash
# plus_auto_shapes.sh [SIM]   (2.1.1)  SIM FIGURES ONLY, no device. MODEL=mini runs it on the Tracker Mini sim (default plus)
# The Synth Automation LFO shapes of the sample page (Exp Up, Exp Down, Drunk, Tri Once, Sqr Once, Rnd Once) and the per slot Retrig on the Tracker+ and Mini
# part destination run path (partauto::tick, the same open_modrun.h code the original Tracker runs, part_auto_sim.sh section 6). A slot of the part
# destination Pan is set the way the page sets it (partauto setSlot) and the part's applied pan is read every 30 ms ("partauto 0": auto pan).
#   S1  a second note on another track while the first still sounds: Free keeps the phase, Retrig restarts it
#   S2  Tri Once plays one period and holds 0, Sqr Once holds -100, Rnd Once holds one value, the plain Triangle keeps moving
#   S3  Exp Up and Exp Down spend most of the period low (mean below -25), inside -100..100
#   S4  Drunk holds one value per period (3 to 8 distinct values in 17 polls)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "plus_auto_shapes defaults: DEVTOOLS_DIR=${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"; exit 0; }
MODEL="${MODEL:-plus}"
A="${1:-$ROOT/build/ui-shot-$MODEL-console-bridge/ui_shot}"
if [ ! -x "$A" ] && [ -z "${1:-}" ]; then
    # no smoke build here (a fresh worktree under run_tests.sh): a sim folder of its own, as plus_auto_xcompat.sh does
    D="${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"
    grep -q UISHOT_PLUS "$D/firmware/include/UsbTest.h" 2>/dev/null || { echo "plus_auto_shapes: SKIP (no devtools checkout with the UISHOT_PLUS guards, set DEVTOOLS_DIR)"; exit 0; }
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" || { echo "plus_auto_shapes: no bridge environment" >&2; exit 1; }
    mkdir -p "$ROOT/build"; OUTB="$ROOT/build/ui-shot-$MODEL-console-bridge-shapes"; prod=""; [ "$MODEL" = mini ] && prod="PRODUCT=MINI"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX $prod CONSOLE=1 "${BRIDGE_ARGS[@]}" DEVTOOLS_DIR="$D" OUT="$OUTB" >"$OUTB.make.log" 2>&1 \
        || { tail -20 "$OUTB.make.log"; echo "plus_auto_shapes: $MODEL sim build failed" >&2; exit 1; }
    A="$OUTB/ui_shot"
fi
[ -x "$A" ] || { echo "plus_auto_shapes: no $A" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_auto_shapes.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
ok()   { checks=$((checks + 1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks + 1)); fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
expect() { if [ "$2" = "$3" ]; then ok "$1"; else fail "$1"; printf '      expected: %s\n      got:      %s\n' "$2" "$3"; fi; }
SD="$WORK/sd"
"$A" "$SD" "wait 100" >/dev/null 2>&1
PAN=0   # the part destination of Pan (partauto::Slot dest)
polls() { local n=$1 gap=$2 i s=""; for ((i = 0; i < n; i++)); do s="$s; wait $gap; poke partauto 0"; done; printf '%s' "$s"; }
# run NAME "script": the applied pan of every poll, one per line
run() {
    rm -f "$WORK/poke.out"; : > "$WORK/poke"
    UISHOT_POKE="$WORK/poke" timeout 200 "$A" "$SD" "wait 3000; tap Pattern; wait 2000; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    grep -E '^partauto part 0 ' "$WORK/poke.out" | sed -n 's/^partauto part 0 mask [0-9]* auto \([-0-9.]*\),.*/\1/p'
}
N1="audio 1; poke lastinstr 64; poke stepnote 0 0 48 64"
N2="$N1; poke stepnote 1 2 52 64"   # a second note on track 2 250 ms later, the first one still held: not after silence
slot() { printf 'poke partauto 0 slot 0 1 %s %s %s 50 50 10 500 500 %s' "$1" "$2" "$PAN" "${3:-0}"; }   # SHAPE SPEED [TRIG]
# the highest value before the first fall of more than 60 points (a wrap or a restart)
climb() { awk 'NR > 1 && $1 < p - 60 { print p; done = 1; exit } { p = $1 } END { if (!done) print p }' <<<"$1"; }
mean() { awk '{ s += $1; n++ } END { if (n) printf "%.0f", s / n }' <<<"$1"; }

v=$(run s1a "$N2; $(slot 1 11 0); tap Play$(polls 17 30); tap Play"); free=$(climb "$v")
v=$(run s1b "$N2; $(slot 1 11 1); tap Play$(polls 17 30); tap Play"); ret=$(climb "$v")
expect "S1a $MODEL: Saw on Part Pan with Free keeps rising through the second note (highest value before the wrap above 90)" "1" "$(awk -v v="$free" 'BEGIN { print (v > 90) }')"
expect "S1b $MODEL: Saw on Part Pan with Retrig restarts at the second note (falls back below 50 before it could wrap)" "1" "$(awk -v v="$ret" 'BEGIN { print (v < 50) }')"
v=$(run s2a "$N1; $(slot 8 14); tap Play$(polls 17 30); tap Play" | tail -12)
expect "S2a $MODEL: Tri Once plays one period of the note and holds 0 (12 polls at 0.0)" "12" "$(grep -c '^0\.0$' <<<"$v")"
v=$(run s2b "$N1; $(slot 2 14); tap Play$(polls 17 30); tap Play" | tail -12)
expect "S2b $MODEL: the plain Triangle at the same speed keeps moving (6 or more distinct values)" "1" "$(sort -u <<<"$v" | awk 'END { print (NR >= 6) }')"
v=$(run s2c "$N1; $(slot 9 14); tap Play$(polls 17 30); tap Play" | tail -12)
expect "S2c $MODEL: Sqr Once holds -1 after its period (12 polls at -100.0)" "12" "$(grep -c '^-100\.0$' <<<"$v")"
v=$(run s2d "$N1; $(slot 10 14); tap Play$(polls 17 30); tap Play" | tail -12)
expect "S2d $MODEL: Rnd Once holds one value after its period" "1" "$(sort -u <<<"$v" | wc -l | tr -d ' ')"
vu=$(run s3a "$N1; $(slot 5 14); tap Play$(polls 17 30); tap Play"); vd=$(run s3b "$N1; $(slot 6 14); tap Play$(polls 17 30); tap Play")
expect "S3a $MODEL: Exp Up and Exp Down spend most of the period low (mean below -25)" "1 1" "$(awk -v a="$(mean "$vu")" -v b="$(mean "$vd")" 'BEGIN { print (a < -25), (b < -25) }')"
expect "S3b $MODEL: Exp Up and Exp Down stay inside the pan range (-100 .. 100)" "1" "$(awk 'BEGIN { ok = 1 } { if ($1 < -100.01 || $1 > 100.01) ok = 0 } END { print ok }' <<<"$vu
$vd")"
nd=$(run s4 "$N1; $(slot 7 14); tap Play$(polls 17 30); tap Play" | sort -u | wc -l | tr -d ' ')
expect "S4 $MODEL: Drunk holds one value per period (3 to 8 distinct values in 17 polls)" "1" "$(awk -v n="$nd" 'BEGIN { print (n >= 3 && n <= 8) }')"
grep -E 'runtime error|AddressSanitizer' "$WORK"/*.err >/dev/null 2>&1 && fail "sanitizer report"
if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; else echo "RESULT: RED ($fails failing of $checks)"; exit 1; fi
