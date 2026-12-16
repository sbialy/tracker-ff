#!/bin/bash
# mods_page_sim.sh [EVIDENCE_DIR]   (env BIN = the ui_shot to run, default build/ui-shot/ui_shot, PLAT = OG|PLUS|MINI for the labels and goldens)
#
# G11 Modulators page (core/interface/instrumentEditor/ModsPage.cpp): the third page of a sample instrument, five columns (the 4 free slots of
# instrMods.h and the note and velocity tracking amounts). Runs the real firmware UI of this tree (ui_shot) on the Tracker (default), the Tracker+
# and the Mini simulator (microtune_p3_imx_sim.sh PLUS|MINI mods_page_sim.sh).
#   1  the page: Params three times opens it, F1-F5 Left Right pick the column, Up Down the row, the encoder edits (a new slot takes the type's
#      defaults, values clamp), the store (poke modfull) holds what the keys set, screens byte equal to goldens/modspage/<PLAT>/
#   2  Delete: the Type row turns the slot Off and clears it, Amount goes to 0, a parameter to the type's default, a tracking amount to 0
#   3  the other pages: Parameters and Automation look exactly as before a visit (the page moves the lists and labels and puts them back)
#   4  project.mtff: the edits save as instr.1.mod.K and instr.1.mods lines, a loaded file shows on the page
#   5  the sound: an LFO on Volume set on the page plays exactly what the same slot set by the modslot command plays, the page edits the
#      instrument picked last (instrument 2)
# MODSPAGE_UPDATE=1 writes the goldens. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLAT="${PLAT:-OG}"
[ -x "$BIN" ] || { echo "mods_page_sim.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
EVD="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/mods_page_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
run() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    if [ -n "${3:-}" ]; then UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$sd/Workspace/project.mtff"; fi
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    local r=$?; [ $r = 0 ] || { echo "  note: $1 exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$1.err")"; }
}
mf() { grep '^modfull ' "$WORK/poke.out" | sed -n "${1}p"; }
GOLD="$HERE/goldens/modspage/$(echo "$PLAT" | tr 'A-Z' 'a-z')"; SH="$WORK/shots"; mkdir -p "$SH"
golden() {
    [ -s "$SH/$1.png" ] || { check "golden $1" "no screenshot"; return; }
    [ -z "$EVD" ] || cp "$SH/$1.png" "$EVD/modspage_${PLAT}_$1.png"
    if [ -n "${MODSPAGE_UPDATE:-}" ]; then mkdir -p "$GOLD"; cp "$SH/$1.png" "$GOLD/$1.png"; check "golden $1 written ($PLAT)" ok; return; fi
    check "golden $1: byte equal to goldens/modspage/$(basename "$GOLD")/$1.png" "$(cmp -s "$SH/$1.png" "$GOLD/$1.png" && echo ok || echo "differs (MODSPAGE_UPDATE=1 rewrites it)")"
}
PAGE="tap Params; wait 400; tap Params; wait 400; tap Params; wait 400;"

echo "### 1: the page"
rm -f "$WORK/poke.out"
# Mod 1: LFO (encoder 4 from Off), Dest +1 (Cutoff -> Reso), Amount -30 (100 -> 70). Mod 2 (F2): Trig env, its Track row (the 7th) +1 = track 2.
# Tracking (F5): Note Cut +40, Down 4: Vel Cut -20. F3: Mod 3, Off. Then the clamps: Left to Mod 2 (its row stays on Track), Amount +240 stops at +100,
# Trig track +20 stops at track 8
run page "instr 0; $PAGE shot $SH/empty.png; enc 4; tap Down; enc 1; tap Down; enc -30; tap F2; enc 6; tap Down 6; enc 1; tap F5; enc 40; tap Down 4; enc -20; \
tap F3; wait 200; shot $SH/edit.png; poke modfull 0; tap Left; tap Up 4; enc 120; enc 120; tap Down 4; enc 20; poke modfull 0; tap Right; tap Right; \
tap Down 7; tap Up; enc 1; poke modfull 0; wait 100; shot $SH/clamp.png"
check "the keys set the slots and the tracking: Mod 1 LFO on Reso 70 %, Mod 2 Trig env Volume -100 % from track 2, Note Cut +40, Vel Cut -20" \
    "$([ "$(mf 1)" = "modfull 4.4.70.0.0.96.0.0 6.1.-100.0.0.40.1.0 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 | 40 0 0 0 -20 0 0 0" ] && echo ok || echo "got $(mf 1)")"
check "the values clamp: Amount +100 at most, the Trig env source track 8 at most, each column keeps its row" \
    "$(mf 2 | grep -q '^modfull 4.4.70.0.0.96.0.0 6.1.100.0.0.40.7.0 ' && echo ok || echo "got $(mf 2)")"
check "Mod 4 (Right from Mod 3) stays Off on a parameter row it does not have (Off has the Type row only), Up and the encoder make it AHD" \
    "$(mf 3 | grep -q ' 1.3.100.0.0.64.0.0 |' && echo ok || echo "got $(mf 3)")"
for g in empty edit clamp; do golden "$g"; done

