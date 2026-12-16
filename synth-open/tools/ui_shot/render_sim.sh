#!/bin/bash
# render_sim.sh [UI_SHOT_BIN]
#
# Render Selection to a new instrument (m8g-render), driven through the real buttons of the pattern editor on the real file manager, exporter and
# sample importer (host only, no device). Edit mode, a selection of one 16 step bar, action page 2, F1 Render Selection, the keyboard screen:
#   option on (default)   F8 Render & Load writes Export/<project>/Selection/<name>.wav and loads it into the first free instrument, F7 Render WAV only does not
#   option off (stock)    F7 Render & Load loads, F8 Render Selection does not
#   full list             all 48 instruments taken: the load button says so BEFORE the render, no WAV is written and the screen stays on the keyboard
#                         (F7 WAV only still renders), so nothing is rendered for nothing
#   two loads             the second render lands on the next free instrument, not on the first one
# The loaded instrument must hold exactly the frames of the WAV (the bar rounded up to the 128 frame block, export_bpm_sim.sh).
# The WAV must hold the sound of every buffer flush: the sim card truncates a file that is created again, as a card does when the clusters
# are not handed back in the same order, so an export that creates its file at every flush is RED here.
# G13, File > Export > Render Options (section 7): Repeat (the song rendered N times in one pass, the tail of a pass running on into the next) and the
# Delay, Reverb and ModFX bypass (their return into the master and their stems are silent, stems stay 16 bit, no ModFX send).
# Ends with "RESULT: GREEN (n checks)" or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-$ROOT/build/ui-shot/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/render_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$BIN" ] || { echo "render_sim.sh: no ui_shot at $BIN (make -C synth-open/tools/ui_shot)" >&2; exit 2; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
checks=0; fails=0
TEMPO=125
WANT=$(python3 -I -c "import math, sys; print(math.ceil(4 * 60.0 / float(sys.argv[1]) * 44100 / 128) * 128)" "$TEMPO")
STEPS='setstep 0 0 60 0 -1 0 -1 0; setstep 0 4 60 0 -1 0 -1 0; setstep 0 8 60 0 -1 0 -1 0; setstep 0 12 60 0 -1 0 -1 0'
# instrument 0 lives in the sample pool (a card sample), the instruments the sim fills for the full list too (poolslot N FRAMES)
PRE="wait 500; poolslot 0 22050; tap Pattern; wait 300; tempo $TEMPO; plen 16; $STEPS; tap Rec; wait 200"
# SELECT_AND_OPEN: the selection, action page 2, F1 Render Selection (the keyboard screen with the name Selection0001)
OPEN="selrange 0 15; tap F8; wait 100; tap F1; wait 800"

