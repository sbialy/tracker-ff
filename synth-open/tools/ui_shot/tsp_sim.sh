#!/bin/bash
# tsp_sim.sh [PNG_DIR]
#
# Transpose (core/source/mtTranspose.h, M8 gap item 1) on the real sequencer, the real project.mtff codec and the real Parts player of this
# tree (ui_shot) on the Mac. Host only: no device. Track 1 plays MIDI instrument 48 (channel 1), track 2 instrument 49 (channel 2), the
# notes are read from the USB MIDI log ("midilog", the step note + 24 goes out, the default octave of a MIDI instrument).
#   1  no key: the notes as written
#   2  tsp.project 5 / -7 in project.mtff: every note moves, the file keeps the key, 0 and a value out of range write no key
#   3  the TSP step FX (id 55): sets the transpose of all tracks from its step, the next Play starts from the project value again
#   4  tsp.skip: an instrument in the ignore set keeps its notes, the other one moves
#   5  Parts: pat.tsp.N moves the track of the Part that plays, the Parts after it do not carry it, it adds to the project transpose,
#      the ignore set wins, and the line is written back by a save
#   6  bad lines: out of range, not hex, too short - nothing moves
# PNG_DIR: not used (no screen of its own). SAN=address,undefined: the sanitizer build (a report fails the run, except the stock
# mtWavetableEnvelopes.cpp:206). Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"  # UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests)
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tsp_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() {   # run NAME "script": the lines the checks read. The same NAME again is the same card (a restart of the unit)
    local sd="$WORK/$1"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $2" 2>>"$WORK/$1.err" | grep -E '^(midi on |proj|track\.|step |pat\.|tsp\.|parts )'
}
chan() { grep '^midi on' | grep " ch $1 " | awk '{print $3}' | paste -sd' ' -; }   # the notes of one MIDI channel, in order
PLAY='audio 1; midilog 1; tap Play; wait 1900; tap Play; wait 100'
PLAY2='audio 1; midilog 1; tap Play; wait 1900; tap Play; wait 300; tap Play; wait 1900; tap Play; wait 100'
NOTES1="setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 0 0 0 0; setstep 0 8 52 48 0 0 0 0; setstep 0 12 53 48 0 0 0 0"
NOTES2="setstep 1 0 60 49 0 0 0 0; setstep 1 8 62 49 0 0 0 0"
file() { printf 'put Workspace/project.mtff tffproj 1\\n%s\\n' "$1"; }   # a project.mtff the next start reads
keys() { grep -E '^(tsp\.|pat\.tsp\.)' | paste -sd'|' -; }

# 1. no key: as written (50 51 52 53 and 60 62, +24)
out=$(run none "$NOTES1; $NOTES2; $PLAY")
expect "no key: track 1 as written" "74 75 76 77" "$(chan 1 <<<"$out")"
expect "no key: track 2 as written" "84 86" "$(chan 2 <<<"$out")"

# 2. the project transpose
run p5 "$(file 'tsp.project 5')" >/dev/null
out=$(run p5 "$NOTES1; $NOTES2; $PLAY; dirty; wait 4000; cat Workspace/project.mtff")
expect "tsp.project 5: both tracks +5" "79 80 81 82|89 91" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
expect "tsp.project 5: the Workspace file keeps the key" "tsp.project 5" "$(keys <<<"$out")"
run m7 "$(file 'tsp.project -7')" >/dev/null
out=$(run m7 "$NOTES1; $PLAY; dirty; wait 4000; cat Workspace/project.mtff")
expect "tsp.project -7: -7" "67 68 69 70" "$(chan 1 <<<"$out")"
expect "tsp.project -7: the key keeps its sign" "tsp.project -7" "$(keys <<<"$out")"
run big "$(file 'tsp.project 49')" >/dev/null
out=$(run big "$NOTES1; $PLAY; dirty; wait 4000; cat Workspace/project.mtff")
expect "tsp.project 49 is out of range: no transpose" "74 75 76 77" "$(chan 1 <<<"$out")"
run hi "$(file 'tsp.project 48')" >/dev/null
out=$(run hi "setstep 0 0 100 48 0 0 0 0; setstep 0 4 127 48 0 0 0 0; setstep 0 8 20 48 0 0 0 0; $PLAY")
expect "tsp.project 48: a note past 127 stops at 127 (the MIDI out adds 24 and stops at 127 too)" "127 127 92" "$(chan 1 <<<"$out")"
run lo "$(file 'tsp.project -48')" >/dev/null
out=$(run lo "setstep 0 0 10 48 0 0 0 0; setstep 0 4 60 48 0 0 0 0; $PLAY")
expect "tsp.project -48: a note below 0 stops at 0" "24 36" "$(chan 1 <<<"$out")"

