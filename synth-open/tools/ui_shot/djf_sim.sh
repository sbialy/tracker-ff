#!/bin/bash
# djf_sim.sh
#
# The DJ filter on the master bus (m8g-djf: step FX DJF id 60, MIDI CC 89 knob and CC 90 resonance, core/AudioEngine/djf_dsp.h and DjFilter.h).
#   A. the DSP on the host (synth-open/tools/djf_dsp_test.cpp, the code of the firmware): response, resonance, stability, the knob maths, the control state
#   B. the real firmware code of this tree (ui_shot): a synth note (ACD, note 60, about 259 Hz) through the audio graph (limiter, DJ filter, final mixer), the level of the
#      final mix per block (audiostat dump). The DJF step FX on any track, the centre is bit exact, the CC knob, Stop gives the knob back,
#      the FX is no FX for the grid of older firmware (id 60 in the list, name, default and range)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)". SAN=address,undefined: the sanitizer build.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"  # UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests)
WORK="$(mktemp -d "${TMPDIR:-/tmp}/djf_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }

# A. the DSP on the host
CXX="${HOST_CXX:-clang++}"
if "$CXX" -std=c++20 -O2 -ffp-contract=off -I "$ROOT/core/AudioEngine" "$HERE/../djf_dsp_test.cpp" -o "$WORK/dsp" 2>"$WORK/dsp.cc.log"; then
    "$WORK/dsp" > "$WORK/dsp.out"; rc=$?
    grep -E '^(ok|FAIL|info)' "$WORK/dsp.out"
    n=$(grep -c '^ok' "$WORK/dsp.out"); f=$(grep -c '^FAIL' "$WORK/dsp.out")
    checks=$((checks+n+f)); fails=$((fails+f))
    [ "$rc" -eq 0 ] || [ "$f" -gt 0 ] || check "the DSP test exits clean" "exit $rc"
else
    check "the DSP test compiles" "$(tail -5 "$WORK/dsp.cc.log")"
fi

# B. the firmware graph. play MS "setup" -> the blocks of the final mix. Tempo 120: one step is 125 ms = 43 blocks.
S="instr 64;"
play() {
    local sd="$WORK/$1"; rm -rf "$sd"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $3 audio 1; audiostat 1; tap Play; wait $2; tap Play; audiostat 0; audiostat dump" 2>"$WORK/$1.err" | grep -E '^blk '
}
# rms FILE A B -> the mean level of blocks A..B (integer)
rms() { python3 -I - "$1" "$2" "$3" <<'PY'
import sys
rows=[l.split() for l in open(sys.argv[1])]
a,b=int(sys.argv[2]),int(sys.argv[3])
w=[float(r[3]) for r in rows[a:b+1]]
print("%d" % round(sum(w)/len(w)) if w else "-1")
PY
}
# the block level lines identical in A..B of two files (bit exact test: same level to the digit)
same() { python3 -I - "$1" "$2" "$3" "$4" <<'PY'
import sys
a=[l.split()[3:6] for l in open(sys.argv[1])]; b=[l.split()[3:6] for l in open(sys.argv[2])]
lo,hi=int(sys.argv[3]),int(sys.argv[4])
print("yes" if a[lo:hi+1]==b[lo:hi+1] and len(a)>hi else "no")
PY
}
inband() { [ "$1" -ge "$2" ] && [ "$1" -le "$3" ]; }

N=$((43*12))   # 12 steps
play base 1700 "$S setstep 0 0 60 64 0 0 0 0;" > "$WORK/base.txt"
R0=$(rms "$WORK/base.txt" 20 150)
check "the reference tone is audible (rms $R0)" "$([ "$R0" -ge 3000 ] && echo ok || echo "rms $R0")"

