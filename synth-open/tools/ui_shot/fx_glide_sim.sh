#!/bin/bash
# fx_glide_sim.sh
#
# MIDI Glide (Config > MIDI > MIDI Glide: Off / Legato / Bend), ported from FatRodzianko 1ce93b77 (Legato) and z3phyr2 44604628 (MIDI glide), fitted to the
# note ids of the New Note Action. Real sequencer, real shim, plain ui_shot on the Mac, host only. Glide FX id 19 (G), MIDI Chord 14, Arp 21.
# MIDI track (instrument 48, channel 1) read with "midilog", a synth part (instrument 64) read with "poke voices" and "poke overlaps" (note-ons that took over a
# voice that was still gated, the engines' legato).
#   G1  Off (the default): note 60 then note 64 with G is off 60, on 64, as stock
#   G2  Legato: the same steps send on 64 before off 60
#   G3  Legato keeps stock order for a step without G, for the same pitch, for a MIDI Chord step, and when the old note ended (Off step)
#   G4  Bend: off 60, bend to the old pitch, on 64, a ramp down to bend 0 (RPN 0,0 range 4 for the 4 semitones), no ramp for G 0
#   G5  Bend: Stop ends a ramp (bend 0)
#   G6  synth part, one voice: Off the second note-on finds the voice released (0 overlaps), Legato it takes the gated voice over (1 overlap), the late off of the old
#       note finds nothing: the new note keeps sounding
#   G7  synth part, four voices: Legato, the old voice is released by its own id and the new note has a voice of its own
#   G8  Legato on a synth step without G is as stock
#   G9  Bend with MPE out: the ramp bend rides on the member channel scaled from its own range to the member range 48, no glide RPN on the master (R2-21)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/fx_glide_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "fx_glide_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
G=19; CH=14; ARP=21; OFF=-4
# the sim's MIDI note is the step note + 24 (60 -> 84, 64 -> 88, as the Tracker's middle C)
# mid NAME "steps" MODE [ms]: plays the pattern on the MIDI track (instrument 48, channel 1) and stops it, the midilog lines go to $WORK/NAME.out
mid() {
    local sd="$WORK/$1"; rm -rf "$sd"
    "$BIN" "$sd" "wait 500; instr 48; audio 1; midiglide $3; midilog 1; $2 tap Play; wait ${4:-700}; tap Play; wait 200; midilog 0" >"$WORK/$1.out" 2>"$WORK/$1.err"
}
# the note events in order: "on84 off84 on88 ..."
seq_of() { grep -E '^midi (on|off) ' "$WORK/$1.out" | awk '{ if ($2 == "on") printf "on%s ", $3; else printf "off%s ", $3 }' | sed 's/ $//'; }
# the bend values of channel 1 after the first note-on, then the time of the last one
pbs() { grep -E '^midi pb .* ch 1 ' "$WORK/$1.out" | awk '{printf "%s ", $3}' | sed 's/ $//'; }
STK="setstep 0 0 60 48 0 0 0 0;"
mid g1 "$STK setstep 0 1 64 48 $G 50 0 0;" 0
check "G1 Off: off 60 then on 64, as stock" "on84 off84 on88 off88" "$(seq_of g1)"
check "G1 Off: no ramp, no RPN" "0" "$(grep -c 'midi cc' "$WORK/g1.out")"
mid g2 "$STK setstep 0 1 64 48 $G 50 0 0;" 1
check "G2 Legato: on 64 before off 60" "on84 on88 off84 off88" "$(seq_of g2)"
check "G2 Legato: the old off goes out at the time of the new on" "$(grep 'midi on 88' "$WORK/g2.out" | awk '{print $NF}')" "$(grep 'midi off 84' "$WORK/g2.out" | awk '{print $NF}')"
check "G2 Legato: no pitch bend and no RPN" "0" "$(grep -c 'midi cc' "$WORK/g2.out")"
mid g3a "$STK setstep 0 1 64 48 0 0 0 0;" 1;       check "G3 Legato, no G on the new step: stock order" "on84 off84 on88 off88" "$(seq_of g3a)"
mid g3b "$STK setstep 0 1 60 48 $G 50 0 0;" 1;     check "G3 Legato, same pitch: stock order" "on84 off84 on84 off84" "$(seq_of g3b)"
mid g3c "$STK setstep 0 1 64 48 $G 50 $CH 3;" 1;   check "G3 Legato, MIDI Chord on the new step: the old note ends first" "off84" "$(seq_of g3c | awk '{print $2}')"
mid g3d "setstep 0 0 60 48 $CH 3 0 0; setstep 0 1 64 48 $G 50 0 0;" 1; check "G3 Legato, MIDI Chord on the old step: the old chord ends first" "off" "$(seq_of g3d | tr ' ' '\n' | grep -m1 off | cut -c1-3)"
mid g3e "$STK setstep 0 1 $OFF 0 0 0 0 0; setstep 0 2 64 48 $G 50 0 0;" 1; check "G3 Legato, the old note ended by an Off step: stock order" "on84 off84 on88 off88" "$(seq_of g3e)"
mid g3f "$STK setstep 0 1 64 48 $ARP 20 $G 50;" 1; check "G3 Legato, Arp on the new step: stock order for the first note" "off84" "$(seq_of g3f | awk '{print $2}')"
# Bend
mid g4 "$STK setstep 0 1 64 48 $G 50 0 0;" 2
check "G4 Bend: the old note ends first, then the bend, then the new note" "on84 off84 on88 off88" "$(seq_of g4)"
check "G4 Bend: RPN 0,0 range 4 for the 4 semitones" "cc 101 0|cc 100 0|cc 6 4|cc 38 0|cc 101 127|cc 100 127" "$(grep 'midi cc' "$WORK/g4.out" | head -6 | awk '{printf "%s%s %s %s", (NR>1 ? "|" : ""), "cc", $3, $4}')"
first=$(pbs g4 | awk '{print $1}')
check "G4 Bend: the bend starts at the old pitch (4 st below the new note on a range of 4 = -8192)" "-8192" "$first"
mono=$(pbs g4 | tr ' ' '\n' | awk 'NR > 1 && $1 < prev { bad++ } { prev = $1 } END { print bad + 0 }')
check "G4 Bend: the ramp only rises toward 0" "0" "$mono"
mid g4b "$STK setstep 0 1 64 48 $G 0 0 0;" 2; check "G4 Bend: G 0 is no ramp and no RPN" "0" "$(grep -c 'midi cc' "$WORK/g4b.out")"
mid g4c "$STK setstep 0 1 64 48 $G 5 0 0;" 2 1500
last=$(grep -E '^midi pb .* ch 1 ' "$WORK/g4c.out" | awk '{print $3}' | grep -v '^0$' | tail -1)
tail1=$(grep -E '^midi pb .* ch 1 ' "$WORK/g4c.out" | tail -17 | head -1 | awk '{print $3}')
check "G4 Bend: a short glide (G 5) ends at bend 0 before the stop" "0" "$(grep -E '^midi pb .* ch 1 ' "$WORK/g4c.out" | sed -n '2,$p' | awk '$3 == 0 {z = 1} END {print z + 0 ? 0 : "no zero"}')"
check "G4 Bend: and the range goes back to 2 after the ramp" "cc 6 2" "$(grep 'midi cc 6 ' "$WORK/g4c.out" | tail -1 | awk '{print "cc", $3, $4}')"
# G4: an Off step two steps later ends the ramp with its note (the 10 ms step finds no track holding it): bend 0 within 30 ms of the off, long before the 15 s end
mid g4d "$STK setstep 0 1 64 48 $G 100 0 0; setstep 0 2 $OFF 0 0 0 0 0;" 2 500
offt=$(grep 'midi off 88' "$WORK/g4d.out" | head -1 | awk '{print $NF}')
zt=$(grep -E '^midi pb 0 ch 1 ' "$WORK/g4d.out" | awk -v o="$offt" '$NF >= o {print $NF; exit}')
check "G4 Bend: an Off step ends the ramp (bend 0 within 30 ms of the note-off)" ok "$(awk -v o="${offt:-0}" -v z="${zt:-999999}" 'BEGIN {print (o > 0 && z - o <= 30) ? "ok" : "off " o " zero " z}')"
# G4: a plain note right after a glide note starts on a centred wheel (the replace ends the ramp)
mid g4e "$STK setstep 0 1 64 48 $G 100 0 0; setstep 0 2 67 48 0 0 0 0;" 2 500
on91=$(grep 'midi on 91' "$WORK/g4e.out" | head -1 | awk '{print $NF}')
lastpb=$(grep -E '^midi pb .* ch 1 ' "$WORK/g4e.out" | awk -v t="$on91" '$NF <= t {v = $3} END {print v}')
check "G4 Bend: a plain note after a glide note: the wheel is 0 when it starts" 0 "$lastpb"
# G5: a Stop in the middle of the ramp (long glide) ends it
mid g5 "$STK setstep 0 1 64 48 $G 100 0 0;" 2 600
check "G5 Bend: Stop in the middle of a 15 s ramp sends bend 0 on the channel" "0" "$(grep -E '^midi pb .* ch 1 ' "$WORK/g5.out" | tail -1 | awk '{print $3}')"
# G9 (R2-21): Bend with MPE out on (15 members). The ramp's bend means its own range (4 semitones for the 4 semitone glide), the member channels bend +-48:
# the new note starts 4 st low = -8192 * 4 / 48 = -683 on its member channel (the bug read it as +-2 st: -341). No RPN 0 for the ramp (it went to the master)
mid g9 "mpeout 15; wait 300; $STK setstep 0 1 64 48 $G 50 0 0;" 2
on88=$(grep 'midi on 88' "$WORK/g9.out" | head -1)
mch=$(echo "$on88" | awk '{print $6}')
check "G9 Bend + MPE out: the glide note starts on a member channel" "member" "$(awk -v c="${mch:-0}" 'BEGIN {print (c >= 2 && c <= 16) ? "member" : "channel " c}')"
check "G9 Bend + MPE out: its bend before the note on is the old pitch on the 48 st member range (-683)" "-683" "$(awk -v c="${mch:-0}" '/^midi pb/ && $5 == c {b = $3} /^midi on 88/ {print b; exit}' "$WORK/g9.out")"
check "G9 Bend + MPE out: the ramp ends at member bend 0 or rises toward it" "0" "$(awk -v c="${mch:-0}" '/^midi on 88/ {on = 1; next} on && /^midi pb/ && $5 == c {if (n++ && $3 < prev) bad++; prev = $3} END {print bad + 0}' "$WORK/g9.out")"
check "G9 Bend + MPE out: no RPN 0 range for the glide (only the zone setup's range 48 lines)" "0" "$(grep -E '^midi cc 6 ' "$WORK/g9.out" | grep -vc -E '^midi cc 6 (48|15) ')"
# G6 / G7 / G8: synth part 1 (instrument 64), the part has one voice
syn() {   # NAME "steps" MODE VOICES -> $WORK/NAME.syn: the voices of part 1 after the second note-on, then "overlaps N"
    local sd="$WORK/$1"; rm -rf "$sd"
    rm -f "$WORK/$1.poke.out"
    UISHOT_POKE="$WORK/$1.poke" "$BIN" "$sd" "wait 500; instr 64; poke voicecount 0 $4; audio 1; midiglide $3; $2 tap Play; wait 190; poke voices; poke overlaps; tap Play" >"$WORK/$1.raw" 2>"$WORK/$1.err"
    grep -E '^(voices 0|overlaps)' "$WORK/$1.poke.out" | tr '\n' ' ' | sed 's/ $//' >"$WORK/$1.syn"
}
SSTK="setstep 0 0 60 64 0 0 0 0;"
syn s6a "$SSTK setstep 0 1 64 64 $G 50 0 0;" 0 1; check "G6 synth, one voice, Off: the new note finds the voice released (0 overlaps)" "overlaps 0" "$(grep -o 'overlaps [0-9]*' "$WORK/s6a.syn")"
syn s6b "$SSTK setstep 0 1 64 64 $G 50 0 0;" 1 1; check "G6 synth, one voice, Legato: the new note takes the gated voice over (1 overlap)" "overlaps 1" "$(grep -o 'overlaps [0-9]*' "$WORK/s6b.syn")"
check "G6 synth, one voice, Legato: the late off of the old note finds nothing, the new note is gated" "1:64" "$(grep -o '[0-9]:[01]:[0-9]*:[0-9]*' "$WORK/s6b.syn" | head -1 | awk -F: '{print $2 ":" $3}')"
syn s6c "$SSTK setstep 0 1 64 64 0 0 0 0;" 1 1; check "G8 synth, one voice, Legato, no G: stock (0 overlaps)" "overlaps 0" "$(grep -o 'overlaps [0-9]*' "$WORK/s6c.syn")"
syn s7a "$SSTK setstep 0 1 64 64 $G 50 0 0;" 1 4
check "G7 synth, four voices, Legato: two voices on, the old one released by its own id" "n=2" "$(grep -o 'n=[0-9]*' "$WORK/s7a.syn")"
check "G7 synth, four voices, Legato: old voice gate 0, new voice gate 1" "0:60 1:64" "$(tr ' ' '\n' <"$WORK/s7a.syn" | grep -E '^[0-9]+:[01]:[0-9]+:[0-9]+:' | awk -F: '{printf "%s%s:%s", (NR>1 ? " " : ""), $2, $3}')"
syn s7b "$SSTK setstep 0 1 64 64 $G 50 0 0;" 0 4
check "G7 synth, four voices, Off: the same voices (as stock)" "n=2" "$(grep -o 'n=[0-9]*' "$WORK/s7b.syn")"
errs=$(cat "$WORK"/*.err 2>/dev/null | grep -c "AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report" 0 "$errs"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
