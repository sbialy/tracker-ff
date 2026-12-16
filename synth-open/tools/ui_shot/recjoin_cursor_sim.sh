#!/bin/bash
# recjoin_cursor_sim.sh
#
# The live record join with SEVERAL armed tracks. USER DECISION 2026-12-07 (sbialy/tracker-ff#4, the cause of the 2.0 multi-track
# live recording regression) REVERSES the 2026-11-12 rule "the cursor track records alone, a note that cannot join is never given to another armed
# track": with several armed tracks the stock spread is the base and record join is an OVERLAY.
#
# The rule (mtSequencer.cpp handleNoteOn / handleNoteOff, mtSequencer_chord.cpp recJoinTry):
#   - exactly one track armed (any cursor)            old single-armed path: the note goes onto it, a note that cannot join is dropped (stock)
#   - several armed                                   every note goes to the next armed, empty, free track from the cursor track (the 1.x spread).
#                                                     A note within the join window of the group's first (still held) note JOINS the group's step
#                                                     (chord in the MIDI Chord FX) only when the held notes form an EXACT chord (chordExact: no note added,
#                                                     dropped or moved). A note that does not join stays where the spread put it (or is dropped with one
#                                                     armed track) and WAITS: the note that completes an exact chord pulls those members back into the
#                                                     group's step and clears their own steps (a triad played note by note joins)
#   - sample instruments, drum kits, Instr pads       never join: the stock spread
# Everything is armed with the keys of the device run (Shift + Rec, F1..F8 on both track pages), never with the "arm" shortcut.
#
# Sections:  R exact chords on the cursor track   N cursor track not armed   S one armed = several armed for a chord   T notes that do not join spread   P Instr pads
#            X no approximate chord, a note nobody played is never written   W a triad played note by note   C a roll across a step boundary   1 one armed track keeps the stock drop
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)". SAN=address,undefined: the sanitizer build.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"  # UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests)
WORK="$(mktemp -d "${TMPDIR:-/tmp}/recjoin_cursor_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() {   # run NAME "script": the lines the script prints (ONLY=letters: only the scenarios whose name starts with one of them, the mutant runs)
    if [ -n "${ONLY:-}" ]; then case "$1" in [$ONLY]*) ;; *) return;; esac; fi
    local sd="$WORK/$1"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $2" 2>"$WORK/$1.err" | grep -E '^(step|armed|cursor) '
}
# the written steps as "track:step=note[/fx]" (tracks 1 based, steps hex), empty steps left out
cells() { grep '^step' | grep -v 'note -1 instr 0 fx0 0:0 fx1 0:0' | awk '{printf "%s%d:%x=%s%s", (n++ ? " " : ""), $2 + 1, $3, $5, ($9 != "0:0" ? "/" $9 : "")} END {print ""}'; }
STEPS=""; for t in $(seq 0 15); do for i in $(seq 0 40); do STEPS="$STEPS step $t $i;"; done; done

# the device run: Pattern, cursor on track 3 (index 2), instrument 63 (MIDI 16) with Instr + encoder
GO="audio 1; tap Pattern; wait 1200; tap Right 2; wait 1200"
INST="hold Instr; wait 300; enc 64; wait 300; unhold Instr; wait 400"
CURSOR="$GO; $INST"          # MIDI instrument on the cursor
CURSOR_S="$GO"               # the default (sample) instrument
# Shift + Rec arming UI, then F keys toggle the tracks of the cursor's page (fPatternEdit.cpp:1451). Every track starts armed.
fkeys() { local k out="hold Shift; tap Rec; wait 400;"; for k in "$@"; do out="$out tap F$k; wait 200;"; done; printf '%s unhold Shift; wait 500' "$out"; }
PAGE_NEXT="tap Right 6; wait 300"; PAGE_PREV="tap Left 6; wait 300"
ARM_DEV="$(fkeys 1 2 4 5 6 7 8)"                                   # track 3 + the 8 MIDI tracks stay armed (the device run)
ARM_MIDI_OFF="$PAGE_NEXT; $(fkeys 1 2 3 4 5 6 7 8); $PAGE_PREV"    # the MIDI page disarmed
ARM_3_ONLY="$ARM_DEV; $ARM_MIDI_OFF"                               # track 3 alone
ARM_3_OFF="$(fkeys 3)"                                             # 15 armed, the cursor track not
ARM_5_ONLY="$(fkeys 1 2 3 4 6 7 8); $ARM_MIDI_OFF"                 # only track 5 armed, cursor on 3
START="tap Play; wait 200; hold Rec; tap Play; unhold Rec; wait 100"
STOP="wait 300; tap Play; wait 300"

