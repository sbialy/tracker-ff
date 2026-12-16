#!/bin/bash
# eq_wire_sim.sh [BIN]
#
# OG by default. On the Tracker+ and the Mini: microtune_p3_imx_sim.sh PLUS|MINI eq_wire_sim.sh (it sets BIN, PLAT and LISTKEYS). Rows 5 (linked pair, OG only: the IMX
# products have no Stereo pairs) say SKIP there. The Mini has no encoder in its lists and the firmware reverses the list direction on it (interfaceGlobals.invertValForList),
# so the injected `enc 3` of row 6 moves the list by -3 there: LISTKEYS=tap moves it by Down taps instead (the keys of a Mini user).
#
# The per track EQ (core/libs/Audio/track_eq.h, branch m8g-eq) wired into the audio graph, on the real firmware code of this tree (ui_shot) on the Mac.
# Host only, no device. The rows of Project Settings > Track EQ are driven through `poke eq T B G` (the same setProjEq the menu calls).
#   1  a flat EQ is bit exact: no key, and a project.mtff with a band that has only a changed frequency and Q, render the same WAV as a project with no EQ
#   2  a +12 dB band at the pitch of the sample lifts that track by the Sample Editor gain (about 4), and only that track
#   3  the cap: a third band with a gain is refused (the track keeps its two), a flat band raises once another one went flat
#   4  project.mtff: a file with three gains keeps two, a save writes track.N.m8geq for a track that differs from the default and nothing else, the
#      lines come back through a reload
#   5  linked pair: both voices of a linked pair read the leader's EQ
#   6  the real menu keys
#   7  the band types (G5): a Low cut takes out a tone below it, an All pass keeps the level, a cut band counts against the cap, project.mtff
#      writes and reads the types
#   8  EQ banks (gapfill-g6): a project with banks and no pick plays bit exact with no EQ, a picked bank plays like the same own EQ, two tracks
#      share a bank, the EQ bank step FX (63) picks a bank from a step and Stop puts the page pick back, a table row sweeps banks 1 and 2,
#      MIDI learn moves band gain and frequency, project.mtff writes and reads the picks and banks, a switch mid note stays bounded (click figure)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}}"
PLAT="${PLAT:-og}"; LISTKEYS="${LISTKEYS:-enc}"
[ -x "$BIN" ] || { echo "eq_wire_sim.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/eq_wire_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
# wav NAME SETUP [MTFF]: one render of 1500 ms of Play into $WORK/NAME.wav, the optional project.mtff text is the Workspace file at start
wav() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    if [ -n "${3:-}" ]; then "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$sd/Workspace/project.mtff"; fi
    ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $2 audio 1; wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wav off" >"$WORK/$1.out" 2>"$WORK/$1.err"
}
same() { if cmp -s "$WORK/$1.wav" "$WORK/$2.wav" && [ -s "$WORK/$1.wav" ]; then check "$3" ok; else check "$3" "$1.wav and $2.wav differ ($(cmp "$WORK/$1.wav" "$WORK/$2.wav" 2>&1 | head -1))"; fi; }
# rms NAME -> the RMS of the left channel over the middle of the render (16 bit stereo)
rms() { python3 -I - "$WORK/$1.wav" <<'PY'
import sys, struct, math
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 4
x = struct.unpack('<%dh' % (n * 2), d[:n * 4])[0::2]
x = x[n // 4: 3 * n // 4]
print("%.1f" % math.sqrt(sum(v * v for v in x) / max(1, len(x))))
PY
}
# poke SETUP -> the answer of `poke eq`, a fresh card each time
eqstate() { local sd="$WORK/sd_eq"; rm -rf "$sd"; rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE $1 poke eq" >/dev/null 2>&1; grep '^eq ' "$WORK/poke.out" | tail -1; }
rm -f "$WORK/poke.out"

# poke eq needs the Config editor on screen (setProjEq refreshes its list): File, F7 opens the Project Settings page, Pattern leaves it
PAGE="tap File; wait 800; tap F7; wait 800;"
LEAVE="tap Pattern; wait 500;"
# track 1 (0 based 0) plays 80 Hz, track 2 plays 80 Hz too: the default band 1 is a bell at 80 Hz
TONE="sampletonehz 0 80 250; sampletonehz 1 80 250; instr 0; setstep 0 0 60 0 0 0 0 0; setstep 1 0 60 1 0 0 0 0;"

echo "### 1: a flat EQ is bit exact"
wav ref "$TONE"
wav flatkey "$TONE" 'tffproj 1\ntrack.1.m8geq 0 200 30 0 900 5 0 9000 20\n'
wav flatrow "$TONE $PAGE poke eq 0 0 12; $LEAVE"
same ref flatkey "a track.1.m8geq line with every gain 0 (frequency and Q changed) plays exactly like no line"
same ref flatrow "a Track EQ row at 0 dB plays exactly like no EQ"

echo "### 2: a +12 dB band lifts its track"
wav boost "$TONE $PAGE poke eq 0 0 24; $LEAVE"
r0=$(rms ref); r1=$(rms boost)
ratio=$(awk -v a="$r0" -v b="$r1" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "+12 dB at 80 Hz on tracks 1 and 2 lifts only track 1: the mix grows by 1.5..2.7 (track 1 x4 of a two track sum, got $ratio)" "$(awk -v r="$ratio" 'BEGIN{exit !(r>=1.5 && r<=2.7)}' && echo ok || echo "ratio $ratio")"
wav boost2 "$TONE $PAGE poke eq 0 0 24; poke eq 1 0 24; $LEAVE"
r2=$(rms boost2); ratio2=$(awk -v a="$r0" -v b="$r2" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "both tracks +12 dB: x3.6..4.2 (got $ratio2)" "$(awk -v r="$ratio2" 'BEGIN{exit !(r>=3.6 && r<=4.2)}' && echo ok || echo "ratio $ratio2")"
wav cut "$TONE $PAGE poke eq 0 0 0; poke eq 1 0 0; $LEAVE"
r3=$(rms cut); ratio3=$(awk -v a="$r0" -v b="$r3" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "both tracks -12 dB: x0.15..0.25 (got $ratio3)" "$(awk -v r="$ratio3" 'BEGIN{exit !(r>=0.15 && r<=0.25)}' && echo ok || echo "ratio $ratio3")"
wav offagain "$TONE $PAGE poke eq 0 0 24; poke eq 0 0 12; $LEAVE"
same ref offagain "a band turned off again leaves no trace (state cleared, bit exact with no EQ)"

echo "### 3: the cap of 2 active bands"
got="$(eqstate 'poke eq 0 0 24; poke eq 0 1 20;')"
check "two bands on track 1 are accepted" "$([ "$got" = "eq 2:12/8/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
got="$(eqstate 'poke eq 0 0 24; poke eq 0 1 20; poke eq 0 2 18;')"
check "the third band is refused, its row goes back to 0 dB, the track keeps its two" "$([ "${got#eq }" = "2:12/8/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
got="$(eqstate 'poke eq 0 0 24; poke eq 0 1 20; poke eq 0 0 12; poke eq 0 2 18;')"
check "after band 1 went flat the third band is accepted" "$([ "${got#eq }" = "2:0/8/6 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
got="$(eqstate 'poke eq 0 0 24; poke eq 0 1 20; poke eq 1 0 14; poke eq 1 1 10; poke eq 1 2 22;')"
check "the cap is per track: track 2 has its own two, a third is refused there too" "$([ "${got#eq }" = "2:12/8/0 2:2/-2/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
wav third "$TONE $PAGE poke eq 0 0 24; poke eq 0 1 20; poke eq 0 2 24; $LEAVE"
wav two "$TONE $PAGE poke eq 0 0 24; poke eq 0 1 20; $LEAVE"
same two third "the refused third band changes nothing in the sound"

echo "### 4: project.mtff"
printf 'tffproj 1\ntrack.3.m8geq 6 100 10 -4 800 14 9 12000 10\nfoo 1\ntrack.2.m8geq 3 100 10\n' >"$WORK/three.mtff"
sd="$WORK/sd_read"; rm -rf "$sd"; "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; cp "$WORK/three.mtff" "$sd/Workspace/project.mtff"
rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE poke eq" >/dev/null 2>&1
got="$(grep '^eq ' "$WORK/poke.out" | tail -1)"
check "a line with three gains keeps the first two, a short line is no line" "$([ "${got#eq }" = "0:0/0/0 0:0/0/0 2:6/-4/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
sd="$WORK/sd_save"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0 "$BIN" "$sd" "wait 500; $PAGE poke eq 1 0 24; poke eq 1 2 6; $LEAVE dirty; wait 12000" >/dev/null 2>&1
mt="$sd/Workspace/project.mtff"
check "a save writes the lines of the tracks that differ from the default and no other" "$([ "$(grep -c 'm8geq' "$mt" 2>/dev/null)" = 1 ] && grep -qx 'track.2.m8geq 12 80 10 0 800 10 -6 12000 10' "$mt" && echo ok || cat "$mt" 2>&1)"
rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE poke eq" >/dev/null 2>&1
got="$(grep '^eq ' "$WORK/poke.out" | tail -1)"
check "a reload of that card gives the EQ back" "$([ "${got#eq }" = "0:0/0/0 2:12/0/-6 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
ASAN_OPTIONS=detect_leaks=0 "$BIN" "$sd" "wait 500; $PAGE poke eq 1 0 12; poke eq 1 2 12; $LEAVE dirty; wait 12000" >/dev/null 2>&1
check "a track set back to the default drops its line (and the file with it)" "$(! grep -q 'm8geq' "$mt" 2>/dev/null && echo ok || cat "$mt")"

echo "### 5: a linked pair reads the leader's EQ"
if [ "$PLAT" != og ]; then
    echo "SKIP  linked pair rows ($PLAT has no Stereo pairs, linked pairs are OG only)"
else
wav pairref "pair 1; $TONE"
wav pairboost "pair 1; $TONE $PAGE poke eq 0 0 24; $LEAVE"
r4=$(rms pairref); r5=$(rms pairboost); ratio5=$(awk -v a="$r4" -v b="$r5" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "EQ on the leader of a linked pair lifts the pair (x3.6..4.2, got $ratio5)" "$(awk -v r="$ratio5" 'BEGIN{exit !(r>=3.6 && r<=4.2)}' && echo ok || echo "ratio $ratio5")"
got="$(eqstate 'pair 1; poke eq 1 0 24;')"
check "a row edit on the follower track edits the leader's EQ" "$([ "${got#eq }" = "1:12/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
fi

echo "### 6: the real menu, Track Settings (Master x4) > F7 F7 > Track EQ, the keys of a user"
# Master x4 opens Track Settings (the Mini: Fn4), F7 picks the EQ column and a second F7 opens the Track EQ menu of the cursor track, F4 = the Gain column on Band 1,
# the encoder edits (enc N moves N dB, the Mini: Plus1 taps), Down = Band 2, Down = Band 3. Band 1 and band 2 get +3 dB, the third is refused
if [ "$LISTKEYS" = tap ]; then UP3="tap Plus1 3;"; MK="tap Fn4"; else UP3="enc 3;"; MK="tap Master"; fi
KEYS="$MK; wait 500; $MK; wait 500; $MK; wait 500; $MK; wait 700; tap F7; wait 200; tap F7; wait 400; tap F4; $UP3 wait 300; tap Down; $UP3 wait 300; tap Down; $UP3 wait 300;"
rm -f "$WORK/poke.out"; sd="$WORK/sd_ui"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $KEYS shot $WORK/cap.png; poke eq" >/dev/null 2>&1
got="$(grep '^eq ' "$WORK/poke.out" | tail -1)"
check "three gain edits through the menu: bands 1 and 2 hold +3 dB, the third is refused" "$([ "${got#eq }" = "2:3/3/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
if [ -n "${EQ_SHOTS:-}" ]; then mkdir -p "$EQ_SHOTS"; cp "$WORK/cap.png" "$EQ_SHOTS/"; fi

echo "### 7: band types"
# eqt T B Y sets a Band type row (0 Low cut, 1 Low shelf, 2 Bell, 3 Band pass, 4 High shelf, 5 High cut, 6 All pass). Band 2 sits at 800 Hz, Q 1.0
eqtstate() { local sd="$WORK/sd_eqt"; rm -rf "$sd"; rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE $1 poke eqt" >/dev/null 2>&1; grep '^eqt ' "$WORK/poke.out" | tail -1; }
wav lowcut "$TONE $PAGE poke eqt 0 1 0; $LEAVE"
r6=$(rms lowcut); ratio6=$(awk -v a="$r0" -v b="$r6" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "a Low cut at 800 Hz on track 1 takes its 80 Hz tone out: the two track mix falls to x0.4..0.6 (got $ratio6)" "$(awk -v r="$ratio6" 'BEGIN{exit !(r>=0.4 && r<=0.6)}' && echo ok || echo "ratio $ratio6")"
wav allpass "$TONE $PAGE poke eqt 0 1 6; poke eqt 1 1 6; $LEAVE"
r7=$(rms allpass); ratio7=$(awk -v a="$r0" -v b="$r7" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "an All pass on both tracks keeps the level (x0.95..1.05, got $ratio7)" "$(awk -v r="$ratio7" 'BEGIN{exit !(r>=0.95 && r<=1.05)}' && echo ok || echo "ratio $ratio7")"
wav hishelf0 "$TONE $PAGE poke eqt 0 2 4; $LEAVE"
same ref hishelf0 "a High shelf at 0 dB is off: bit exact with no EQ"
got="$(eqtstate 'poke eqt 0 0 0;')"
check "a Low cut at 0 dB is on (1 active band, type 0)" "$([ "${got#eqt }" = "1:0/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2" ] && echo ok || echo "$got")"
got="$(eqtstate 'poke eq 0 0 24; poke eq 0 1 20; poke eqt 0 2 5;')"
check "a High cut past the cap is refused, the band stays a Bell" "$([ "${got#eqt }" = "2:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2" ] && echo ok || echo "$got")"
got="$(eqtstate 'poke eq 0 0 24; poke eqt 0 2 4;')"
check "a High shelf at 0 dB is not counted: it is accepted beside one band" "$([ "${got#eqt }" = "1:2/2/4 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2" ] && echo ok || echo "$got")"
sd="$WORK/sd_tsave"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0 "$BIN" "$sd" "wait 500; $PAGE poke eqt 2 1 3; $LEAVE dirty; wait 12000" >/dev/null 2>&1
mt="$sd/Workspace/project.mtff"
check "a save writes the types after the 9 values when a band is not a Bell" "$(grep -qx 'track.3.m8geq 0 80 10 0 800 10 0 12000 10 2 3 2' "$mt" && echo ok || cat "$mt" 2>&1)"
rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE poke eqt" >/dev/null 2>&1
got="$(grep '^eqt ' "$WORK/poke.out" | tail -1)"
check "a reload gives the Band pass back" "$([ "${got#eqt }" = "0:2/2/2 0:2/2/2 1:2/3/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2 0:2/2/2" ] && echo ok || echo "$got")"

echo "### 8: EQ banks and the EQ bank FX (gapfill-g6)"
eqbstate() { local sd="$WORK/sd_eqb"; rm -rf "$sd"; rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE $1 poke eqb" >/dev/null 2>&1; grep '^eqb ' "$WORK/poke.out" | tail -1; }
wav bankonly "$TONE" 'tffproj 1\neq.bank.1 12 80 10 0 800 10 0 12000 10\neq.bank.2 -12 80 10 0 800 10 0 12000 10\n'
same ref bankonly "a project with EQ banks and no track.N.eqbank line plays exactly like no EQ (an old project, no bank = its own EQ)"
wav bankpick "$TONE $PAGE poke eqb 0 1; poke eq 0 0 24; $LEAVE"
same boost bankpick "track 1 on bank 1 (+12 dB at 80 Hz) plays exactly like the same own EQ"
wav bankshare "$TONE $PAGE poke eqb 0 1; poke eq 0 0 24; poke eqb 1 1; $LEAVE"
same boost2 bankshare "tracks 1 and 2 on the one bank play exactly like both own EQs at +12 dB"
got="$(eqbstate 'poke eqb 0 1; poke eq 0 0 24; poke eqb 0 0;')"
check "the band rows edit the bank the track picks: bank 1 holds +12, back on Own the track is flat (eqb $got)" "$(case "$got" in 'eqb 0:0 0:0 0:0 0:0 0:0 0:0 0:0 0:0 b1 12/0/0 b2 0/0/0 f 80/800/12000') echo ok;; *) echo "$got";; esac)"
got="$(eqstate 'poke eqb 0 1; poke eq 0 0 24;')"
check "a bank edit leaves the track's own EQ alone (eq $got)" "$([ "${got#eq }" = "0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$got")"
# the FX: bank 1 is +12 dB, the track stays on Own, step 1 of track 1 has the note and EQ bank 1
FXSTEP="setstep 0 0 60 0 63 1 0 0;"
wav bankfx "$TONE $PAGE poke eqb 0 1; poke eq 0 0 24; poke eqb 0 0; $LEAVE $FXSTEP"
# the 1.45 s of Play only: after Stop the FX lets go (live back to Own) while the own EQ of "boost" stays, so the release tails differ by design
PLAYB=$((44 + 44100 * 4 * 145 / 100))
check "the EQ bank FX 1 on the note step plays exactly like the track on bank 1 while playing (the FX picks the bank from its step)" "$(cmp -s -n $PLAYB "$WORK/boost.wav" "$WORK/bankfx.wav" && [ -s "$WORK/bankfx.wav" ] && echo ok || cmp -n $PLAYB "$WORK/boost.wav" "$WORK/bankfx.wav" 2>&1 | head -1)"
sd="$WORK/sd_fxlive"; rm -rf "$sd"; rm -f "$WORK/poke.out"
ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $TONE $PAGE poke eqb 0 1; poke eq 0 0 24; poke eqb 0 0; $LEAVE $FXSTEP audio 1; tap Play; wait 600; poke eqb; tap Play; wait 300; poke eqb" >/dev/null 2>&1
l1="$(grep '^eqb ' "$WORK/poke.out" | tail -2 | head -1)"; l2="$(grep '^eqb ' "$WORK/poke.out" | tail -1)"
check "while playing the FX holds bank 1 on track 1 (live 1, pick 0): $l1" "$(case "$l1" in 'eqb 0:1 '*) echo ok;; *) echo "$l1";; esac)"
check "Stop puts the page pick back (live 0): $l2" "$(case "$l2" in 'eqb 0:0 '*) echo ok;; *) echo "$l2";; esac)"
# a table row sweeps the banks: table 1, 4 rows of 6 uSteps, rows 0/2 EQ bank 1, rows 1/3 EQ bank 2, looped, bound to instrument 1
sd="$WORK/sd_tbl"; rm -rf "$sd"; rm -f "$WORK/poke.out"
TBL="table 1 6 1 4; table row 1 0 -128 255 63 1; table row 1 1 -128 255 63 2; table row 1 2 -128 255 63 1; table row 1 3 -128 255 63 2; table bind 0 1;"
ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; sampletonehz 0 80 2000; instr 0; setstep 0 0 60 0 0 0 0 0; $TBL table fxok 63; audio 1; tap Play; wait 37; poke eqb; wait 37; poke eqb; wait 37; poke eqb; wait 37; poke eqb; wait 37; poke eqb; wait 37; poke eqb; tap Play; wait 300" >"$WORK/tbl.out" 2>&1
seen="$(grep '^eqb ' "$WORK/poke.out" | awk '{print $2}' | sort -u | tr '\n' ' ')"
check "a table row takes the EQ bank FX (table fxok 63: $(grep -o 'fxok.*' "$WORK/tbl.out" | tail -1))" "$(grep -q 'fxok 63 1' "$WORK/tbl.out" && echo ok || grep -o 'fxok.*' "$WORK/tbl.out" | tail -1)"
check "the table sweeps track 1 over banks 1 and 2 while it plays (pick:live seen: $seen)" "$(case "$seen" in *0:1*) case "$seen" in *0:2*) echo ok;; *) echo "no live 2: $seen";; esac;; *) echo "no live 1: $seen";; esac)"
wav tblsweep "sampletonehz 0 80 2000; instr 0; setstep 0 0 60 0 0 0 0 0; $TBL $PAGE poke eqb 0 1; poke eq 0 0 24; poke eqb 0 2; poke eq 0 0 0; poke eqb 0 0; $LEAVE"
wav tblnone "sampletonehz 0 80 2000; instr 0; setstep 0 0 60 0 0 0 0 0; $TBL"
r8=$(rms tblsweep); r9=$(rms tblnone); ratio8=$(awk -v a="$r9" -v b="$r8" 'BEGIN{printf "%.2f", (a>0)?b/a:0}')
check "the sweep over +12 dB and -12 dB banks moves the level (x1.3..3.0 of the flat banks, got $ratio8)" "$(awk -v r="$ratio8" 'BEGIN{exit !(r>=1.3 && r<=3.0)}' && echo ok || echo "ratio $ratio8")"
# MIDI learn: target 61 = EQ 1 gain (CC 91), 62 = EQ 1 freq (CC 92), on the track under the pattern cursor (track 1)
sd="$WORK/sd_learn"; rm -rf "$sd"; rm -f "$WORK/poke.out"
ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; ccin 3 1; learn set 0 20 61 0 127; learn set 1 21 62 0 127; midicc 1 20 127; midicc 1 21 0; wait 200; $PAGE poke eq; poke eqb" >"$WORK/learn.out" 2>&1
g="$(grep '^eq ' "$WORK/poke.out" | tail -1)"; b="$(grep '^eqb ' "$WORK/poke.out" | tail -1)"
check "a CC learned to EQ 1 gain sets band 1 of track 1 to +12 dB ($g)" "$([ "${g#eq }" = "1:12/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$g")"
check "a CC learned to EQ 1 freq at 0 sets band 1 to 20 Hz ($b)" "$(case "$b" in *' f 20/800/12000') echo ok;; *) echo "$b";; esac)"
sd="$WORK/sd_learnb"; rm -rf "$sd"; rm -f "$WORK/poke.out"
ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE poke eqb 0 2; $LEAVE ccin 3 1; learn set 0 20 61 0 127; midicc 1 20 0; wait 200; $PAGE poke eqb; poke eq" >/dev/null 2>&1
b="$(grep '^eqb ' "$WORK/poke.out" | tail -1)"; g="$(grep '^eq ' "$WORK/poke.out" | tail -1)"
check "on a track that picks bank 2 the learned gain moves bank 2 (-12 dB), not the own EQ ($b | $g)" "$(case "$b" in *' b2 -12/0/0 '*) [ "${g#eq }" = "0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0 0:0/0/0" ] && echo ok || echo "$g";; *) echo "$b";; esac)"
# project.mtff: the pick and the bank write, a reload gives them back
sd="$WORK/sd_bsave"; rm -rf "$sd"
ASAN_OPTIONS=detect_leaks=0 "$BIN" "$sd" "wait 500; $PAGE poke eqb 0 1; poke eq 0 0 24; poke eqb 2 1; $LEAVE dirty; wait 12000" >/dev/null 2>&1
mt="$sd/Workspace/project.mtff"
check "a save writes track.1.eqbank 1, track.3.eqbank 1 and eq.bank.1, no own EQ line" "$(grep -qx 'track.1.eqbank 1' "$mt" && grep -qx 'track.3.eqbank 1' "$mt" && grep -qx 'eq.bank.1 12 80 10 0 800 10 0 12000 10' "$mt" && ! grep -q m8geq "$mt" && echo ok || cat "$mt" 2>&1)"
rm -f "$WORK/poke.out"; ASAN_OPTIONS=detect_leaks=0 UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $PAGE poke eqb" >/dev/null 2>&1
got="$(grep '^eqb ' "$WORK/poke.out" | tail -1)"
check "a reload gives the picks and bank 1 back ($got)" "$(case "$got" in 'eqb 1:1 0:0 1:1 0:0 0:0 0:0 0:0 0:0 b1 12/0/0 b2 0/0/0 '*) echo ok;; *) echo "$got";; esac)"
# click figure: a long note, bank 1 a Low cut at 800 Hz (+0 dB, type 0), the FX switches to it on step 5 mid note (no note on that step)
wav clickref "sampletonehz 0 80 2000; instr 0; setstep 0 0 60 0 0 0 0 0;"
wav click "sampletonehz 0 80 2000; instr 0; setstep 0 0 60 0 0 0 0 0; setstep 0 4 -1 0 63 1 0 0; $PAGE poke eqb 0 1; poke eqt 0 1 0; poke eqb 0 0; $LEAVE"
cf="$(python3 -I - "$WORK/clickref.wav" "$WORK/click.wav" <<'PY'
import sys, struct
def left(p):
    d = open(p, 'rb').read()[44:]
    n = len(d) // 4
    return struct.unpack('<%dh' % (n * 2), d[:n * 4])[0::2]
a, b = left(sys.argv[1]), left(sys.argv[2])
w = 44100 * 145 // 100   # the Play window only (Stop puts the page pick back, Own here: that edge is the same switch the other way)
a, b = a[:w], b[:w]
step = lambda x: max(abs(x[i] - x[i - 1]) for i in range(1, len(x))) if len(x) > 1 else 0
pk = lambda x: max(abs(v) for v in x) if x else 0
print("%d %d %d %d" % (step(a), step(b), pk(a), pk(b)))
PY
)"
set -- $cf
echo "      click figure: largest sample step without / with the switch $1 / $2, peak $3 / $4 (16 bit). The switch has no ramp: flat to an 800 Hz Low cut on a full scale 80 Hz tone is an audible step (REPORT: it clicks)"
check "a bank switch mid note stays bounded: peak with the switch at most the peak without ($3 / $4), largest step under 10x ($1 / $2)" "$([ -n "${4:-}" ] && [ "$4" -le "$3" ] && [ "$2" -lt $(( $1 * 10 )) ] && echo ok || echo "$cf")"

if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
