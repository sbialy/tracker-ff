#!/bin/bash
# tables_sim.sh [EVIDENCE_DIR]
#
# Tables (Table lite, core/source/tables.h, tables_format.h): per instrument sub-step rows of transpose (N), volume (V) and one FX, played by
# the sequencer's per track runner, on the real firmware code of this tree (ui_shot, the plugin host configuration) on the Mac. Host only,
# no device. The sim plays a pattern with the firmware's own audio callback ("audio 1") and reads the audio back block by block:
#   sample track: "audiostat tap T" (the sample voice of track T, a 441 Hz sine in instrument 0, "sampletone 0": pitch from zero
#                 crossings) and "audiostat tapamp T" (the same voice times the gain of the track's amplifier: the level the step volume,
#                 the V column and a Volume FX set; the host's sample chain after the voice is silent, kb runbook)
#   synth track:  the master mix ("audiostat dump"), the Poly part (instrument 64) playing note 60
# Tempo 120: one step is 125 ms = 43.07 blocks of 128 frames, one uStep (1/48 step) 0.897 blocks. Tic 24 = half a step = 21.5 blocks per
# row, tic 12 = 10.8 blocks. Windows are in blocks from the onset (the first block with rms > 500) and leave 3 blocks at each row edge.
# Pitch within 3 % of the expected note (a semitone is 5.9 %), levels as ratios to row 0 of the same run.
#   1 N column on a sample track, Loop: 0 +12 +7 -5 then row 0 again, the row edges at k x tic
#   2 tic 12: the same rows twice as fast (timing of the runner)
#   3 Once: the last row holds
#   4 V column and the row FX on a sample track (tapamp): V 50 is half the voice gain (linear, user 2026-11-20), an empty V is the note's
#     volume again, a row FX (Volume 20) stays on through the next rows (an empty FX cell keeps the last FX)
#   5 TBL step FX (id 53): with a note and no binding, 0 with a note overrides the binding, on an empty step starts on the sounding note,
#     0 on an empty step stops and restores the voice
#   6 per track position: the same instrument on tracks 1 and 2, notes one step apart, each track runs its own rows
#   7 synth track: N and V through the part (transpose, gain), a row FX the synth does not take (Tune) changes nothing
#   8 project.mtff: tbl. and instr.N.table lines are loaded and play, an autosave writes them back byte identical, a project without
#     tables writes no table line
#  10 an Off step leaves a Loop table running through the release, a Once table ends on its own (runner state, "table run")
#  11 live notes: a pad and a USB MIDI note start the bound table with the sequencer stopped, the rows advance (runner state and pitch), the
#     release (pad or MIDI note off) ends a Loop table once its voice is silent (a synth part runs through its release first)
#  14 a project open (console open, File screen) binds the tables like the boot load, also for a project folder of another name and path
#  15 the FX picker (a held Fx, Vol or F8 key lists every FX a row takes: arrows, encoder, pads, steps from None, Delete, the release sets it)
#  16 full tables (m8g-tables): 3 FX per row (the 2nd and 3rd act on their own slots), HOP inside a table (x times to a row, for ever, nested
#     counters), tbl2 in project.mtff (loads, plays, written back byte identical, an old file has no tbl2 line)
#  12 the Table page (instrument editor, Params pressed four times: Parameters, Automation, Modulators, Table): screens byte equal to goldens/tables/, edits through the encoder,
#     copy, paste and clear of rows and of a whole table ("table dump"), the synth part's page, the edits reach project.mtff
#  17 Delay and Reverb Send in a row FX: a later 0 ends a send set earlier in another column (the more significant slot used to hold it)
#  20 retrigger and randomise (gapfill-g8): RET 03 gives 3 onsets in a tic 12 row and ends with another FX in its column, RET does not restart
#     the table, RET single and ramp, ARP 37 on C plays C D# G, RNL with a fixed seed repeats, RND re-sends the column's FX at random
#  19 TIC modes (gapfill-g2): 00 per trigger (3 notes step through an arpeggio, a 4th wraps), FE note map (row n for note C+n), FD velocity
#     layers (4 velocities, 4 rows), FC octave map, the map modes never advance, FF tempo free (row period equal at 60 and 240 BPM), Tic names
#   9 no sanitizer report (run last)
# TABLES_UPDATE=1 writes the goldens, TABLES_PNG_DIR=DIR copies every screenshot.
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)". SAN=address,undefined: the sanitizer build.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
EVID="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tables_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
BIN="${BIN:-${UI_SHOT_BIN:-}}"   # UI_SHOT_BIN (or BIN): a prebuilt binary of this flavour, no make (run_tests)
if [ -z "${BIN:-}" ]; then
    BIN="$ROOT/build/ui-shot${SAN:+-san}/ui_shot"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "tables_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
[ -n "$EVID" ] && mkdir -p "$EVID"
KEEP="${EVID:-$WORK}"

fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
# play NAME "setup" SRC [MS] [SD]: SRC tap T | tapamp T | mix. Blocks to $KEEP/NAME.blk, the rest of the output to $KEEP/NAME.out
play() {
    local sd="${5:-$WORK/$1}"; [ -z "${5:-}" ] && rm -rf "$sd"
    local stat="audiostat $3; audiostat 1;" dump=tapdump
    [ "$3" = mix ] && { stat="audiostat 1;"; dump=dump; }
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $2 audio 1; $stat tap Play; wait ${4:-800}; tap Play; audiostat 0; audiostat $dump" \
        2>"$WORK/$1.err" >"$WORK/$1.raw"
    grep -E '^blk ' "$WORK/$1.raw" >"$KEEP/$1.blk"; grep -vE '^blk |^audiostat blocks|^wav ' "$WORK/$1.raw" >"$KEEP/$1.out"
}
# win NAME A B: "hz rms" of blocks onset+A .. onset+B (A, B may be fractional: rounded inward)
win() { python3 -I - "$KEEP/$1.blk" "$2" "$3" <<'PY'
import math, sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]; zc = [int(r[5]) for r in rows]
on = next((i for i, v in enumerate(rms) if v > 500), None)
if on is None:
    print("0 0"); sys.exit()
a, b = on + math.ceil(float(sys.argv[2])), on + math.floor(float(sys.argv[3]))
w = range(a, min(b, len(rms) - 1) + 1)
n = len(w)
print("%.1f %.1f" % (sum(zc[i] for i in w) / 2 / (n * 128 / 44117.647) if n else 0, sum(rms[i] for i in w) / n if n else 0))
PY
}
hz() { win "$@" | cut -d' ' -f1; }
lv() { win "$@" | cut -d' ' -f2; }
want() { awk -v n="$1" -v f="${2:-441}" 'BEGIN {printf "%.1f", f * 2 ^ (n / 12)}'; }
near() { awk -v a="$1" -v b="$2" -v t="${3:-0.03}" 'BEGIN {d = a - b; if (d < 0) d = -d; exit !(b > 0 && d <= b * t)}'; }
# row NAME K TIC SEMIS LABEL [TOL]: row K of a table with that tic (uSteps) sounds SEMIS above 441 Hz (TOL: relative, default 3 %; the rows of
# a test are 5 semitones or more apart, so the 8 % of the short tic 12 windows cannot take a wrong row)
row() {
    local blk; blk=$(awk -v t="$3" 'BEGIN {printf "%.3f", t * 0.8973}')
    local a b got w; a=$(awk -v k="$2" -v r="$blk" 'BEGIN {print k * r + 3}'); b=$(awk -v k="$2" -v r="$blk" 'BEGIN {print (k + 1) * r - 3}')
    got=$(hz "$1" "$a" "$b"); w=$(want "$4")
    [ -n "$EVID" ] && printf '%-24s row %2s  blocks %6s..%-6s want %7s Hz  got %7s Hz\n' "$1" "$2" "$a" "$b" "$w" "$got" >> "$EVID/table.txt"
    if near "$got" "$w" "${6:-0.03}"; then check "$5 (row $2: ${4} st, $w Hz)" ok; else check "$5 (row $2)" "want $w Hz, got $got Hz over blocks $a..$b"; fi
}
ratio() { awk -v a="$1" -v b="$2" 'BEGIN {printf "%.4f", (b > 0) ? a / b : 0}'; }
inr() { awk -v x="$1" -v lo="$2" -v hi="$3" 'BEGIN {exit !(x >= lo && x <= hi)}'; }
[ -n "$EVID" ] && : > "$EVID/table.txt"