# 3. the TSP step FX: value 48 = 0, 51 = +3, 60 = +12 (all tracks, from its step on), the next Play starts again from the project value
out=$(run fx "setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 55 51 0 0; setstep 0 8 52 48 0 0 0 0; setstep 0 12 53 48 55 60 0 0; $NOTES2; $PLAY2; step 0 4; dirty; wait 4000; cat Workspace/project.mtff")
expect "TSP FX: track 1, then the next Play from the project value again" "74 78 79 89 74 78 79 89" "$(chan 1 <<<"$out")"
expect "TSP FX: track 2 hears it from step 5 on (step 9 +3, same on the 2nd Play)" "84 89 84 89" "$(chan 2 <<<"$out")"
expect "TSP FX: the FX is in the step" "step 0 4 note 51" "$(grep '^step 0 4' <<<"$out" | awk '{print $1,$2,$3,$4,$5}')"
expect "TSP FX: it is not written to the project file (a play state, not a setting)" "" "$(keys <<<"$out")"
# a TSP FX in the 2nd FX slot and a step with no note
out=$(run fx2 "setstep 0 0 50 48 0 0 55 52; setstep 0 4 51 48 0 0 0 0; setstep 0 6 -1 48 55 36 0 0; setstep 0 8 52 48 0 0 0 0; $PLAY")
expect "TSP FX: the 2nd slot works, a step with no note sets it too (+4 then -12)" "78 79 64" "$(chan 1 <<<"$out")"

# 4. the ignore set: instrument 49 (byte 6 bit 1) keeps its notes, instrument 48 moves
run skip "$(file 'tsp.project 5\ntsp.skip 000000000000020000')" >/dev/null
out=$(run skip "$NOTES1; $NOTES2; $PLAY; dirty; wait 4000; cat Workspace/project.mtff")
expect "tsp.skip: instrument 48 +5, instrument 49 as written" "79 80 81 82|84 86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
expect "tsp.skip: the file keeps both keys" "tsp.project 5|tsp.skip 000000000000020000" "$(keys <<<"$out")"
run skipfx "$(file 'tsp.skip 000000000000020000')" >/dev/null
out=$(run skipfx "setstep 0 0 50 49 55 51 0 0; setstep 0 4 51 48 0 0 0 0; $PLAY")
expect "tsp.skip: a TSP FX on a step of instrument 49 moves instrument 48 (+3) and not 49" "78|74" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"

