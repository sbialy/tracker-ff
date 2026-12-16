#!/bin/bash
# learn_sim.sh
#
# MIDI learn (core/source/midiLearn.h, Project Settings > MIDI learn, project.mtff learn.map) on the real UI, CC handlers and project file code of this
# tree (ui_shot) on the Mac. Host only: no device, no audio, every scenario has its own SD card folder. A mapping takes the CC that arrives, scales
# it into a range and hands it to the fixed CC map of the mixer, so the mixer volumes are what the rows read. The rows are driven through their own
# actions (ui_shot "learn" command): Mapping, CC in, Target, Min, Max, Learn, Delete.
# Target indexes of midilearn::kTargetName: 0..7 Track 1..8 vol, 8 Delay vol, 9 Reverb vol, 10 Dry vol, 11 Line in vol, 12 Cutoff.
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)". UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/learn_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$BIN" ] || { echo "learn_sim.sh: build first (make -C synth-open/tools/ui_shot)" >&2; exit 2; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }

stage() {   # a card with the Workspace of a first power up
    local sd="$1"
    rm -rf "$sd"; mkdir -p "$sd"
    "$BIN" "$sd" "wait 100" >/dev/null 2>&1 || { echo "priming run failed"; exit 2; }
}
runs() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$1" "$2" 2>/dev/null | grep -v "^boot:"; }   # runs SD SCRIPT: the stdout lines
line() { sed -n "${2}p" <<<"$1"; }
CCIN="ccin 3 1"   # Config > MIDI > CC in: USB and DIN, channel 1

echo "### L1: no mapping: the fixed CC map answers as before (CC 71 moves Track 1 vol), and a save writes no learn line"
sd="$WORK/l1"; stage "$sd"
out=$(runs "$sd" "$CCIN; learn vols; midicc 1 71 127; learn vols; midicc 1 71 0; learn vols; learn list; poke projsave; wait 300")
v0=$(line "$out" 1 | cut -d' ' -f3)
expect "L1 CC 71 at 127 sets Track 1 vol to 100" "learn vols 100" "$(line "$out" 2 | cut -d' ' -f1-3)"
expect "L1 CC 71 at 0 sets it to 0" "learn vols 0" "$(line "$out" 3 | cut -d' ' -f1-3)"
expect "L1 the list is empty" "learn n=0 rows" "$(line "$out" 4 | cut -d' ' -f1-3)"
expect "L1 no learn line in the Workspace project.mtff (a project that never used it has the file it had)" "0" "$(grep -c '^learn' "$sd/Workspace/project.mtff" 2>/dev/null)"

echo "### L2: a mapping with a range: CC 23 -> Track 3 vol 20..100, and a reversed one: CC 24 -> Track 4 vol 100..20"
sd="$WORK/l2"; stage "$sd"
out=$(runs "$sd" "$CCIN; learn set 0 23 2 20 100; learn set 1 24 3 100 20; learn list; midicc 1 23 127; learn vols; midicc 1 23 0; learn vols; midicc 1 24 127; learn vols; midicc 1 24 0; learn vols")
expect "L2 the list holds both, as CC > the fixed CC of the target [min..max]" "learn n=2 23>73[20..100] 24>74[100..20]" "$(line "$out" 1 | cut -d' ' -f1-4)"
t3() { line "$out" "$1" | cut -d' ' -f5; }
t4() { line "$out" "$1" | cut -d' ' -f6; }
expect "L2 CC 23 at 127: Track 3 vol 100 of 100 (the target gets the max, the mixer takes it as 0..127 of 100 %: 100 * 100 / 127 = 78)" "78" "$(t3 2)"
expect "L2 CC 23 at 0: the min 20 -> 15" "15" "$(t3 3)"
expect "L2 CC 24 at 127 (reversed): the min 20 -> 15" "15" "$(t4 4)"
expect "L2 CC 24 at 0 (reversed): the max 100 -> 78" "78" "$(t4 5)"

echo "### L3: a CC with a mapping loses its fixed meaning: CC 71 mapped to Track 2 vol leaves Track 1 vol alone, CC 72 (not mapped) keeps its own"
sd="$WORK/l3"; stage "$sd"
out=$(runs "$sd" "$CCIN; learn vols; learn set 0 71 1 0 127; midicc 1 71 127; learn vols; midicc 1 72 127; learn vols")
expect "L3 Track 1 vol unchanged by the mapped CC 71" "$(line "$out" 1 | cut -d' ' -f3)" "$(line "$out" 2 | cut -d' ' -f3)"
expect "L3 CC 71 moved Track 2 vol to 100" "100" "$(line "$out" 2 | cut -d' ' -f4)"
expect "L3 CC 72 has no mapping and still moves Track 2 vol (fixed map)" "100" "$(line "$out" 3 | cut -d' ' -f4)"

echo "### L4: one CC, two targets, and Delete"
sd="$WORK/l4"; stage "$sd"
out=$(runs "$sd" "$CCIN; learn set 0 30 0 0 127; learn set 1 30 1 0 127; midicc 1 30 127; learn vols; learn del 0; learn list; midicc 1 30 0; learn vols")
expect "L4 CC 30 moved Track 1 and Track 2" "learn vols 100 100" "$(line "$out" 1 | cut -d' ' -f1-4)"
expect "L4 Delete removed the first, the second moved up" "learn n=1 30>72[0..127]" "$(line "$out" 2 | cut -d' ' -f1-3)"
expect "L4 CC 30 at 0 now moves only Track 2" "learn vols 100 0" "$(line "$out" 3 | cut -d' ' -f1-4)"

