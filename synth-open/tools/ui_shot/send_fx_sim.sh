#!/bin/bash
# send_fx_sim.sh [BIN]
#
# The send effect step FX (gapfill-g12, core/AudioEngine/send_fx.h): ids 64..71 XDT (Delay time), XDF (Delay feedback), XRS (Reverb size),
# XRD (Reverb damping), XRZ (Reverb freeze), VMX (ModFX volume), VDE (Delay volume), VRE (Reverb volume), on the real firmware code of this
# tree (ui_shot) on the Mac. Runs on the OG, Tracker+ and Mini sims alike (BIN = build/ui-shot, ui-shot-plus or ui-shot-mini ui_shot).
#   1  every FX moves its parameter while the pattern plays (poke sendfx), Stop puts every value back to the line read before Play
#   2  freeze: XRZ 1 holds the reverb (decay 1, no damping, no input), an XRS under the freeze waits, XRZ 0 lets go with the XRS size
#   3  audio: a frozen reverb keeps its tail level while the reference decays, VDE 0 / VRE 0 / VMX 0 play exactly like no send at all
#   5  the same FX in table rows (gapfill-tblpick): the rows of a table on a sample and a synth track set the parameters like the step FX,
#      Stop puts them back, XRZ in a row freezes, a Chance FX gates the cell, VDE 0 in the row of the note plays like no delay send
#   4  (OLD_BIN set: the sim of the base tree) a project with the new ids plays on the base exactly like the project without them (the
#      old firmware shows and plays them as no FX), and a project without them plays the same on both (the send paths are bit exact)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
OLD_BIN="${OLD_BIN:-}"
[ -x "$BIN" ] || { echo "send_fx_sim.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/send_fx_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }

XDT=64; XDF=65; XRS=66; XRD=67; XRZ=68; VMX=69; VDE=70; VRE=71
DSEND=30; RSEND=32; MSEND=61

# state SETUP -> three poke lines: before Play, while playing (600 ms in), after Stop
state() {
    local sd="$WORK/sd_state"; rm -rf "$sd"; rm -f "$WORK/poke.out"
    ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $1 poke sendfx; audio 1; tap Play; wait 600; poke sendfx; tap Play; wait 300; poke sendfx" >/dev/null 2>&1
    grep '^sendfx ' "$WORK/poke.out" 2>/dev/null
}
field() { echo "$1" | awk -v k="$2" '{for(i=1;i<NF;i++) if($i==k){print $(i+1); exit}}'; }
# wav BIN NAME SETUP MS: one render of MS ms of Play into $WORK/NAME.wav
wav() {
    local sd="$WORK/sd_$2"; rm -rf "$sd"
    ASAN_OPTIONS=detect_leaks=0 "$1" "$sd" "wait 500; $3 audio 1; wav $WORK/$2.wav; tap Play; wait $4; tap Play; wav off" >"$WORK/$2.out" 2>&1
}
# rmsw NAME FROM TO -> RMS of the left channel between FROM and TO ms after the start of the file
rmsw() { python3 -I - "$WORK/$1.wav" "$2" "$3" <<'PY'
import sys, struct, math
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 4
x = struct.unpack('<%dh' % (n * 2), d[:n * 4])[0::2]
a = int(sys.argv[2]) * 441 // 10; b = min(n, int(sys.argv[3]) * 441 // 10)
w = x[a:b]
print("%.1f" % math.sqrt(sum(v * v for v in w) / max(1, len(w))))
PY
}
# same NAME1 NAME2 TEXT [BYTES]: the two renders are equal (over the first BYTES only, if given)
same() {
    if [ -s "$WORK/$1.wav" ] && cmp -s ${4:+-n $4} "$WORK/$1.wav" "$WORK/$2.wav"; then check "$3" ok
    else check "$3" "$1.wav and $2.wav differ ($(cmp ${4:+-n $4} "$WORK/$1.wav" "$WORK/$2.wav" 2>&1 | head -1))"; fi
}

echo "### 1: every FX moves its parameter while playing, Stop puts it back"
ALL="sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $XDT 12 $XDF 80; setstep 1 0 -1 0 $XRS 90 $XRD 10; setstep 2 0 -1 0 $VMX 50 $VDE 40; setstep 3 0 -1 0 $VRE 30 0 0;"
mapfile -t L < <(state "$ALL")
before="${L[0]:-}"; during="${L[1]:-}"; after="${L[2]:-}"
echo "      before: $before"; echo "      during: $during"; echo "      after:  $after"
check "three poke lines read" "$([ ${#L[@]} -eq 3 ] && echo ok || echo "${#L[@]} lines")"
check "before Play no FX holds a value (m0)" "$([ "$(field "$before" sendfx)" = m0 ] && echo ok || echo "$before")"
check "while playing the 7 FX hold (mask 239 = all but XRZ)" "$([ "$(field "$during" sendfx)" = m239 ] && echo ok || echo "$during")"
dt=$(field "$during" dt)
check "XDT 12 = 2 steps at 130 BPM = 230 ms (got $dt)" "$([ "${dt:-0}" -ge 229 ] && [ "${dt:-0}" -le 231 ] && echo ok || echo "dt $dt")"
check "XDF 80 = feedback 204 of 255 (got $(field "$during" fb))" "$([ "$(field "$during" fb)" = 204 ] && echo ok || echo "$during")"
check "XRS 90 = reverb time 0.900 (got $(field "$during" rt))" "$([ "$(field "$during" rt)" = 900 ] && echo ok || echo "$during")"
check "XRD 10 = low pass 0.900 (1 - damping, got $(field "$during" lp))" "$([ "$(field "$during" lp)" = 900 ] && echo ok || echo "$during")"
mx=$(field "$during" mx)
check "VMX 50 = ModFX return of the Mixer scale at 50 (0.1..0.6, got $mx)" "$([ "${mx:-0}" -ge 100 ] && [ "${mx:-0}" -le 600 ] && echo ok || echo "mx $mx")"
check "VDE 40 and VRE 30 = the volumes the sends use (got dv $(field "$during" dv) rv $(field "$during" rv))" "$([ "$(field "$during" dv)" = 40 ] && [ "$(field "$during" rv)" = 30 ] && echo ok || echo "$during")"
check "Stop puts every value back: the line after Stop equals the one before Play" "$([ -n "$before" ] && [ "$before" = "$after" ] && echo ok || echo "before '$before' after '$after'")"

echo "### 2: freeze"
mapfile -t F < <(state "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $XRZ 1 $XRS 90;")
fz="${F[1]:-}"
echo "      frozen: $fz"
check "XRZ 1 holds the reverb: time 1.000, low pass 1.000, input gain 0 (an XRS 90 on the same step waits)" "$([ "$(field "$fz" rt)" = 1000 ] && [ "$(field "$fz" lp)" = 1000 ] && [ "$(field "$fz" ig)" = 0 ] && echo ok || echo "$fz")"
check "Stop lets the freeze go: the line equals the one before Play" "$([ -n "${F[0]:-}" ] && [ "${F[0]}" = "${F[2]:-}" ] && echo ok || echo "before '${F[0]:-}' after '${F[2]:-}'")"
mapfile -t G < <(state "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $XRZ 1 $XRS 90; setstep 1 2 -1 0 $XRZ 0 0 0;")
uz="${G[1]:-}"
check "XRZ 0 two steps later lets go with the XRS size kept (time 0.900, input gain 0.100: $uz)" "$([ "$(field "$uz" rt)" = 900 ] && [ "$(field "$uz" ig)" = 100 ] && echo ok || echo "$uz")"

echo "### 3: audio"
# a tone cut at step 2 into the reverb (send 100), the freeze at step 6 (692 ms at 130 BPM) when the tail rings, 6 s of Play: the reference
# decays, the frozen tail stays at its level (it rises once as the damping goes, then holds) and does not grow
TONE="sampletonehz 0 220 6000; instr 0; setstep 0 0 60 0 $RSEND 100 0 0; setstep 0 2 -3 0 0 0 0 0;"
wav "$BIN" rref "$TONE" 3600
wav "$BIN" rfrz "$TONE setstep 1 6 -1 0 $XRZ 1 0 0;" 3600
a=$(rmsw rref 1000 2000); b=$(rmsw rref 2500 3500); c=$(rmsw rfrz 1000 2000); d=$(rmsw rfrz 2500 3500)
echo "      tail RMS 1-2 s / 2.5-3.5 s: reference $a / $b, frozen $c / $d"
check "the frozen tail holds: 2.5-3.5 s over 1-2 s is 0.7..1.3 (got $(awk -v x="$c" -v y="$d" 'BEGIN{printf "%.2f", (x>0)?y/x:0}'))" "$(awk -v x="$c" -v y="$d" 'BEGIN{exit !(x>200 && y/x>=0.7 && y/x<=1.3)}' && echo ok || echo "frozen $c / $d")"
check "the reference decays: at 2.5-3.5 s the frozen tail is more than 10x the reference (got ref $b, frozen $d)" "$(awk -v x="$b" -v y="$d" 'BEGIN{exit !(y > 10 * x)}' && echo ok || echo "ref $b frozen $d")"
# the return volumes at 0 play exactly like no send (1.45 s of the Play window: after Stop the volume is back by design)
PLAYB=$((44 + 44100 * 4 * 145 / 100))
wav "$BIN" dry "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 0 0 0 0;" 1500
wav "$BIN" vde0 "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $DSEND 100 $VDE 0;" 1500
wav "$BIN" vre0 "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $RSEND 100 $VRE 0;" 1500
wav "$BIN" vmx0 "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $MSEND 100 $VMX 0;" 1500
wav "$BIN" dsend "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $DSEND 100 0 0;" 1500
same dry vde0 "VDE 0 on the note step: the delay send plays exactly like no delay send" $PLAYB
same dry vre0 "VRE 0 on the note step: the reverb send plays exactly like no reverb send" $PLAYB
same dry vmx0 "VMX 0 on the note step: the ModFX send plays exactly like no ModFX send" $PLAYB
check "the delay send itself is heard (dsend differs from dry, so VDE 0 took something away)" "$(cmp -s "$WORK/dry.wav" "$WORK/dsend.wav" && echo "dsend equals dry" || echo ok)"

echo "### 5: the same FX in table rows (gapfill-tblpick): a row moves the parameter like the step FX, Stop puts it back"
# table 1: tic 12, Once, 4 rows, FX in the three columns (table fx N R COL TYPE VAL), bound to the instrument, started by the note of step 0
TBLROWS="table 1 12 0 4; table row 1 0 -128 255 $XDT 12; table fx 1 0 1 $XDF 80; table row 1 1 -128 255 $XRS 90; table fx 1 1 1 $XRD 10; table row 1 2 -128 255 $VMX 50; table fx 1 2 1 $VDE 40; table fx 1 2 2 $VRE 30;"
for kind in sample synth; do
    if [ "$kind" = sample ]; then PRE="sampletonehz 0 220 250; instr 0; $TBLROWS table bind 0 1; setstep 0 0 60 0 0 0 0 0;"
    else PRE="instr 64; $TBLROWS table bind 64 1; setstep 0 0 60 64 0 0 0 0;"; fi
    mapfile -t L < <(state "$PRE")
    before="${L[0]:-}"; during="${L[1]:-}"; after="${L[2]:-}"
    echo "      $kind during: $during"
    check "$kind track: before Play no FX holds a value" "$([ "$(field "$before" sendfx)" = m0 ] && echo ok || echo "$before")"
    check "$kind track: the rows of the table set the 7 FX (mask 239)" "$([ "$(field "$during" sendfx)" = m239 ] && echo ok || echo "$during")"
    dt=$(field "$during" dt)
    check "$kind track: XDT 12 in a row = 230 ms (got $dt), XDF 80 = 204, XRS 90 = 900, XRD 10 = 900" "$([ "${dt:-0}" -ge 229 ] && [ "${dt:-0}" -le 231 ] && [ "$(field "$during" fb)" = 204 ] && [ "$(field "$during" rt)" = 900 ] && [ "$(field "$during" lp)" = 900 ] && echo ok || echo "$during")"
    mx=$(field "$during" mx)
    check "$kind track: VMX 50 moves the ModFX return ($mx), VDE 40 and VRE 30 (third column) set the volumes" "$([ "${mx:-0}" -ge 100 ] && [ "${mx:-0}" -le 600 ] && [ "$(field "$during" dv)" = 40 ] && [ "$(field "$during" rv)" = 30 ] && echo ok || echo "$during")"
    check "$kind track: Stop puts every value back (the line equals the one before Play)" "$([ -n "$before" ] && [ "$before" = "$after" ] && echo ok || echo "before '$before' after '$after'")"
done
# the row FX equals the step FX: the same state line as section 1 reads from the 7 step FX of the pattern
mapfile -t R < <(state "sampletonehz 0 220 250; instr 0; $TBLROWS table bind 0 1; setstep 0 0 60 0 0 0 0 0;")
mapfile -t Q < <(state "$ALL")
check "the state line of the table rows equals the one of the step FX" "$([ -n "${R[1]:-}" ] && [ "${R[1]:-}" = "${Q[1]:-}" ] && echo ok || echo "rows '${R[1]:-}' steps '${Q[1]:-}'")"
mapfile -t Z < <(state "sampletonehz 0 220 250; instr 0; table 1 12 0 2; table row 1 0 -128 255 $XRZ 1; table fx 1 0 1 $XRS 90; table row 1 1 -128 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;")
check "XRZ 1 in a row freezes the reverb (time 1.000, low pass 1.000, input gain 0, XRS waits), Stop lets it go" "$([ "$(field "${Z[1]:-}" rt)" = 1000 ] && [ "$(field "${Z[1]:-}" lp)" = 1000 ] && [ "$(field "${Z[1]:-}" ig)" = 0 ] && [ -n "${Z[0]:-}" ] && [ "${Z[0]}" = "${Z[2]:-}" ] && echo ok || echo "${Z[*]:-}")"
# a gated cell does not fire: a Chance FX of 0 percent (FX 48) in the column right of it
mapfile -t C < <(state "sampletonehz 0 220 250; instr 0; table 1 12 0 2; table row 1 0 -128 255 $XRS 90; table fx 1 0 1 48 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;")
check "a Chance FX 0 to the right of the cell gates it: no FX holds a value" "$([ "$(field "${C[1]:-}" sendfx)" = m0 ] && echo ok || echo "${C[*]:-}")"
# the voice stays untouched: VDE 0 in a row with a delay send of 100 on the note, same render as no table and no delay send
wav "$BIN" tdry "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 0 0 0 0;" 1500
wav "$BIN" tvde0 "sampletonehz 0 220 250; instr 0; table 1 12 0 2; table row 1 0 -128 255 $VDE 0; table bind 0 1; setstep 0 0 60 0 $DSEND 100 0 0;" 1500
wav "$BIN" tnone "sampletonehz 0 220 250; instr 0; table 1 12 0 2; table row 1 0 -128 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" 1500
same tdry tnone "control: a table with an empty row plays exactly like no table" $PLAYB
same tdry tvde0 "VDE 0 in the row of the note: the delay send plays exactly like no delay send" $PLAYB

if [ -n "$OLD_BIN" ] && [ -x "$OLD_BIN" ]; then
    echo "### 4: the base firmware ($OLD_BIN)"
    wav "$OLD_BIN" odsend "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $DSEND 100 0 0;" 1500
    wav "$OLD_BIN" ovde0 "sampletonehz 0 220 250; instr 0; setstep 0 0 60 0 $DSEND 100 $VDE 0;" 1500
    wav "$OLD_BIN" orfrz "$TONE setstep 1 6 -1 0 $XRZ 1 0 0;" 3600
    wav "$OLD_BIN" orref "$TONE" 3600
    same odsend ovde0 "the base plays a step with VDE 0 exactly like the step without it (no FX there)"
    same orref orfrz "the base plays a pattern with XRZ 1 exactly like the pattern without it"
    same odsend dsend "a project without the new FX plays the same on the base and on this tree (send paths bit exact)"
    same orref rref "the reverb render without the new FX is the same on the base and on this tree"
fi

echo "checks: $checks, failing: $fails"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