# 5. Parts: patterns 1 as the source of tracks 1 and 2, three Parts of 16 steps. Part 1 plain, Part 2 +7 / -5, Part 3 plain again
PARTS='pat.parts.mode 1\npat.part.1 01010000000000000000000000000000 16 1 1 0\npat.part.2 01010000000000000000000000000000 16 1 1 0\npat.part.3 01010000000000000000000000000000 16 1 1 0\npat.tsp.2 07fb0000000000000000000000000000'
SONG='tap Song; wait 300; tap Up 3; audio 1; midilog 1; tap F2; wait 6200; midilog 0; audio 0'   # the song stops by itself after the last Part (3 x 1,845 ms)
SETUP='pattern 1; plen 16; setstep 0 0 60 48 0 0 0 0; setstep 1 0 62 49 0 0 0 0; dirty; pattern 2; wait 300; pattern 1; wait 300'   # the switch stores pattern 1: a Part reads its sources from the files
run parts "$SETUP" >/dev/null
run parts "$(file "$PARTS")" >/dev/null
out=$(run parts "$SONG; dirty; wait 4000; cat Workspace/project.mtff")
expect "Parts: Part 2 moves track 1 +7 and track 2 -5, Parts 1 and 3 play as written" "84 91 84|86 81 86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
expect "Parts: a save writes the pat.tsp line back" "pat.tsp.2 07fb0000000000000000000000000000" "$(keys <<<"$out")"
run partp "$SETUP" >/dev/null
run partp "$(file "$PARTS\ntsp.project 12")" >/dev/null
out=$(run partp "$SONG")
expect "Parts + project: they add (12, 12 + 7 / 12 - 5)" "96 103 96|98 93 98" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
run parts2 "$SETUP" >/dev/null
run parts2 "$(file "$PARTS\ntsp.project 12\ntsp.skip 000000000000020000")" >/dev/null
out=$(run parts2 "$SONG")
expect "Parts + ignore set: instrument 49 never moves" "96 103 96|86 86 86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
# the Part transpose is the Part's, not the project's: the pattern play after the song is untouched (Play, not Play Song)
out=$(run parts2 'audio 1; midilog 1; tap Play; wait 1500; tap Play; wait 100')
expect "Play (not Play Song) uses the project transpose only" "96|86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
# a Part edit through the sim's partset: the list takes the number (the Parts view edit writes the same table), a save writes the line
run partset "$SETUP" >/dev/null
run partset "$(file 'pat.parts.mode 1\npat.part.1 01010000000000000000000000000000 16 1 1 0')" >/dev/null
out=$(run partset "partset 0 tsp0 -12; partset 0 tsp1 12; dirty; wait 4000; cat Workspace/project.mtff")
expect "partset tsp: the save writes the line (signed hex bytes)" "pat.tsp.1 f40c0000000000000000000000000000" "$(keys <<<"$out")"

# Parts view: Shift + F8, Build (Rec), Insert makes Part 1 from the pattern on screen (tracks 1 and 2 hold notes).
# Hold the track 1 button + Shift + Up three times and Down once: +2 on track 1 of the selected Part, track 2 is not held
PARTUI='tap Song; wait 300; hold Shift; tap F8; unhold Shift; wait 200; tap Rec; wait 100; tap Insert'
run partui "$SETUP" >/dev/null
out=$(run partui "$PARTUI; hold F1; hold Shift; tap Up 3; tap Down; unhold Shift; unhold F1; projsave /Projects T; cat Projects/T/project.mtff")
expect "Parts view: held track + Shift + Up / Down sets the transpose of that track in the selected Part" "pat.tsp.1 02000000000000000000000000000000" "$(keys <<<"$out")"
run partui2 "$SETUP" >/dev/null
out=$(run partui2 "$PARTUI; hold F2; hold Shift; tap Down 60; unhold Shift; unhold F2; projsave /Projects T; cat Projects/T/project.mtff")
expect "Parts view: the value stops at -48 (d0 is a signed byte)" "pat.tsp.1 00d00000000000000000000000000000" "$(keys <<<"$out")"