# 1. the centre value 128: the FX is on, the blocks are bit identical to the run without it
play c128 1700 "$S setstep 0 0 60 64 60 128 0 0;" > "$WORK/c128.txt"
check "DJF 128 (off): every block of the run is the same as without the FX" "$([ "$(same "$WORK/base.txt" "$WORK/c128.txt" 0 150)" = yes ] && echo ok || echo "levels differ")"
# 2. low-pass 20: the 259 Hz note is cut (cutoff about 110 Hz)
play lp10 1700 "$S setstep 0 0 60 64 60 10 0 0;" > "$WORK/lp10.txt"
r=$(rms "$WORK/lp10.txt" 60 150)
check "DJF 10 (low-pass, closed): the 259 Hz note is down more than 12 dB (rms $r of $R0)" "$([ "$r" -le $((R0/4)) ] && echo ok || echo "rms $r")"
# 3. low-pass 120: almost open, the tone passes
play lp120 1700 "$S setstep 0 0 60 64 60 120 0 0;" > "$WORK/lp120.txt"
r=$(rms "$WORK/lp120.txt" 60 150)
check "DJF 120 (low-pass, almost open): the tone passes within 5 % (rms $r of $R0)" "$(inband "$r" $((R0*95/100)) $((R0*105/100)) && echo ok || echo "rms $r")"
# 4. high-pass 235: the tone is cut (cutoff about 3 kHz)
play hp235 1700 "$S setstep 0 0 60 64 60 235 0 0;" > "$WORK/hp235.txt"
r=$(rms "$WORK/hp235.txt" 60 150)
check "DJF 235 (high-pass): the 259 Hz note is down more than 12 dB (rms $r of $R0)" "$([ "$r" -le $((R0/4)) ] && echo ok || echo "rms $r")"
# 5. high-pass 129: almost open
play hp129 1700 "$S setstep 0 0 60 64 60 129 0 0;" > "$WORK/hp129.txt"
r=$(rms "$WORK/hp129.txt" 60 150)
check "DJF 129 (high-pass, almost open): the tone passes within 5 % (rms $r of $R0)" "$(inband "$r" $((R0*95/100)) $((R0*105/100)) && echo ok || echo "rms $r")"
# 6. the FX from another track (track 2, step 0, an empty step) and the sweep back: LP 20 on step 0, off (128) on step 4 (block 172)
play any 2500 "$S setstep 0 0 60 64 0 0 0 0; setstep 1 0 -1 0 60 10 0 0; setstep 1 8 -1 0 60 128 0 0;" > "$WORK/any.txt"
a=$(rms "$WORK/any.txt" 60 330); b=$(rms "$WORK/any.txt" 380 430)
check "DJF on an empty step of track 2: the tone of track 1 is cut (rms $a)" "$([ "$a" -le $((R0/4)) ] && echo ok || echo "rms $a")"
check "DJF 128 on step 8 brings it back after the smoothing (rms $b of $R0)" "$(inband "$b" $((R0*95/100)) $((R0*105/100)) && echo ok || echo "rms $b")"
# 7. a smooth fade, no jump: the largest step of the block level while the knob moves is under 35 % of the tone level
python3 -I - "$WORK/any.txt" "$R0" > "$WORK/jump.txt" <<'PY'
import sys
rows=[float(l.split()[3]) for l in open(sys.argv[1])]
r0=float(sys.argv[2])
seg=rows[340:400]
print(max(abs(seg[i+1]-seg[i]) for i in range(len(seg)-1))/r0)
PY
check "the way back is smooth (largest block to block step $(cat "$WORK/jump.txt") of the tone level)" "$(python3 -I -c "import sys;sys.exit(0 if float(open('$WORK/jump.txt').read())<0.35 else 1)" && echo ok || echo "jump")"
# 8. the MIDI knob: CC 89 value 0 closes (low-pass), CC 89 value 64 is the centre, CC 90 is the resonance (no jump, still finite). The CC channel and mode
# default to all channels, USB (midicc CH NUMBER VALUE)
play ccmuted 1700 "$S ccin 1 1; midicc 1 89 0; setstep 0 0 60 64 0 0 0 0;" > "$WORK/ccmuted.txt"
r=$(rms "$WORK/ccmuted.txt" 60 150)
check "CC 89 value 0: the knob closes the low-pass (rms $r of $R0)" "$([ "$r" -le $((R0/4)) ] && echo ok || echo "rms $r")"
play cccentre 1700 "$S ccin 1 1; midicc 1 89 0; midicc 1 89 64; setstep 0 0 60 64 0 0 0 0;" > "$WORK/cccentre.txt"
check "CC 89 value 64 is the centre: the tone is the reference again" "$([ "$(same "$WORK/base.txt" "$WORK/cccentre.txt" 30 150)" = yes ] && echo ok || echo "levels differ")"
play cchp 1700 "$S ccin 1 1; midicc 1 89 127; setstep 0 0 60 64 0 0 0 0;" > "$WORK/cchp.txt"
r=$(rms "$WORK/cchp.txt" 60 150)
check "CC 89 value 127: the knob closes the high-pass (rms $r of $R0)" "$([ "$r" -le $((R0/4)) ] && echo ok || echo "rms $r")"
# 9. the step FX wins over the knob while the pattern plays: the knob is closed (CC 0), the FX at step 0 opens it (128)
play fxwins 1700 "$S ccin 1 1; midicc 1 89 0; setstep 0 0 60 64 60 128 0 0;" > "$WORK/fxwins.txt"
r=$(rms "$WORK/fxwins.txt" 60 150)
check "DJF 128 on a closed knob: the FX wins while it plays (rms $r of $R0)" "$(inband "$r" $((R0*95/100)) $((R0*105/100)) && echo ok || echo "rms $r")"
# 10. Stop gives the knob back: the same session plays the FX pattern, stops, clears the FX and plays again: the closed knob is back
sd="$WORK/stopback"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $S ccin 1 1; midicc 1 89 0; setstep 0 0 60 64 60 128 0 0; audio 1; tap Play; wait 800; tap Play; wait 300; setstep 0 0 60 64 0 0 0 0; audiostat 1; tap Play; wait 1200; tap Play; audiostat 0; audiostat dump" 2>"$WORK/stopback.err" | grep -E '^blk ' > "$WORK/stopback.txt"
r=$(rms "$WORK/stopback.txt" 60 120)
check "after Stop the knob is back: the second play without the FX is closed again (rms $r)" "$([ "$r" -le $((R0/4)) ] && echo ok || echo "rms $r")"
# 10b. the resonance: knob 39 puts the low-pass cutoff at about 259 Hz (the note), CC 90 at 127 lifts the peak: the level rises by 2x or more against CC 90 at 0
play resa 1700 "$S ccin 1 1; midicc 1 90 0; setstep 0 0 60 64 60 39 0 0;" > "$WORK/resa.txt"
play resb 1700 "$S ccin 1 1; midicc 1 90 127; setstep 0 0 60 64 60 39 0 0;" > "$WORK/resb.txt"
ra=$(rms "$WORK/resa.txt" 60 150); rb=$(rms "$WORK/resb.txt" 60 150)
check "CC 90 (resonance) lifts the peak at the cutoff (rms $ra -> $rb)" "$([ "$rb" -ge $((ra*2)) ] && echo ok || echo "rms $ra $rb")"
# 11. the list: the FX has id 60, its range is 0..255, the default is 64 (fxnames_test.sh and fxdesc_test.sh pin the names and the text)
out=$(ASAN_OPTIONS=detect_leaks=0 "$BIN" "$WORK/grid" "wait 500; setstep 0 0 60 64 60 255 0 0; setstep 0 1 60 0 60 128 0 0; step 0 0; step 0 1; grid 0 0; grid 0 1" 2>/dev/null | grep -E '^(step|grid) ')
check "the grid keeps FX 60 with value 255" "$([ "$(sed -n 1p <<<"$out")" = "step 0 0 note 60 instr 64 fx0 60:255 fx1 0:0" ] && echo ok || echo "got: $(sed -n 1p <<<"$out")")"
cell0=$(grep "^grid 0 0 " <<<"$out" | sed 's/.* fx0 \[\([^]]*\)\].*/\1/'); cell1=$(grep "^grid 0 1 " <<<"$out" | sed 's/.* fx0 \[\([^]]*\)\].*/\1/')
check "the grid cells read the letter 5 and the value" "$([ "$cell0" = "5255" ] && [ "$cell1" = "5128" ] && echo ok || echo "got '$cell0' '$cell1'")"