echo "### L5: the learn gesture: armed, the next CC is taken (and not delivered), it becomes CC in of the selected slot"
sd="$WORK/l5"; stage "$sd"
out=$(runs "$sd" "$CCIN; learn vols; learn set 0 23 0 0 127; learn arm 1; learn armed; midicc 1 71 77; learn armed; learn vols; learn takecap; learn list; midicc 1 40 127; learn vols; midicc 1 71 127; learn vols")
t1() { line "$out" "$1" | cut -d' ' -f3; }
expect "L5 armed" "learn armed 1 captured -1" "$(line "$out" 2)"
expect "L5 the CC arrived: taken, gesture ended" "learn armed 0 captured 71" "$(line "$out" 3)"
expect "L5 the taken CC 71 moved nothing (Track 1 vol is as it was)" "$(t1 1)" "$(t1 4)"
expect "L5 the page took it: a new mapping 71 with the target and range of the rows (Track 1 vol, 0..127)" "learn n=2 23>71[0..127] 71>71[0..127]" "$(line "$out" 5 | cut -d' ' -f1-4)"
expect "L5 CC 40 has no mapping and no fixed meaning: nothing moves" "$(t1 1)" "$(t1 6)"
expect "L5 CC 71 is now the mapping: Track 1 vol 100" "100" "$(t1 7)"

echo "### L6: the list is in project.mtff, comes back after a restart and acts"
sd="$WORK/l6"; stage "$sd"
runs "$sd" "learn set 0 23 2 20 100; learn set 1 24 11 100 20; poke projsave; wait 300" >/dev/null
expect "L6 the Workspace project.mtff holds the two lines in list order" "learn.map 23 73 20 100|learn.map 24 82 100 20" "$(grep '^learn' "$sd/Workspace/project.mtff" 2>/dev/null | paste -sd'|' -)"
out=$(runs "$sd" "$CCIN; learn list; midicc 1 23 127; learn vols")
expect "L6 after a restart the list is back" "learn n=2 23>73[20..100] 24>82[100..20]" "$(line "$out" 1 | cut -d' ' -f1-4)"
expect "L6 and acts: CC 23 at 127 moves Track 3 vol to 78" "78" "$(line "$out" 2 | cut -d' ' -f5)"

echo "### L7: older firmware: a project.mtff with learn.map lines and a build that does not own them keeps them (plug_mtff / midi_learn_test), and a file with bad lines loads what is good"
sd="$WORK/l7"; stage "$sd"
printf 'tffproj 1\nlearn.map 23 73 20 100\nlearn.map 999 1 2 3\nlearn.map 5 6\nlearn.map 24 74 0 127\nx.future 1\n' > "$sd/Workspace/project.mtff"
out=$(runs "$sd" "learn list; poke projsave; wait 300")
expect "L7 the good lines load, the bad ones are dropped" "learn n=2 23>73[20..100] 24>74[0..127]" "$(line "$out" 1 | cut -d' ' -f1-4)"
expect "L7 the save keeps the line it does not know" "1" "$(grep -c '^x.future 1' "$sd/Workspace/project.mtff")"

echo "### L8: 128 mappings fit, a 129th is refused, the file holds 128 lines"
sd="$WORK/l8"; stage "$sd"
cmds=""; for i in $(seq 0 129); do cmds="$cmds learn set $i $((i % 128)) 0 0 127;"; done
out=$(runs "$sd" "$cmds learn list; poke projsave; wait 300")
expect "L8 128 mappings" "learn n=128" "$(line "$out" 1 | cut -d' ' -f1-2)"
expect "L8 128 lines in the Workspace project.mtff" "128" "$(grep -c '^learn.map' "$sd/Workspace/project.mtff")"

case "$BIN" in
*mini*) echo "### L9: skipped on the Mini sim (no encoder: the Mini moves a list by taps, the rows above prove the same actions)" ;;
*)
echo "### L9: the rows on the real page (File > F7 > MIDI learn): CC in by the encoder makes a mapping, Target changes it, Mapping steps to a new one"
sd="$WORK/l9"; stage "$sd"
out=$(runs "$sd" "wait 500; tap File; wait 800; tap F7; wait 800; tap Down 30; tap Up 2; wait 300; tap F8; wait 400; learn list; tap Down; wait 200; tap F8; wait 300; enc 3; enc 2; wait 200; tap F8; wait 300; learn list; tap Down 2; tap F8; wait 300; enc 2; wait 100; tap F8; wait 300; learn list; tap Up 3; tap F8; wait 300; enc 1; tap F8; wait 300; learn list")
expect "L9 the page opens on an empty list" "learn n=0 rows slot=0 in=0 target=0 lo=0 hi=127" "$(line "$out" 1)"
expect "L9 CC in 5 on the new mapping makes it (Track 1 vol, 0..127)" "learn n=1 5>71[0..127] rows slot=0 in=5 target=0 lo=0 hi=127" "$(line "$out" 2)"
expect "L9 Target two steps down: Track 3 vol (73)" "learn n=1 5>73[0..127] rows slot=0 in=5 target=2 lo=0 hi=127" "$(line "$out" 3)"
expect "L9 Mapping one up: the new mapping, nothing made until CC in or Learn" "learn n=1 5>73[0..127] rows slot=1 in=5 target=2 lo=0 hi=127" "$(line "$out" 4)"
;;
esac

if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