# 21 the user guide recipes T1-T6 (ref/tables-user-guide.md), sample instrument 0 so the law is the same on every flavour. Rendered WAVs, taps and
# the analysis (tables_recipes.py) stay under $KEEP. TABLES_FLAVOUR=og|plus|mini (default: from the binary path, ui-shot-plus / ui-shot-mini)
# gates the expectations per flavour. TABLES_ONLY=recipes runs just this section (the IMX sims: the Table page goldens are OG screens).
# Every FX value is set explicitly, no recipe relies on the start value of a new cell.
FLAVOUR="${TABLES_FLAVOUR:-}"
if [ -z "$FLAVOUR" ]; then case "${PLAT:-}$BIN" in PLUS*) FLAVOUR=plus;; MINI*) FLAVOUR=mini;; esac; fi   # PLAT: microtune_p3_imx_sim.sh (run_tests tables_sim_plus / _mini)
if [ -z "$FLAVOUR" ]; then case "$BIN" in *-mini/*|*-mini) FLAVOUR=mini;; *-plus/*|*-plus) FLAVOUR=plus;; *) FLAVOUR=og;; esac; fi
recipes_section() {
    echo "### 21 user guide recipes T1-T6 (flavour $FLAVOUR)"
    local RS="sampletone 0; instr 0;" RL="sampletonehz 0 441 1000; instr 0;" RN="setstep 0 0 60 0 0 0 0 0;" RP="rc_"
    # rcplay NAME SETUP SRC(tap0|tapamp0|lr) MS: raw blocks to $KEEP/rc_NAME.blk / .lr
    rcplay() {
        local sd="$WORK/rc_$1" stat dump ext=blk; rm -rf "$sd"
        case "$3" in tap0) stat="audiostat tap 0; audiostat 1;"; dump="audiostat tapdump";; tapamp0) stat="audiostat tapamp 0; audiostat 1;"; dump="audiostat tapdump";;
            lr) stat="audiostat 1;"; dump="audiostat lrdump"; ext=lr;; esac
        ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $2 audio 1; $stat tap Play; wait $4; tap Play; audiostat 0; $dump" \
            2>"$WORK/rc_$1.err" >"$WORK/rc_$1.raw"
        grep -E '^(blk|lr) ' "$WORK/rc_$1.raw" >"$KEEP/rc_$1.$ext"
    }
    # rcwav NAME SETUP MS: the audio callback renders to $KEEP/rc_NAME.wav
    rcwav() {
        local sd="$WORK/rcw_$1"; rm -rf "$sd"
        ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $2 audio 1; wav $KEEP/rc_$1.wav; tap Play; wait $3; tap Play; wav off" \
            2>"$WORK/rcw_$1.err" >/dev/null
    }
    rows() { local i=0 s="" n; for n in "$@"; do s="$s table row 1 $i $n 255 0 0;"; i=$((i+1)); done; echo "$s"; }
    rcwav w1 "$RL table 1 24 1 4; $(rows 0 4 7 12) table bind 0 1; $RN" 1200
    rcplay t1 "$RS table 1 24 1 4; $(rows 0 4 7 12) table bind 0 1; $RN" tap0 1200
    rcplay t2 "$RS table 1 24 0 8; $(i=0; for v in 100 70 50 35 25 15 8 0; do printf 'table row 1 %d -128 %d 0 0; ' $i $v; i=$((i+1)); done) table bind 0 1; $RN" tapamp0 2200
    rcplay t2b "$RS table 1 6 1 2; table row 1 0 -128 100 0 0; table row 1 1 -128 30 0 0; table bind 0 1; $RN" tapamp0 600
    rcplay t3 "$RL table 1 48 1 4; table row 1 0 -128 255 31 0; table row 1 1 -128 255 31 50; table row 1 2 -128 255 31 100; table row 1 3 -128 255 31 50; table bind 0 1; $RN" lr 1300
    rcplay t3b "$RL table 1 48 0 5; table row 1 0 -128 255 31 0; table row 1 1 -128 255 31 25; table row 1 2 -128 255 31 50; table row 1 3 -128 255 31 75; table row 1 4 -128 255 31 100; table bind 0 1; $RN" lr 1100
    rcplay t3c "$RL table 1 48 0 1; table row 1 0 -128 255 31 0; table bind 0 1; $RN setstep 0 2 -1 0 53 0 0 0;" lr 1000
    rcplay t3d "$RL $RN" lr 500
    rcwav w4 "$RL table 1 4 0 8; $(rows 12 7 4 2 0 -2 -5 -12) table bind 0 1; $RN" 500
    rcwav w4b "$RL table 1 8 0 8; $(rows 12 7 4 2 0 -2 -5 -12) table bind 0 1; $RN" 700
    rcwav w5 "$RL table 1 24 1 4; $(rows 0 4 7 12) table fx 1 3 0 240 1; table bind 0 1; $RN" 1500
    rcwav w5b "$RL table 1 24 1 4; $(rows 0 4 7 12) table fx 1 3 0 240 33; table bind 0 1; $RN" 1700
    rcwav w6 "$RL table 1 24 1 1; table row 1 0 -128 255 244 12; table bind 0 1; $RN" 800
    rcwav w6b "$RL table 1 24 1 1; table row 1 0 -128 255 244 55; table bind 0 1; $RN" 800
    local st name det n=0
    while IFS='|' read -r st name det; do
        n=$((n+1)); [ -n "$EVID" ] && printf '[%s] %s: %s\n' "$FLAVOUR" "$name" "$det" >> "$EVID/table.txt"
        if [ "$st" = ok ]; then check "recipe $name" ok; else check "recipe $name" "$det"; fi
    done < <(python3 -I "$HERE/tables_recipes.py" "$KEEP" rc_ 2>"$WORK/rc_an.err" || echo "FAIL|analysis|$(tail -3 "$WORK/rc_an.err" | tr '\n' ' ')")
    check "recipes analysed (13 or more checks, got $n)" "$([ "$n" -ge 13 ] && echo ok || echo "$n")"
}
tables_finish() {
    echo "### 9 sanitizer"
    local errs; errs=$(cat "$WORK"/*.err 2>/dev/null | grep -c "ERROR: AddressSanitizer\|runtime error" | tr -d ' ')
    check "no sanitizer report in any run" "$([ "$errs" = 0 ] && echo ok || echo "$errs reports")"
    echo
    if [ "$fails" -eq 0 ]; then echo "$checks checks"; echo "RESULT: GREEN"; exit 0; fi
    echo "$checks checks"; echo "RESULT: RED ($fails failing)"; exit 1
}
[ "${TABLES_ONLY:-}" = recipes ] && { recipes_section; tables_finish; }
[ "${TABLES_ONLY:-}" = restart ] && { echo "### 17 restart rows (flavour $FLAVOUR)"; . "$HERE/tables_restart_rows.sh"; tables_finish; }

S="sampletone 0; instr 0;"
# table N tic loop len, then its rows: table row N R NOTE VOL FXTYPE FXVAL (NOTE -128 / VOL 255 empty)
T1="table 1 24 1 4; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table row 1 2 7 255 0 0; table row 1 3 -5 255 0 0;"

echo "### 1 N column, sample track, tic 24 (half a step), Loop, rows 0 +12 +7 -5"
play n24 "$S $T1 table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000
for k in "0 0" "1 12" "2 7" "3 -5" "4 0" "5 12"; do set -- $k; row n24 "$1" 24 "$2" "sample N, Loop"; done
# the edge of row 1: the first block (after the onset) whose crossings say 882 Hz, expect 21.5 blocks after the onset (+-2)
edge=$(python3 -I - "$KEEP/n24.blk" <<'PY'
import sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]; zc = [int(r[5]) for r in rows]
on = next(i for i, v in enumerate(rms) if v > 500)
print(next((i - on for i in range(on + 3, len(zc)) if zc[i] >= 5), -1))
PY
)
check "row 1 starts 24 uSteps (21.5 blocks) after the note (+-2 blocks)" "$(inr "$edge" 19.5 23.5 && echo ok || echo "first 882 Hz block at onset+$edge")"

echo "### 2 tic 12: the same rows at a quarter step"
play n12 "$S ${T1//table 1 24 1 4/table 1 12 1 4} table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 600
for k in "0 0" "1 12" "2 7" "3 -5" "4 0"; do set -- $k; row n12 "$1" 12 "$2" "sample N, tic 12" 0.08; done

echo "### 3 Once: rows 0 +12, then +12 holds"
play once "$S table 1 24 0 2; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 800
row once 1 24 12 "Once"
row once 2 24 12 "Once: the last row holds"
row once 3 24 12 "Once: the last row holds"

echo "### 4 V column and the row FX (tapamp: level after the track amplifier)"
play vol "$S table 1 24 1 4; table row 1 0 -128 255 0 0; table row 1 1 -128 50 0 0; table row 1 2 -128 255 0 0; table row 1 3 -128 255 18 20; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 1000
l0=$(lv vol 3 18.5); l1=$(lv vol 24.5 40); l2=$(lv vol 46 61.5); l3=$(lv vol 67.5 83); l4=$(lv vol 89 104.5)
[ -n "$EVID" ] && printf 'vol levels row0 %s row1 %s row2 %s row3 %s row4 %s\n' "$l0" "$l1" "$l2" "$l3" "$l4" >> "$EVID/table.txt"
r1=$(ratio "$l1" "$l0"); r2=$(ratio "$l2" "$l0"); r3=$(ratio "$l3" "$l0"); r4=$(ratio "$l4" "$l0")
check "V 50 is half the voice gain (linear)" "$(inr "$r1" 0.45 0.55 && echo ok || echo "row1/row0 $r1")"
check "an empty V is the note's volume again" "$(inr "$r2" 0.95 1.05 && echo ok || echo "row2/row0 $r2")"
check "row FX Volume 20 lowers the level" "$(inr "$r3" 0.005 0.2 && echo ok || echo "row3/row0 $r3")"
check "the row FX stays on through the next row (row 0 again, an empty FX cell keeps it)" "$(inr "$(ratio "$l4" "$l3")" 0.95 1.05 && echo ok || echo "row4/row0 $r4 row4/row3 $(ratio "$l4" "$l3")")"
# same note without any table: the level stays
play vol0 "$S setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 600
check "control: without a table the level is the same over the rows" "$(inr "$(ratio "$(lv vol0 24.5 40)" "$(lv vol0 3 18.5)")" 0.98 1.02 && echo ok || echo "$(lv vol0 24.5 40) vs $(lv vol0 3 18.5)")"
check "control: row 0 of a table with no N, V or FX has the level of the plain note" "$(inr "$(ratio "$l0" "$(lv vol0 3 18.5)")" 0.98 1.02 && echo ok || echo "$l0 vs $(lv vol0 3 18.5)")"

echo "### 5 TBL step FX (id 53)"
play tblnote "$S $T1 setstep 0 0 60 0 53 1 0 0;" "tap 0" 600
row tblnote 1 24 12 "TBL 1 on a note step, no binding: the table runs"
row tblnote 2 24 7 "TBL 1 on a note step, no binding: the table runs"
play tbl0 "$S $T1 table bind 0 1; setstep 0 0 60 0 53 0 0 0;" "tap 0" 600
row tbl0 1 24 0 "TBL 0 on a note step overrides the binding: no table"
row tbl0 2 24 0 "TBL 0 on a note step overrides the binding: no table"
# TBL 1 on the empty step 2 (86.1 blocks after the note): rows from there
play tblempty "$S $T1 setstep 0 0 60 0 0 0 0 0; setstep 0 2 -1 0 53 1 0 0;" "tap 0" 1100
check "TBL on an empty step: before it the note is plain" "$(near "$(hz tblempty 3 80)" 441 && echo ok || echo "$(hz tblempty 3 80) Hz")"
check "TBL on an empty step: the sounding note gets row 1 (+12)" "$(near "$(hz tblempty 110.6 125.6)" 882 && echo ok || echo "$(hz tblempty 110.6 125.6) Hz")"
check "TBL on an empty step: then row 2 (+7)" "$(near "$(hz tblempty 132.1 147.1)" "$(want 7)" && echo ok || echo "$(hz tblempty 132.1 147.1) Hz")"
# a bound table of one row +12, TBL 0 on the empty step 2 stops it and puts the instrument's tune back
play tblstop "$S table 1 24 1 1; table row 1 0 12 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 0 2 -1 0 53 0 0 0;" "tap 0" 1000
check "TBL 0 on an empty step: before it the table sounds (+12)" "$(near "$(hz tblstop 3 80)" 882 && echo ok || echo "$(hz tblstop 3 80) Hz")"
check "TBL 0 on an empty step: after it the voice is back at its own tune" "$(near "$(hz tblstop 92 120)" 441 && echo ok || echo "$(hz tblstop 92 120) Hz")"

echo "### 6 each track keeps its own position"
play trk2 "$S $T1 table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 1 1 60 0 0 0 0 0;" "tap 1" 800
row trk2 0 24 0 "track 2, note one step later: its own row 0"
row trk2 1 24 12 "track 2: its own row 1"
row trk2 2 24 7 "track 2: its own row 2"

echo "### 7 synth track (Poly part, instrument 64): N and V through the part"
TS="table 1 24 1 4; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table row 1 2 7 50 0 0; table row 1 3 0 255 40 48;"
play syn "instr 64; $TS table bind 64 1; setstep 0 0 60 64 0 0 0 0;" mix 1000
play syn0 "instr 64; setstep 0 0 60 64 0 0 0 0;" mix 1000
f0=$(hz syn 3 18.5); f1=$(hz syn 24.5 40); f2=$(hz syn 46 61.5); f3=$(hz syn 67.5 83); c0=$(hz syn0 3 18.5); c3=$(hz syn0 67.5 83)
L0=$(lv syn 3 18.5); L2=$(lv syn 46 61.5); C2=$(lv syn0 46 61.5); C0=$(lv syn0 3 18.5)
[ -n "$EVID" ] && printf 'synth hz row0 %s row1 %s row2 %s row3 %s | plain %s %s | rms row0 %s row2 %s plain %s %s\n' "$f0" "$f1" "$f2" "$f3" "$c0" "$c3" "$L0" "$L2" "$C0" "$C2" >> "$EVID/table.txt"
check "synth row 0 (N 0) plays the plain note" "$(near "$f0" "$c0" 0.04 && echo ok || echo "$f0 vs $c0 Hz")"
check "synth row 1 (+12) doubles the pitch" "$(inr "$(ratio "$f1" "$f0")" 1.92 2.08 && echo ok || echo "ratio $(ratio "$f1" "$f0")")"
check "synth row 2 (+7) is a fifth up" "$(inr "$(ratio "$f2" "$f0")" 1.44 1.56 && echo ok || echo "ratio $(ratio "$f2" "$f0")")"
check "synth row 2 (V 50) is about half the level of the plain note there" "$(inr "$(ratio "$L2" "$C2")" 0.4 0.6 && echo ok || echo "ratio $(ratio "$L2" "$C2")")"
check "synth row 3: a Tune FX (not a synth FX) is ignored, the pitch is the plain note" "$(near "$f3" "$c3" 0.04 && echo ok || echo "$f3 vs $c3 Hz")"

echo "### 8 project.mtff: the tables load, play and are written back byte identical"
sd="$WORK/mt"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
"$BIN" "$sd" "wait 500" >/dev/null 2>&1
crc_of() { od -An -tx1 -j "$(( $(stat -f %z "$1") - 4 ))" -N4 "$1" | awk '{printf "%s%s%s%s", $4, $3, $2, $1}'; }
check "a new project writes no table line" "$([ -f "$sd/Workspace/project.mtff" ] && [ "$(grep -cE '^(tbl|instr)\.' "$sd/Workspace/project.mtff")" = 0 ] && echo ok || cat "$sd/Workspace/project.mtff")"
HDR="$(head -1 "$sd/Workspace/project.mtff")"
printf '%s\n' "$HDR" "mt $(crc_of "$sd/Workspace/project.mt") $(stat -f %z "$sd/Workspace/project.mt")" "strum.ramp 100" \
    "tbl.1 24 1 4 00ff00000cff000007ff0000fbff0000" "instr.1.table 1" >"$sd/Workspace/project.mtff"
cp "$sd/Workspace/project.mtff" "$WORK/mtff.before"
play mtffplay "$S setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000 "$sd"
for k in "0 0" "1 12" "2 7" "3 -5"; do set -- $k; row mtffplay "$1" 24 "$2" "from project.mtff"; done
"$BIN" "$sd" "wait 500; dirty; wait 4000" >/dev/null 2>&1
check "an autosave writes the table lines back unchanged" "$([ "$(grep -cE '^(tbl|instr)\.' "$WORK/mtff.before")" = 2 ] && diff <(grep -E '^(tbl|instr)\.' "$WORK/mtff.before") <(grep -E '^(tbl|instr)\.' "$sd/Workspace/project.mtff") >/dev/null && echo ok || { echo; cat "$sd/Workspace/project.mtff"; })"

echo "### 10 an Off step: Loop runs on, Once ends on its own"
OFFST="setstep 0 0 60 0 0 0 0 0; setstep 0 1 -4 0 0 0 0 0;"
runst() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/$1" "wait 500; tempo 120; $2" 2>"$WORK/$1.err" | grep -E '^table(run|dump|bind|more)'; }
o=$(runst offloop "$S $T1 table bind 0 1; $OFFST audio 1; tap Play; wait 400; table run; wait 100; table run; tap Play; wait 100; table run")
l1=$(echo "$o" | sed -n 1p | awk '{print $4}'); l2=$(echo "$o" | sed -n 2p | awk '{print $4}'); l3=$(echo "$o" | sed -n 3p | awk '{print $3}')
check "Loop table: after the Off step (step 2) the runner still plays table 1" "$([ "${l1%%/*}" = 0:1 ] && [ "$(echo "$o" | sed -n 1p | awk '{print $3}')" = 0001 ] && echo ok || echo "$o")"
check "Loop table: its rows still advance after the Off step" "$([ "$l1" != "$l2" ] && echo ok || echo "$l1 then $l2")"
check "Stop still stops the table" "$([ "$l3" = 0000 ] && echo ok || echo "$o")"
o=$(runst offonce "$S table 1 24 0 2; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table bind 0 1; $OFFST audio 1; tap Play; wait 400; table run")
check "Once table: holds its last row and stops advancing (mask clear, table kept)" "$(echo "$o" | grep -q 'mask 0000 0:1/1 ' && echo ok || echo "$o")"

echo "### 11 live notes start the bound table (sequencer stopped)"
o=$(runst livepad "$S $T1 table bind 0 1; audio 1; padon 0 50; table run; wait 70; table run; padoff 0 50")
check "pad note: the bound table starts on track 1" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/0 ' && echo ok || echo "$o")"
check "pad note: its rows advance with the sequencer stopped" "$(echo "$o" | sed -n 2p | grep -q 'mask 0001 0:1/1 ' && echo ok || echo "$o")"
o=$(runst livemidi "$S $T1 table bind 0 1; audio 1; midion 60 100 50; table run; midioff 60 0 50")
check "USB MIDI note: the bound table starts" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/' && echo ok || echo "$o")"
o=$(runst livenone "$S $T1 audio 1; padon 0 50; table run; padoff 0 50")
check "pad note of an instrument without a table: no runner" "$(echo "$o" | grep -q 'mask 0000 0:0/' && echo ok || echo "$o")"
# a release ends a live note's Loop table once the voice is silent (user 2026-11-21), also with the sequencer stopped. Held: it keeps running
o=$(runst liverel "$S $T1 table bind 0 1; audio 1; padon 0 50; table run; wait 400; table run; padoff 0 50; wait 100; table run")
check "pad held: the Loop table keeps advancing (no end before the release)" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/' && echo "$o" | sed -n 2p | grep -q 'mask 0001 0:1/' && echo ok || echo "$o")"
check "pad release (sample): the Loop table ends, the runner is empty again" "$(echo "$o" | sed -n 3p | grep -q 'mask 0000 0:0/' && echo ok || echo "$o")"
o=$(runst liverelsyn "instr 64; $T1 table bind 64 1; audio 1; padon 0 50; table run; padoff 0 50; wait 3000; table run")
check "pad release (synth part): the Loop table runs through the release, then ends" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/' && echo "$o" | sed -n 2p | grep -q 'mask 0000 0:0/' && echo ok || echo "$o")"
o=$(runst livereladd "$S $T1 table bind 0 1; audio 1; padon 0 50; padoff 0 50; padon 0 50; table run; wait 200; table run")
check "pad struck again after a release: the table starts anew and keeps running while held" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/' && echo "$o" | sed -n 2p | grep -q 'mask 0001 0:1/' && echo ok || echo "$o")"
o=$(runst livemidirel "$S $T1 table bind 0 1; audio 1; midion 60 100 50; table run; midioff 60 0 50; wait 100; table run")
check "USB MIDI note off: the Loop table ends like a pad release" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/' && echo "$o" | sed -n 2p | grep -q 'mask 0000 0:0/' && echo ok || echo "$o")"
# pitch of the pad note on the voice tap: row 1 (+12) is twice row 0
ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/livepitch" "wait 500; tempo 120; $S $T1 table bind 0 1; audio 1; audiostat tap 0; audiostat 1; padon 0 600; audiostat 0; audiostat tapdump" \
    2>"$WORK/livepitch.err" | grep -E '^blk ' >"$KEEP/livepitch.blk"
p0=$(hz livepitch 3 18.5); p1=$(hz livepitch 24.5 40)
[ -n "$EVID" ] && printf 'live pad hz row0 %s row1 %s\n' "$p0" "$p1" >> "$EVID/table.txt"
check "pad note: row 1 (+12) doubles the pitch of row 0 with the sequencer stopped" "$(inr "$(ratio "$p1" "$p0")" 1.94 2.06 && echo ok || echo "row0 $p0 row1 $p1")"

echo "### 13 stopped on an external clock with no pulses (tableIdleFallback)"
# midiclk 0 only selects the USB clock in: no pulse ever arrives, so only the fallback (last known tempo, after 0.5 s without a pulse) can advance
o=$(runst extidle "$S $T1 table bind 0 1; midiclk 0; audio 1; padon 0 50; table run; wait 300; table run; wait 2000; table run; padoff 0 50")
e1=$(echo "$o" | sed -n 1p | awk '{print $4}'); e2=$(echo "$o" | sed -n 2p | awk '{print $4}'); e3=$(echo "$o" | sed -n 3p | awk '{print $4}')
check "external clock, no pulses: the pad note starts the bound table" "$(echo "$o" | sed -n 1p | grep -q 'mask 0001 0:1/0 ' && echo ok || echo "$o")"
check "external clock, no pulses: the table holds row 0 for the first 0.5 s" "$([ "$e2" = "$e1" ] && echo ok || echo "$e1 then $e2")"
check "external clock, no pulses: the rows advance after 0.5 s without a pulse" "$([ "$e3" != "$e1" ] && echo ok || echo "$e1 then $e3 (held)")"
o=$(runst intidle "$S $T1 table bind 0 1; audio 1; padon 0 50; table run; wait 2300; table run; padoff 0 50")
check "internal clock: unchanged, the rows advance at once" "$([ "$(echo "$o" | sed -n 1p | awk '{print $4}')" != "$(echo "$o" | sed -n 2p | awk '{print $4}')" ] && echo ok || echo "$o")"

echo "### 12 the Table page"
GOLD="$HERE/goldens/tables"; SH="$WORK/shots"; mkdir -p "$SH"
golden() {
    [ -s "$SH/$1.png" ] || { check "golden $1" "no screenshot"; return; }
    [ -z "${TABLES_PNG_DIR:-}" ] || { mkdir -p "$TABLES_PNG_DIR"; cp "$SH/$1.png" "$TABLES_PNG_DIR/$1.png"; }
    if [ -n "${TABLES_UPDATE:-}" ]; then mkdir -p "$GOLD"; cp "$SH/$1.png" "$GOLD/$1.png"; check "golden $1 written" ok; return; fi
    check "golden $1: byte equal to goldens/tables/$1.png" "$(cmp -s "$SH/$1.png" "$GOLD/$1.png" && echo ok || echo "differs (TABLES_UPDATE=1 rewrites it)")"
}
PAGE="instr 0; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400;"   # Parameters, Automation, Modulators (G11), Table
sd="$WORK/page"; rm -rf "$sd"
o=$(runst page "$PAGE shot $SH/page-empty.png; enc 3; wait 100; shot $SH/page-bound.png; tap F2; enc 12; tap F3; enc -12; tap F4; enc -1; \
tap Down; enc 12; tap Down; enc -5; tap Right; enc -40; tap Down; tap Right; enc 2; tap Right; enc 20; tap Up; tap Up; tap Left; tap Left; wait 100; shot $SH/page-edit.png; \
table dump bind 0; table dump 3; \
tap Left; hold Shift; tap Down; unhold Shift; wait 100; shot $SH/page-select.png; tap F5; tap Down 8; tap F6; wait 100; shot $SH/page-paste.png; table dump 3; \
tap Down; hold Shift; tap Up; unhold Shift; tap F7; table dump 3; \
tap F1; tap F5; enc 1; tap F6; table dump 4; tap F7; table dump 4; wait 100; shot $SH/page-cleared.png; dirty; wait 4000")
echo "$o" > "$KEEP/page.out"
d1=$(echo "$o" | grep '^tabledump 3' | sed -n 1p); d2=$(echo "$o" | grep '^tabledump 3' | sed -n 2p); d3=$(echo "$o" | grep '^tabledump 3' | sed -n 3p)
check "F1 + encoder binds table 3 to instrument 1" "$(echo "$o" | grep -q '^tablebind 0 3$' && echo ok || echo "$o")"
# rows: 0 N+12, 1 N-5 V60, 2 FX Panning(2nd) 70 (a new Pan starts at the centre 50, the encoder adds 20), tic 24, Once, len 4
R0=0cff0000; R1=fb3c0000
check "encoder edits: Tic 24, Once, Len 4, row 1 +12, row 2 -5 at 60 %, row 3 an FX at 20" \
    "$(echo "$d1" | grep -qE "^tabledump 3 24 0 4 $R0 $R1 80ff[0-9a-f]{2}46 80ff0000" && echo ok || echo "$d1")"
check "copy rows 1-2 (Shift+Down), paste at row 10" "$(echo "$d2" | awk -v a=$R0 -v b=$R1 '{exit !($15 == a && $16 == b && $6 == a && $7 == b)}' && echo ok || echo "$d2")"
check "clear rows 10-11 (Shift+Up selection, F7), rows 1-2 stay" "$(echo "$d3" | awk -v a=$R0 -v b=$R1 '{exit !($15 == "80ff0000" && $16 == "80ff0000" && $6 == a && $7 == b)}' && echo ok || echo "$d3")"
d4=$(echo "$o" | grep '^tabledump 4' | sed -n 1p); d5=$(echo "$o" | grep '^tabledump 4' | sed -n 2p)
check "copy the whole table (header), bind table 4, paste: table 4 = table 3" "$([ "${d4#tabledump 4}" = "${d3#tabledump 3}" ] && echo ok || echo "$d4 vs $d3")"
check "clear the whole table (header): table 4 is empty again" "$(echo "$d5" | grep -q '^tabledump 4 12 1 16 80ff0000' && echo ok || echo "$d5")"
check "the page's edits reach project.mtff (tbl.3 and instr.1.table 4)" \
    "$(grep -q '^tbl\.3 24 0 4 ' "$WORK/page/Workspace/project.mtff" && grep -q '^instr\.1\.table 4$' "$WORK/page/Workspace/project.mtff" && echo ok || cat "$WORK/page/Workspace/project.mtff")"
runst syn "instr 64; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; shot $SH/page-synth.png; tap Params; wait 400; shot $SH/page-synth-back.png" >/dev/null
# the grid takes the theme (Reddit, tracker-ff 2.0.0 beta 2: a fixed black page on every theme, all eight F key labels dimmed in the grid):
# theme 1 (Whiteout, background block 3E3E3E) must paint the page with that colour, not the dark theme's 0A0A0A, and the labels must stay in the
# active colours (the F8 label's own box colour is the label bar colour of the active set, not the inactive one)
runst thm "instr 64; theme 1; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap F1; enc 3; wait 200; shot $SH/page-theme.png" >/dev/null
px() { python3 -I - "$1" "$2" "$3" <<'PY'
import struct, sys, zlib
d = open(sys.argv[1], 'rb').read(); i = 8; idat = b''
while i < len(d):
    n, t = struct.unpack('>I4s', d[i:i + 8]); c = d[i + 8:i + 8 + n]; i += 12 + n
    if t == b'IHDR': w, h, bd, ct = struct.unpack('>IIBB', c[:10])
    if t == b'IDAT': idat += c
bp = {2: 3, 6: 4}[ct]; raw = zlib.decompress(idat); st = w * bp; rows = []; prev = bytearray(st); o = 0
for y in range(h):
    f = raw[o]; row = bytearray(raw[o + 1:o + 1 + st]); o += 1 + st
    for x in range(st):
        a = row[x - bp] if x >= bp else 0; b = prev[x]; cc = prev[x - bp] if x >= bp else 0
        if f == 1: row[x] = (row[x] + a) & 255
        elif f == 2: row[x] = (row[x] + b) & 255
        elif f == 3: row[x] = (row[x] + ((a + b) >> 1)) & 255
        elif f == 4:
            p = a + b - cc; pa, pb, pc = abs(p - a), abs(p - b), abs(p - cc)
            row[x] = (row[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else cc)) & 255
    rows.append(row); prev = row
x, y = int(sys.argv[2]), int(sys.argv[3]); print('%02X%02X%02X' % tuple(rows[y][x * bp:x * bp + 3]))
PY
}
check "Table page on theme 1: the page background is the theme's (3E3E3E), not the fixed 0A0A0A" \
    "$([ "$(px "$SH/page-theme.png" 400 300)" = 3E3E3E ] && echo ok || echo "pixel (400,300) = $(px "$SH/page-theme.png" 400 300)")"
check "Table page on the dark theme: the page background is still 0A0A0A" \
    "$([ "$(px "$SH/page-synth.png" 400 300)" = 0A0A0A ] && echo ok || echo "pixel (400,300) = $(px "$SH/page-synth.png" 400 300)")"
# live playhead: the mark moves with no key press (pads start the table, the page only waits)
o=$(runst live "$PAGE audio 1; enc 3; wait 100; padon 0 50; wait 80; shot $SH/live-a.png; wait 330; shot $SH/live-b.png; padoff 0 50; wait 100")
check "the Table page playhead moves with no key press (two screens apart differ)" "$([ -s "$SH/live-a.png" ] && [ -s "$SH/live-b.png" ] && ! cmp -s "$SH/live-a.png" "$SH/live-b.png" && echo ok || echo "no change (or no shot)")"
for n in page-empty page-bound page-edit page-select page-paste page-cleared page-synth; do golden "$n"; done
check "Params on the synth Table page goes back to Synth Parameters 1/4" "$([ -s "$SH/page-synth-back.png" ] && ! cmp -s "$SH/page-synth.png" "$SH/page-synth-back.png" && echo ok || echo "no change")"
# The page always opens with the cursor on the Table field (user decision 2026-11-21), whatever field the last visit left it on: after F2 the cursor
# stands on Tic, and the first encoder move after the return changes the bound table (Table 3 to 6) and leaves Tic alone
o=$(runst pagecur "$PAGE enc 3; wait 150; table dump bind 0; table dump 3; tap F2; wait 150; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; enc 3; wait 150; table dump bind 0; table dump 3; table dump 6")
check "Table page shown again: the cursor is back on the Table field (the first encoder move changes the bound table 3 to 6), Tic is not edited" \
    "$([ "$(echo "$o" | grep '^tablebind' | sed -n 2p)" = "tablebind 0 6" ] && echo "$o" | grep '^tabledump 3' | sed -n 2p | grep -q '^tabledump 3 12 1 16 ' && echo ok || echo "$o")"

echo "### 14 a project open binds the tables like the boot load (project folder with another name and path)"
# A project saved as /Projects/Tbl/Tp and found as /TblTest/P1 (copied, uploaded by the console): the open writes the new name and path into the
# Workspace project.mt, so its CRC is no longer the one project.mtff was stamped with. The open used to take that for a project.mt changed
# outside FF and parked instr.N.table (0 table calls on the unit after `open`, only a boot load of the same files bound them)
OP="Projects/Tbl"
sd="$WORK/opensrc"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth" "$sd/$OP"
"$BIN" "$sd" "wait 500; $T1 table bind 0 1; dirty; wait 3000; poke fmsave $OP Tp; wait 5000" >/dev/null 2>"$WORK/opensrc.err"
check "the saved project folder holds the table lines" "$(grep -q '^tbl\.1 24 1 4 ' "$sd/$OP/Tp/project.mtff" && grep -q '^instr\.1\.table 1$' "$sd/$OP/Tp/project.mtff" && echo ok || cat "$sd/$OP/Tp/project.mtff")"
sd="$WORK/opendst"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth" "$sd/TblTest"; cp -R "$WORK/opensrc/$OP/Tp" "$sd/TblTest/P1"
o=$("$BIN" "$sd" "wait 500; table dump bind 0; poke fmopen /TblTest P1; wait 8000; table dump 1; table dump bind 0" 2>"$WORK/opendst.err" | grep '^table')
check "open: before it the instrument has no table" "$(echo "$o" | sed -n 1p | grep -q '^tablebind 0 0$' && echo ok || echo "$o")"
check "open: the table rows of project.mtff load" "$(echo "$o" | grep -q '^tabledump 1 24 1 4 00ff0000 0cff0000 07ff0000 fbff0000' && echo ok || echo "$o")"
check "open: instrument 1 is bound to table 1 (a project of another name and path)" "$(echo "$o" | grep -q '^tablebind 0 1$' && echo ok || echo "$o")"
check "open: no 'parked' line in the Workspace project.mtff, the binding is kept" "$(! grep -q 'parked' "$sd/Workspace/project.mtff" && grep -q '^instr\.1\.table 1$' "$sd/Workspace/project.mtff" && echo ok || cat "$sd/Workspace/project.mtff")"
o=$("$BIN" "$sd" "wait 3000; table dump bind 0" 2>>"$WORK/opendst.err" | grep '^table')
check "start after the open: the Workspace project.mtff still binds instrument 1 (its stamp follows the Workspace project.mt)" "$(echo "$o" | grep -q '^tablebind 0 1$' && echo ok || echo "$o")"
# a project.mtff written for another project.mt still parks the binding (the stamp check is not switched off)
sd="$WORK/openstale"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth" "$sd/TblTest"; cp -R "$WORK/opensrc/$OP/Tp" "$sd/TblTest/P1"
sed -i.bak 's/^mt [0-9a-f]* /mt 00000001 /' "$sd/TblTest/P1/project.mtff" && rm -f "$sd/TblTest/P1/project.mtff.bak"   # a stamp of some other project.mt (-i.bak: the same on BSD and GNU sed)
o=$("$BIN" "$sd" "wait 500; poke fmopen /TblTest P1; wait 8000; table dump 1; table dump bind 0" 2>>"$WORK/openstale.err" | grep '^table')
check "open of a project.mtff with another stamp: the table rows load, the binding stays parked" "$(echo "$o" | grep -q '^tabledump 1 24 1 4 00ff' && echo "$o" | grep -q '^tablebind 0 0$' && echo ok || echo "$o")"

echo "### 14b a live table's send FX and a project open (Neon 4 of poly-neon-review-210)"
# A pad starts the bound table with the sequencer stopped: row 0 holds a Reverb freeze (XRZ, FX 68, value 1). Nothing but Stop used to give the
# project's reverb back, and a stopped sequencer has no Stop to run. The release of the pad ends the table and with it the freeze
LIVEFX="$S $T1 table row 1 0 0 255 68 1; table bind 0 1; audio 1;"
sendm() { grep '^sendfx' "$WORK/$1.poke.out" | sed -n "${2}p" | sed -n 's/^sendfx m\([0-9]*\) .*/\1/p'; }   # the mask of the send FX that hold a step value, line N of the poke output
rm -rf "$WORK/livefx" "$WORK/livefx.poke" "$WORK/livefx.poke.out"
UISHOT_POKE="$WORK/livefx.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/livefx" "wait 500; tempo 120; $LIVEFX padon 0 50; wait 150; poke sendfx; padoff 0 50; wait 400; poke sendfx; wait 100" >/dev/null 2>"$WORK/livefx.err"
check "live table: the pad holds a Reverb freeze (XRZ set, mask 16)" "$([ "$(sendm livefx 1)" = 16 ] && echo ok || cat "$WORK/livefx.poke.out")"
check "live table: its end (pad release, sequencer stopped) lets the freeze go (mask 0)" "$([ "$(sendm livefx 2)" = 0 ] && echo ok || cat "$WORK/livefx.poke.out")"
# a table started by a step while the sequencer plays is not touched by the end of an idle one: Stop still ends it (control)
rm -rf "$WORK/livefx2" "$WORK/livefx2.poke" "$WORK/livefx2.poke.out"
UISHOT_POKE="$WORK/livefx2.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/livefx2" "wait 500; tempo 120; $LIVEFX padon 0 50; wait 150; tap Play; wait 150; poke sendfx; tap Play; wait 200; poke sendfx" >/dev/null 2>"$WORK/livefx2.err"
check "live table kept while the sequencer plays: still held (mask 16)" "$([ "$(sendm livefx2 1)" = 16 ] && echo ok || cat "$WORK/livefx2.poke.out")"
check "live table: Stop of the sequencer lets it go (control, mask 0)" "$([ "$(sendm livefx2 2)" = 0 ] && echo ok || cat "$WORK/livefx2.poke.out")"
# a project open with the pad still held: the new project starts with no send FX of the old one and no table of it running
sd="$WORK/openlive"; rm -rf "$sd" "$WORK/openlive.poke" "$WORK/openlive.poke.out"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth" "$sd/TblTest"; cp -R "$WORK/opensrc/$OP/Tp" "$sd/TblTest/P1"
UISHOT_POKE="$WORK/openlive.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $LIVEFX padon 0 50; wait 150; poke sendfx; poke fmopen /TblTest P1; wait 8000; poke sendfx; table run" 2>"$WORK/openlive.err" >"$WORK/openlive.out"
check "open while a live table holds a Reverb freeze: it is held before the open (mask 16)" "$([ "$(sendm openlive 1)" = 16 ] && echo ok || cat "$WORK/openlive.poke.out")"
check "open while a live table holds a Reverb freeze: the new project starts with no send FX moved (mask 0)" "$([ "$(sendm openlive 2)" = 0 ] && echo ok || cat "$WORK/openlive.poke.out")"
check "open while a live table runs: no table of the old project keeps running" "$(grep '^tablerun' "$WORK/openlive.out" | tail -1 | grep -q 'mask 0000 ' && echo ok || cat "$WORK/openlive.out")"

