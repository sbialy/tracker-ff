#!/bin/bash
# plus_otedit_stereo.sh [SIM]   (parity R1 row 26)  SIM FIGURES ONLY, no device. MODEL=mini runs the same proof on the Tracker Mini sim (default plus)
# The five mono OpenTracker Sample Editor effects (Tape Saturation, Lo-Fi Chip, Dirt Drive, BBD Chorus, Dub Echo, editor-fx-sdk, none flagged
# PTFX_FLAG_STEREO) process one channel. The original runs the effect once per channel (mtEffectModular, a fresh plug-in state per pass), the IMX
# build compiled that pass out, so on a stereo sample (the normal Tracker+ / Mini case) the right channel came back dry. Here the real
# card .ptfx bytes run under the Unicorn bridge (BRIDGE=1 ui_shot of the Plus). The effect is loaded the way a user does it: the Load Effect row, Load effect (F6), the
# file picker of the Effects folder (the card holds only that file in a run, so the first row is the one), Select (F8), then the effect is the row above Load Effect:
#   per effect: a STEREO sample (L 441 Hz, R 882 Hz, 8000 peak) gets the effect applied, the same effect is applied to a MONO 441 Hz and a MONO 882 Hz sample.
#   GREEN per effect: the stereo flag is kept, the left channel equals the mono 441 Hz result and the right channel the mono 882 Hz result (FNV, bit
#   exact), both differ from the untouched channel, and the lengths are equal (Dub Echo and Reverb append a tail)
# Variables: MODEL (plus or mini), PTFX_DIR (the folder with ot_*.ptfx, default smoke_ptfx_dir: $RT_STANDIN/ptfx when set, else build/release-2.0.0-int/effects of the main checkout), TURN (first parameter turn, 5)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "plus_otedit_stereo defaults: DEVTOOLS_DIR=${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"; exit 0; }
MODEL="${MODEL:-plus}"
A="${1:-$ROOT/build/ui-shot-$MODEL-console-bridge/ui_shot}"
PTFX="${PTFX_DIR:-$(smoke_ptfx_dir)}"
TURN="${TURN:-5}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_otedit_stereo.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ ! -x "$A" ] && [ -z "${1:-}" ]; then
    # no smoke build of the sim here (a fresh worktree under run_tests.sh): build the BRIDGE=1 console sim into a folder of its own, so a
    # parallel job that makes the shared build/ui-shot-$MODEL-console-bridge never writes the same objects
    D="${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"
    grep -q UISHOT_PLUS "$D/firmware/include/UsbTest.h" 2>/dev/null || { echo "plus_otedit_stereo: SKIP (no devtools checkout with the UISHOT_PLUS guards, set DEVTOOLS_DIR)"; exit 0; }
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" || { echo "plus_otedit_stereo: no bridge environment" >&2; exit 1; }
    mkdir -p "$ROOT/build"; OUTB="$ROOT/build/ui-shot-$MODEL-console-bridge-otedit"; prod=""; [ "$MODEL" = mini ] && prod="PRODUCT=MINI"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX $prod CONSOLE=1 "${BRIDGE_ARGS[@]}" DEVTOOLS_DIR="$D" OUT="$OUTB" >"$OUTB.make.log" 2>&1 \
        || { tail -20 "$OUTB.make.log"; echo "plus_otedit_stereo: $MODEL sim build failed" >&2; exit 1; }
    A="$OUTB/ui_shot"