# 12. the filter type DJT (G13: LP:HP 0, LP:BANDSTOP 1, BANDSTOP:HP 2, the page DJ Filter of Master > Limiter, "djtype N" in the sim). The note is 259 Hz.
#     knob 39 puts the low side cutoff (a band stop's centre too) at 259 Hz, knob 182 the high side one
play t1lp 1700 "djtype 1; $S setstep 0 0 60 64 60 10 0 0;" > "$WORK/t1lp.txt"
check "DJT 1 (LP:BANDSTOP) knob 10: the low side is the low-pass of LP:HP, block for block" "$([ "$(same "$WORK/lp10.txt" "$WORK/t1lp.txt" 0 150)" = yes ] && echo ok || echo "levels differ")"
play t2hp 1700 "djtype 2; $S setstep 0 0 60 64 60 235 0 0;" > "$WORK/t2hp.txt"
check "DJT 2 (BANDSTOP:HP) knob 235: the high side is the high-pass of LP:HP, block for block" "$([ "$(same "$WORK/hp235.txt" "$WORK/t2hp.txt" 0 150)" = yes ] && echo ok || echo "levels differ")"
for t in 1 2; do
    play tc$t 1700 "djtype $t; $S setstep 0 0 60 64 60 128 0 0;" > "$WORK/tc$t.txt"
    check "DJT $t at the centre 128: every block is the same as without the FX (bit exact, 0 CPU)" "$([ "$(same "$WORK/base.txt" "$WORK/tc$t.txt" 0 150)" = yes ] && echo ok || echo "levels differ")"