run() {   # run SCRIPT: a fresh card, the script, the log in $WORK/log
    local sd="$WORK/sd"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    # no UI_SHOT_FATFS_REOPEN here: the host card truncates on kWriteCreateNew, so an exporter that creates the WAV again at a later flush
    # loses the earlier flushes (the flush check below)
    timeout 280 "$BIN" "$sd" "$1" > "$WORK/log" 2>&1 || { echo "ui_shot failed"; tail -4 "$WORK/log"; }
}
ok() {   # ok NAME CONDITION(0 = pass)
    checks=$((checks + 1))
    if [ "$2" -eq 0 ]; then echo "ok    $1"; else echo "FAIL  $1"; fails=$((fails + 1)); fi
}
wavs() { find "$WORK/sd/Export" -name '*.wav' 2> /dev/null | sort; }
frames() { python3 -I -c "import sys, wave; print(wave.open(sys.argv[1]).getnframes())" "$1"; }
# silent_flushes WAV: how many of the 70 block flushes of mtAudioExport::saveMasterBufferToSD (8,960 frames each) hold only zeros. The four notes
# of the bar sound through every flush, so a flush of zeros is one the file lost (the WAV created again by a later flush, upstream fix 2cf0d19e)
silent_flushes() { python3 -I -c "
import sys, wave
w = wave.open(sys.argv[1]); d = w.readframes(w.getnframes()); c = 8960 * w.getnchannels() * w.getsampwidth()
print(sum(1 for i in range(0, len(d), c) if not any(d[i:i + c])))" "$1"; }
info() { command grep "^instrinfo $1 active" "$WORK/log" | tail -1; }   # info N
active() { info "$1" | awk '{print $4}'; }
length() { info "$1" | awk '{for (i = 1; i <= NF; i++) if ($i == "length") print $(i + 1)}'; }
name() { info "$1" | awk '{print $6}'; }

# RENDER_SIM_ONLY=modfx: only the ModFX bypass rows (a quick check, run_tests runs the whole script on the OG, Tracker+ and Mini sims)
ONLY="${RENDER_SIM_ONLY:-}"
if [ -z "$ONLY" ]; then
# 1. option on (default): F8 Render & Load
run "$PRE; $OPEN; tap F8; wait 5000; instrinfo 1; instrinfo 2"
n=$(wavs | wc -l); ok "on: one WAV written ($n)" $((n == 1 ? 0 : 1))
w=$(wavs | head -1); [ -n "$w" ] && f=$(frames "$w") || f=0
ok "on: the WAV is the bar rounded to the block ($f, want $WANT)" $((f == WANT ? 0 : 1))
[ -n "$w" ] && z=$(silent_flushes "$w") || z=-1
ok "on: every flush of the export is in the WAV ($z silent of $(( (f + 8959) / 8960 )))" $((z == 0 ? 0 : 1))
ok "on: F8 loaded instrument 2 (active $(active 1))" $(( $(active 1) == 1 ? 0 : 1 ))
ok "on: named after the render ($(name 1))" $([ "$(name 1)" = "Selection0001" ]; echo $?)
ok "on: the instrument holds the frames of the WAV ($(length 1))" $(( $(length 1) == f ? 0 : 1 ))
ok "on: the next slot stays free ($(active 2))" $(( $(active 2) == 0 ? 0 : 1 ))

# 2. option on: F7 Render WAV only
run "$PRE; $OPEN; tap F7; wait 5000; instrinfo 1"
n=$(wavs | wc -l); ok "on: WAV only writes the WAV ($n)" $((n == 1 ? 0 : 1))
ok "on: WAV only loads nothing ($(active 1))" $(( $(active 1) == 0 ? 0 : 1 ))

# 3. option off: the stock buttons, F7 Render & Load and F8 Render Selection
run "$PRE; renderload 0; $OPEN; tap F7; wait 5000; instrinfo 1"
ok "off: F7 Render & Load loads ($(active 1))" $(( $(active 1) == 1 ? 0 : 1 ))
run "$PRE; renderload 0; $OPEN; tap F8; wait 5000; instrinfo 1"
n=$(wavs | wc -l); ok "off: F8 Render Selection writes the WAV ($n)" $((n == 1 ? 0 : 1))
ok "off: F8 Render Selection loads nothing ($(active 1))" $(( $(active 1) == 0 ? 0 : 1 ))

# 4. full list: instruments 2 to 48 taken as well (instrument 1 = index 0 is the card sample, 1..47 filled here), F8 says so before the render
FILL=""
for ((i = 1; i < 48; i++)); do FILL="$FILL; poolslot $i 16"; done
run "$PRE$FILL; $OPEN; tap F8; wait 3000; instrinfo 47"
n=$(wavs | wc -l); ok "full: the load button renders nothing ($n WAV)" $((n == 0 ? 0 : 1))
run "$PRE$FILL; $OPEN; tap F8; wait 500; tap F7; wait 5000; instrinfo 47"
n=$(wavs | wc -l); ok "full: the screen stays on the keyboard, WAV only still renders ($n WAV)" $((n == 1 ? 0 : 1))
ok "full: nothing was loaded over the last instrument ($(length 47))" $(( $(length 47) == 16 ? 0 : 1 ))

# 5. two renders: the second lands on the next free instrument (the load leaves the pattern editor on action page 2, so F1 opens Render Selection again)
run "$PRE; $OPEN; tap F8; wait 5000; tap Pattern; wait 500; selrange 0 15; tap F1; wait 800; tap F8; wait 5000; instrinfo 1; instrinfo 2; instrinfo 3"
ok "two: first on instrument 2 ($(name 1))" $([ "$(name 1)" = "Selection0001" ]; echo $?)
ok "two: second on instrument 3 ($(name 2))" $([ "$(name 2)" = "Selection0002" ]; echo $?)
ok "two: nothing on instrument 4 ($(active 3))" $(( $(active 3) == 0 ? 0 : 1 ))

# 6. cancel: the load flag does not outlive the keyboard (Cancel, then F1 again and WAV only)
run "$PRE; $OPEN; tap F6; wait 300; $OPEN; tap F7; wait 5000; instrinfo 1"
ok "cancel: a later WAV only render loads nothing ($(active 1))" $(( $(active 1) == 0 ? 0 : 1 ))

fi   # ONLY
# 7. Render Options (G13): a one bar song with a Reverb send (FX 32) and a Delay send (FX 30) on the first kick, stems exports in a fresh card each
SENDS='setstep 0 0 60 0 32 100 30 100; setstep 0 4 60 0 -1 0 -1 0; setstep 0 8 60 0 -1 0 -1 0; setstep 0 12 60 0 -1 0 -1 0'
DRY='setstep 0 0 60 0 -1 0 -1 0; setstep 0 4 60 0 -1 0 -1 0; setstep 0 8 60 0 -1 0 -1 0; setstep 0 12 60 0 -1 0 -1 0'
rrun() {   # rrun DIR STEPS SCRIPT: a fresh card DIR (under $WORK), the one bar song, SCRIPT (exportopt, export)
    local sd="$WORK/$1"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    timeout 280 "$BIN" "$sd" "wait 500; samplekick 0; tap Pattern; wait 300; tempo $TEMPO; plen 16; $2; playlist 1; $3" > "$WORK/log" 2>&1 || { echo "ui_shot failed"; tail -4 "$WORK/log"; }
}
# wavinfo DIR N STEM: frames, peak and the sample width of stem STEM of the Nth export folder of the card DIR (1 = the first)
wavinfo() { python3 -I - "$WORK/$1" "$2" "$3" <<'PY'
import array, glob, sys, wave
d = sorted(glob.glob(sys.argv[1] + "/Export/*/*_Song_S*"))[int(sys.argv[2]) - 1]
w = wave.open(d + "/" + sys.argv[3] + ".wav"); a = array.array("h"); a.frombytes(w.readframes(w.getnframes()))
print(w.getnframes(), max(map(abs, a)) if len(a) else 0, w.getsampwidth())
PY
}
# wavdiff DIRA NA DIRB NB FROM TO: the largest difference of the master frames FROM..TO of two exports, or with a shift: wavdiff A NA B NB FROM TO SHIFT compares A at FROM+SHIFT
wavdiff() { python3 -I - "$WORK/$1" "$2" "$WORK/$3" "$4" "$5" "$6" "${7:-0}" <<'PY'
import array, glob, sys, wave
def rd(dd, n):
    d = sorted(glob.glob(dd + "/Export/*/*_Song_S*"))[int(n) - 1]
    w = wave.open(d + "/master.wav"); a = array.array("h"); a.frombytes(w.readframes(w.getnframes())); return a
a, b = rd(sys.argv[1], sys.argv[2]), rd(sys.argv[3], sys.argv[4])
lo, hi, sh = int(sys.argv[5]), int(sys.argv[6]), int(sys.argv[7])
print(max(abs(a[2 * (lo + sh) + i] - b[2 * lo + i]) for i in range(2 * (hi - lo))))
PY
}
if [ -z "$ONLY" ]; then
rrun r1 "$SENDS" "export songstems"
rrun r2 "$SENDS" "exportopt 2 0 0; export songstems"
rrun r3 "$SENDS" "exportopt 3 0 0; export songstems"
read f1 p1 w1 <<< "$(wavinfo r1 1 master)"; read f2 p2 w2 <<< "$(wavinfo r2 1 master)"; read f3 p3 w3 <<< "$(wavinfo r3 1 master)"
ok "repeat: x1 renders the song and its tail ($f1 frames, one bar is $WANT)" $((f1 > WANT ? 0 : 1))
ok "repeat: x2 is one bar longer ($((f2 - f1)) frames more, want $WANT)" $(( (f2 - f1 - WANT) * (f2 - f1 - WANT) <= 256 * 256 ? 0 : 1 ))
ok "repeat: x3 is two bars longer ($((f3 - f1)) frames more, want $((2 * WANT)))" $(( (f3 - f1 - 2 * WANT) * (f3 - f1 - 2 * WANT) <= 256 * 256 ? 0 : 1 ))
ok "repeat: the first pass of x2 is the x1 render ($(wavdiff r1 1 r2 1 0 $WANT) LSB apart)" $([ "$(wavdiff r1 1 r2 1 0 $WANT)" = 0 ]; echo $?)
ok "repeat: the tail of pass 1 runs into pass 2, it is not the x1 start (diff $(wavdiff r2 1 r1 1 0 4096 $WANT) LSB over the first 4,096 frames of pass 2)" $(( $(wavdiff r2 1 r1 1 0 4096 $WANT) > 1000 ? 0 : 1 ))
read fr2 pr2 wr2 <<< "$(wavinfo r2 1 reverb)"
ok "repeat: the stems repeat too (reverb stem $fr2 frames, master $f2)" $((fr2 == f2 ? 0 : 1))
ok "repeat: master and stems stay 16 bit ($w2 $wr2 bytes a sample)" $((w2 == 2 && wr2 == 2 ? 0 : 1))
rrun r4 "$SENDS" "exportopt 2 0 0; export patternstems"
rrun r5 "$SENDS" "export patternstems"
read g4 q4 v4 <<< "$(wavinfo r4 1 master 2> /dev/null)"
ok "repeat: a pattern export ignores the count (a Song only option)" $([ "$(python3 -I -c "import glob,wave,sys; print(*[wave.open(f).getnframes() for f in sorted(glob.glob(sys.argv[1] + '/Export/*/*/master.wav'))])" "$WORK/r4")" = "$(python3 -I -c "import glob,wave,sys; print(*[wave.open(f).getnframes() for f in sorted(glob.glob(sys.argv[1] + '/Export/*/*/master.wav'))])" "$WORK/r5")" ]; echo $?)
# bypass
rrun b0 "$SENDS" "export songstems"
rrun bd "$SENDS" "exportopt 1 1 0; export songstems"
rrun br "$SENDS" "exportopt 1 0 1; export songstems"
rrun bb "$SENDS" "exportopt 1 1 1; export songstems"
rrun bn "$DRY" "export songstems"
read _ pd0 _ <<< "$(wavinfo b0 1 delay)"; read _ pr0 _ <<< "$(wavinfo b0 1 reverb)"
ok "bypass: without it the Delay and the Reverb stems sound (peaks $pd0 $pr0)" $((pd0 > 1000 && pr0 > 1000 ? 0 : 1))
read _ pdd _ <<< "$(wavinfo bd 1 delay)"; read _ prd wd <<< "$(wavinfo bd 1 reverb)"
ok "bypass Delay: the Delay stem is silent ($pdd), the Reverb stem sounds ($prd), 16 bit ($wd)" $((pdd == 0 && prd > 1000 && wd == 2 ? 0 : 1))
read _ pdr _ <<< "$(wavinfo br 1 delay)"; read _ prr _ <<< "$(wavinfo br 1 reverb)"
ok "bypass Reverb: the Reverb stem is silent ($prr), the Delay stem sounds ($pdr)" $((prr == 0 && pdr > 1000 ? 0 : 1))
read _ pdb _ <<< "$(wavinfo bb 1 delay)"; read _ prb _ <<< "$(wavinfo bb 1 reverb)"
ok "bypass both: both stems are silent ($pdb $prb)" $((pdb == 0 && prb == 0 ? 0 : 1))
read fbb _ _ <<< "$(wavinfo bb 1 master)"; read fbn _ _ <<< "$(wavinfo bn 1 master)"; mn=$(( fbb < fbn ? fbb : fbn ))
ok "bypass both: the master is the dry song, the sends left it ($(wavdiff bb 1 bn 1 0 $mn) LSB apart over $mn frames)" $([ "$(wavdiff bb 1 bn 1 0 $mn)" = 0 ]; echo $?)
read _ _ _ <<< ""
ok "bypass Delay only: the master is not the dry song (the Reverb is in it, $(wavdiff bd 1 bn 1 0 $mn) LSB)" $(( $(wavdiff bd 1 bn 1 0 $mn) > 100 ? 0 : 1 ))
# the next render in the same session has the sends back
rrun bs "$SENDS" "exportopt 1 1 1; export songstems; exportopt 1 0 0; export songstems"
read _ pds _ <<< "$(wavinfo bs 2 delay)"; read _ prs _ <<< "$(wavinfo bs 2 reverb)"
ok "bypass: the next render without it has the Delay and the Reverb back (peaks $pds $prs)" $((pds > 1000 && prs > 1000 ? 0 : 1))
# the real buttons: File > Export > F7 Render Options, F1 Repeat (x2), F2 Delay (bypass), Back, F2 Export Song Stems
rrun ui "$SENDS" "tap File; wait 600; tap F6; wait 500; tap F7; wait 300; tap F1; tap F2; wait 200; tap F8; wait 300; tap F2; wait 9000"
rrun uo "$SENDS" "exportopt 2 1 0; export songstems"
read fu _ _ <<< "$(wavinfo ui 1 master 2> /dev/null)"; read fo _ _ <<< "$(wavinfo uo 1 master)"; read _ pdu _ <<< "$(wavinfo ui 1 delay 2> /dev/null)"; read _ pru _ <<< "$(wavinfo ui 1 reverb 2> /dev/null)"
ok "buttons: Render Options Repeat x2 and Delay bypass reach the render ($fu frames, the same options set directly give $fo, Delay peak ${pdu:-?}, Reverb peak ${pru:-?})" $(( ${fu:-0} >= fo - 256 && ${fu:-0} <= fo + 256 && ${fu:-0} > f1 - 100000 && ${pdu:-1} == 0 && ${pru:-0} > 1000 ? 0 : 1 ))

else
rrun bn "$DRY" "export songstems"
read fbn _ _ <<< "$(wavinfo bn 1 master)"
fi   # ONLY
# ModFX in the send bypass (the fourth option, F4 on the Render Options screen): the same bar with an FX 61 send (100) and FX 62 Flanger on the first kick. Bypassed,
# the master is the dry song bit for bit (the ModFX has no stem, its send is the master only), not bypassed it differs, and the next render has it back
MFX='setstep 0 0 60 0 61 100 62 2; setstep 0 4 60 0 -1 0 -1 0; setstep 0 8 60 0 -1 0 -1 0; setstep 0 12 60 0 -1 0 -1 0'
rrun m0 "$MFX" "export songstems"
rrun m1 "$MFX" "exportopt 1 0 0 1; export songstems"
rrun m2 "$MFX" "exportopt 1 0 0 1; export songstems; exportopt 1 0 0 0; export songstems"
read fm0 _ _ <<< "$(wavinfo m0 1 master)"; read fm1 _ _ <<< "$(wavinfo m1 1 master)"; mm=$(( fm0 < fbn ? fm0 : fbn )); mb=$(( fm1 < fbn ? fm1 : fbn ))
ok "modfx: without the bypass the ModFX is in the master ($(wavdiff m0 1 bn 1 0 $mm) LSB from the dry song)" $(( $(wavdiff m0 1 bn 1 0 $mm) > 100 ? 0 : 1 ))
ok "modfx bypass: the master is the dry song, no ModFX ($(wavdiff m1 1 bn 1 0 $mb) LSB apart over $mb frames)" $([ "$(wavdiff m1 1 bn 1 0 $mb)" = 0 ]; echo $?)
ok "modfx bypass: the render is as long as the dry song ($fm1 frames, dry $fbn)" $((fm1 == fbn ? 0 : 1))
read fm2 _ _ <<< "$(wavinfo m2 2 master)"; mq=$(( fm2 < fbn ? fm2 : fbn ))
ok "modfx bypass: the next render without it has the ModFX back ($(wavdiff m2 2 bn 1 0 $mq) LSB from the dry song, the first render of that session $(wavdiff m2 1 bn 1 0 $mb))" $(( $(wavdiff m2 2 bn 1 0 $mq) > 100 && $(wavdiff m2 1 bn 1 0 $mb) == 0 ? 0 : 1 ))
rrun mb "$MFX" "exportopt 1 1 1 1; export songstems"
read _ pmd _ <<< "$(wavinfo mb 1 delay)"; read _ pmr _ <<< "$(wavinfo mb 1 reverb)"; read fmb _ _ <<< "$(wavinfo mb 1 master)"
ok "modfx bypass: with all three off the master is the dry song ($(wavdiff mb 1 bn 1 0 $mb) LSB, stems $pmd $pmr)" $([ "$(wavdiff mb 1 bn 1 0 $mb)" = 0 ] && [ "$pmd" = 0 ] && [ "$pmr" = 0 ]; echo $?)
# the real buttons: File > Export > F7 Render Options, F4 ModFX (bypass), Back, F2 Export Song Stems
rrun mu "$MFX" "tap File; wait 600; tap F6; wait 500; tap F7; wait 300; tap F4; wait 200; tap F8; wait 300; tap F2; wait 9000"
read fmu _ _ <<< "$(wavinfo mu 1 master 2> /dev/null)"; mu=$(( ${fmu:-0} < fbn ? ${fmu:-0} : fbn ))
ok "modfx buttons: Render Options F4 bypasses the ModFX in the render ($(wavdiff mu 1 bn 1 0 $mu) LSB from the dry song over $mu frames)" $([ "${fmu:-0}" -gt 0 ] && [ "$(wavdiff mu 1 bn 1 0 $mu)" = 0 ]; echo $?)

# 8. Astra 03 (review 2.1 1212): the Cancel of a render removes only the files of THAT render. A stems export A, then a master only song export B
# cancelled in its render and a stems export C cancelled in its render: every WAV of A keeps its bytes (before the fix Cancel walked the stem
# paths A had left behind and removed A's stems)
rrun c1 "$DRY" "export songstems; exportcancel song 300; exportcancel songstems 300"
ca="$(ls -d "$WORK"/c1/Export/*/*_Song_S* 2> /dev/null | head -1)"; ca_n="$(ls "$ca" 2> /dev/null | grep -c '\.wav$')"
rrun c0 "$DRY" "export songstems"
c0_n="$(ls -d "$WORK"/c0/Export/*/*_Song_S* 2> /dev/null | head -1 | xargs -I{} ls {} | grep -c '\.wav$')"
ok "cancel: the stems of the earlier export are all there after two cancelled renders ($ca_n WAVs, a lone export writes $c0_n)" $([ "$ca_n" -gt 1 ] && [ "$ca_n" = "$c0_n" ]; echo $?)
c1_all="$(find "$WORK/c1/Export" -type f \( -name '*.wav' -o -name rawFile \) | wc -l | tr -d ' ')"
ok "cancel: the cancelled renders left none of their own files ($c1_all files on the card, the earlier export has $ca_n)" $([ "$c1_all" = "$ca_n" ]; echo $?)
ok "cancel: the earlier master is whole after the cancels ($(wavinfo c1 1 master | cut -d' ' -f1) frames, a lone export $(wavinfo c0 1 master | cut -d' ' -f1))" \
    $([ "$(wavinfo c1 1 master | cut -d' ' -f1)" = "$(wavinfo c0 1 master | cut -d' ' -f1)" ]; echo $?)
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; else echo "RESULT: RED ($fails failing of $checks)"; exit 1; fi
