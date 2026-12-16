#!/bin/bash
# isr_share_sim.sh
#
# Review 2.1 round 4: state the audio interrupt (midiUpdate, sequencer.tick, engine.update) shares with the main loop. Every row puts a preempt
# point (ff_host_seam.h FF_PREEMPT_*) INSIDE the main loop's write and arms one "audio interrupt" there (ui_shot israrm). When the write masks
# the audio interrupt the interrupt is held and runs at the unmask, as the NVIC runs a pending one (host_stubs.cpp): fired 0 held 1 ran 1.
# Without the mask it runs inside the write: fired 1 held 0, and the row is RED. Every row also checks that the interrupt did run (held + fired
# = 1), so a point the scenario never reaches fails instead of passing. Host only, the plain ui_shot (EXT_BIN: the EXTHOOKS=1 one for M1,
# PLUS_BIN: the BRIDGE=1 Tracker+ sim for C1).
#   S1  finding 6   Stop clears the MIDI Glide ramps, strum and the player state with the audio interrupt masked (Sequencer::stop)
#   L1  finding 10  a MIDI learn edit (CC in of a mapping) and L2 a Delete run masked, the held CC then plays through the new list
#   G1  finding 11  a groove preset written while the GRV FX latches the highest empty slot takes another slot, the table write is masked
#   R1  finding 21  setRefreshBit from the main loop and the interrupt at once: both bits stay (lock free, the interrupt runs inside it)
#   M1  R2-5        a MIDI remote key: the interrupt only queues it, no UI input call runs inside the interrupt (EXT_BIN)
#   P1  R2-13       a Synth Play pad changes the router table masked, a USB note held behind it lands too
#   E1  R2-20       MPE out set (zone, slots) masked against a USB note
#   C1  R2-8        Tracker+ and Mini: the Patch FX macro and automation swap masked against a USB note (PLUS_BIN)
#   A1  r9          a project open applies project.mtff (mtffApply: grooves, follow chord, tuning) masked against an audio block
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
EXT_BIN="${EXT_BIN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/isr_share_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$BIN" ] || { echo "isr_share_sim.sh: no ui_shot at $BIN (make -C synth-open/tools/ui_shot)" >&2; exit 2; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
# run NAME "script" [BIN]: stdout to NAME.out, pokes to NAME.poke.out
run() {
    rm -rf "$WORK/$1"; mkdir -p "$WORK/$1"
    [ -n "${CFG:-}" ] && { mkdir -p "$WORK/$1/Features"; printf '%b' "$CFG" >"$WORK/$1/Features/${CFGNAME}.cfg"; }
    UISHOT_POKE="$WORK/$1.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "${3:-$BIN}" "$WORK/$1" "wait 500; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    [ -f "$WORK/$1.poke.out" ] || : >"$WORK/$1.poke.out"
}
stat() { grep -m1 '^isr point' "$WORK/$1.out" | sed 's/^isr point [0-9]* //'; }
MASKED="fired 0 held 1 ran 1"

# --- S1 finding 6: Stop during a MIDI Glide ramp
run s1 "instr 48; audio 1; midiglide 2; setstep 0 0 60 48 0 0 0 0; setstep 0 1 64 48 19 100 0 0; tap Play; wait 400; israrm 3 1 block; tap Play; wait 200; isrstat"
expect "S1 Stop in a glide ramp: the audio block arriving in Stop is held to the unmask" "$MASKED" "$(stat s1)"

# --- L1 / L2 finding 10: MIDI learn edits against a CC of the controller
run l1 "ccin 3 1; israrm 4 1 cc 1 23 127; learn set 0 23 0 0 127; isrstat; learn list; learn vols"
expect "L1 learn edit: the CC arriving in the list write is held to the unmask" "$MASKED" "$(stat l1)"
expect "L1 the held CC 23 then moves Track 1 through the new mapping" "learn vols 100" "$(grep -m1 '^learn vols' "$WORK/l1.out" | cut -d' ' -f1-3)"
run l2 "ccin 3 1; learn set 0 30 0 0 127; learn set 1 31 1 0 127; israrm 4 1 cc 1 31 127; learn del 0; isrstat; learn list"
expect "L2 learn Delete: the CC arriving in the list remove is held to the unmask" "$MASKED" "$(stat l2)"
expect "L2 the list after the Delete" "learn n=1 31>72[0..127]" "$(grep -m1 '^learn n=' "$WORK/l2.out" | cut -d' ' -f1-3)"

# --- G1 finding 11: a groove preset while a GRV FX latches slot 16 (empty: plays straight). Project Settings > Groove, track 3 = Triplet
GROUP="tap Master; wait 500; tap Master; wait 500; tap Master; wait 500; tap Master; wait 700"   # the Track Settings page (the Project Settings Groove group is gone)
PICK3="tap Down 2; wait 100; tap F3; wait 200; enc 1; wait 100; tap Up 2; wait 100"
run g1 "instr 48; audio 1; setstep 0 0 50 48 56 16 0 0; setstep 0 1 52 48 0 0 0 0; tap Play; wait 300; grvfx; $GROUP; israrm 5 1 block; $PICK3; isrstat; grv; grv 16; grvfx"
expect "G1 the GRV FX latches slot 16 on track 1 while playing" "16" "$(grep -m1 '^grvfx' "$WORK/g1.out" | awk '{split($2, a, "/"); print a[1]}')"
expect "G1 Triplet for track 3 goes to slot 15, not to the latched slot 16" "grv 0 0 15" "$(grep -m1 '^grv 0' "$WORK/g1.out" | cut -d' ' -f1-4)"
expect "G1 the slot table write holds the audio block to the unmask" "$MASKED" "$(stat g1)"
expect "G1 track 1 still latched on slot 16, and it is still empty" "16 empty" "$(grep '^grvfx' "$WORK/g1.out" | tail -1 | awk '{split($2, a, "/"); printf "%s ", a[1]}')$(grep -m1 '^grv 16' "$WORK/g1.out" | awk '{s = 0; for (i = 3; i <= NF; i++) s += $i; print (s == 0) ? "empty" : "written"}')"

# --- R1 finding 21: two setRefreshBit at once
run r1 "refreshbits; israrm 6 1 refresh 536870912; refreshbits 1073741824; isrstat"
b0=$(grep -m1 '^refreshbits' "$WORK/r1.out" | awk '{print $2}')
b1=$(grep '^refreshbits' "$WORK/r1.out" | sed -n 2p | awk '{print $2}')
expect "R1 bits 29 and 30 are clear before the row" "0" "$(( (${b0:-1610612736} >> 29) & 3 ))"
expect "R1 the interrupt ran inside the main loop's setRefreshBit (between its load and its store)" "fired 1 held 0 ran 0" "$(stat r1)"
expect "R1 both bits are set after (the interrupt's 1<<29 and the main loop's 1<<30)" "3" "$(( (${b1:-0} >> 29) & 3 ))"

# --- M1 R2-5: a MIDI remote key in the interrupt only queues (EXT_BIN, the remote is a Feature)
if [ -n "$EXT_BIN" ] && [ -x "$EXT_BIN" ]; then
    CFGNAME=midirmt CFG='feature 1\nid midirmt\nversion 1\non 1\n' run m1 "tap Pattern; wait 500; remoterace 3; status" "$EXT_BIN"
    r=$(grep -m1 '^remoterace' "$WORK/m1.out")
    expect "M1 three remote keys arrived in the interrupt" "fired=3" "$(echo "$r" | awk '{print $2}')"
    expect "M1 no UI input call ran inside the interrupt" "uiInIsr=0" "$(echo "$r" | awk '{print $3}')"
    expect "M1 the keys ran from the main loop (Pattern key: at least 3 calls)" "yes" "$(echo "$r" | awk '{split($4, a, "="); print (a[2] >= 3) ? "yes" : "no " a[2]}')"
else
    echo "skip  M1 (no EXT_BIN)"
fi

# --- P1 R2-13: Synth Play pads against a USB note
run p1 "instr 64; audio 1; hold Shift; tap Performance; unhold Shift; wait 300; israrm 8 1 note 1 62 100; padon 12 60; isrstat; wait 40; poke synthplay"
expect "P1 the pad's router write holds the USB note to the unmask" "$MASKED" "$(stat p1)"
expect "P1 the pad and the held USB note are both in the router table" "2" "$(grep '^synthplay cells' "$WORK/p1.poke.out" | head -1 | sed 's/^synthplay cells//' | wc -w | tr -d ' ')"

# --- E1 R2-20: MPE out set against a USB note
run e1 "instr 48; audio 1; israrm 9 1 note 1 60 100; mpeout 15; isrstat"
expect "E1 MPE out set holds the USB note to the unmask" "$MASKED" "$(stat e1)"

# --- A1 review 2.1 r9 (R2-15 follow-up): Open of a project whose project.mtff holds a groove, an audio block arrives in mtffApply
run a1 "tap Pattern; wait 1200; groove 2 33; dirty; wait 3500; saveproj Projects Apply; israrm 11 1 block; openproj Projects Apply; isrstat; groove"
expect "A1 the project opened with its groove (the apply ran)" "groove 0 0 33" "$(grep -m1 '^groove ' "$WORK/a1.out" | cut -d' ' -f1-4)"
expect "A1 the project.mtff apply holds the audio block to the unmask" "$MASKED" "$(stat a1)"

# --- C1 R2-8 (Tracker+ and Mini only, PLUS_BIN: the BRIDGE=1 plus sim with its plus-synth harness): the Patch FX swaps the macros and the
# automation of part 1 to slot 1's (slotcfg: M1 on parameter 5 at 60 %, an LFO), a USB note comes during the swap
if [ -n "${PLUS_BIN:-}" ] && [ -x "$PLUS_BIN" ]; then
    run c1 "instr 65; tap Params; wait 1500; poke slotcfg 1 1 5 60 1; tap Pattern; wait 300; setstep 0 0 60 65 46 1 0 0; israrm 7 1 note 2 60 100; audio 1; tap Play; wait 600; tap Play; wait 300; isrstat" "$PLUS_BIN"
    expect "C1 slot 1 of part 1 has its own macro and automation config" "slotcfg part 1 slot 1 select 2 saved 1 back 1" "$(grep -m1 '^slotcfg' "$WORK/c1.poke.out")"
    expect "C1 the Patch FX config swap holds the USB note to the unmask" "$MASKED" "$(stat c1)"
else
    echo "skip  C1 (no PLUS_BIN)"
fi

echo
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