done
play t2bs 1700 "djtype 2; $S setstep 0 0 60 64 60 39 0 0;" > "$WORK/t2bs.txt"
r=$(rms "$WORK/t2bs.txt" 60 150)
check "DJT 2 (BANDSTOP:HP) knob 39: the band stop on the 259 Hz note takes it down (rms $r of $R0)" "$([ "$r" -le $((R0/2)) ] && echo ok || echo "rms $r")"
play t1bs 1700 "djtype 1; $S setstep 0 0 60 64 60 182 0 0;" > "$WORK/t1bs.txt"
r=$(rms "$WORK/t1bs.txt" 60 150)
check "DJT 1 (LP:BANDSTOP) knob 182: the band stop on the 259 Hz note takes it down (rms $r of $R0)" "$([ "$r" -le $((R0/2)) ] && echo ok || echo "rms $r")"
play t0bs 1700 "$S setstep 0 0 60 64 60 182 0 0;" > "$WORK/t0bs.txt"
r=$(rms "$WORK/t0bs.txt" 60 150)
check "DJT 0 (LP:HP) knob 182: the same knob is a high-pass that leaves the note ($r of $R0), the type changed the sound" "$(inband "$r" $((R0*60/100)) $((R0*130/100)) && [ "$r" -gt $((R0/2)) ] && echo ok || echo "rms $r")"
play t1far 1700 "djtype 1; $S setstep 0 0 60 64 60 235 0 0;" > "$WORK/t1far.txt"
r=$(rms "$WORK/t1far.txt" 60 150)
check "DJT 1 knob 235: the band stop at 3 kHz leaves the 259 Hz note (rms $r of $R0)" "$(inband "$r" $((R0*80/100)) $((R0*120/100)) && echo ok || echo "rms $r")"
play t2res 1700 "djtype 2; $S ccin 1 1; midicc 1 90 127; setstep 0 0 60 64 60 39 0 0;" > "$WORK/t2res.txt"
rb=$(rms "$WORK/t2res.txt" 60 150); ra=$(rms "$WORK/t2bs.txt" 60 150)
check "DJR (CC 90) narrows the band stop: the note comes back with the resonance up (rms $ra -> $rb)" "$([ "$rb" -ge $((ra*2)) ] && echo ok || echo "rms $ra $rb")"
# 12b. the page: Master > F4 Limiter > F7 DJ Filter, F1 the knob, F2 the resonance, F3 the type (encoder steps, LP:HP LP:BS BS:HP)
sd="$WORK/pagert"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $S setstep 0 0 60 64 0 0 0 0; tap Master; wait 800; tap F4; wait 600; tap F7; wait 600; tap F1; enc 54; tap Right; tap Right; enc 1; wait 300; tap Pattern; wait 300; audio 1; audiostat 1; tap Play; wait 1700; tap Play; audiostat 0; audiostat dump" 2>"$WORK/pagert.err" | grep -E '^blk ' > "$WORK/pagert.txt"
r=$(rms "$WORK/pagert.txt" 60 150)
check "the page: knob 182 and DJ Type LP:BS set with the real keys cut the note like the FX does (rms $r of $R0)" "$([ "$r" -le $((R0/2)) ] && echo ok || echo "rms $r")"
sd="$WORK/pagert2"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tap Master; wait 800; tap F4; wait 600; tap F7; wait 600; tap F1; enc 54; tap Right; tap Right; enc 1; enc -1; wait 300; tap Pattern; wait 300; $S setstep 0 0 60 64 0 0 0 0; audio 1; audiostat 1; tap Play; wait 1700; tap Play; audiostat 0; audiostat dump" 2>"$WORK/pagert2.err" | grep -E '^blk ' > "$WORK/pagert2.txt"
r=$(rms "$WORK/pagert2.txt" 60 150)
check "the page: the type back to LP:HP, the same knob 182 is the high-pass again (rms $r of $R0)" "$(inband "$r" $((R0*60/100)) $((R0*130/100)) && echo ok || echo "rms $r")"

new=$(cat "$WORK"/*.err 2>/dev/null | grep "SUMMARY" | sort | uniq -c)
if [ -n "$new" ]; then fails=$((fails+1)); echo "FAIL  sanitizer report in a run:"; echo "$new"; fi
echo
echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; else echo "RESULT: RED ($fails failing)"; exit 1; fi
