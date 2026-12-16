#!/bin/bash
# flow_sim.sh [PNG_DIR]
#
# The per track flow step FX (m8g-flow, M8 gap item 7): HOP (FX id 57, FX_TYPE_HOP), RMX (58, FX_TYPE_RMX) and INS (59, FX_TYPE_INS) on the real UI and
# sequencer code of this tree (ui_shot) on the Mac. Host only: no device, every scenario has its own SD card folder. Same MIDI log method as
# snap_fx_sim.sh: "midilog 1" prints every note sent to USB MIDI out, a step note N is sent as MIDI note N + 24 on MIDI instrument 48 (channel 1),
# 49 (channel 2) and 50 (channel 3). At the default tempo a step is 115.4 ms.
# The rules checked (core/source/mtSequencer_flow.inc):
#  HOP v  (v 1..128): after this step the track plays row v (1 based) of its next pass, the rows in between are skipped, the other tracks play on.
#  HOP 0: the track is quiet from the next step to the end of its pass (the loop of the pattern, a pattern change or Stop and Play).
#  RMX v: from the next step on every other track plays row v, a track too short for the row is left alone, it is not a new pass.
#  INS v: the note, instrument and velocity of the step also play on the track v places to the right, at the start of its step, only when that step
#         has no note of its own. On an empty step the sounding note of the track goes. Nothing past the last track.
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${BIN:-${UI_SHOT_BIN:-$BUILD/ui_shot}}"  # UI_SHOT_BIN or BIN (microtune_p3_imx_sim.sh PLUS|MINI): a prebuilt binary of this flavour, no make
PNG_DIR="${1:-}"
[ -n "$PNG_DIR" ] && mkdir -p "$PNG_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/flow_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}${PLAT:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

HOP=57; RMX=58; INS=59; CH=4; OFFFX=1

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/$1" "wait 500; $2" 2>"$WORK/$1.err"; }
onsch() { grep '^midi on' | awk -v c="$1" '$6 == c {printf "%s%s", (n++ ? " " : ""), $3}'; }
first() { cut -d' ' -f1-"$1"; }
# play from the top for MS ms, then stop
PLAY() { echo "audio 1; midilog 1; tap Play; wait $1; tap Play; wait 200; midilog 0"; }
# track T: a note on every step of an 8 step pattern, step S plays note 40 + S (MIDI 64 + S) on instrument I
FILL() { local t=$1 i=$2 s; for s in 0 1 2 3 4 5 6 7; do printf 'setstep %s %s %s %s 0 0 0 0; ' "$t" "$s" "$((40+s))" "$i"; done; }

# 1. no flow FX: the pattern plays as written, pass after pass
out=$(run plain "instr 48; patlen 8; $(FILL 0 48); $(PLAY 1100)")
expect "no flow FX: 64..71 then 64 again" "64 65 66 67 68 69 70 71 64 65" "$(onsch 1 <<<"$out" | first 10)"

# 2. HOP 6 on step 2: steps 0 1 2 then row 6 (step 5), 6, 7, and the next pass starts at row 1 again
out=$(run hop "instr 48; patlen 8; $(FILL 0 48); setstep 0 2 42 48 $HOP 6 0 0; $(PLAY 1300)")
expect "HOP 6 on step 2: 64 65 66 then 69 70 71 and 64 65 66 again" "64 65 66 69 70 71 64 65 66 69" "$(onsch 1 <<<"$out" | first 10)"
out=$(run hopback "instr 48; patlen 8; $(FILL 0 48); setstep 0 5 45 48 $HOP 3 0 0; $(PLAY 1100)")
expect "HOP 3 on step 5 (a jump back): 64..69 then 66 67 ..." "64 65 66 67 68 69 66 67 68 69" "$(onsch 1 <<<"$out" | first 10)"
out=$(run hopfar "instr 48; patlen 8; $(FILL 0 48); setstep 0 2 42 48 $HOP 100 0 0; $(PLAY 1100)")
expect "HOP past the end of the track (100): no jump" "64 65 66 67 68 69 70 71 64 65" "$(onsch 1 <<<"$out" | first 10)"
out=$(run hopfx "instr 48; patlen 8; setstep 0 0 40 48 0 0 0 0; setstep 0 1 41 48 $HOP 5 0 0; setstep 0 4 44 48 0 0 0 0; setstep 0 5 45 48 0 0 0 0; $(PLAY 1200)")
expect "HOP on a note step: its own note plays, then the row (4)" "64 65 68 69 64 65 68 69" "$(onsch 1 <<<"$out" | first 8)"
# the other track keeps its pattern while track 1 hops
out=$(run hoptr "instr 48; patlen 8; $(FILL 0 48); $(FILL 1 49); setstep 0 2 42 48 $HOP 6 0 0; $(PLAY 1300)")
expect "HOP on track 1 leaves track 2 alone (64 65 66 67 68 69 70 71 64 65)" "64 65 66 67 68 69 70 71 64 65" "$(onsch 2 <<<"$out" | first 10)"

# 3. HOP 0 stops the track for the rest of the pass, the next pass plays again
out=$(run hopstop "instr 48; patlen 8; $(FILL 0 48); setstep 0 3 43 48 $HOP 0 0 0; $(PLAY 1800)")
expect "HOP 0 on step 3: 64 65 66 67, quiet to the end of the pass, then 64 65 66 67 again" "64 65 66 67 64 65 66 67" "$(onsch 1 <<<"$out" | first 8)"
out=$(run hopstop2 "instr 48; patlen 8; $(FILL 0 48); setstep 0 3 43 48 $HOP 0 0 0; audio 1; midilog 1; tap Play; wait 700; tap Play; wait 200; tap Play; wait 400; tap Play; wait 200; midilog 0")
expect "HOP 0: Stop and Play start the track again (take 1 and take 2 both begin 64 65 66 67)" "64 65 66 67 64 65 66" "$(onsch 1 <<<"$out" | first 7)"

