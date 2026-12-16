#!/bin/bash
# mods_free_sim_ui.sh [EVIDENCE_DIR]   (env BIN = the ui_shot to run, default build/ui-shot/ui_shot, PLAT = OG|PLUS|MINI for the labels)
#
# G10 free routing modulators (core/source/instrMods.h free slots, project.mtff instr.N.mod.K) on the real firmware code of this tree (ui_shot).
# The slots are set here with the ui_shot command `modslot` or a project.mtff line (the G11 page has its own sim, mods_page_sim.sh), the engine is read with `poke freemods`.
# The same script runs on the Tracker (default), the Tracker+ and the Mini simulator (microtune_p3_imx_sim.sh PLUS|MINI mods_free_sim_ui.sh).
#   1  the engine: a voice wakes for an instrument with a slot only, an LFO sum moves while the note plays, an ADSR holds and releases at
#      the note off, mod of mod by slot order, a note of an instrument without slots puts the voice back to sleep
#   2  the sound: an LFO on Volume, Pan, Cutoff, Loop Start, Length and the sends each changes the output, a slot of amount 0 plays exactly
#      the sound of no slot, mod of mod changes the sound of a slot of amount 0
#   3  project.mtff: a save writes one instr.N.mod.K line per slot and nothing for a project without slots, a reload brings the slots back and
#      plays exactly what the command set slots played, malformed lines leave the slot Off
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLAT="${PLAT:-OG}"
[ -x "$BIN" ] || { echo "mods_free_sim_ui.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
EVD="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/mods_free_sim_ui.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
# run NAME SCRIPT [MTFF]: one run on a fresh card, the optional project.mtff text is the Workspace file at start
run() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    if [ -n "${3:-}" ]; then UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$sd/Workspace/project.mtff"; fi
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    local r=$?; [ $r = 0 ] || { echo "  note: $1 exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$1.err")"; }
}
fmods() { grep '^freemods ' "$WORK/poke.out"; }
# field N of the sums after the bar: 1 active, 2 touched, 3.. the sums Vol Pan Cut Res Fine Pos LoopSt Length Delay Reverb
sumf() { sed 's/.*| //' | awk -v f="$1" '{print $f}'; }
BASE="sampletonehz 0 440 20000; sampletonehz 1 660 20000; instr 0"
ST="setstep 0 0 60 0 0 0 0 0; patlen 16; audio 1"

echo "### 1: the engine"
rm -f "$WORK/poke.out"
# slot 1: Triangle LFO 0.8 Hz on Cutoff, slot 2: ADSR on Pan (attack 0, decay 20, sustain 128, release 60)
run eng "$BASE; modslot 0 1 4 3 100 0 1 96 0 0; modslot 0 2 2 2 100 0 20 128 60 0; setstep 0 0 60 0 0 0 0 0; setstep 0 8 60 1 0 0 0 0; patlen 16; audio 1; poke freemods 0 0; tap Play; wait 100; poke freemods 0 0; wait 200; poke freemods 0 0; wait 200; poke freemods 0 0; tap Play; wait 60; poke freemods 0 0; wait 600; poke freemods 0 0"
mapfile -t R < <(fmods)
check "the slots are set: 4.3.100 2.2.100" "$(echo "${R[0]}" | grep -q '^freemods 4.3.100 2.2.100 0.0.0 0.0.0' && echo ok || echo "got ${R[0]}")"
check "the voice sleeps before the first note" "$([ "$(echo "${R[0]}" | sumf 1)" = 0 ] && echo ok || echo "got ${R[0]}")"
c1=$(echo "${R[1]}" | sumf 5); c2=$(echo "${R[2]}" | sumf 5); c3=$(echo "${R[3]}" | sumf 5)
check "the note wakes the voice, the LFO sum on Cutoff moves ($c1 $c2 $c3)" "$([ "$(echo "${R[1]}" | sumf 1)" = 1 ] && [ "$c1" != "$c2" ] && [ "$c2" != "$c3" ] && echo ok || echo "got ${R[1]} / ${R[2]} / ${R[3]}")"
p2=$(echo "${R[2]}" | sumf 4); p3=$(echo "${R[3]}" | sumf 4)
check "the ADSR on Pan holds its sustain while the note is held ($p2 $p3)" "$([ "$p2" = 0.5020 ] && [ "$p3" = 0.5020 ] && echo ok || echo "got $p2 $p3")"
p5=$(echo "${R[5]}" | sumf 4)
check "Stop releases it: Pan back to 0 after the release ($p5)" "$([ "$p5" = 0.0000 ] && echo ok || echo "got ${R[5]}")"
rm -f "$WORK/poke.out"
# slot 1 -> Mod 2 (Tracking note, low = high = +100 %, amount 50), slot 2 Tracking on Pan with amount 20: 0.2 + 0.5 = 0.7. Slot 3 -> Mod 2 too, earlier: ignored
run mom "$BASE; modslot 0 1 5 12 50 0 255 255 0 0; modslot 0 2 5 2 20 0 255 255 0 0; modslot 0 3 5 12 100 0 255 255 0 0; modslot 1 1 0 0 0 0 0 0 0 0; $ST; setstep 0 4 60 1 0 0 0 0; tap Play; wait 100; poke freemods 0 0; wait 400; poke freemods 0 0; tap Play"
mapfile -t R < <(fmods)
check "mod of mod: slot 1 lifts the amount of slot 2 (Pan 0.7), slot 3 (an earlier target) is ignored" "$([ "$(echo "${R[0]}" | sumf 4)" = 0.7000 ] && echo ok || echo "got ${R[0]}")"
check "a note of an instrument without slots puts the voice back to sleep, the sums are cleared" "$([ "$(echo "${R[1]}" | sumf 1)" = 0 ] && [ "$(echo "${R[1]}" | sumf 4)" = 0.0000 ] && echo ok || echo "got ${R[1]}")"

