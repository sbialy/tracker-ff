#!/bin/bash
# drive_sim_ui.sh [EVIDENCE_DIR]   (env BIN = the ui_shot to run, default build/ui-shot/ui_shot, PLAT = OG|PLUS|MINI for the labels,
# LISTKEYS unused: the row takes Up and Down on every product, the Mini has no encoder and needs none here)
#
# Drive modes (M8 gap fill G4, core/libs/Audio/drive_shape.h, instrMods.h, project.mtff instr.N.drive) on the real firmware code of this tree
# (ui_shot). The row sits on the second page of the Instrument editor (Params, F8: Instrument Effects), seventh column, F7 selects it, Up and
# Down step Clip, Sin, Fold, Wrap, Delete is Clip. The same script runs on the Tracker (default), the Tracker+ and the Mini simulator
# (microtune_p3_imx_sim.sh PLUS|MINI drive_sim_ui.sh).
#   1  the row: F7 selects it, Up steps to Wrap and stops there, Down steps back, Delete gives Clip, Left and Right never leave the seven columns,
#      the mode belongs to the instrument on screen (instrument 2 stays on Clip)
#   2  the sound: an overdriven sine in Clip, Sin, Fold and Wrap (picked with the keys) differs between the modes, Clip is the same sound as the
#      project with no mode, every sample inside 16 bit (the shapes themselves are drive_sim.sh)
#   3  project.mtff: the row writes instr.N.drive 1..3 and nothing for Clip, a reload brings the mode back and plays exactly what the keys played,
#      a file with a mode of 0, 4 or text leaves Clip
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLAT="${PLAT:-OG}"
[ -x "$BIN" ] || { echo "drive_sim_ui.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
EVD="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/drive_sim_ui.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
rm -f "$WORK/poke.out"
# run NAME SCRIPT [MTFF]: one run on a fresh card, the optional project.mtff text is the Workspace file at start
run() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    if [ -n "${3:-}" ]; then UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$sd/Workspace/project.mtff"; fi
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    local r=$?; [ $r = 0 ] || echo "  note: $1 exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$1.err")"
}
drives() { grep '^drive ' "$WORK/poke.out" | sed 's/^drive //'; }
d0() { cut -c1-3; }
BASE="sampletonehz 0 440 20000; sampletonehz 1 440 20000; instr 0"
PAGE="tap Params; wait 500; tap F8; wait 500;"

echo "### 1: the row"
rm -f "$WORK/poke.out"
run row "$BASE; $PAGE tap F7; poke drive; tap Up; poke drive; tap Up; tap Up; tap Up; poke drive; tap Down; poke drive; tap Delete; poke drive; tap Up; tap Up; tap Right; tap Right; tap Left; tap Delete; poke drive; tap F7; tap Left; tap Left; tap Left; tap Left; tap Left; tap Left; tap Left; tap Left; tap Right; tap Right; tap Right; tap Right; tap Right; tap Right; tap Right; tap Right; tap Right; tap Delete; poke drive; $( [ -n "$EVD" ] && echo "shot $EVD/drive_${PLAT}_row.png;" )"
mapfile -t R < <(drives | d0)
check "F7 selects Drive: instrument 1 starts on Clip" "$([ "${R[0]}" = 000 ] && echo ok || echo "got ${R[0]}")"
check "Up: Sin (1)" "$([ "${R[1]}" = 100 ] && echo ok || echo "got ${R[1]}")"
check "Up three more times stops at Wrap (3)" "$([ "${R[2]}" = 300 ] && echo ok || echo "got ${R[2]}")"
check "Down: Fold (2)" "$([ "${R[3]}" = 200 ] && echo ok || echo "got ${R[3]}")"
check "Delete: back to Clip" "$([ "${R[4]}" = 000 ] && echo ok || echo "got ${R[4]}")"
check "Delete on the Repitch column (Left from Drive) leaves the mode alone" "$([ "${R[5]}" = 200 ] && echo ok || echo "got ${R[5]}")"
check "Right and Left stay inside the columns, Delete on Drive again gives Clip" "$([ "${R[6]}" = 000 ] && echo ok || echo "got ${R[6]}")"

echo "### 1b: the mode belongs to its instrument"
rm -f "$WORK/poke.out"
run own "$BASE; $PAGE tap F7; tap Up; tap Up; poke drive; tap F8; tap Pattern; wait 300; instr 1; tap Params; wait 500; tap F8; wait 500; poke drive; tap F7; tap Up; poke drive"
mapfile -t R < <(drives | d0)
check "instrument 1 Fold, instrument 2 starts on Clip and takes Sin without touching instrument 1" "$([ "${R[0]}" = 200 ] && [ "${R[2]}" = 210 ] && echo ok || echo "got ${R[*]}")"

