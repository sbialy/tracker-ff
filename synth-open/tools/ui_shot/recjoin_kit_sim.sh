#!/bin/bash
# recjoin_kit_sim.sh
#
# Record join on drum kits and the Config > Record join row (sbialy/tracker-ff#4, user decision 2026-12-07). PERC and T-Type pick the DRUM by note number,
# so the record join of 2.0.0 RC 2 (a chord of the notes played together in one step) wrote a drum nobody played (kick 60 + snare 62 = idx 1 with the fifth 67) or drops
# the second pad (60 + 69 has no chord). With several armed tracks and the cursor track armed the join used to run on a kit too.
#
# The rule (mtSequencer.cpp handleNoteOn, mtSequencer_chord.cpp recJoinKitInstrument / recJoinInstrumentOk):
#   - Record join On and the recorded instrument is a synth part on PERC or T-Type   no join: the pads take the stock spread, each note goes to the next
#                                                                                    armed free track from the cursor track, no chord FX, no extra note
#   - Record join On, a pitched synth engine (ACD)                                   an EXACT chord joins the cursor track (maj in the MIDI Chord FX), any other
#                                                                                    pair spreads (the approximate match that added a note is gone)
#   - Record join Off ("recjoin 0" is the row)                                       the stock spread for every instrument, a pitched one too
# The engine of the part is set with "poke ptype PART STORED" (PERC 4, T-Type 13: STORED in synth-open/engine_list.h, 0x85 is only its type id), the sequencer reads the stored number. Everything armed (the default),
# cursor on track 3. Notes 10 ms apart (pads 12 14 = 60 62 kick and snare, 12 21 = 60 69 a pair the matcher refuses, 12 16 19 = C E G).
# Sections: K kits On   P pitched engine On (the join as before)   O row Off   M mutant (RJK_MUTANT=1: the kit rows see a pitched engine instead, so they must be RED, run_tests asserts it)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)". SAN=address,undefined: the sanitizer build.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"  # UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests)
WORK="$(mktemp -d "${TMPDIR:-/tmp}/recjoin_kit_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/$1" "wait 500; $2" 2>"$WORK/$1.err" | grep -E '^(step|armed|cursor) '; }
# the written steps as "track:step=note[/fx0]" (tracks 1 based, steps hex), empty steps left out
cells() { grep '^step' | grep -v 'note -1 instr 0 fx0 0:0 fx1 0:0' | awk '{printf "%s%d:%x=%s%s", (n++ ? " " : ""), $2 + 1, $3, $5, ($9 != "0:0" ? "/" $9 : "")} END {print ""}'; }
STEPS=""; for t in $(seq 0 15); do for i in $(seq 0 40); do STEPS="$STEPS step $t $i;"; done; done

GO="audio 1; tap Pattern; wait 1200; tap Right 2; wait 1200"   # cursor on track 3
START="tap Play; wait 200; hold Rec; tap Play; unhold Rec; wait 100"
STOP="wait 300; tap Play; wait 300"
# scen NAME PART_STORED ROW "pad script": the written cells of one run (the synth part 1 is instrument 64)
scen() { local st=$2; [ "${RJK_MUTANT:-}" = 1 ] && st=0   # mutant: the engine of the part is a pitched one, i.e. what the RC 2 code saw on a kit
    run "$1" "$GO; poke ptype 0 $st; recjoin $3; instr 64; $START; $4; $STOP; $STEPS" | cells; }
PAIR_KS="padon 12 10; padon 14 300; padoff 12 5; padoff 14 150"    # kick 60 + snare 62: the matcher takes it (idx 1) and plays 60 62 67
PAIR_NO="padon 12 10; padon 21 300; padoff 12 5; padoff 21 150"    # 60 + 69: no chord, the second pad was dropped
TRIAD="padon 12 10; padon 16 10; padon 19 300; padoff 12 5; padoff 16 5; padoff 19 150"
PERC=4; TTYPE=13; ACD=0

echo "-- K: drum kits, Record join On: the stock spread"
for k in "PERC $PERC" "TTYPE $TTYPE"; do
    n="${k% *}"; s="${k#* }"
    expect "K $n kick + snare: two tracks, no chord FX, no extra note" "3:5=60 3:7=-4 4:5=62 4:7=-4" "$(scen k1$n $s 1 "$PAIR_KS")"
    expect "K $n 60 + 69 (the matcher refuses): two tracks, nothing dropped" "3:5=60 3:7=-4 4:5=69 4:7=-4" "$(scen k2$n $s 1 "$PAIR_NO")"
    expect "K $n C E G: three tracks, no chord FX" "3:5=60 3:7=-4 4:5=64 4:8=-4 5:5=67 5:8=-4" "$(scen k3$n $s 1 "$TRIAD")"
done

echo "-- P: a pitched engine (ACD), Record join On: the chord joins as before"
expect "P ACD C E G: one step on the cursor track with maj" "3:5=60/14:5 3:8=-4" "$(scen p1 $ACD 1 "$TRIAD")"
expect "P ACD kick + snare pads (60 + 62): not an exact chord, two tracks and no invented 67" "3:5=60 3:7=-4 4:5=62 4:7=-4" "$(scen p2 $ACD 1 "$PAIR_KS")"
expect "P ACD 60 + 69: no chord, two tracks, nothing dropped" "3:5=60 3:7=-4 4:5=69 4:7=-4" "$(scen p3 $ACD 1 "$PAIR_NO")"

echo "-- O: Record join Off: the stock spread for every instrument"
expect "O ACD C E G: three tracks, no chord FX" "3:5=60 3:7=-4 4:5=64 4:8=-4 5:5=67 5:8=-4" "$(scen o1 $ACD 0 "$TRIAD")"
expect "O ACD 60 + 69: two tracks" "3:5=60 3:7=-4 4:5=69 4:7=-4" "$(scen o2 $ACD 0 "$PAIR_NO")"
expect "O PERC kick + snare: two tracks" "3:5=60 3:7=-4 4:5=62 4:7=-4" "$(scen o3 $PERC 0 "$PAIR_KS")"

if [ -n "$SAN" ]; then
    bad=$(cat "$WORK"/*.err 2>/dev/null | grep -E 'runtime error|Sanitizer' | grep -vc 'mtWavetableEnvelopes.cpp:206')
    expect "new sanitizer reports in the $SAN runs (the stock mtWavetableEnvelopes.cpp:206 one is left out)" "0" "$bad"
fi

echo
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