# 4. RMX 1 on track 2 step 2: track 1 plays rows 1 2 3, back to row 1 after step 2 of track 2, then on 4 5 and 6 7 8 until the next RMX
out=$(run rmx "instr 48; patlen 8; $(FILL 0 48); setstep 1 2 0 0 $RMX 1 0 0; $(PLAY 1500)")
expect "RMX 1 on track 2: track 1 plays 64 65 66, back to 64, runs on, again at the next RMX" "64 65 66 64 65 66 67 68 69 70 71 64" "$(onsch 1 <<<"$out" | first 12)"
out=$(run rmxself "instr 48; patlen 8; $(FILL 0 48); setstep 0 2 42 48 $RMX 6 0 0; $(PLAY 1100)")
expect "RMX on track 1 does not move track 1 itself" "64 65 66 67 68 69 70 71 64 65" "$(onsch 1 <<<"$out" | first 10)"
out=$(run rmxshort "instr 48; patlen 8; $(FILL 0 48); tracklen 0 4; setstep 1 1 0 0 $RMX 7 0 0; $(PLAY 900)")
expect "RMX 7 on a track of 4 steps: the short track is left alone (64 65 66 67 64 ...)" "64 65 66 67 64 65 66 67" "$(onsch 1 <<<"$out" | first 8)"
out=$(run rmxall "instr 48; patlen 8; $(FILL 0 48); $(FILL 2 50); setstep 1 2 0 0 $RMX 4 0 0; $(PLAY 700)")
expect "RMX 4 on track 2: tracks 1 and 3 both play row 4 after step 2 (67 after 66)" "64 65 66 67 68|64 65 66 67 68" "$(onsch 1 <<<"$out" | first 5)|$(onsch 3 <<<"$out" | first 5)"

# 5. INS: the note of the step also plays on the next track when its step is empty
out=$(run ins "instr 48; patlen 8; setstep 0 1 41 48 $INS 1 0 0; $(PLAY 1100)")
expect "INS 1 (instrument 48 on an empty step of track 2): the note plays twice on channel 1" "65 65 65" "$(onsch 1 <<<"$out" | first 3)"
out=$(run insown "instr 48; patlen 8; setstep 0 1 41 48 $INS 1 0 0; setstep 1 1 50 49 0 0 0 0; $(PLAY 600)")
expect "INS 1 with a note on the next track: only its own note (ch 2 74), none extra on ch 1" "65|74" "$(onsch 1 <<<"$out" | first 3)|$(onsch 2 <<<"$out" | first 3)"
out=$(run ins2 "instr 48; patlen 8; setstep 0 1 41 49 $INS 2 0 0; $(PLAY 600)")
expect "INS 2: two tracks to the right, the instrument of the step (channel 2 twice)" "65 65" "$(onsch 2 <<<"$out" | first 3)"
out=$(run inslast "instr 48; patlen 8; setstep 15 1 41 48 $INS 1 0 0; $(PLAY 600)")
expect "INS on the last track: nothing beyond it (one note)" "65" "$(onsch 1 <<<"$out" | first 3)"
out=$(run insfar "instr 48; patlen 8; setstep 14 1 41 48 $INS 5 0 0; $(PLAY 600)")
expect "INS 5 from track 15: past the last track, ignored (one note)" "65" "$(onsch 1 <<<"$out" | first 3)"
out=$(run insempty "instr 48; patlen 8; setstep 0 0 40 48 0 0 0 0; setstep 0 1 -1 0 $INS 1 0 0; $(PLAY 400)")
expect "INS on a step with no note: the sounding note (64) goes to the next track as well" "64 64" "$(onsch 1 <<<"$out" | first 3)"
out=$(run insnone "instr 48; patlen 8; setstep 0 1 -1 0 $INS 1 0 0; $(PLAY 600)")
expect "INS with nothing sounding: no note at all" "" "$(onsch 1 <<<"$out" | first 3)"

# 6. a note off step on the target is its own step: INS does not replace it
out=$(run insoff "instr 48; patlen 8; setstep 0 1 41 48 $INS 1 0 0; setstep 1 1 -2 49 0 0 0 0; $(PLAY 400)")
expect "INS onto a step with its own (off) entry: one note on channel 1" "65" "$(onsch 1 <<<"$out" | first 3)"

# 7. the FX list: names, value cells and the id of each FX
out=$(run grid "instr 48; setstep 0 0 40 48 $HOP 0 $HOP 6; setstep 0 1 40 48 $RMX 4 $INS 2; grid 0 0; grid 0 1")
echo "$out" | grep '^grid'
expect "grid cells of HOP 0, HOP 6, RMX 4, INS 2 (letters 3 3 4 1)" "grid 0 0 fx0 [3stp] fx1 [3  6]|grid 0 1 fx0 [4  4] fx1 [1+2]" "$(grep '^grid' <<<"$out" | sed 's/ \+/ /g;s/\[\(.\) /[\1 /' | paste -sd'|' -)"

printf '\n%d checks, %d failing\n' "$checks" "$fails"
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