midiseq() {   # "+60@0 -60@123 ...": the events at those ms (5 ms grid of the simulator loop) as midion / midioff with the loop run between
    local out="" w i
    local -a ev=($1)
    for ((i = 0; i < ${#ev[@]}; i++)); do
        local e="${ev[$i]}" next
        local note="${e:1}"; note="${note%@*}"
        if [ $((i + 1)) -lt ${#ev[@]} ]; then next="${ev[$((i + 1))]#*@}"; w=$(( (next - ${e#*@} + 2) / 5 * 5 )); else w=0; fi
        if [ "${e:0:1}" = "+" ]; then out="$out midion $note 100 $w;"; else out="$out midioff $note 100 $w;"; fi
    done
    printf '%s' "$out"
}
PADS="padon 12 5; padon 16 5; padon 19 300; padoff 12 5; padoff 16 5; padoff 19 150"          # C E G, 6 ms apart, C released first
OLDJ1="+72@0 +76@79 +79@153 -72@565 -76@591 -79@612"                                          # old midisend gaps (79 and 74 ms)
TSJ1="+72@0 +76@18 +79@36 -72@346 -76@351 -79@356"                                              # midisend_ts gaps
# scen NAME HEAD ARMING MOVE INPUT: the written cells of one run
scen() { run "$1" "$2; $3; $4; $START; $5; $STOP; $STEPS" | cells; }

# ---- R. an exact chord, several armed, the cursor track armed: the group's step is on the cursor track
echo "-- R: cursor track armed, several armed"
expect "R1 arming check: all 16 armed by default, F keys only toggle their page" "armed 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1" "$(run r1 "$CURSOR; armed" | sed -n 1p)"
expect "R2 pads, all 16 armed, cursor on 3: one step C with maj" "3:5=60/14:5 3:7=-4" "$(scen r2 "$CURSOR" "" "" "$PADS")"
expect "R3 pads, device arming (3 + MIDI page), cursor on 3: one step C with maj" "3:5=60/14:5 3:7=-4" "$(scen r3 "$CURSOR" "$ARM_DEV" "" "$PADS")"
expect "R4 pads, all armed, cursor on MIDI track 9: joins there" "9:5=60/14:5 9:7=-4" "$(scen r4 "$CURSOR" "" "$PAGE_NEXT" "$PADS")"
expect "R5 pads, sample page F keys only (MIDI page armed), cursor on 9: joins there" "9:5=60/14:5 9:7=-4" "$(scen r5 "$CURSOR" "$ARM_DEV" "$PAGE_NEXT" "$PADS")"
expect "R6 pads, all armed, cursor on MIDI track 12 (Right 9): joins there" "12:5=60/14:5 12:7=-4" "$(scen r6 "$CURSOR" "" "tap Right 9; wait 300" "$PADS")"
expect "R7 MIDI timestamped gaps, all armed, cursor on 3: maj" "3:5=48/14:5 3:8=-4" "$(scen r7 "$CURSOR" "" "" "$(midiseq "$TSJ1")")"
expect "R8 MIDI old gaps (79 and 74 ms), device arming, cursor on 3: maj, OFF 5 steps later" "3:5=48/14:5 3:a=-4" "$(scen r8 "$CURSOR" "$ARM_DEV" "" "$(midiseq "$OLDJ1")")"
expect "R9 MIDI timestamped gaps, all armed, cursor on 9: maj on the MIDI track" "9:5=48/14:5 9:8=-4" "$(scen r9 "$CURSOR" "" "$PAGE_NEXT" "$(midiseq "$TSJ1")")"
expect "R10 MIDI, first note released at 100 ms, last at 500 ms: the OFF waits for the last release (step 9)" "3:5=48/14:5 3:9=-4" "$(scen r10 "$CURSOR" "" "" "$(midiseq "+72@0 +76@18 +79@36 -72@100 -76@300 -79@500")")"

# ---- N. cursor track not armed: the first note takes the next armed free track, the chord joins there
echo "-- N: cursor track not armed"
expect "N1 pads, cursor on 3 disarmed, 15 armed: the group starts on the next armed track 4 and the exact chord joins there" "4:5=60/14:5 4:7=-4" "$(scen n1 "$CURSOR" "$ARM_3_OFF" "" "$PADS")"
expect "N2 MIDI, cursor on 3 disarmed, 15 armed: maj on track 4" "4:5=48/14:5 4:8=-4" "$(scen n2 "$CURSOR" "$ARM_3_OFF" "" "$(midiseq "$TSJ1")")"
expect "N3 pads, cursor on 3 (not armed), track 5 the only armed: old single-armed rule, joins on 5" "5:5=60/14:5 5:7=-4" "$(scen n3 "$CURSOR" "$ARM_5_ONLY" "" "$PADS")"
expect "N4 pads, cursor on 3 not armed, MIDI page armed: maj joins on the first MIDI track" "9:5=60/14:5 9:7=-4" "$(scen n4 "$CURSOR" "$(fkeys 1 2 3 4 5 6 7 8)" "" "$PADS")"
expect "N5 Config > Record join Off, cursor on 3 disarmed: no join, the notes spread over the armed tracks (stock)" "4:5=60 4:7=-4 5:5=64 5:7=-4 6:5=67 6:7=-4" "$(scen n5 "recjoin 0; $CURSOR" "$ARM_3_OFF" "" "$PADS")"
expect "N6 Config > Record join Off, cursor on 3 armed: the same spread from track 3" "3:5=60 3:7=-4 4:5=64 4:7=-4 5:5=67 5:7=-4" "$(scen n6 "recjoin 0; $CURSOR" "" "" "$PADS")"
expect "N7 Config > Record join Off, MIDI timestamped gaps: spread" "3:5=48 3:8=-4 4:5=52 4:8=-4 5:5=55 5:8=-4" "$(scen n7 "recjoin 0; $CURSOR" "" "" "$(midiseq "$TSJ1")")"
expect "N8 Config > Record join Off, ONE armed track: the old single-armed drop (no chord, no spread)" "5:5=60 5:7=-4" "$(scen n8 "recjoin 0; $CURSOR" "$ARM_5_ONLY" "" "$PADS")"

# ---- S. an exact chord gives the same grid with one or several armed tracks (the cursor track is the group's track)
echo "-- S: an exact chord: several armed = single armed"
for t in "pads|$PADS" "ts|$(midiseq "$TSJ1")" "old|$(midiseq "$OLDJ1")"; do
    name="${t%%|*}"; inp="${t#*|}"
    one=$(scen "s1$name" "$CURSOR" "$ARM_3_ONLY" "" "$inp")
    many=$(scen "s2$name" "$CURSOR" "" "" "$inp")
    expect "S $name: all armed on 3 = track 3 alone" "$one" "$many"
done
# two chords and a lone note after them, then the same again on the MIDI track (the lone note lands on the next free track with several armed)
SEQ="$PADS; padoff 19 300; padon 14 100; padoff 14 400; padon 12 5; padon 16 5; padon 19 300; padoff 19 5; padoff 16 5; padoff 12 150"
one=$(scen s3one "$CURSOR" "$ARM_3_ONLY" "" "$SEQ"); many=$(scen s3many "$CURSOR" "" "" "$SEQ")
expect "S seq: chord, lone note, chord: the same chord steps on track 3 with one or several armed" "$(echo "$one" | tr ' ' '\n' | grep '^3:' | tr '\n' ' ')" "$(echo "$many" | tr ' ' '\n' | grep '^3:' | tr '\n' ' ')"

# ---- T. notes that do not join are never dropped with several armed: the spread
echo "-- T: sample instruments and notes that are no exact chord spread"
expect "T1 sample instrument on the cursor track 3: no join, the three notes spread over tracks 3 4 5" "3:5=60 3:7=-4 4:5=64 4:7=-4 5:5=67 5:7=-4" "$(scen t1 "$CURSOR_S" "" "" "$PADS")"
expect "T2 two notes that are no chord (pad 12 and pad 24, an octave apart): two tracks" "3:5=60 3:7=-4 4:5=48 4:7=-4" "$(scen t2 "$CURSOR" "" "" "padon 12 5; padon 24 300; padoff 12 5; padoff 24 150")"
expect "T3 one lone note, all armed: written on the cursor track as before" "3:5=60 3:7=-4" "$(scen t3 "$CURSOR" "" "" "padon 12 300; padoff 12 150")"
T4="padon 12 5; padon 16 5; padon 19 5; padon 23 300; padoff 12 5; padoff 16 5; padoff 19 5; padoff 23 150"
one=$(scen t4one "$CURSOR" "$ARM_3_ONLY" "" "$T4"); many=$(scen t4many "$CURSOR" "" "" "$T4")
expect "T4 four pads (C E G B = an exact maj7): all armed = track 3 alone" "$one" "$many"
LATE="padon 12 5; padon 16 300; padoff 12 5; padoff 16 150"
expect "T5 second note after the join window, first still held: it takes the next track (nothing is dropped)" "3:5=60 3:7=-4 4:5=64 4:7=-4" "$(scen t5many "$CURSOR" "" "" "$LATE")"
expect "T6 MIDI chord on a sample instrument cursor track 3: the three notes spread" "3:5=48 3:8=-4 4:5=52 4:8=-4 5:5=55 5:8=-4" "$(scen t6 "$CURSOR_S" "" "" "$(midiseq "$TSJ1")")"
# the cursor track step is taken (a step of 50 on every step of track 3): the group starts on track 4, the chord joins there
FULL3=""; for i in $(seq 0 40); do FULL3="$FULL3 setstep 2 $i 50 63 0 0 0 0;"; done
ref=$(run t7ref "$CURSOR; $FULL3 $START; $STOP; $STEPS" | cells)
expect "T7 cursor track 3 has every step taken: the chord is written on the next free track 4" "$ref 4:5=60/14:5 4:7=-4" "$(run t7 "$CURSOR; $FULL3 $START; $PADS; $STOP; $STEPS" | cells)"

# ---- X. record join never writes a note the player did not play (exact chords only)
echo "-- X: no approximate chord"
expect "X1 pads 60 + 62 on a MIDI instrument (the approximate matcher wrote 60 62 67): two tracks, no chord FX, no 67" "3:5=60 3:7=-4 4:5=62 4:7=-4" "$(scen x1 "$CURSOR" "" "" "padon 12 10; padon 14 300; padoff 12 5; padoff 14 150")"
expect "X2 pads 60 + 69: two tracks" "3:5=60 3:7=-4 4:5=69 4:7=-4" "$(scen x2 "$CURSOR" "" "" "padon 12 10; padon 21 300; padoff 12 5; padoff 21 150")"
expect "X3 ONE armed track, 60 + 62: the second note is dropped (stock), no chord, no 67" "5:5=60 5:7=-4" "$(scen x3 "$CURSOR" "$ARM_5_ONLY" "" "padon 12 10; padon 14 300; padoff 12 5; padoff 14 150")"

# ---- W. a triad played note by note: C + E is no table entry, E spreads first and G pulls it back into the group's step
echo "-- W: note by note"
WIN="padon 12 50; padon 16 50; padon 19 300; padoff 12 5; padoff 16 5; padoff 19 150"
expect "W1 C E G 50 ms apart, all armed: one step with maj on track 3, E's own step on track 4 is cleared" "3:5=60/14:5 3:8=-4" "$(scen w1 "$CURSOR" "" "" "$WIN")"
expect "W2 the same with ONE armed track (E was dropped, G pulls it into the chord)" "3:5=60/14:5 3:8=-4" "$(scen w2 "$CURSOR" "$ARM_3_ONLY" "" "$WIN")"
expect "W3 the same on a sample instrument: no join, three tracks" "3:5=60 3:8=-4 4:5=64 4:8=-4 5:6=67 5:8=-4" "$(scen w3 "$CURSOR_S" "" "" "$WIN")"
expect "W4 C E 50 ms apart (never an exact chord), then G after the window: E stays on track 4, G on 5" "3:5=60 3:9=-4 4:5=64 4:a=-4 5:7=67 5:a=-4" "$(scen w4 "$CURSOR" "" "" "padon 12 50; padon 16 200; padon 19 300; padoff 12 5; padoff 16 5; padoff 19 150")"

# ---- C. a rolled triad crosses a step boundary: the notes of one chord land on two steps (the 2.0.0 fix ce51ac5c, 163d456a on 2.1). The step
# boundary of this scenario falls between 80 and 100 ms after the start of the input (probe: the first note lands on step 5 up to a lead-in of 80 ms,
# on step 6 from 100 ms), so lead-ins of 20 ms (C E on step 5, G on 6) and 60 ms (C on 5, E and G on 6) put the boundary inside the roll. The
# note that landed on the next step waits as a pending note of the group and the note that completes the chord pulls it back: one step on the
# FIRST note's step with maj, the next step is empty again, OFF after the last release. C2 and C4 go RED without the fix (E stays alone on 3:6),
# C1 and C3 are guards (they pass without it)
echo "-- C: a roll across a step boundary"
ROLL="padon 12 40; padon 16 40; padon 19 300; padoff 12 5; padoff 16 5; padoff 19 150"
expect "C1 C E G 40 ms apart, G lands on the next step, ONE armed track: one maj step on 3:5, nothing on step 6" "3:5=60/14:5 3:8=-4" "$(scen c1 "$CURSOR" "$ARM_3_ONLY" "" "wait 20; $ROLL")"
expect "C2 the same, E and G land on the next step, ONE armed track: one maj step on 3:5, E's step 6 is empty again" "3:5=60/14:5 3:9=-4" "$(scen c2 "$CURSOR" "$ARM_3_ONLY" "" "wait 60; $ROLL")"
expect "C3 the same with all 16 armed (E waits on its own track in the spread, G pulls it back): the same one step, no stray notes" "3:5=60/14:5 3:9=-4" "$(scen c3 "$CURSOR" "" "" "wait 60; $ROLL")"
expect "C4 the roll over the boundary as MIDI (timestamped gaps 18 ms, lead-in 80 ms so G lands after it): one maj step" "3:5=48/14:5 3:8=-4" "$(scen c4 "$CURSOR" "$ARM_3_ONLY" "" "wait 80; $(midiseq "$TSJ1")")"

# ---- Q. Replace recording (Config > Recording mode) with several armed tracks stays on the track under the cursor (groove_sim R6b), the spread only overdubs the others
echo "-- Q: Replace recording with several armed tracks"
FULL4=""; for i in $(seq 0 40); do FULL4="$FULL4 setstep 3 $i 50 63 0 0 0 0;"; done
left4=$(run q1 "$CURSOR; recmode 1; $FULL4 $START; wait 800; $STOP; $STEPS" | cells | tr ' ' '\n' | grep -c '^4:[0-9a-f]*=50')
expect "Q1 Replace, all armed, cursor on 3: the filled track 4 keeps all 41 steps (only the cursor track is erased)" "41" "$left4"

# ---- P. Instr pads record instruments, they keep the stock spread (a different instrument per pad on the next armed track)
echo "-- P: Instr pads"
INSTR_PADS="tap Instr; wait 300"
expect "P1 Instr pads, all armed: stock, one instrument per track from the cursor, no join" "3:5=60 4:5=60 5:5=60" "$(scen p1 "$GO" "" "$INSTR_PADS" "padon 3 5; padon 4 5; padon 5 300; padoff 3 5; padoff 4 5; padoff 5 150")"

if [ -n "$SAN" ]; then   # the sanitizers print to stderr, which every run kept. Known and not ours: stock UBSan nan to short in mtWavetableEnvelopes.cpp:206
    bad=$(cat "$WORK"/*.err 2>/dev/null | grep -E 'runtime error|Sanitizer' | grep -vc 'mtWavetableEnvelopes.cpp:206')
    expect "new sanitizer reports in the $SAN runs (the stock mtWavetableEnvelopes.cpp:206 one is left out)" "0" "$bad"
fi

echo
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