fresh() { rm -rf "$WORK/$1"; echo "$WORK/$1"; }
echo "### 15 the FX picker (a held Fx key shows every FX of a row at once)"
# The ids the encoder gave before the picker (the pattern editor's list order, the FX a row takes), in that order: Volume Panning Micro-tune
# Glide Rnd Volume Rev Playback Position Slice Vol/Pan/Filt/Pos/F.tune LFO Overdrive Low-pass Band-pass High-pass Delay Reverb Bit Depth Tune
# Slide up/down WT Vol Env WT Filt Env Gran Length CC A-F. The picker has the same FX in another order (four columns filled down)
OLDFX="12 1f 22 13 07 1a 16 19 17 18 23 24 21 26 1b 1d 1c 1e 20 27 28 29 2a 2b 2c 2d 08 09 0a 0b 0c 25"
FXROW="$PAGE enc 3; wait 100; tap Down; tap Right; tap Right;"      # table 3 bound, the cursor on row 1, the FX cell
rowtype() { echo "$1" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 2)}'; }
# the encoder: 33 clicks from None, one FX each, no id twice, the same set as before, the last click stays on the last FX
cmd="wait 500; $FXROW"; for i in $(seq 1 52); do cmd="$cmd enc 1; table dump 3;"; done
sweep=$("$BIN" "$(fresh pksweep)" "$cmd" 2>"$WORK/pksweep.err" | grep '^tabledump 3' | awk '{printf "%s ", substr($6, 5, 2)}')
n=$(echo $sweep | wc -w | tr -d ' ')
NEWFX="f1 f2 35 30 f3 f4 f5 f6 3f 40 41 42 43 44 45 46 47"   # rows A (gapfill-g1): Kil, Del, TBL, Chance FX, g8: Ret, Arp, Rnd, Rnl, g6: EQ bank (step FX 63), gapfill-tblpick: XDT XDF XRS XRD XRZ VMX VDE VRE (64..71). Hop (f0) is never in rowFxAllowed
check "encoder: 52 clicks from None, the 31st is Hop (f0), the 40th is Chance FX (30), the 41st Rnl (f6), the 42nd EQ bank (3f), the 43rd XDT (40), the 50th VRE (47), the last two stay on it" \
    "$([ "$n" = 52 ] && [ "$(echo $sweep | cut -d' ' -f31)" = f0 ] && [ "$(echo $sweep | cut -d' ' -f40)" = 30 ] && [ "$(echo $sweep | cut -d' ' -f41)" = f6 ] && [ "$(echo $sweep | cut -d' ' -f42)" = 3f ] && [ "$(echo $sweep | cut -d' ' -f43)" = 40 ] && [ "$(echo $sweep | cut -d' ' -f50)" = 47 ] && [ "$(echo $sweep | cut -d' ' -f50)" = "$(echo $sweep | cut -d' ' -f52)" ] && echo ok || echo "$sweep")"