echo "### 2: Delete"
rm -f "$WORK/poke.out"
run del "instr 0; modslot 0 1 4 3 -40 5 2 200 0 0; modslot 0 2 1 1 60 9 9 9 0 0; $PAGE tap Down 5; tap Delete; poke modfull 0; tap Up 3; tap Delete; poke modfull 0; \
tap Up 2; tap Delete; poke modfull 0; tap F2; tap Delete; poke modfull 0; tap F5; enc 33; tap Delete; poke modfull 0"
check "Delete on a parameter (LFO Rate) gives the type's default (96)" "$(mf 1 | grep -q '^modfull 4.3.-40.5.2.96.0.0 ' && echo ok || echo "got $(mf 1)")"
check "Delete on Amount gives 0" "$(mf 2 | grep -q '^modfull 4.3.0.5.2.96.0.0 ' && echo ok || echo "got $(mf 2)")"
check "Delete on Type turns the slot Off and clears it" "$(mf 3 | grep -q '^modfull 0.0.0.0.0.0.0.0 1.1.60.9.9.9.0.0 ' && echo ok || echo "got $(mf 3)")"
check "Delete on Mod 2's Type (F2, row 1) clears Mod 2" "$(mf 4 | grep -q '^modfull 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 ' && echo ok || echo "got $(mf 4)")"
check "Delete on a tracking amount gives 0" "$(mf 5 | grep -q '| 0 0 0 0 0 0 0 0$' && echo ok || echo "got $(mf 5)")"

echo "### 3: the other pages"
run round "instr 0; tap Params; wait 400; shot $SH/p1.png; tap Params; wait 400; shot $SH/p2.png; tap Params; wait 400; enc 4; tap F5; enc 10; wait 100; \
tap Params; wait 400; tap Params; wait 400; shot $SH/p1b.png; tap Params; wait 400; shot $SH/p2b.png"
# Params from the page: Table 4/4, then Parameters and Automation again. The page was left with a slot and a tracking amount set: the Parameters and Automation screens do not show either, so they must be byte equal
check "Parameters 1/N looks exactly as before the visit" "$([ -s "$SH/p1.png" ] && cmp -s "$SH/p1.png" "$SH/p1b.png" && echo ok || echo "p1.png and p1b.png differ")"
check "Automation 2/N looks exactly as before the visit" "$([ -s "$SH/p2.png" ] && cmp -s "$SH/p2.png" "$SH/p2b.png" && echo ok || echo "p2.png and p2b.png differ")"
golden p1
golden p2

echo "### 4: project.mtff"
rm -f "$WORK/poke.out"
run save "instr 0; $PAGE enc 4; tap Down; enc 1; tap F2; enc 6; tap F5; enc 40; wait 100; poke projsave; cat Workspace/project.mtff"
check "the page's edits save as instr.1.mod.1, instr.1.mod.2 and instr.1.mods" \
    "$([ "$(grep -cE '^instr\.1\.mod\.1 4 4 100 0 0 96 0 0$|^instr\.1\.mod\.2 6 1 -100 0 0 40 0 0$|^instr\.1\.mods 40 0 0 0 0 0 0 0 0$' "$WORK/save.out")" = 3 ] && echo ok || echo "$(grep 'instr\.1' "$WORK/save.out" | tr '\n' ' ')")"
run load "instr 0; $PAGE wait 100; shot $SH/loaded.png; poke modfull 0" 'tffproj 1\ninstr.1.mod.1 3 8 -55 20 128 90 0 0\ninstr.1.mod.4 5 12 33 1 0 255 0 0\ninstr.1.mods 0 25 0 0 0 0 0 -10 0\n'
check "a loaded project.mtff is what the store and the page hold" \
    "$(grep -q '^modfull 3.8.-55.20.128.90.0.0 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 5.12.33.1.0.255.0.0 | 0 25 0 0 0 0 0 -10$' "$WORK/poke.out" && echo ok || echo "got $(grep modfull "$WORK/poke.out")")"
golden loaded

echo "### 5: the sound"
rm -f "$WORK/poke.out"
play() { echo "wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wait 300; wav off"; }
BASE="sampletonehz 0 440 20000; sampletonehz 1 660 20000"
ST="setstep 0 0 60 0 0 0 0 0; patlen 16; audio 1"
ST2="setstep 0 0 60 1 0 0 0 0; patlen 16; audio 1"
# the page: LFO (defaults Triangle, Free, rate 96) on Cutoff -> Up the Dest to Volume (encoder -2), amount 100
run cmd "$BASE; instr 0; modslot 0 1 4 1 100 0 0 96 0 0; $ST; $(play cmd)"
run ui "$BASE; instr 0; $PAGE enc 4; tap Down; enc -2; tap Params; wait 400; tap Params; wait 400; $ST; $(play ui)"
run none "$BASE; instr 0; $ST; $(play none)"
run ui2 "$BASE; instr 1; $PAGE enc 4; tap Down; enc -2; poke modfull 0; poke modfull 1; tap Params; wait 400; tap Params; wait 400; $ST2; $(play ui2)"
run cmd2 "$BASE; instr 1; modslot 1 1 4 1 100 0 0 96 0 0; $ST2; $(play cmd2)"
h() { tail -c +45 "$WORK/$1.wav" | head -c 229320 | shasum -a 256 | cut -c1-16; }
same() { if [ -s "$WORK/$1.wav" ] && [ "$(h $1)" = "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav differ"; fi; }
diff2() { if [ -s "$WORK/$1.wav" ] && [ -s "$WORK/$2.wav" ] && [ "$(h $1)" != "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav are equal or empty"; fi; }
check "an LFO on Volume set on the page plays exactly the slot the modslot command sets" "$(same ui cmd)"
check "and it is heard (not the plain note)" "$(diff2 ui none)"
check "the page edits the instrument picked last (instrument 2 gets the slot, instrument 1 none)" \
    "$(grep -q '^modfull 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 0.0.0.0.0.0.0.0 |' "$WORK/poke.out" && grep -q '^modfull 4.1.100.0.0.96.0.0 ' "$WORK/poke.out" && echo ok || echo "got $(grep modfull "$WORK/poke.out" | tr '\n' ' ')")"
check "instrument 2's page slot plays exactly the command set slot" "$(same ui2 cmd2)"
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks, $PLAT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks, $PLAT)"; exit 1
