#!/bin/bash
# osc_prep_sim.sh [UI_SHOT_BIN]
#
# The Sample Editor "Osc Prep" effect (core/effector/mtEffectOscPrep.cpp, osc_prep.cpp) in the host build of the real UI (ui_shot, no device).
# The instrument is `sampletonehz 0 HZ 12000` (a 4 s sine, single shot), the editor opens on it, the encoder moves the effect list to the Osc Prep row,
# Select effect, Apply, leave the editor. The keys are the ones a mirror flow presses (the demo shows the same path on screen).
#   (the host holds an Apply 5 s on a row past the kUnitApplyMs table of gen_overlay.py, so every Apply waits 9 s)
#   OP1  110 Hz (401 frames a cycle): Apply puts the instrument in Oscillator, Loop is exactly round(44100 / 110) = 401 frames (osclook cycle), the
#        sample changed (samplestat) and its peak is -1 dBFS (29204)
#   OP2  the same with 131 Hz (336.6 frames, resampled to 337): cycle 337
#   OP3  Undo (F4 = interfaceButton3 on the main screen) after the Apply: the sample is the sine again and the play mode and points are the old ones
#   OP4  the effect list ends with the Osc Prep row, Apply is on for it
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/osc_prep_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
BIN="${1:-${UI_SHOT_BIN:-}}"
if [ -z "$BIN" ]; then
    BIN="$ROOT/build/ui-shot/ui_shot"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "osc_prep_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides

fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
run() {
    local sd="$WORK/sd" script="$1"
    rm -rf "$sd" "$sd.poke.out"; mkdir -p "$sd"
    "$BIN" "$sd" "wait 100" >/dev/null 2>&1
    UISHOT_POKE="$sd.poke" timeout 240 "$BIN" "$sd" "$script" >"$WORK/run.log" 2>&1
    local rc=$?
    cat "$sd.poke.out" 2>/dev/null
    return $rc
}
field() { sed -n "s/.* $1 \([^ ]*\).*/\1/p" <<<"$2" | head -1; }
# the Osc Prep row is the last built in row (18 rows down from Normalizer would overshoot, the list clamps): 4 turns of 5
OPEN() { printf 'wait 300; sampletonehz 0 %s 12000; instr 0; tap SampleEdit; wait 800; tap F8; enc 5; wait 100; enc 5; wait 100; enc 5; wait 100; enc 5; wait 100;' "$1"; }
APPLY='poke seeffects; tap F6; wait 500; tap F8; wait 9000;'
OSC=10   # playModeOscillator (mtStructs.h instrumentPlayMode, the .pti byte make_osc.py wrote)

for spec in 110:401 131:337; do
    hz=${spec%%:*} want=${spec##*:}
    out="$(run "$(OPEN "$hz") $APPLY tap Pattern; wait 500; poke osclook 0; poke samplestat 0")"
    rc=$?
    look="$(grep '^osclook' <<<"$out")" stat="$(grep '^samplestat' <<<"$out")" rows="$(grep '^seeffects' <<<"$out")"
    tag=$([ "$hz" = 110 ] && echo OP1 || echo OP2)
    if [ $rc -ne 0 ]; then fail "$tag $hz Hz: ui_shot exit $rc"; continue; fi
    [ "$(field cycle "$look")" = "$want" ] && ok "$tag $hz Hz: Loop is exactly one $want frame cycle [$look]" || fail "$tag $hz Hz: loop [$look] want cycle $want"
    [ -n "$OSC" ] && [ "$(field pm "$look")" = "$OSC" ] && ok "$tag $hz Hz: play mode Oscillator ($OSC)" || fail "$tag $hz Hz: play mode [$look] want $OSC"
    [ "$(field peak "$stat")" = "29204" ] && ok "$tag $hz Hz: the prepared sample peaks at -1 dBFS [$stat]" || fail "$tag $hz Hz: sample [$stat]"
    if [ "$hz" = 110 ]; then
        [[ "$rows" == *"|Fade Out|Osc Prep]" ]] && grep -q "apply 1" <<<"$rows" && ok "OP4 the effect list ends with Osc Prep and Apply is on [$rows]" || fail "OP4 rows [$rows]"
    fi
done

before="$(run "wait 300; sampletonehz 0 110 12000; instr 0; wait 300; poke osclook 0; poke samplestat 0")"
out="$(run "$(OPEN 110) $APPLY tap F4; wait 1500; tap Pattern; wait 500; poke osclook 0; poke samplestat 0")"
if [ "$(grep '^samplestat' <<<"$out")" = "$(grep '^samplestat' <<<"$before")" ] && [ "$(grep '^osclook' <<<"$out")" = "$(grep '^osclook' <<<"$before")" ]; then
    ok "OP3 Undo gives back the sine and the old play mode and points [$(grep '^osclook' <<<"$out")]"
else
    fail "OP3 Undo: before [$before] after [$out]"
fi

[ $fails -eq 0 ] && { echo "RESULT: GREEN"; exit 0; } || { echo "RESULT: RED ($fails failing)"; exit 1; }