check "encoder: the picker order holds the 32 row FX of before plus Hop, Kil, Del, TBL, Chance FX, Ret, Arp, Rnd, Rnl, EQ bank and the 8 send effect FX (no id twice, none missing)" \
    "$([ "$(echo $sweep | tr ' ' '\n' | head -50 | sort | tr '\n' ' ')" = "$(echo $OLDFX f0 $NEWFX | tr ' ' '\n' | sort | tr '\n' ' ')" ] && echo ok || echo "$sweep")"
cmd="wait 300;"; for i in $(seq 1 255); do cmd="$cmd table fxok $i;"; done
okset=$("$BIN" "$(fresh pkok)" "$cmd" 2>"$WORK/pkok.err" | awk '/^tablefxok/ && $3 == 1 {printf "%02x\n", $2}' | sort | tr '\n' ' ')
check "tables::rowFxAllowed and the runner FX take exactly the FX of the picker but Hop (every id 1..255 asked)" \
    "$([ "$okset" = "$(echo $OLDFX $NEWFX | tr ' ' '\n' | sort | tr '\n' ' ')" ] && echo ok || echo "allowed: $okset")"
# steps from an empty FX cell to an FX: encoder clicks before and after, key presses with the picker (arrows, or hold + one pad)
[ -n "$EVID" ] && printf '%-12s %-3s %14s %14s %12s %10s\n' FX id "enc before" "enc after" "picker arrows" "picker pad" > "$EVID/steps.txt"
for c in "Volume|12|1|1|Down|1|1" "Panning|1f|2|2|Down 2|2|2" "Delay Send|1e|18|11|Right|1|11" "Reverb Send|20|19|12|Right;Down|2|12" "Low-pass|1b|15|13|Right;Down 2|3|13" "CC A|08|27|33|Right 3|3|33" "XDT|40|43|44|Right 4|4|44" "XRD|43|46|47|Right 4;Down 3|7|47"; do
    IFS='|' read -r nm id before after arrows presses pad <<<"$c"
    keys=""; IFS=';' read -ra parts <<<"$arrows"; for q in "${parts[@]}"; do keys="$keys tap $q;"; done
    o=$("$BIN" "$(fresh pkarr)" "wait 500; $FXROW hold Fx; wait 60;$keys unhold Fx; wait 100; table dump 3" 2>"$WORK/pkarr.err" | grep '^table'); got=$(rowtype "$o")
    check "picker: $nm in $presses arrow press(es) after the held Fx key (the encoder took $before clicks)" "$([ "$got" = "$id" ] && echo ok || echo "got $got: $o")"
    o=$("$BIN" "$(fresh pkpad)" "wait 500; $FXROW hold Fx; wait 60; pad $pad; unhold Fx; wait 100; table dump 3" 2>"$WORK/pkpad.err" | grep '^table'); got=$(rowtype "$o")
    check "picker: $nm with one pad press (pad $pad) after the held Fx key" "$([ "$got" = "$id" ] && echo ok || echo "got $got: $o")"
    o=$("$BIN" "$(fresh pkenc)" "wait 500; $FXROW hold Fx; wait 60; enc $after; unhold Fx; wait 100; table dump 3" 2>"$WORK/pkenc.err" | grep '^table'); got=$(rowtype "$o")
    check "picker: $nm after $after encoder clicks in the picker" "$([ "$got" = "$id" ] && echo ok || echo "got $got: $o")"
    [ -n "$EVID" ] && printf '%-12s %-3s %14s %14s %12s %10s\n' "$nm" "$id" "$before" "$after" "$presses" 1 >> "$EVID/steps.txt"
