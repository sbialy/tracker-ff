#!/bin/bash
# screens_play_sim.sh   (UI_SHOT_BIN=path to a ui_shot, default build/ui-shot/ui_shot of this tree)
#
# Every firmware screen is opened twice, once with the sequencer stopped and once while a pattern plays, and each time every function key is
# pressed on it. A run passes when ui_shot exits 0 without a crash signal and writes the screen. The playing pass first checks that the sequencer
# really plays (a "parts" line says play 1) so the pass cannot go green by not playing.
#
# What it catches (both were found by a third-party desktop port that faults on a null read, the hardware reads address 0 and goes on):
#   - Sample Editor opened for the first time while a pattern plays: start() stops at the "This action will stop the pattern" popup before it chose
#     an effect, and update() read the effect that did not exist yet (cSampleEditor::update, fSampleEdit.cpp)
#   - Config rows without a description (Metronome and its neighbours): the description box is built without a text and refreshed hidden
#     (cTextBox::update, textBox.cpp, strlen of a null text). Each Config group is entered and its first rows walked, stopped and playing
# The host build faults on a null read like Linux does, so these two were dead code on the hardware only by luck.
#
# Output: one line per run, the last line is RESULT: GREEN or RESULT: RED (<n> failed). Exit code 0 only for GREEN. Host only.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
[ -x "$BIN" ] || { echo "screens_play_sim.sh: no ui_shot at $BIN" >&2; echo "RESULT: RED (no binary)"; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
TMP="$(mktemp -d "${TMPDIR:-/tmp}/screens-play.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
SCREENS="${SCREENS:-Params Performance File Config Master SampleLoad SamplePlay SampleEdit SampleRec Song Note Instr Vol Fx Pattern}"
FKEYS="F1 F2 F3 F4 F5 F6 F7 F8"
fails=0; runs=0; failed=""

one() {   # one MODE SCREEN | one MODE cfgN (the Config group N of the base list, entered, its rows walked)
    local mode="$1" scr="$2" tag="$1-$2" sd="$TMP/sd-$1-$2" script log rc play_ok=1
    mkdir -p "$sd"; log="$TMP/$tag.log"
    script="wait 800"
    [ "$mode" = play ] && script="$script; tap Play; wait 800; parts"
    local k n=1
    case "$scr" in
        cfg*) script="$script; tap Config; wait 900; tap Down ${scr#cfg}; wait 200; tap F8; wait 400; shot $TMP/$tag-0.png; tap F8; wait 400"
              for k in 1 2 3 4 5 6 7 8; do script="$script; tap Down; wait 150"; done
              script="$script; shot $TMP/$tag-8.png" ;;
        *)    script="$script; tap $scr; wait 900; shot $TMP/$tag-0.png"
              for k in $FKEYS; do script="$script; tap $k; wait 250; shot $TMP/$tag-$n.png"; n=$((n + 1)); done ;;
    esac
    timeout 120 "$BIN" "$sd" "$script" >"$log" 2>&1; rc=$?
    runs=$((runs + 1))
    if [ "$mode" = play ] && ! grep -q "^parts .* play 1 " "$log"; then play_ok=0; fi
    if [ $rc -eq 0 ] && [ "$play_ok" = 1 ] && [ -s "$TMP/$tag-0.png" ] && [ -s "$TMP/$tag-8.png" ] && ! grep -q "ui_shot: signal" "$log"; then
        echo "ok   $tag"
    else
        local why="exit $rc"; [ "$play_ok" = 1 ] || why="$why, the sequencer was not playing"
        grep -q "ui_shot: signal" "$log" && why="$why, $(grep -m1 'ui_shot: signal' "$log" | cut -c1-60)"
        echo "FAIL $tag ($why)"; fails=$((fails + 1)); failed="$failed $tag"
    fi
}

CFG_GROUPS="${CFG_GROUPS:-0 1 2 3 4 5 6 7 8 9}"
for mode in stop play; do
    for s in $SCREENS; do one "$mode" "$s"; done
    for g in $CFG_GROUPS; do one "$mode" "cfg$g"; done
done

if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($runs runs, every screen and Config group stopped and playing)"; exit 0; fi
echo "RESULT: RED ($fails of $runs failed:$failed)"; exit 1