# 5b. Bake (finding 2 of poly-neon-review-210): the baked song plays what the Parts played, the Part transpose included. Part 1 and Part 3
# are the same plain Part (they share one pattern), Part 2 differs only in its transpose (+7 / -5): it bakes to a pattern of its own.
# The same project is played as Parts (live, the sequencer adds the Part transpose) and, after F5 in the Song screen, as the baked playlist
# (no Part plays then, the notes carry the transpose): the two note lists must be equal, and track 2 of Part 2 sits in the ignore set row below
BAKE='tap Song; wait 300; tap F5; wait 600; parts'
PLAYB='tap Song; wait 300; audio 1; midilog 1; tap F2; wait 5400; tap Play; wait 100; midilog 0; audio 0'   # 3 passes of 1,846 ms, then Stop before the playlist wraps
runb() { local sd="$WORK/$1"; ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $2" 2>>"$WORK/$1.err" | grep -aE '^(midi on |playlist|parts count|part )'; }
run bake "$SETUP" >/dev/null
run bake "$(file "$PARTS")" >/dev/null
out=$(runb bake "$BAKE; $PLAYB; parts")
expect "Bake: Part 2 differs only in tsp, so it gets a pattern of its own (playlist 2 3 2 unlike 2 2 2)" "playlist 2 3 2" "$(grep -a '^playlist' <<<"$out" | head -1)"
expect "Bake: the baked song plays the transposed Parts as the Parts played them (+7 / -5 in Part 2)" "84 91 84|86 81 86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
run bakep "$SETUP" >/dev/null
run bakep "$(file "$PARTS\ntsp.project 12\ntsp.skip 000000000000020000")" >/dev/null
out=$(runb bakep "$BAKE; $PLAYB")
expect "Bake: with the project transpose and the ignore set the baked song equals the Parts song (96 103 96|86 86 86)" "96 103 96|86 86 86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"
run bakeb "$SETUP" >/dev/null
run bakeb "$(file 'pat.parts.mode 1\npat.part.1 01000000000000000000000000000000 16 1 1 0\npat.part.2 01000000000000000000000000000000 16 1 1 0\npat.tsp.2 000c0000000000000000000000000000')" >/dev/null
out=$(runb bakeb "$BAKE")
expect "Bake control: a transpose on a track that is Off does not split a pattern (both Parts bake to pattern 2)" "playlist 2 2" "$(grep -a '^playlist' <<<"$out" | head -1)"

# 5c. A TSP FX that is gated does not move the transpose (Astra 17 of poly-astra-review-210). Chance FX id 48, Chance id 4, HOP id 57,
# Random value id 16. Track 1 notes 50 51 52 on steps 0 4 8 (74 75 76), the TSP FX +12 (value 60) sits on step 4
COND=48; CHANCE=4; TSPID=55; HOPID=57; RNDV=16
out=$(run tg1 "setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 $COND 0 $TSPID 60; setstep 0 8 52 48 0 0 0 0; $PLAY")
expect "TSP behind a failed Chance FX (0 %, slot 2): the transpose stays 0" "74 75 76" "$(chan 1 <<<"$out")"
out=$(run tg2 "setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 $TSPID 60 $COND 0; setstep 0 8 52 48 0 0 0 0; $PLAY")
expect "TSP behind a failed Chance FX (0 %, slot 1): the transpose stays 0" "74 75 76" "$(chan 1 <<<"$out")"
out=$(run tg3 "setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 $COND 100 $TSPID 60; setstep 0 8 52 48 0 0 0 0; $PLAY")
expect "TSP behind a Chance FX that passes (100 %): +12 from the step on" "74 87 88" "$(chan 1 <<<"$out")"
out=$(run tg4 "setstep 0 0 50 48 0 0 0 0; setstep 0 4 51 48 $CHANCE 0 $TSPID 60; setstep 0 8 52 48 0 0 0 0; $PLAY")
expect "TSP on a step the Chance FX of the step cancels: no note and no transpose" "74 76" "$(chan 1 <<<"$out")"
# track 2 (instrument 49) sits behind the muted track 1 and behind a HOP stop: the TSP FX of a track that does nothing moves nothing
out=$(run tg5 "mute 0 1; setstep 0 0 50 48 $TSPID 60 0 0; setstep 1 0 60 49 0 0 0 0; setstep 1 8 62 49 0 0 0 0; $PLAY")
expect "TSP on a muted track: track 2 plays as written" "84 86" "$(chan 2 <<<"$out")"
out=$(run tg6 "patlen 8; setstep 0 2 50 48 $HOPID 0 0 0; setstep 0 6 51 48 $TSPID 60 0 0; setstep 1 3 60 49 0 0 0 0; setstep 1 7 62 49 0 0 0 0; audio 1; midilog 1; tap Play; wait 1000; tap Play; wait 100")
expect "TSP on a step after a HOP stop (quiet to the end of the pass): track 2 plays as written" "84 86" "$(chan 2 <<<"$out")"
# the order of one row is the order of the tracks: a TSP of track 2 moves track 2 itself and every later track from the same row on, the
# tracks before it play that row with the transpose that was in force (the tracks run 1..16 one after the other, a gate needs its own roll)
out=$(run tgo "setstep 0 4 51 48 0 0 0 0; setstep 1 4 60 49 $TSPID 60 0 0; setstep 2 4 61 50 0 0 0 0; $PLAY")
expect "TSP of track 2 on a row: track 1 as written, track 2 and 3 +12" "75|96|97" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")|$(chan 3 <<<"$out")"
# a Random value FX next to the TSP FX: the rolled value replaces the TSP value, a roll of the full range (0..96) is not the written 48 (the
# note plays, so it moves by the rolled value -48..48: a shift of 0 has a chance of 1 in 97 per play, three plays all at 0 is not seen)
moved=0
for k in 1 2 3; do
    out=$(run trnd$k "setstep 0 0 50 48 $RNDV 96 $TSPID 48; setstep 0 4 51 48 0 0 0 0; $PLAY")
    [ "$(chan 1 <<<"$out" | awk '{print $2}')" != "75" ] && moved=1
done
expect "TSP with a Random value FX in the other slot: the rolled value is the transpose" "1" "$moved"

# 5d. INS carries the pitch the source plays: the project transpose is applied once (Astra 18 of poly-astra-review-210)
INSID=59
run ip12 "$(file 'tsp.project 12')" >/dev/null
out=$(run ip12 "setstep 0 1 41 48 $INSID 1 0 0; $PLAY")
expect "INS under tsp.project 12: both tracks play 77, not 89 on the empty step" "77 77" "$(chan 1 <<<"$out" | awk '{print $1, $2}' | head -1)"
out=$(run ip12 "setstep 0 1 41 49 $INSID 1 0 0; $PLAY")
expect "INS under tsp.project 12 on channel 2: 12 + 41 + 24 once, twice" "77 77" "$(chan 2 <<<"$out" | awk '{print $1, $2}')"
out=$(run itsp "setstep 0 1 41 49 $INSID 1 $TSPID 60; $PLAY")
expect "INS next to a TSP FX +12: the source and the destination play 77" "77 77" "$(chan 2 <<<"$out" | awk '{print $1, $2}')"
out=$(run ins0 "setstep 0 1 41 49 $INSID 1 0 0; $PLAY")
expect "INS control, no transpose: 65 twice" "65 65" "$(chan 2 <<<"$out" | awk '{print $1, $2}')"

# 6. bad lines: nothing moves, nothing is written back
for bad in 'pat.tsp.1 07fb' 'pat.tsp.1 zz' 'pat.tsp.1 07fb0000000000000000000000000000ff' 'pat.tsp.99 07fb0000000000000000000000000000' 'tsp.skip 00' 'tsp.skip zz0000000000000000' 'tsp.project x'; do
    n="bad$checks"
    run "$n" "$(file "$bad")" >/dev/null
    out=$(run "$n" "$NOTES1; $PLAY; dirty; wait 4000; cat Workspace/project.mtff")
    expect "bad line '$bad': plays as written" "74 75 76 77" "$(chan 1 <<<"$out")"
done
# parts bad line applies to nothing: pat.tsp with a Part that does not exist plays no Part
run badp "$SETUP" >/dev/null
run badp "$(file 'pat.parts.mode 1\npat.part.1 01010000000000000000000000000000 16 1 1 0\npat.tsp.1 07fb0000000000000000000000000000ff')" >/dev/null
out=$(run badp "$SONG")
expect "bad pat.tsp (34 digits): Part 1 plays as written" "84|86" "$(chan 1 <<<"$out")|$(chan 2 <<<"$out")"

new=$(cat "$WORK"/*.err 2>/dev/null | grep "SUMMARY" | grep -v "mtWavetableEnvelopes.cpp:206" | sort | uniq -c)
if [ -n "$new" ]; then fails=$((fails+1)); echo "FAIL  sanitizer report in a run:"; echo "$new"; fi
echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