done
# the other keys that open it, Delete, the release, a table-less instrument
o=$("$BIN" "$(fresh pkf8)" "wait 500; $FXROW hold F8; wait 60; tap Right; unhold F8; wait 100; table dump 3; hold Vol; wait 60; tap Down; unhold Vol; wait 100; table dump 3" 2>"$WORK/pkf8.err" | grep '^table')
check "F8 held opens the picker (Right: Delay Send), Vol held too (the Down from Delay Send: Reverb Send)" \
    "$([ "$(rowtype "$(echo "$o" | sed -n 1p)")" = 1e ] && [ "$(rowtype "$(echo "$o" | sed -n 2p)")" = 20 ] && echo ok || echo "$o")"
o=$("$BIN" "$(fresh pkdel)" "wait 500; $FXROW enc 2; hold Fx; wait 60; tap Right; tap Delete; unhold Fx; wait 100; table dump 3" 2>"$WORK/pkdel.err" | grep '^table')
check "Delete in the picker picks none: the row's Panning goes" "$([ "$(rowtype "$o")" = 00 ] && echo ok || echo "$o")"
o=$("$BIN" "$(fresh pkkeep)" "wait 500; $FXROW enc 2; enc 5; table dump 3; hold Fx; wait 60; unhold Fx; wait 100; table dump 3" 2>"$WORK/pkkeep.err" | grep '^table')
check "a tap on the Fx key changes nothing (the FX and its value stay)" "$([ "$(echo "$o" | sed -n 1p)" = "$(echo "$o" | sed -n 2p)" ] && echo ok || echo "$o")"
o=$("$BIN" "$(fresh pkoff)" "wait 500; $PAGE hold Fx; wait 60; tap Down; unhold Fx; wait 100; table dump bind 0; table dump 3" 2>"$WORK/pkoff.err" | grep '^table')
check "no table on the instrument: the held Fx key opens nothing" "$(echo "$o" | grep -q '^tablebind 0 0$' && echo "$o" | grep -q '^tabledump 3 12 1 16 80ff0000' && echo ok || echo "$o")"
# screens: the picker open on an empty FX cell, moved, set, and the cells with the long names
runst pkshot "$FXROW tap Down; tap Down; hold Fx; wait 100; shot $SH/page-pick.png; tap Right; tap Down; wait 100; shot $SH/page-pick-sel.png; unhold Fx; wait 100; shot $SH/page-pick-set.png" >/dev/null
runst pkname "$PAGE enc 3; wait 100; table row 3 0 -128 255 32 5; table row 3 1 -128 255 30 5; table row 3 2 -128 255 26 5; table row 3 3 -128 255 8 5; table row 3 4 -128 255 45 5; table row 3 5 -128 255 44 5; table row 3 6 -128 255 31 5; table row 3 7 -128 255 18 64; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; shot $SH/page-fxnames.png" >/dev/null
# tables-ux (2026-12-15): a new Pan starts at the centre (50 = 0x32), the other FX at their smallest value
o=$("$BIN" "$(fresh pkpan)" "wait 500; $FXROW enc 2; table dump 3" 2>"$WORK/pkpan.err" | grep '^table')
check "a new Pan FX starts at 50 (the centre), not 0" "$([ "$(rowtype "$o")" = 1f ] && [ "$(echo "$o" | tail -1 | awk '{print substr($6, 7, 2)}')" = 32 ] && echo ok || echo "$o")"
o=$("$BIN" "$(fresh pkvol)" "wait 500; $FXROW enc 1; table dump 3" 2>"$WORK/pkvol.err" | grep '^table')
check "a new Volume FX still starts at 0" "$([ "$(rowtype "$o")" = 12 ] && [ "$(echo "$o" | tail -1 | awk '{print substr($6, 7, 2)}')" = 00 ] && echo ok || echo "$o")"
# tables-ux2: a new Microtune starts at 99 (0x63, offset 0), a new Tune at 24 (0x18, offset 0), Shift + encoder moves the X digit of a hex XY value 16 at a time
o=$("$BIN" "$(fresh pkmic)" "wait 500; $FXROW enc 4; table dump 3" 2>"$WORK/pkmic.err" | grep '^table')
check "a new Microtune FX starts at 99 (offset 0)" "$([ "$(rowtype "$o")" = 22 ] && [ "$(echo "$o" | tail -1 | awk '{print substr($6, 7, 2)}')" = 63 ] && echo ok || echo "$o")"
o=$("$BIN" "$(fresh pktune)" "wait 500; $FXROW enc 5; table dump 3" 2>"$WORK/pktune.err" | grep '^table')
check "a new Tune FX starts at 24 (offset 0)" "$([ "$(rowtype "$o")" = 28 ] && [ "$(echo "$o" | tail -1 | awk '{print substr($6, 7, 2)}')" = 18 ] && echo ok || echo "$o")"
xyval() { echo "$1" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 4)}'; }
o=$("$BIN" "$(fresh xyarp)" "wait 500; $FXROW enc 9; tap Right; enc 3; hold Shift; enc 1; enc 1; unhold Shift; enc 2; table dump 3" 2>"$WORK/xyarp.err" | grep '^table')
check "Arp: encoder +3 gives 03, Shift + encoder twice adds 2 x 16, the encoder alone 2 more: 25 (X digit 2, Y digit 5)" "$([ "$(xyval "$o")" = f425 ] && echo ok || echo "$(xyval "$o")")"
o=$("$BIN" "$(fresh xyhop)" "wait 500; $FXROW enc 31; tap Right; hold Shift; enc 3; unhold Shift; enc 2; hold Shift; enc -3; unhold Shift; enc 1; table dump 3" 2>"$WORK/xyhop.err" | grep '^table')
check "Hop: Shift + encoder 16 up, encoder 2 up, Shift + encoder 16 down, encoder 1 up: row 4 of count 0 (value 03)" "$([ "$(xyval "$o")" = f003 ] && echo ok || echo "$(xyval "$o")")"
o=$("$BIN" "$(fresh xyvol)" "wait 500; $FXROW enc 1; tap Right; hold Shift; enc 2; unhold Shift; table dump 3" 2>"$WORK/xyvol.err" | grep '^table')
check "Shift + encoder on a plain value (Volume) keeps the generic acceleration (2 detents boost to 4, not 16)" "$([ "$(xyval "$o")" = 1204 ] && echo ok || echo "$(xyval "$o")")"
# a synth part ignores Volume (12) and Tune (28): its picker steps over them, the other 48 entries and their order stay
SFXROW="instr 64; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap F1; enc 3; wait 100; tap Down; tap Right; tap Right;"
cmd="wait 500; $SFXROW"; for i in $(seq 1 52); do cmd="$cmd enc 1; table dump 3;"; done
ssweep=$("$BIN" "$(fresh pksyn)" "$cmd" 2>"$WORK/pksyn.err" | grep '^tabledump 3' | awk '{printf "%s ", substr($6, 5, 2)}')
want=$(echo $sweep | tr ' ' '\n' | head -50 | grep -v -x -e 12 -e 28 | tr '\n' ' ')
check "synth picker, encoder: 52 clicks give the 48 FX of a sample row but Volume and Tune, in the same order, the last 4 stay on VRE" \
    "$([ "$(echo $ssweep | tr ' ' '\n' | head -48 | tr '\n' ' ')" = "$want" ] && [ "$(echo $ssweep | wc -w | tr -d ' ')" = 52 ] && [ "$(echo $ssweep | cut -d' ' -f48)" = 47 ] && [ "$(echo $ssweep | cut -d' ' -f52)" = 47 ] && echo ok || echo "$ssweep vs $want")"
o=$("$BIN" "$(fresh pksynkey)" "wait 500; $SFXROW hold Fx; wait 60; tap Down; unhold Fx; wait 100; table dump 3" 2>"$WORK/pksynkey.err" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 2)}')
check "synth picker: Down from None lands on Panning (1f), Volume is skipped" "$([ "$o" = 1f ] && echo ok || echo "got $o")"
o=$("$BIN" "$(fresh pksynpad1)" "wait 500; $SFXROW hold Fx; wait 60; pad 1; unhold Fx; wait 100; table dump 3" 2>"$WORK/pksynpad1.err" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 2)}')
o2=$("$BIN" "$(fresh pksynpad5)" "wait 500; $SFXROW hold Fx; wait 60; pad 5; unhold Fx; wait 100; table dump 3" 2>"$WORK/pksynpad5.err" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 2)}')
check "synth picker: the pad of Volume (entry 1) picks Panning (1f), the pad of Tune (entry 5) picks Glide (13), not the hidden FX" "$([ "$o" = 1f ] && [ "$o2" = 13 ] && echo ok || echo "got $o $o2")"
# a synth row that already holds Volume keeps it (the picker stays on it, closing it changes nothing) and the cell shows it
o=$("$BIN" "$(fresh pksynheld)" "wait 500; $SFXROW table fx 3 0 0 18 40; hold Fx; wait 60; unhold Fx; wait 100; table dump 3" 2>"$WORK/pksynheld.err" | grep '^tabledump 3' | tail -1 | awk '{print substr($6, 5, 2) substr($6, 7, 2)}')
check "synth row holding Volume 40 (0x28): the picker opens and closes on it, the FX and value stay" "$([ "$o" = 1228 ] && echo ok || echo "got $o")"
# gapfill-tblpick: the picker on a send effect FX (the 5th column, no pad past entry 47: VMX VDE VRE are reached by the arrows), and the cells that name them
runst pksend "$FXROW hold Fx; wait 60; pad 47; wait 100; shot $SH/page-pick-send.png; tap Down 4; wait 100; shot $SH/page-pick-send-end.png; unhold Fx; wait 100; shot $SH/page-pick-send-set.png" >/dev/null
runst fxsend "$PAGE enc 3; wait 100; table row 3 0 -128 255 64 12; table fx 3 0 1 65 80; table row 3 1 -128 255 66 90; table fx 3 1 1 67 10; table row 3 2 -128 255 68 1; table fx 3 2 2 69 50; table row 3 3 -128 255 70 40; table fx 3 3 1 71 30; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; shot $SH/page-fxsend.png" >/dev/null
# tables-ux: Pan as L50..C..R50, Tune and Micro-tune as offsets (the stored values 0..100, 0..48, 0..198 stay), the synth picker without Volume and Tune
runst vals "table bind 0 3; table row 3 0 7 80 0 0; table fx 3 0 0 31 0; table fx 3 0 1 40 0; table fx 3 0 2 34 0; table fx 3 1 0 31 49; table fx 3 1 1 40 24; table fx 3 1 2 34 99; table fx 3 2 0 31 50; table fx 3 2 1 40 48; table fx 3 2 2 34 198; table fx 3 3 0 31 51; table fx 3 3 1 40 25; table fx 3 3 2 34 100; table fx 3 4 0 31 100; $PAGE wait 100; shot $SH/page-values.png" >/dev/null
runst synpick "$SFXROW hold Fx; wait 100; shot $SH/page-synth-pick.png; unhold Fx" >/dev/null
# tables-ux2: the dim defaults of an empty N and V cell, the row time next to Tic, the V mult head, the Volume FX hint in the picker, Hop and XY values
runst hints "$PAGE enc 3; wait 100; table row 3 0 7 80 0 0; table fx 3 1 0 240 35; table fx 3 1 1 243 37; table fx 3 2 0 244 55; table fx 3 2 2 31 18; table row 3 3 -128 255 18 40; wait 100; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; tap Params; wait 400; shot $SH/page-hints.png" >/dev/null
runst pkvol "$FXROW hold Fx; wait 100; tap Down; wait 100; shot $SH/page-pick-volume.png; unhold Fx" >/dev/null
for n in page-pick page-pick-sel page-pick-set page-fxnames page-pick-send page-pick-send-end page-pick-send-set page-fxsend page-values page-synth-pick page-hints page-pick-volume; do golden "$n"; done

