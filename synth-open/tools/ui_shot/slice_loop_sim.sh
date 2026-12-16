#!/bin/bash
# slice_loop_sim.sh
#
# Play Thru Loop for Slice and Beat Slice (FatRodzianko feat/slice-loop 6d40c54c): Play Thru is Off (0), On (1) or Loop (2, strInstrument::slicePlayThru,
# no format change, an older build reads 2 as On). Real player and sample memory code, plain ui_shot, host only. A 4 s sine in instrument 1, four slices,
# one pass of the pattern, the master blocks of two windows are counted ("audiostat lrdump", a block is 128 frames, sound = level above 300).
#   L1-L3  slice 2 (a middle slice): Off stops at slice 3, On and Loop play on. L4 the last slice, On: reaches the sample's end and stops
#   L5     the last slice, Loop: the whole sample loops past the end. The same for Beat Slice. Off and On are the code paths of the tip
#   L6     the last slice, Loop, a Reverse step FX at 1.5 s (after the wrap at 1.07 s, the position is in the sample's head, below the slice):
#          it plays back down to the sample's first frame through the second window (review 2.1 finding 15, the note used to end at the FX)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/slice_loop_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "slice_loop_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
# run NAME MODE THRU SEL: blocks with sound in the first window (0.1 to 0.8 s of the note) and the second (1.25 to 1.85 s) of one pass of the pattern (16 steps
# at 120 bpm = 2 s, the next pass plays the note again). Slices start at 0, 16000, 32000, 48000 of 65535 over a 4 s sample: slice 2 (index 1) starts at 0.98 s
# and slice 4 (index 3) at 2.93 s of the sample, so its note reaches the sample's end 1.07 s after it starts
run() {
    local sd="$WORK/$1"; rm -rf "$sd"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; sampletonehz 0 440 8000; playmode 0 $2; slicecfg 0 $3 $4; instr 0; audio 1; setstep 0 0 60 0 0 0 0 0; ${5:-}audiostat 1; tap Play; wait 1950; tap Play; audiostat 0; audiostat lrdump" \
        2>"$WORK/$1.err" >"$WORK/$1.raw"
    grep -E '^lr ' "$WORK/$1.raw" | awk '$4 > 300 {if (NR > 35 && NR < 280) a++; if (NR > 430 && NR < 640) b++} END {printf "%d %d\n", a, b}'
}
snd() { awk -v i="$2" '{print ($(i + 1) > 100) ? 1 : 0}' <<<"$1"; }
SLICE=4; BEAT=5
for m in $SLICE $BEAT; do
    n=slice; [ $m = $BEAT ] && n=beat
    off=$(run "$n-off" $m 0 1); on=$(run "$n-on" $m 1 1); lp=$(run "$n-loop" $m 2 1)
    lon=$(run "$n-lon" $m 1 3); llp=$(run "$n-lloop" $m 2 3)
    check "L1 $n slice 2 Off: sounds, then stops at slice 3 ($off)" "$([ "$(snd "$off" 0)" = 1 ] && [ "$(snd "$off" 1)" = 0 ] && echo ok || echo "$off")"
    # Beat Slice On is the tip's own behaviour (a beat slice note is as long as its beat), not asserted: Off and On are the code paths of the tip
    [ $m = $SLICE ] && check "L2 $n slice 2 On: plays on ($on)" "$([ "$(snd "$on" 0)" = 1 ] && [ "$(snd "$on" 1)" = 1 ] && echo ok || echo "$on")"
    check "L3 $n slice 2 Loop: plays on ($lp)" "$([ "$(snd "$lp" 0)" = 1 ] && [ "$(snd "$lp" 1)" = 1 ] && echo ok || echo "$lp")"
    check "L4 $n last slice On: reaches the end of the sample and stops ($lon)" "$([ "$(snd "$lon" 0)" = 1 ] && [ "$(snd "$lon" 1)" = 0 ] && echo ok || echo "$lon")"
    check "L5 $n last slice Loop: the whole sample loops past the end ($llp)" "$([ "$(snd "$llp" 0)" = 1 ] && [ "$(snd "$llp" 1)" = 1 ] && echo ok || echo "$llp")"
    lrv=$(run "$n-lrev" $m 2 3 "setstep 0 12 -1 0 26 1 -1 0; ")
    check "L6 $n last slice Loop, Reverse FX after the wrap: plays back to the sample's start ($lrv)" "$([ "$(snd "$lrv" 0)" = 1 ] && [ "$(snd "$lrv" 1)" = 1 ] && echo ok || echo "$lrv")"
done
errs=$(cat "$WORK"/*.err 2>/dev/null | grep -c "ERROR: AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report in any run" "$([ "$errs" = 0 ] && echo ok || echo "$errs reports")"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