fi
[ -x "$A" ] || { echo "plus_otedit_stereo: no $A" >&2; exit 2; }
NAMES="ot_tape ot_lofi ot_dirt ot_bbd_chorus ot_dub_echo"
for n in $NAMES; do [ -f "$PTFX/$n.ptfx" ] || { echo "plus_otedit_stereo: SKIP (no $PTFX/$n.ptfx)"; exit 0; }; done
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
# rowmv N: the effect list N rows down (the Mini: its Down key, one row per press, enc does nothing on the Mini)
rowmv() { local r="$1" s out=""; while [ "$r" -gt 0 ]; do if [ "$MODEL" = mini ]; then out="${out}tap Down; wait 60; "; r=$((r - 1)); else s=$(( r > 5 ? 5 : r )); out="${out}enc $s; wait 100; "; r=$(( r - s )); fi; done; printf '%s' "$out"; }
OPEN='wait 300; instr 0; tap SampleEdit; wait 800; tap F8;'
# turn N: the first effect parameter N steps up with the Up key on both models (the Mini has no encoder, enc does nothing there, and one enc N
# adds N steps at once, which rounds differently from N single steps: BBD Chorus came out 22 frames longer on the Tracker+)
turn() { local n="$1" out=""; while [ "$n" -gt 0 ]; do out="${out}tap Up; wait 100; "; n=$((n - 1)); done; printf '%s' "$out"; }
# AW: the ms the script waits after Apply (F8) before it reads the sample. 9000 on an idle box. Under heavy machine load the bridge effect
# (a Unicorn lane thread, real time) can still be running when that virtual wait ends, so a row whose three runs do not all show an
# edited sample is run again with the wait and the process timeout doubled (up to AW_TRIES times). The verdict checks below are unchanged:
# a channel that really comes back dry stays dry at any wait and fails after the last try.
AW0="${AW0:-9000}"; AW=$AW0; RUN_TMO=300; AW_TRIES="${AW_TRIES:-4}"   # AW0 / AW_TRIES: the first wait and the number of tries (a test of the retry path starts short)
# edit ROW TURN: ROW is the Load Effect row of the list, the picker loads the one card file, the loaded effect takes the row above it and stays selected
edit() { printf '%s %s wait 300; tap F6; wait 1500; tap F8; wait 3000; tap F6; wait 800; %swait 300; tap F8; wait %s; tap Pattern; wait 800; poke samplelr 0' "$OPEN" "$(rowmv "$1")" "$(turn "$2")" "$AW"; }
CARD="$WORK/card"; mkdir -p "$CARD"; "$A" "$CARD" "wait 100" >/dev/null 2>&1; mkdir -p "$CARD/Effects"
for n in $NAMES; do cp "$PTFX/$n.ptfx" "$CARD/Effects/"; done
run() {   # run NAME SCRIPT: one run on its own copy of the card, poke lines to $WORK/NAME.out
    local sd="$WORK/sd_$1"; rm -rf "$sd" "$sd.poke.out"; cp -R "$CARD" "$sd"
    # a run of one effect has only that file in the Effects folder, so the picker's first row is it
    [ -z "${EFFECT_FILE:-}" ] || find "$sd/Effects" -name '*.ptfx' ! -name "$EFFECT_FILE.ptfx" -delete
    UISHOT_POKE="$sd.poke" timeout "$RUN_TMO" "$A" "$sd" "$2" >"$WORK/$1.log" 2>&1; local rc=$?
    cp "$sd.poke.out" "$WORK/$1.out" 2>/dev/null; return $rc
}
# the effect list: the card files after the built in rows, their row numbers by name
run list "$OPEN wait 300; poke seeffects" || { echo "ui_shot list run failed"; tail -3 "$WORK/list.log"; exit 2; }
LIST="$(grep '^seeffects' "$WORK/list.out" | head -1)"
echo "$LIST"
rowof() {   # rowof: the index of the Load Effect row (the picker opens from it)
    python3 -I - "$LIST" <<'PY'
import sys, re
rows = re.search(r'\[(.*)\]', sys.argv[1]).group(1).split('|')
idx = [i for i, r in enumerate(rows) if r == 'Load Effect...']
print(idx[-1] if idx and idx[-1] >= 17 else -1)
PY
}
f() { sed -n "s/.* $2 \([^ ]*\).*/\1/p" <<<"$1"; }   # field NAME "samplelr 0 stereo S len L peakL ..."
RAWL="" RAWR=""
run rawst "wait 500; pair 1 mode; samplestereo 0 441 882 8000; instr 0; poke samplelr 0"; RAW="$(grep '^samplelr' "$WORK/rawst.out" | head -1)"
RAWL="$(f "$RAW" fnvL)"; RAWR="$(f "$RAW" fnvR)"
echo "untouched stereo sample: $RAW"
run rawml "wait 500; sampletonehz 0 441 8000; instr 0; poke samplelr 0"; RAWML="$(f "$(grep '^samplelr' "$WORK/rawml.out" | head -1)" fnvL)"   # the untouched mono samples: a run that still reads them is not done yet
run rawmr "wait 500; sampletonehz 0 882 8000; instr 0; poke samplelr 0"; RAWMR="$(f "$(grep '^samplelr' "$WORK/rawmr.out" | head -1)" fnvL)"
[ -n "$RAWML" ] && [ -n "$RAWMR" ] || { echo "plus_otedit_stereo: no untouched mono reference" >&2; exit 2; }
# the length each effect gives at TURN 5 (five Up presses) on the Tracker+ (BBD Chorus and Dub Echo append a tail): both models must give it, so the Mini turned the
# same first parameter on the same effect
for spec in "ot_tape:Tape Saturation:176400" "ot_lofi:Lo-Fi Chip:176400" "ot_dirt:Dirt Drive:176400" "ot_bbd_chorus:BBD Chorus:176684" "ot_dub_echo:Dub Echo:352800"; do
    IFS=: read -r file label want <<<"$spec"
    row="$(rowof)"
    [ "$row" -ge 17 ] || { fail "$label: no Load Effect row in the list"; continue; }
    export EFFECT_FILE="$file"
    AW=$AW0; RUN_TMO=300; try=1
    while :; do
        ( run "st_$file" "wait 500; pair 1 mode; samplestereo 0 441 882 8000; $(edit "$row" "$TURN")" ) &
        ( run "ml_$file" "wait 500; sampletonehz 0 441 8000; $(edit "$row" "$TURN")" ) &
        ( run "mr_$file" "wait 500; sampletonehz 0 882 8000; $(edit "$row" "$TURN")" ) &
        wait
        st="$(grep '^samplelr' "$WORK/st_$file.out" 2>/dev/null | head -1)"; ml="$(grep '^samplelr' "$WORK/ml_$file.out" 2>/dev/null | head -1)"; mr="$(grep '^samplelr' "$WORK/mr_$file.out" 2>/dev/null | head -1)"
        # ready: all three runs gave a sample and none of them is still the untouched one (the effect had not finished, or the run timed out)
        if [ -n "$st" ] && [ -n "$ml" ] && [ -n "$mr" ] && [ "$(f "$st" fnvL)" != "$RAWL" ] && [ "$(f "$ml" fnvL)" != "$RAWML" ] && [ "$(f "$mr" fnvL)" != "$RAWMR" ]; then break; fi
        [ "$try" -lt "$AW_TRIES" ] || break
        try=$((try + 1)); AW=$((AW * 2)); RUN_TMO=$((RUN_TMO * 2)); echo "note  $label: the effect had not finished (load), run again with a ${AW} ms wait (try $try of $AW_TRIES)"
    done
    if [ -z "$st" ] || [ -z "$ml" ] || [ -z "$mr" ]; then fail "$label: no result (stereo [$st] monoL [$ml] monoR [$mr])"; continue; fi
    why=""
    [ "$(f "$st" stereo)" = 1 ] || why="$why not stereo;"
    [ "$(f "$st" fnvL)" = "$(f "$ml" fnvL)" ] || why="$why left != mono 441 Hz result;"
    [ "$(f "$st" fnvR)" = "$(f "$mr" fnvL)" ] || why="$why right != mono 882 Hz result;"
    [ "$(f "$st" len)" = "$(f "$ml" len)" ] || why="$why length;"
    [ "$TURN" != 5 ] || [ "$(f "$st" len)" = "$want" ] || why="$why length $(f "$st" len) not the Tracker+ $want;"
    [ "$(f "$st" fnvL)" != "$RAWL" ] || why="$why left untouched;"
    [ "$(f "$st" fnvR)" != "$RAWR" ] || why="$why right untouched (the channel came back dry);"
    if [ -z "$why" ]; then ok "$label (row $row): L = mono 441 Hz result, R = mono 882 Hz result, both changed, bit exact, len $(f "$st" len)"; else fail "$label (row $row):$why [$st] [$ml] [$mr]"; fi
done
unset EFFECT_FILE
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