echo "### 16 full tables: 3 FX per row and HOP"
# table fx N R COL TYPE VAL: FX column COL 0..2 of row R. HOP is type 240, value = count * 16 + row (0-based)
HOPT="table 1 24 1 4; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table row 1 2 7 255 0 0; table row 1 3 -5 255 0 0;"
# 2 hops from row 2 to row 1, then row 3: 0 +12 +7 +12 +7 +12 +7 -5, then Loop to row 0
play hop2 "$S $HOPT table fx 1 2 1 240 33; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1400
n=0; for sm in 0 12 7 12 7 12 7 -5 0 12; do row hop2 $n 24 $sm "HOP 2x to row 2 (FX2 column)" 0.08; n=$((n+1)); done
# for ever (count 0): 0 +12 +7 +12 +7 +12 +7 ..., row 3 (-5) is never reached
play hopev "$S $HOPT table fx 1 2 2 240 1; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1400
n=0; for sm in 0 12 7 12 7 12 7 12 7; do row hopev $n 24 $sm "HOP for ever to row 2 (FX3 column)" 0.08; n=$((n+1)); done
# the HOP in the first FX column (the Row's own FX) works the same, in a Once table too
play hopc0 "$S table 1 24 0 3; table row 1 0 0 255 0 0; table row 1 1 12 255 240 16; table row 1 2 7 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000
n=0; for sm in 0 12 0 12 7; do row hopc0 $n 24 $sm "Once, HOP 1x back to row 1 in the FX1 column (rows 1 2 twice, then row 3 holds)" 0.08; n=$((n+1)); done
# 3 FX: the 2nd and the 3rd column act (Volume 20 lowers the level, each alone), the runner stops them with the table
VT="table 1 24 1 2; table row 1 0 0 255 0 0; table row 1 1 0 255 0 0;"
play fx1 "$S $VT table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
play fx2 "$S $VT table fx 1 1 1 18 20; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
play fx3 "$S $VT table fx 1 1 2 18 20; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
play fx0 "$S $VT table fx 1 1 0 18 20; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
b0=$(lv fx1 24.5 40); b1=$(lv fx1 3 18.5)
check "control: a table without FX keeps the level on row 1" "$(inr "$(ratio "$b0" "$b1")" 0.95 1.05 && echo ok || echo "$b0 vs $b1")"
for c in 0 1 2; do
    k=fx$c; [ $c = 0 ] && k=fx0; [ $c = 1 ] && k=fx2; [ $c = 2 ] && k=fx3
    l0=$(lv $k 3 18.5); l1=$(lv $k 24.5 40)
    [ -n "$EVID" ] && printf 'FX column %s volume row0 %s row1 %s\n' "$((c+1))" "$l0" "$l1" >> "$EVID/table.txt"
    check "Volume 20 in FX column $((c+1)) lowers the level on row 1" "$(inr "$(ratio "$l1" "$l0")" 0.005 0.2 && echo ok || echo "row1/row0 $(ratio "$l1" "$l0")")"
done
# the three columns together: Volume in col 1, Panning in col 2 and a Delay Send in col 3 (no clash: three slots, the dump holds all three)
o=$(runst fx3dump "table 1 12 1 2; table fx 1 0 0 18 20; table fx 1 0 1 31 64; table fx 1 0 2 30 5; table dump 1; table dump more 1")
check "table dump: the 1st, 2nd and 3rd FX of a row are stored apart" "$(echo "$o" | grep -q '^tabledump 1 12 1 2 80ff1214' && echo ok || echo "$o")"
o=$("$BIN" "$(fresh fx3d)" "wait 500; table 1 12 1 2; table fx 1 0 0 18 20; table fx 1 0 1 31 64; table fx 1 0 2 30 5; table dump more 1" 2>"$WORK/fx3d.err" | grep '^tablemore')
check "table dump more: FX 2 (31 64) and FX 3 (30 5) of row 0" "$(echo "$o" | grep -q '^tablemore 1 1f401e05 00000000' && echo ok || echo "$o")"
# project.mtff with a tbl2 line: the rows play, the HOP hops, an autosave writes tbl and tbl2 back unchanged, an old file writes no tbl2 line
sd="$WORK/mt2"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
"$BIN" "$sd" "wait 500" >/dev/null 2>&1
HDR="$(head -1 "$sd/Workspace/project.mtff")"
printf '%s\n' "$HDR" "mt $(crc_of "$sd/Workspace/project.mt") $(stat -f %z "$sd/Workspace/project.mt")" "strum.ramp 100" \
    "tbl.1 24 1 4 00ff00000cff000007ff0000fbff0000" "tbl2.1 0000000000000000f0211214" "instr.1.table 1" >"$sd/Workspace/project.mtff"
cp "$sd/Workspace/project.mtff" "$WORK/mtff2.before"
play mt2play "$S setstep 0 0 60 0 0 0 0 0;" "tap 0" 1400 "$sd"
n=0; for sm in 0 12 7 12 7 12 7 -5; do row mt2play $n 24 $sm "from project.mtff with tbl2 (HOP in FX2)" 0.08; n=$((n+1)); done
"$BIN" "$sd" "wait 500; dirty; wait 4000" >/dev/null 2>&1
check "an autosave writes the tbl and tbl2 lines back unchanged" "$(diff <(grep -E '^(tbl|tbl2|instr)\.' "$WORK/mtff2.before") <(grep -E '^(tbl|tbl2|instr)\.' "$sd/Workspace/project.mtff") >/dev/null && grep -q '^tbl2\.1 ' "$sd/Workspace/project.mtff" && echo ok || { echo; cat "$sd/Workspace/project.mtff"; })"
o=$("$BIN" "$(fresh mt3)" "wait 500; $HOPT table bind 0 1; dirty; wait 4000" 2>/dev/null; true)
check "a table with no 2nd or 3rd FX writes no tbl2 line" "$(! grep -q '^tbl2\.' "$WORK/mt3/Workspace/project.mtff" && grep -q '^tbl\.1 24 1 4 ' "$WORK/mt3/Workspace/project.mtff" && echo ok || cat "$WORK/mt3/Workspace/project.mtff")"
# the page: the FX2 / FX3 cells of a row, the Hop in the picker, a screen
runst pagefx "table bind 0 3; table row 3 0 7 80 0 0; table fx 3 0 0 18 20; table fx 3 0 1 240 33; table fx 3 0 2 31 64; table fx 3 1 1 30 5; table fx 3 2 2 240 0; $PAGE wait 100; shot $SH/page-fx3.png" >/dev/null
golden page-fx3
o=$("$BIN" "$(fresh pkhop)" "wait 500; $FXROW tap Right; tap Right; hold Fx; wait 60; enc 31; unhold Fx; wait 100; tap Right; enc 17; table dump 3; table dump more 3" 2>"$WORK/pkhop.err" | grep '^table')
check "the picker on the FX2 name cell sets Hop (f0) in FX2 only, the encoder on its value makes 17" "$(echo "$o" | grep -q '^tablemore 3 f0110000 00000000' && echo ok || echo "$o")"

echo "### 17 Delay and Reverb send in the row FX: a later 0 ends a send set earlier, also from another column"
# sendpoll NAME "setup" PEEK: the table (Once, tic 192 = 4 steps per row, 2 rows) plays on track 0, PEEK ("fx34play player 0" or "partauto 0") is read 12 x 80 ms
# (row 1 starts at 500 ms): the first line is row 0, the last one row 1. Output $WORK/NAME.poke.out
sendpoll() {
    local sd="$WORK/$1"; rm -rf "$sd" "$WORK/$1.poke" "$WORK/$1.poke.out"
    local pk=""; for _ in 1 2 3 4 5 6 7 8 9 10 11 12; do pk="$pk wait 80; poke $3;"; done
    UISHOT_POKE="$WORK/$1.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $2 audio 1; tap Play; $pk tap Play; wait 200" >/dev/null 2>"$WORK/$1.err"
    cp "$WORK/$1.poke.out" "$KEEP/$1.poke.out" 2>/dev/null
}
sendat() { sed -n "${2}p" "$WORK/$1.poke.out" | sed -n "s/.*$3 \([0-9.]*\).*/\1/p"; }   # first (1) or last ($) line, the value after the key
TS="table 1 192 0 2;"
# sample track: Delay Send 100 in column 2 on row 0, 0 in column 1 on row 1 (column 1 sits on the lowest ranked slot, column 2 on a more significant one)
for ty in "30 dly Delay" "32 rev Reverb"; do
    set -- $ty
    sendpoll "snd$2" "sampletone 0; instr 0; $TS table fx 1 0 1 $1 100; table fx 1 1 0 $1 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "fx34play player 0"
    a=$(sendat "snd$2" 1 "$2"); z=$(sendat "snd$2" '$' "$2")
    check "sample track, $3 Send: 100 in FX column 2 on row 0 (the player holds $a)" "$([ "$a" = 100 ] && echo ok || echo "first poll $a")"
    check "sample track, $3 Send: 0 in FX column 1 on row 1 ends it (the player holds $z)" "$([ "$z" = 0 ] && echo ok || echo "last poll $z, want 0: $(tail -1 "$WORK/snd$2.poke.out")")"
done
# the same FX in one column and the other way round (100 in column 1, 0 in column 2): worked before, stays
sendpoll sndcol "sampletone 0; instr 0; $TS table fx 1 0 0 30 100; table fx 1 1 1 30 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "fx34play player 0"
check "sample track, Delay Send: 100 in column 1, 0 in column 2 ends it" "$([ "$(sendat sndcol '$' dly)" = 0 ] && echo ok || tail -1 "$WORK/sndcol.poke.out")"
sendpoll sndone "sampletone 0; instr 0; $TS table fx 1 0 0 30 100; table fx 1 1 0 30 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "fx34play player 0"
check "sample track, Delay Send: 100 and 0 in the same column ends it" "$([ "$(sendat sndone '$' dly)" = 0 ] && echo ok || tail -1 "$WORK/sndone.poke.out")"
# a Reverb Send in column 2 is not touched by a Delay Send in column 1 (another parameter)
sendpoll sndother "sampletone 0; instr 0; $TS table fx 1 0 1 32 100; table fx 1 1 0 30 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "fx34play player 0"
check "sample track: a Delay Send in column 1 leaves the Reverb Send of column 2 on" "$([ "$(sendat sndother '$' rev)" = 100 ] && echo ok || tail -1 "$WORK/sndother.poke.out")"
# synth part (Poly, instrument 64): the part params with every source, the value the engine applies is the number after the "="
for ty in "30 dly Delay" "32 rev Reverb"; do
    set -- $ty
    sendpoll "sns$2" "instr 64; $TS table fx 1 0 1 $1 100; table fx 1 1 0 $1 0; table bind 64 1; setstep 0 0 60 64 0 0 0 0;" "fx34play partauto 0"
    a=$(sed -n "1p" "$WORK/sns$2.poke.out" | sed -n "s/.* $2 \[[^]]*\] = \([-0-9.]*\).*/\1/p"); z=$(sed -n '$p' "$WORK/sns$2.poke.out" | sed -n "s/.* $2 \[[^]]*\] = \([-0-9.]*\).*/\1/p")
    check "synth part, $3 Send: 100 in FX column 2 on row 0 (the part applies $a)" "$([ "$a" = 100.00 ] && echo ok || echo "first poll $a")"
    check "synth part, $3 Send: 0 in FX column 1 on row 1 ends it (the part applies $z)" "$([ "$z" = 0.00 ] && echo ok || echo "last poll $z, want 0.00: $(tail -1 "$WORK/sns$2.poke.out")")"
done

. "$HERE/tables_restart_rows.sh"

echo "### 18 rows A (gapfill-g1): TBL, Chance FX, Kil and Del in a row"
# table fx N R COL TYPE VAL: TBL is 53 (0x35), Chance FX 48 (0x30), Kil 241 (0xf1), Del 242 (0xf2)
# chain: table 1 (0 +12, TBL 2 at the end of row 1) then table 2 (+7 -5, TBL 1 at the end of row 1), 8 rows without a gap, then round again
CH="table 1 24 1 2; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table fx 1 1 1 53 2; table 2 24 1 2; table row 2 0 7 255 0 0; table row 2 1 -5 255 0 0; table fx 2 1 0 53 1;"
play chain "$S $CH table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1100
n=0; for sm in 0 12 7 -5 0 12 7 -5; do row chain $n 24 $sm "TBL in a row: table 1 -> 2 -> 1 (chained rows)" 0.08; n=$((n+1)); done
# the own table number is no chain: table 3 (0 +12, TBL 3 on row 1) just loops
play chainself "$S table 3 24 1 2; table row 3 0 0 255 0 0; table row 3 1 12 255 0 0; table fx 3 1 0 53 3; table bind 0 3; setstep 0 0 60 0 0 0 0 0;" "tap 0" 700
n=0; for sm in 0 12 0 12; do row chainself $n 24 $sm "TBL to the own table is refused (it loops)" 0.08; n=$((n+1)); done
# TBL 0 stops the table at the end of the row and the voice gets its tune back
play chain0 "$S table 1 24 1 2; table row 1 0 12 255 0 0; table row 1 1 12 255 0 0; table fx 1 1 0 53 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 700
row chain0 0 24 12 "TBL 0 in a row: row 0 sounds +12"; row chain0 1 24 12 "TBL 0 in a row: row 1 sounds +12"
row chain0 2 24 0 "TBL 0 in a row: the table is over, the voice is back at its tune" 0.08
# pass: a table of 2 rows, tic 12: row 0 V 100, row 1 V 20 gated by a Chance FX in FX1. Per pass the level of the middle of row 1 against row 0
passes() { python3 -I - "$KEEP/$1.blk" "$2" <<'PY'
import sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]
on = next(i for i, v in enumerate(rms) if v > 500)
R = 12 * 0.8973
out = ""
for p in range(int(sys.argv[2])):
    a = on + int((2 * p + 0.5) * R); b = on + int((2 * p + 1.5) * R)
    if b >= len(rms): break
    out += "1" if rms[b] < 0.5 * rms[a] else "0"