echo "### 2: the sound"
# FX 38 (Overdrive) 100 on a 20000 peak sine: the driven sine is past the knee of Clip and past full scale for the other three
ST="setstep 0 0 60 0 38 100 0 0; patlen 16; audio 1"
play() { echo "wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wait 300; wav off"; }
run m0 "$BASE; $ST; $(play m0)"
run m0k "$BASE; $ST; $PAGE tap F7; tap Up; tap Down; tap F8; wait 300; $(play m0k)"
run m1 "$BASE; $ST; $PAGE tap F7; tap Up; wait 200; tap F8; wait 300; $(play m1)"
run m2 "$BASE; $ST; $PAGE tap F7; tap Up; tap Up; wait 200; tap F8; wait 300; $(play m2)"
run m3 "$BASE; $ST; $PAGE tap F7; tap Up; tap Up; tap Up; wait 200; tap F8; wait 300; $(play m3)"
metrics() { python3 -I - "$WORK/$1.wav" <<'PY'
import sys, struct
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 4
x = struct.unpack('<%dh' % (n * 2), d[:n * 4])[0::2]
core = [v for v in x if abs(v) > 100]
if not core:
    print("0 0 0"); sys.exit()
# the sounding part: from the first to the last sample above 100
first = next(i for i, v in enumerate(x) if abs(v) > 100)
last = len(x) - 1 - next(i for i, v in enumerate(reversed(x)) if abs(v) > 100)
seg = x[first:last + 1]
jump = max(abs(seg[i + 1] - seg[i]) for i in range(len(seg) - 1))
print(max(abs(v) for v in seg), jump, len(seg))
PY
}
# the first 1.3 s (229,320 bytes after the header): the tail after Stop differs once an Overdrive refresh is pending, whatever the mode
head13() { tail -c +45 "$WORK/$1.wav" | head -c 229320 | shasum -a 256 | cut -c1-16; }
same() { if [ -s "$WORK/$1.wav" ] && [ "$(head13 $1)" = "$(head13 $2)" ]; then echo ok; else echo "$1.wav and $2.wav differ in the first 1.3 s"; fi; }
diff2() { if [ -s "$WORK/$1.wav" ] && [ -s "$WORK/$2.wav" ] && [ "$(head13 $1)" != "$(head13 $2)" ]; then echo ok; else echo "$1.wav and $2.wav are equal or empty"; fi; }
read -r p0 j0 n0 < <(metrics m0); read -r p1 j1 n1 < <(metrics m1); read -r p2 j2 n2 < <(metrics m2); read -r p3 j3 n3 < <(metrics m3)
echo "info  peak/max step/length: clip $p0/$j0/$n0 sin $p1/$j1/$n1 fold $p2/$j2/$n2 wrap $p3/$j3/$n3"
check "the driven sine sounds in all four modes" "$([ "$n0" -gt 5000 ] && [ "$n1" -gt 5000 ] && [ "$n2" -gt 5000 ] && [ "$n3" -gt 5000 ] && echo ok || echo "lengths $n0 $n1 $n2 $n3")"
check "Clip picked with the keys (Up, Down) is the sound of a project with no mode" "$(same m0 m0k)"
for a in "m0 m1" "m0 m2" "m0 m3" "m1 m2" "m1 m3" "m2 m3"; do set -- $a; check "$1 and $2 sound different" "$(diff2 $1 $2)"; done
check "no mode leaves 16 bit (peaks $p0 $p1 $p2 $p3)" "$([ "$p0" -le 32768 ] && [ "$p1" -le 32768 ] && [ "$p2" -le 32768 ] && [ "$p3" -le 32768 ] && echo ok || echo too loud)"

echo "### 3: project.mtff"
rm -f "$WORK/poke.out"
run save "$BASE; $PAGE tap F7; tap Up; tap Up; tap F8; tap Pattern; wait 300; instr 1; tap Params; wait 500; tap F8; wait 500; tap F7; tap Up; tap Up; tap Up; tap F8; wait 300; poke projsave; cat Workspace/project.mtff; poke projsave"
check "instr.1.drive 2 and instr.2.drive 3 are in the file, one line each" "$([ "$(grep -c '^instr\.[12]\.drive [23]$' "$WORK/save.out")" = 2 ] && echo ok || echo "$(grep 'drive' "$WORK/save.out" | tr '\n' ' ')")"
check "no instr.N.mods line comes with them" "$(grep -q 'instr\..*\.mods' "$WORK/save.out" && echo "a mods line was written" || echo ok)"
rm -f "$WORK/poke.out"
run clip "$BASE; $PAGE tap F7; tap Up; tap Down; tap F8; wait 300; poke projsave; cat Workspace/project.mtff"
check "a project on Clip writes no drive line" "$(grep -q 'drive' "$WORK/clip.out" && echo "a drive line was written" || echo ok)"
rm -f "$WORK/poke.out"
run reload "$BASE; poke drive" 'tffproj 1\ninstr.1.drive 2\ninstr.2.drive 3\ninstr.4.drive 0\ninstr.5.drive 4\ninstr.6.drive x\ninstr.7.drive 1\n'
mapfile -t R < <(drives)
check "a reload brings instr.1 2 and 7 back, a mode of 0, 4 or text stays Clip" "$([ "${R[0]}" = 230000100000000000000000000000000000000000000000 ] && echo ok || echo "got ${R[0]}")"
run mtff3 "$BASE; $ST; $(play mtff3)" 'tffproj 1\ninstr.1.drive 3\n'
run mtff2 "$BASE; $ST; $(play mtff2)" 'tffproj 1\ninstr.1.drive 2\n'
run mtff1 "$BASE; $ST; $(play mtff1)" 'tffproj 1\ninstr.1.drive 1\n'
check "instr.1.drive 1 plays what the Up key played (Sin)" "$(same mtff1 m1)"
check "instr.1.drive 2 plays Fold" "$(same mtff2 m2)"
check "instr.1.drive 3 plays Wrap" "$(same mtff3 m3)"
if [ -n "$EVD" ]; then cp "$WORK"/m0.wav "$EVD/drive_${PLAT}_clip.wav"; cp "$WORK"/m1.wav "$EVD/drive_${PLAT}_sin.wav"; cp "$WORK"/m2.wav "$EVD/drive_${PLAT}_fold.wav"; cp "$WORK"/m3.wav "$EVD/drive_${PLAT}_wrap.wav"; fi
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks, $PLAT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks, $PLAT)"; exit 1