echo "### 2: the sound"
play() { echo "wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wait 300; wav off"; }
LOOPED="playmode 0 1"
run none "$BASE; $ST; $(play none)"
run zero "$BASE; modslot 0 1 4 1 0 4 1 150 0 0; $ST; $(play zero)"
run vol "$BASE; modslot 0 1 4 1 100 4 1 150 0 0; $ST; $(play vol)"
run pan "$BASE; modslot 0 1 4 2 100 0 1 150 0 0; $ST; $(play pan)"
# Cutoff acts only with the filter on (as the fixed Cutoff envelope): the LP step FX (27) turns it on
FST="setstep 0 0 60 0 27 60 0 0; patlen 16; audio 1"
run cnone "$BASE; $FST; $(play cnone)"
run cut "$BASE; modslot 0 1 4 3 -100 0 1 150 0 0; $FST; $(play cut)"
# Resonance (as the instrument's own): the instrument filter on (ui_shot filteron)
run rnone "$BASE; filteron 0 0.25; $ST; $(play rnone)"
run res "$BASE; filteron 0 0.25; modslot 0 1 4 4 100 0 1 150 0 0; $ST; $(play res)"
run fine "$BASE; modslot 0 1 4 5 100 0 1 150 0 0; $ST; $(play fine)"
run del "$BASE; modslot 0 1 4 9 100 4 1 150 0 0; $ST; $(play del)"
run rev "$BASE; modslot 0 1 4 10 100 4 1 150 0 0; $ST; $(play rev)"
run lnone "$BASE; $LOOPED; $ST; $(play lnone)"
run lst "$BASE; $LOOPED; modslot 0 1 4 7 30 2 1 120 0 0; $ST; $(play lst)"
run len "$BASE; $LOOPED; modslot 0 1 4 8 -30 2 1 120 0 0; $ST; $(play len)"
run mom0 "$BASE; modslot 0 2 4 1 0 4 1 150 0 0; $ST; $(play mom0)"
run mom1 "$BASE; modslot 0 1 5 12 100 0 255 255 0 0; modslot 0 2 4 1 0 4 1 150 0 0; $ST; $(play mom1)"
h() { tail -c +45 "$WORK/$1.wav" | head -c 229320 | shasum -a 256 | cut -c1-16; }
same() { if [ -s "$WORK/$1.wav" ] && [ "$(h $1)" = "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav differ"; fi; }
diff2() { if [ -s "$WORK/$1.wav" ] && [ -s "$WORK/$2.wav" ] && [ "$(h $1)" != "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav are equal or empty"; fi; }
sz=$(stat -f %z "$WORK/none.wav" 2>/dev/null || echo 0)
check "the plain note sounds ($sz bytes)" "$([ "$sz" -gt 100000 ] && echo ok || echo "only $sz bytes")"
check "a slot of amount 0 plays exactly the sound of no slot" "$(same none zero)"
for d in vol pan del rev; do check "an LFO on $d changes the sound" "$(diff2 none $d)"; done
check "an LFO on Cutoff changes a filtered sound" "$(diff2 cnone cut)"
check "an LFO on Resonance changes a filtered sound" "$(diff2 rnone res)"
check "an LFO on Finetune changes the sound" "$(diff2 none fine)"
check "an LFO on Loop Start changes a looped sound" "$(diff2 lnone lst)"
check "an LFO on Length (Loop End) changes a looped sound" "$(diff2 lnone len)"
check "Loop Start and Length are different destinations" "$(diff2 lst len)"
check "mod of mod: slot 1 on the amount of a silent slot 2 makes it move the volume" "$(diff2 mom0 mom1)"
check "mod of mod: the silent slot alone is the plain sound" "$(same none mom0)"

echo "### 3: project.mtff"
rm -f "$WORK/poke.out"
run save "$BASE; modslot 0 1 4 1 -40 1 2 96 0 0; modslot 0 4 2 11 100 5 6 7 8 9; modslot 47 2 5 10 7 1 0 255 0 0; wait 100; poke projsave; cat Workspace/project.mtff"
check "a save writes the three slots as instr.N.mod.K lines" "$([ "$(grep -cE '^instr\.1\.mod\.1 4 1 -40 1 2 96 0 0$|^instr\.1\.mod\.4 2 11 100 5 6 7 8 9$|^instr\.48\.mod\.2 5 10 7 1 0 255 0 0$' "$WORK/save.out")" = 3 ] && echo ok || echo "$(grep 'mod' "$WORK/save.out" | tr '\n' ' ')")"
rm -f "$WORK/poke.out"
run nosave "$BASE; wait 100; poke projsave; cat Workspace/project.mtff"
check "a project without slots writes no mod line" "$(grep -q '\.mod\.' "$WORK/nosave.out" && echo "a mod line was written" || echo ok)"
rm -f "$WORK/poke.out"
run reload "$BASE; poke freemods 0 0; poke freemods 1 0; poke freemods 2 0" 'tffproj 1\ninstr.1.mod.1 4 1 100 4 1 150 0 0\ninstr.1.mod.3 3 8 -100 255 255 255 255 255\ninstr.2.mod.1 7 1 0 0 0 0 0 0\ninstr.2.mod.2 1 15 0 0 0 0 0 0\ninstr.2.mod.3 1 1 101 0 0 0 0 0\ninstr.3.mod.5 1 1 5 0 0 0 0 0\ninstr.3.mod.1 1 1 5 0 0 0 0 256\n'
mapfile -t R < <(fmods)
check "a reload brings instr.1 back (LFO on Volume, Drum on Length)" "$(echo "${R[0]}" | grep -q '^freemods 4.1.100 0.0.0 3.8.-100 0.0.0' && echo ok || echo "got ${R[0]}")"
check "type 7, dest 15, amount 101, slot 5 and a param of 256 leave the slots Off" "$(echo "${R[1]}" | grep -q '^freemods 0.0.0 0.0.0 0.0.0 0.0.0' && echo "${R[2]}" | grep -q '^freemods 0.0.0 0.0.0 0.0.0 0.0.0' && echo ok || echo "got ${R[1]} / ${R[2]}")"
run mtvol "$BASE; $ST; $(play mtvol)" 'tffproj 1\ninstr.1.mod.1 4 1 100 4 1 150 0 0\n'
check "instr.1.mod.1 from the file plays what the command set slot played" "$(same mtvol vol)"
if [ -n "$EVD" ]; then for f in none vol pan cut lst len mom1; do cp "$WORK/$f.wav" "$EVD/modsfree_${PLAT}_$f.wav"; done; fi
echo "### 4: volume shapes and LFO Once (volshapes round)"
# lfoenv N SLOT SHAPE SPEED ONCE VAR: slot 0 = Amp (Volume), 5 = Finetune. Shapes 0 Rev Saw, 1 Saw, 2 Triangle, 3 Square, 4 Random. Amp speed 7 and Finetune
# speed 12 are one period of about 225 ms. The 1.5 s capture holds about 6 periods, the notes are held until Stop.
VW() { python3 -I "$HERE/volshapes_wav.py" "$@"; }
run vsaw "$BASE; lfoenv 0 0 1 7 0 0; $ST; $(play vsaw)"
run vexpup "$BASE; lfoenv 0 0 1 7 0 1; $ST; $(play vexpup)"
run vrsaw "$BASE; lfoenv 0 0 0 7 0 0; $ST; $(play vrsaw)"
run vexpdn "$BASE; lfoenv 0 0 0 7 0 2; $ST; $(play vexpdn)"
run vdrunk "$BASE; lfoenv 0 0 4 7 0 3; $ST; $(play vdrunk)"
run vtri "$BASE; lfoenv 0 0 2 7 0 0; $ST; $(play vtri)"
run vtrio "$BASE; lfoenv 0 0 2 7 1 0; $ST; $(play vtrio)"
run vsqo "$BASE; lfoenv 0 0 3 7 1 0; $ST; $(play vsqo)"
run vrndo "$BASE; lfoenv 0 0 4 7 1 0; $ST; $(play vrndo)"
run vexpupmt "$BASE; lfoenv 0 0 1 7 0 -1; $ST; $(play vexpupmt)" 'tffproj 1\ninstr.1.mods 0 0 0 0 0 0 0 0 1\n'
check "Volume Exp Up: the ramp starts slower than the Saw (lower mean level over the first periods)" "$(VW mean_below "$WORK/vexpup.wav" "$WORK/vsaw.wav" 0 900 0.85)"
check "Volume Exp Up goes on looping (the level is back up at 1.0 to 1.3 s)" "$(VW peak_in "$WORK/vexpup.wav" 1000 1300)"
check "Volume Exp Down: the fall is faster than the Rev Saw" "$(VW mean_below "$WORK/vexpdn.wav" "$WORK/vrsaw.wav" 0 900 0.85)"
check "Volume Exp Down goes on looping (the level is back up at 1.0 to 1.3 s)" "$(VW peak_in "$WORK/vexpdn.wav" 1000 1300)"
check "Volume Drunk: the level holds for a period and steps, no jump over 40 % of the peak" "$(VW stepped "$WORK/vdrunk.wav" 50 1300 3)"
check "Volume Triangle Once: one swell, then the voice is over" "$(VW silent_after "$WORK/vtrio.wav" 450)"
check "Volume Triangle looping goes on (the stock shape is not Once)" "$(VW sounding "$WORK/vtri.wav" 450 1300)"
check "Volume Square Once: the high half, then the voice is over" "$(VW silent_after "$WORK/vsqo.wav" 300)"
check "Volume Random Once: one level for the whole note" "$(VW constant "$WORK/vrndo.wav" 100 1300 0.01)"
check "Volume Exp Up from project.mtff (instr.1.mods bit 0-1) plays what the command set" "$(same vexpup vexpupmt)"
for t in tri:2 sq:3 rnd:4; do
    n=${t%%:*}; sh=${t##*:}
    run f${n} "$BASE; lfoenv 0 5 $sh 12 0 0; $ST; $(play f${n})"
    run f${n}o "$BASE; lfoenv 0 5 $sh 12 1 0; $ST; $(play f${n}o)"
done
check "Finetune Triangle Once: the pitch moves for one period" "$(VW zc_moves "$WORK/ftrio.wav" 0 300 8)"
check "Finetune Triangle Once: the end value holds (pitch constant from 0.5 s)" "$(VW zc_constant "$WORK/ftrio.wav" 500 1400 4)"
check "Finetune Triangle looping keeps moving after 0.5 s" "$(VW zc_moves "$WORK/ftri.wav" 500 1400 8)"
check "Finetune Square Once: the end value holds (pitch constant from 0.5 s)" "$(VW zc_constant "$WORK/fsqo.wav" 500 1400 4)"
check "Finetune Square looping keeps moving after 0.5 s" "$(VW zc_moves "$WORK/fsq.wav" 500 1400 8)"
check "Finetune Random Once: one value for the note (pitch constant from 0.1 s)" "$(VW zc_constant "$WORK/frndo.wav" 100 1400 4)"
check "Finetune Random looping keeps drawing new values" "$(VW zc_moves "$WORK/frnd.wav" 100 1400 8)"
# the G10 free slot LFO: Drunk is its shape 8 (Exp up and Exp down are 6 and 7, Once is its trigger 3)
run sdrunk "$BASE; modslot 0 1 4 5 100 8 1 200 0 0; $ST; $(play sdrunk)"
run sonce "$BASE; modslot 0 1 4 5 100 0 3 200 0 0; $ST; $(play sonce)"
run sexp "$BASE; modslot 0 1 4 5 100 6 1 200 0 0; $ST; $(play sexp)"
check "free slot LFO Drunk: the pitch steps" "$(VW zc_stepped "$WORK/sdrunk.wav" 100 1400 4)"
check "free slot LFO Once (trigger 3) on a Triangle: the end value holds" "$(VW zc_constant "$WORK/sonce.wav" 500 1400 4)"
check "free slot LFO Exp up (shape 6) moves the pitch" "$(VW zc_moves "$WORK/sexp.wav" 0 1400 8)"
run vsave "$BASE; lfoenv 0 0 1 7 0 1; lfoenv 0 5 3 12 1 3; wait 100; poke projsave; cat Workspace/project.mtff"
check "a save writes the Amp variant (Exp Up) and the Finetune variant (Drunk) in instr.1.mods (bits 0-1 and 10-11 = 3073)" "$(grep -qE '^instr\.1\.mods 0 0 0 0 0 0 0 0 3073$' "$WORK/vsave.out" && echo ok || echo "got $(grep 'mods' "$WORK/vsave.out")")"
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks, $PLAT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks, $PLAT)"; exit 1