print(out)
PY
}
CHT="table 1 12 1 2; table row 1 0 -128 100 0 0;"
play chaprob "$S $CHT table row 1 1 -128 20 48 50; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 13500
pr=$(passes chaprob 200); k=$(echo -n "$pr" | tr -cd 1 | wc -c | tr -d ' '); np=${#pr}
[ -n "$EVID" ] && echo "chance 50 over $np passes fired $k" >> "$EVID/table.txt"
check "Chance FX 50 in a row: the V cell to its left was set in 40-60 % of 200 passes (got $k of $np)" "$([ "$np" -ge 190 ] && inr "$k" "$((np*40/100))" "$((np*60/100))" && echo ok || echo "$k of $np")"
play chan2 "$S $CHT table row 1 1 -128 20 48 176; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 1000
pr=$(passes chan2 10)
check "Chance FX 2 of 8 (value 176) in a row: only the 2nd and the 10th pass of the table set V (got $pr)" "$([ "$pr" = 0100000001 ] && echo ok || echo "$pr")"
play chanskip "$S $CHT table row 1 1 -128 20 48 139; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 1000
pr=$(passes chanskip 10)
check "Chance FX skip 1 play 1 (value 139): every second pass of the table sets V (got $pr)" "$([ "$pr" = 0101010101 ] && echo ok || echo "$pr")"
# Chance FX gates the cells to its left only: Chance FX 0 in FX2 gates FX1 (a Volume 20) and not an FX3 cell. Volume 20 in FX1 never lands
play chagate "$S table 1 24 1 2; table row 1 0 -128 255 0 0; table row 1 1 -128 255 18 20; table fx 1 1 1 48 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
check "Chance FX 0 in FX2 gates the Volume FX of FX1 (row 1 keeps the level of row 0)" "$(inr "$(ratio "$(lv chagate 24.5 40)" "$(lv chagate 3 18.5)")" 0.95 1.05 && echo ok || echo "$(lv chagate 24.5 40) vs $(lv chagate 3 18.5)")"
play charight "$S table 1 24 1 2; table row 1 0 -128 255 0 0; table row 1 1 -128 255 48 0; table fx 1 1 1 18 20; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 700
check "control: Chance FX 0 in FX1 leaves the cells to its right (FX2 Volume 20 here) alone" "$(inr "$(ratio "$(lv charight 24.5 40)" "$(lv charight 3 18.5)")" 0.005 0.2 && echo ok || echo "$(lv charight 24.5 40) vs $(lv charight 3 18.5)")"
# Kil: a cut at row 1 of a Loop table: the voice is silent from there, the table runs on (runner state)
KIL="$S table 1 24 1 4; table row 1 1 -128 255 241 1; table bind 0 1; setstep 0 0 60 0 0 0 0 0;"
play kil "$KIL" "tapamp 0" 600
check "Kil 1 (cut) in row 1: row 0 sounds" "$(inr "$(lv kil 3 18.5)" 500 100000 && echo ok || echo "$(lv kil 3 18.5)")"
check "Kil 1 (cut) in row 1: the voice is silent from the row on" "$(inr "$(lv kil 24.5 60)" 0 200 && echo ok || echo "$(lv kil 24.5 60)")"
o=$(runst kilrun "$KIL audio 1; tap Play; wait 400; table run; wait 130; table run; tap Play")
r1=$(echo "$o" | sed -n 1p | awk '{print $3 $4}'); r2=$(echo "$o" | sed -n 2p | awk '{print $3 $4}')
check "Kil in a Loop table: the table keeps running after the cut (mask 0001, the rows go on)" "$([ "$(echo "$o" | sed -n 1p | awk '{print $3}')" = 0001 ] && [ "$r1" != "$r2" ] && echo ok || echo "$o")"
# Del: row 0 of a 3 row table waits 24 uSteps (one row time) before row 1 starts
play del "$S table 1 24 1 3; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table row 1 2 7 255 0 0; table fx 1 0 1 242 24; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 800
row del 0 24 0 "Del 24 on row 0: row 0 (first row time)"; row del 1 24 0 "Del 24 on row 0: row 0 lasts one row time longer"
row del 2 24 12 "Del 24 on row 0: row 1 starts 24 uSteps late"; row del 3 24 7 "Del 24 on row 0: row 2 follows row 1"
# Del under a Chance FX 0 to its right is gated: no delay
play delgate "$S table 1 24 1 3; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table row 1 2 7 255 0 0; table fx 1 0 0 242 24; table fx 1 0 1 48 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 700
row delgate 1 24 12 "Del gated by a Chance FX 0 to its right: no delay"; row delgate 2 24 7 "Del gated: row 2 on time"
# the page with the new cells
runst pagerowsa "table bind 0 3; table row 3 0 7 80 53 2; table row 3 1 0 255 48 50; table fx 3 1 1 241 1; table fx 3 2 0 242 12; table fx 3 3 2 53 0; $PAGE wait 100; shot $SH/page-rowsa.png" >/dev/null
golden page-rowsa
# forward compat: the 2.1.0 reader (FWD_BIN, the ui_shot of release-2.1.0-int) plays a project with the new cells as rows A did not exist:
# TBL, Chance FX stay in the file and are ignored, Kil and Del are unknown ids. Skipped without FWD_BIN
if [ -n "${FWD_BIN:-}" ] && [ -x "${FWD_BIN:-}" ]; then
    sd="$WORK/fwd"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    "$FWD_BIN" "$sd" "wait 500" >/dev/null 2>&1
    HDR="$(head -1 "$sd/Workspace/project.mtff")"
    # rows 0 +12 +7 -5 with the cells of rows A: row 1 TBL 2, row 2 Chance FX 0 in FX1 and Kil 1 in FX2, row 3 Del 24 in FX3
    printf '%s\n' "$HDR" "mt $(crc_of "$sd/Workspace/project.mt") $(stat -f %z "$sd/Workspace/project.mt")" "strum.ramp 100" \
        "tbl.1 24 1 4 00ff00000cff350207ff3000fbff0000" "tbl2.1 0000000000000000f10100000000f218" "instr.1.table 1" >"$sd/Workspace/project.mtff"
    cp "$sd/Workspace/project.mtff" "$WORK/fwd.before"
    SAVEBIN="$BIN"; BIN="$FWD_BIN"
    play fwdplay "$S setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000 "$sd"
    BIN="$SAVEBIN"
    for k in "0 0" "1 12" "2 7" "3 -5"; do set -- $k; row fwdplay "$1" 24 "$2" "2.1.0 reader plays the rows of a rows A table (new cells ignored)"; done
    "$FWD_BIN" "$sd" "wait 500; dirty; wait 4000" >/dev/null 2>&1
    check "2.1.0 reader: an autosave keeps the TBL and Chance FX cells (and the tbl2 line)" "$(grep -q '^tbl\.1 24 1 4 00ff00000cff350207ff3000fbff0000' "$sd/Workspace/project.mtff" && grep -q '^tbl2\.1 ' "$sd/Workspace/project.mtff" && echo ok || cat "$sd/Workspace/project.mtff")"
    # this firmware on the same file: the cells act (TBL 2 at the end of row 1 is table 2, which has no rows: empty rows)
    play fwdnew "$S setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000 "$sd"
    check "this firmware reads the same file (row 0 +0, row 1 +12 as before)" "$(near "$(hz fwdnew 3 18.5)" 441 && near "$(hz fwdnew 24.5 40)" 882 && echo ok || echo "$(hz fwdnew 3 18.5) $(hz fwdnew 24.5 40)")"
else
    echo "skip  2.1.0 reader forward compat (FWD_BIN unset)"
fi

echo "### 19 TIC modes (gapfill-g2): 00 per trigger, FC octave, FD velocity, FE note map, FF tempo free"
# tic 0: rows 0 +4 +7 (Loop, len 3), a note every 2 steps (96 uSteps): each note plays the next row, the 4th wraps to row 0
play trig "$S table 1 0 1 3; table row 1 0 0 255 0 0; table row 1 1 4 255 0 0; table row 1 2 7 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 0 2 60 0 0 0 0 0; setstep 0 4 60 0 0 0 0 0; setstep 0 6 60 0 0 0 0 0;" "tap 0" 1150
n=0; for sm in 0 4 7 0; do row trig $n 96 $sm "TIC 00: note $((n+1)) plays the next row (no advance on time)"; n=$((n+1)); done
o=$(runst trigrun "$S table 1 0 1 3; table bind 0 1; audio 1; padon 0 50; table run; wait 300; table run; padoff 0 50; padon 0 50; table run; padoff 0 50")
check "TIC 00: a note starts row 0 with the runner off the time base (mask 0000)" "$(echo "$o" | sed -n 1p | grep -q 'mask 0000 0:1/0 ' && echo ok || echo "$o")"
check "TIC 00: the row holds while the pad is held (300 ms)" "$(echo "$o" | sed -n 2p | grep -q 'mask 0000 0:1/0 ' && echo ok || echo "$o")"
check "TIC 00: the next pad note plays row 1" "$(echo "$o" | sed -n 3p | grep -q 'mask 0000 0:1/1 ' && echo ok || echo "$o")"
# FE note map: row 0 N 0, row 4 N +12, notes C (60) and E (64): E plays row 4 on top of its own 4 semitones
play keymap "$S table 1 254 1 16; table row 1 0 0 255 0 0; table row 1 4 12 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 0 2 64 0 0 0 0 0;" "tap 0" 600
row keymap 0 96 0 "TIC FE: note C plays row 0"
row keymap 1 96 16 "TIC FE: note E plays row 4 (+12 on its own +4)"
o=$(runst keyrun "$S table 1 254 1 16; table bind 0 1; audio 1; midion 67 100 50; table run; wait 300; table run; midioff 67 0 50; midion 71 100 50; table run; midioff 71 0 50")
check "TIC FE: MIDI note G (67) picks row 7, off the time base" "$(echo "$o" | sed -n 1p | grep -q 'mask 0000 0:1/7 ' && echo ok || echo "$o")"
check "TIC FE: a map table never advances (row 7 after 300 ms)" "$(echo "$o" | sed -n 2p | grep -q 'mask 0000 0:1/7 ' && echo ok || echo "$o")"
check "TIC FE: MIDI note B (71) picks row 11" "$(echo "$o" | sed -n 3p | grep -q 'mask 0000 0:1/11 ' && echo ok || echo "$o")"
# FD velocity layers: len 4, rows -12 0 +7 +12, step velocities 120 80 40 10 (rows 3 2 1 0)
play velmap "$S table 1 253 1 4; table row 1 0 -12 255 0 0; table row 1 1 0 255 0 0; table row 1 2 7 255 0 0; table row 1 3 12 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0 120; setstep 0 2 60 0 0 0 0 0 80; setstep 0 4 60 0 0 0 0 0 40; setstep 0 6 60 0 0 0 0 0 10;" "tap 0" 1150
n=0; for k in "12 120" "7 80" "0 40" "-12 10"; do set -- $k; row velmap $n 96 "$1" "TIC FD: velocity $2 picks its layer"; n=$((n+1)); done
# FC octave map, MIDI in (runner state): USB notes 48, 60, 72 reach the track two octaves down (the MIDI in transpose, mtMidi.cpp), notes 24 36 48: rows 2 3 4
o=$(runst octrun "$S table 1 252 1 16; table bind 0 1; audio 1; midion 48 100 50; table run; midioff 48 0 50; midion 60 100 50; table run; midioff 60 0 50; midion 72 100 50; wait 300; table run; midioff 72 0 50")
check "TIC FC: MIDI notes 48 60 72 (track notes 24 36 48) pick rows 2 3 4 and hold" "$(echo "$o" | sed -n 1p | grep -q 'mask 0000 0:1/2 ' && echo "$o" | sed -n 2p | grep -q 'mask 0000 0:1/3 ' && echo "$o" | sed -n 3p | grep -q 'mask 0000 0:1/4 ' && echo ok || echo "$o")"
play octmap "$S table 1 252 1 16; table row 1 5 7 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 600
row octmap 0 96 7 "TIC FC: note 60 plays row 5 (+7) for the whole note"
# FF tempo free: rows alternate 0 / +12 (Loop, len 2): the row period in blocks over 60 blocks, at 60 and at 240 BPM
FF="$S table 1 255 1 2; table row 1 0 0 255 0 0; table row 1 1 12 255 0 0; table bind 0 1; setstep 0 0 60 0 0 0 0 0;"
period() { python3 -I - "$KEEP/$1.blk" <<'PY2'
import sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]; zc = [int(r[5]) for r in rows]
on = next(i for i, v in enumerate(rms) if v > 500)
st, edges = None, []
for i in range(on + 1, min(on + 70, len(zc))):
    s = 1 if zc[i] >= 5 else 0 if zc[i] <= 3 else st
    if st is not None and s is not None and s != st: edges.append(i)
    st = s if s is not None else st
print("%.3f %d" % ((edges[-1] - edges[0]) / (len(edges) - 1) if len(edges) > 2 else 0, len(edges)))
PY2
}
play ff60 "tempo 60; $FF" "tap 0" 700
play ff240 "tempo 240; $FF" "tap 0" 400
p60=$(period ff60); p240=$(period ff240)
[ -n "$EVID" ] && echo "TIC FF row period blocks (period edges): 60 BPM $p60, 240 BPM $p240 (10 ms = 3.446 blocks)" >> "$EVID/table.txt"
check "TIC FF: the row lasts 10 ms (3.45 blocks +-0.5) at 60 BPM (got $p60)" "$(inr "${p60%% *}" 2.95 3.95 && echo ok || echo "$p60")"
check "TIC FF: the row lasts 10 ms at 240 BPM (got $p240)" "$(inr "${p240%% *}" 2.95 3.95 && echo ok || echo "$p240")"
check "TIC FF: row period at 60 and 240 BPM equal within one block" "$(awk -v a="${p60%% *}" -v b="${p240%% *}" 'BEGIN {d = a - b; if (d < 0) d = -d; exit !(d < 1)}' && echo ok || echo "$p60 vs $p240")"
# Tic names on the page: the encoder from 12 goes down to Trig, up past 192 to Oct Vel Note Free and stops at Free
o=$(runst pagetic "$PAGE enc 3; wait 100; tap F2; enc -9; table dump 3; enc 1; table dump 3; enc 188; table dump 3; enc 1; table dump 3; wait 100; shot $SH/page-tic-oct.png; enc 2; table dump 3; wait 100; shot $SH/page-tic-note.png; enc 9; table dump 3")
t=$(echo "$o" | grep '^tabledump 3 ' | awk '{printf "%s ", $3}')
check "Tic encoder: 12 -9 = Trig (0), +1 = 4, +188 = 192, +1 = Oct (252), +2 = Note (254), +9 stops at Free (255) (got $t)" "$([ "$t" = "0 4 192 252 254 255 " ] && echo ok || echo "$t")"
golden page-tic-oct
golden page-tic-note

echo "### 20 retrigger and randomise (gapfill-g8): RET, ARP, RND, RNL"
# table fx N R COL TYPE VAL: Ret 243 (0xf3), Arp 244 (0xf4), Rnd 245 (0xf5), Rnl 246 (0xf6). onsets NAME A B: rising level edges (a block
# 1.5 x the one before) over blocks onset+A .. onset+B, the note's own onset counts when A <= 0. The tone decays (tau 8 ms): every
# retrigger is a jump
onsets() { python3 -I - "$KEEP/$1.blk" "$2" "$3" <<'PY3'
import math, sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]
on = next(i for i, v in enumerate(rms) if v > 500)
a, b = on + math.ceil(float(sys.argv[2])), on + math.floor(float(sys.argv[3]))
n, prev = 0, False
for i in range(max(a, 1), min(b, len(rms) - 1) + 1):
    up = rms[i] > 1.5 * rms[i - 1] and rms[i] > 200
    if up and not prev: n += 1
    prev = up
print(n + (1 if a <= on else 0))
PY3
}
SD="sampletone 0 8; instr 0;"
# RET 03 in row 0 of a tic 12 table (3 is under the 4 uStep floor: every 4 uSteps): the note and 2 retriggers in the row (uSteps 0, 4, 8).
# Row 1 puts a Volume FX in that column: RET is off, no onset inside row 1
play ret3 "$SD table 1 12 1 2; table row 1 0 -128 255 243 3; table row 1 1 -128 255 18 100; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 500
n0=$(onsets ret3 0 9.8); n1=$(onsets ret3 12 20.5)
[ -n "$EVID" ] && echo "RET 03 tic 12: onsets row 0 $n0, inside row 1 $n1" >> "$EVID/table.txt"
check "RET 03 in a tic 12 row: 3 onsets in the row (the note and 2 retriggers, got $n0)" "$([ "$n0" = 3 ] && echo ok || echo "$n0 onsets")"
check "RET ends when another FX lands in its column: no onset inside row 1 (got $n1)" "$([ "$n1" = 0 ] && echo ok || echo "$n1 onsets")"
# RET 0C in FX2 of row 0 stays on through the rows: the table is not restarted, the rows 0 +12 +7 -5 go on (a sustained tone; every
# retrigger restarts the sine at phase 0, so a short interval reads low on the zero crossings: 12 uSteps)
play retrows "$S $T1 table fx 1 0 1 243 12; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1000
for k in "0 0" "1 12" "2 7" "3 -5" "4 0"; do set -- $k; row retrows "$1" 24 "$2" "RET 0C retriggers without restarting the table" 0.08; done
# RET 30 (Y 0): one retrigger 3 uSteps... the floor does not apply to the single mode: one onset more in the row, then none
play ret30 "$SD table 1 24 1 1; table row 1 0 -128 255 243 48; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 500
n=$(onsets ret30 0 20.5)
check "RET 30 (single): the note and one retrigger 3 uSteps into the row (got $n onsets)" "$([ "$n" = 2 ] && echo ok || echo "$n onsets")"
# RET 74 ramps the velocity down: on a sustained tone the level between two retriggers (every 4 uSteps, 3.59 blocks) falls each time
play retramp "$S table 1 48 1 1; table row 1 0 -128 255 243 116; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 500
pk=""; for k in 0 1 2 3; do pk="$pk $(lv retramp $(awk -v k=$k 'BEGIN {print k * 3.589 + 0.8}') $(awk -v k=$k 'BEGIN {print (k + 1) * 3.589 - 0.8}') | cut -d. -f1)"; done
check "RET 74: each retrigger quieter than the one before (levels$pk)" "$(echo $pk | awk '{exit !($1 > $2 && $2 > $3 && $3 > $4 && $4 > 0)}' && echo ok || echo "$pk")"
# RR2 (device round r3): a step without a volume plays at the instrument volume, so the ramp starts from that level, not from full. Instrument
# volume 40 %, RET 34 (4 uSteps, 12 down: 40 28 16 4): the first retrigger must not be louder than the note, and each one is quieter than the one before
play retramp40 "sampletone 0 0 40; instr 0; table 1 48 1 1; table row 1 0 -128 255 243 52; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 500
pk=""; for k in 0 1 2 3; do pk="$pk $(lv retramp40 $(awk -v k=$k 'BEGIN {print k * 3.589 + 0.8}') $(awk -v k=$k 'BEGIN {print (k + 1) * 3.589 - 0.8}') | cut -d. -f1)"; done
[ -n "$EVID" ] && echo "RET 34 on a step without volume, instrument volume 40: levels$pk" >> "$EVID/table.txt"
check "RET 34 on a default volume step (instrument 40 %): the first retrigger is not louder than the note, each one quieter (levels$pk)" "$(echo $pk | awk '{exit !($1 > $2 && $2 > $3 && $3 > $4 && $4 > 0)}' && echo ok || echo "$pk")"
# ARP 37 on C (note 60 = 441 Hz here): root, +3 (D#) and +7 (G), one note every 8 uSteps. 60 BPM for windows long enough for the pitch
play arp37 "tempo 60; $S table 1 96 1 1; table row 1 0 -128 255 244 55; table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tap 0" 1200
n=0; for sm in 0 3 7 0 3 7; do row arp37 $n 16 $sm "ARP 37 on C plays C D# G" 0.06; n=$((n+1)); done
# RNL C0 in the first column: N of each row +-12 at random. Seed 7 twice: the same notes, and they do change
rnl() { python3 -I - "$KEEP/$1.blk" <<'PY5'
import math, sys
rows = [l.split() for l in open(sys.argv[1])]
rms = [float(r[3]) for r in rows]; zc = [int(r[5]) for r in rows]
on = next(i for i, v in enumerate(rms) if v > 500)
R = 24 * 0.8973
out = []
for k in range(8):
    w = range(on + int(k * R + 3), on + int((k + 1) * R - 3))
    hz = sum(zc[i] for i in w) / 2 / (len(w) * 128 / 44117.647)
    out.append(str(round(12 * math.log2(hz / 441))) if hz > 0 else "x")
print(" ".join(out))
PY5
}
RNL="tempo 60; $S table 1 12 1 1; table row 1 0 0 255 246 192; table bind 0 1; setstep 0 0 60 0 0 0 0 0;"
play rnla "seed 7; $RNL" "tap 0" 1000; play rnlb "seed 7; $RNL" "tap 0" 1000; play rnlc "seed 8; $RNL" "tap 0" 1000
ra=$(rnl rnla); rb=$(rnl rnlb); rc=$(rnl rnlc)
[ -n "$EVID" ] && echo "RNL C0 rows (semitones): seed 7 [$ra] [$rb], seed 8 [$rc]" >> "$EVID/table.txt"
check "RNL C0 with seed 7: two plays give the same rows ($ra)" "$([ "$ra" = "$rb" ] && ! echo "$ra" | grep -q x && echo ok || echo "[$ra] vs [$rb]")"
check "RNL C0: the rows draw at least 3 notes within +-12 ($ra)" "$([ "$(echo $ra | tr ' ' '\n' | sort -u | wc -l | tr -d ' ')" -ge 3 ] && echo $ra | tr ' ' '\n' | awk '$1 < -12 || $1 > 12 {exit 1}' && echo ok || echo "$ra")"
check "RNL C0: seed 8 draws other rows than seed 7 ($rc)" "$([ "$ra" != "$rc" ] && echo ok || echo "$rc")"
# RND F0 on rows 1-7 re-sends the column's Volume FX (row 0: Volume 20) with a random high digit: the level moves from row to row
play rnd "seed 3; $S table 1 24 1 8; table row 1 0 -128 255 18 20; $(for k in 1 2 3 4 5 6 7; do printf 'table row 1 %d -128 255 245 240; ' $k; done) table bind 0 1; setstep 0 0 60 0 0 0 0 0;" "tapamp 0" 1100
lvl=""; for k in 1 2 3 4 5 6 7; do lvl="$lvl $(lv rnd $(awk -v k=$k 'BEGIN {print k * 21.54 + 3}') $(awk -v k=$k 'BEGIN {print (k + 1) * 21.54 - 3}') | cut -d. -f1)"; done
d=$(echo $lvl | tr ' ' '\n' | awk 'NF {v[int($1 / 200)] = 1} END {print length(v)}')
check "RND F0 after Volume 20: the rows set at least 3 different levels ($lvl)" "$([ "$d" -ge 3 ] && echo ok || echo "$lvl")"
# worst case (the CPU row of the plan, function only: the host has no block CPU): 8 sample tracks, one table with RET 03 (the 4 uStep floor), ARP 37
# and RNL 0F (V at random) in one row, 240 BPM, all tracks on the same uStep. The last track still retriggers on every 4th uStep (1.79 blocks),
# the first track the same
WC="tempo 240; $SD table 1 12 1 1; table row 1 0 -128 255 243 3; table fx 1 0 1 244 55; table fx 1 0 2 246 15; table bind 0 1; $(for t in 0 1 2 3 4 5 6 7; do printf 'setstep %d 0 60 0 0 0 0 0; ' $t; done)"
# rises NAME: blocks 1..40 after the onset that are 1.3 x the block before, plus the onset (two retriggers 1.79 blocks apart can share
# a block: 22.3 retriggers read as 16 to 24 rises, one every 8 uSteps would read about 11)
rises() { python3 -I - "$KEEP/$1.blk" <<'PY6'
import sys
rms = [float(l.split()[3]) for l in open(sys.argv[1])]
on = next(i for i, v in enumerate(rms) if v > 500)
print(1 + sum(1 for i in range(on + 1, min(on + 41, len(rms))) if rms[i] > 1.3 * rms[i - 1]))
PY6
}
play wc7 "$WC" "tapamp 7" 400; play wc0 "$WC" "tapamp 0" 400
w7=$(rises wc7); w0=$(rises wc0)
[ -n "$EVID" ] && echo "worst case 8 tracks RET 03 + ARP + RNL 240 BPM: onsets over 40 blocks track 1 $w0, track 8 $w7 rises (22.3 retriggers)" >> "$EVID/table.txt"
check "worst case, 8 tracks at 240 BPM: track 8 retriggers every 4 uSteps (16-24 rises in 40 blocks, got $w7)" "$(inr "$w7" 16 24 && echo ok || echo "$w7")"
check "worst case, 8 tracks at 240 BPM: track 1 the same (got $w0)" "$(inr "$w0" 16 24 && echo ok || echo "$w0")"
# the page: the 4 new cells as two hex digits
runst pageg8 "table bind 0 3; table row 3 0 -128 255 243 116; table fx 3 0 1 244 55; table row 3 1 0 255 245 15; table fx 3 1 1 246 192; $PAGE wait 100; shot $SH/page-g8.png" >/dev/null
golden page-g8

recipes_section
tables_finish
