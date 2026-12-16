#!/bin/bash
# fxpopup_sweep.sh [OG_BIN [PLUS_BIN [OUTDIR]]]
#
# The FX step popup with Description on, over every FX (regression guard of fix/fx-desc-budget): the popup shares a fixed per frame display list
# budget (cDisplay::step3, 8,172 B), and with Description on the base build dropped the FX list in 45 of 71 shots (47 of 73 here) and the
# description text in 10, with nothing failing loudly. Real UI, real firmware code (ui_shot, the host build, no device), OG and Tracker+ sim.
#
# Script per flavor: Fx held (the popup closes on unhold Fx), F8 once (Description on, a fresh empty card so the setting starts off), a shot, then
# STEPS single encoder steps (default 72, the list has 71 FX, the extra steps wrap) each followed by a shot. Every shot is cropped in
# five regions with ffmpeg (crop + signalstats YMAX, PIL is not installed), a region is "present" when its brightest pixel is >= MINY (100, the
# empty region is 25 and a drawn one 221 to 235 on the original and Plus sims):
#   list    the FX list on the right            crop 190:400:604:40
#   desc    the description text box            crop 230:150:364:34
#   grid    the pattern grid behind the popup   crop 170:300:8:60
#   title   the "Pattern 1" title bar           crop 300:22:4:2
#   labels  the bottom labels                   crop 340:40:4:432
# Rows (n = shots of that flavor, 0 missing is a pass):
#   FS_OG_* / FS_PLUS_*  list, desc, grid, title and labels present in every shot
#   FS_*_n               the run produced STEPS+1 shots (a popup that never opened or a crashed run fails here and in the rows above)
# Env: UI_SHOT_BIN / PLUS_BIN the prebuilt binaries (run_tests passes build/ui-shot and build/ui-shot-plus), without them this script makes them.
#      STEPS, MINY, OUT (kept when set). Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)" (exit 1, 2 = harness error).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
OGBIN="${1:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLUSBIN="${2:-${PLUS_BIN:-$ROOT/build/ui-shot-plus/ui_shot}}"
OUT="${3:-${OUT:-}}"
STEPS="${STEPS:-72}"
MINY="${MINY:-100}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/fxpopup_sweep.XXXXXX")"
[ -n "$OUT" ] || { OUT="$WORK/out"; trap 'rm -rf "$WORK"' EXIT; }
mkdir -p "$OUT"
command -v ffmpeg > /dev/null || { echo "fxpopup_sweep: ffmpeg not found (it measures the regions)"; echo "RESULT: RED (no ffmpeg)"; exit 2; }
J="$(sh "$HERE/../jobs.sh" n 2> /dev/null || echo 2)"
if [ -z "${1:-}${UI_SHOT_BIN:-}" ]; then make -s -C "$HERE" -j"$J" > "$OUT/make_og.log" 2>&1 || { tail -20 "$OUT/make_og.log"; echo "RESULT: RED (make og)"; exit 2; }; fi
if [ -z "${2:-}${PLUS_BIN:-}" ]; then make -s -C "$HERE" PLATFORM=IMX -j"$J" > "$OUT/make_plus.log" 2>&1 || { tail -20 "$OUT/make_plus.log"; echo "RESULT: RED (make plus)"; exit 2; }; fi
for b in "$OGBIN" "$PLUSBIN"; do [ -x "$b" ] || { echo "fxpopup_sweep: no binary $b"; echo "RESULT: RED (no binary)"; exit 2; }; done

fails=0; checks=0
# ymax FILE CROP: the brightest luma in the crop (w:h:x:y), empty when ffmpeg failed
ymax() { ffmpeg -loglevel error -i "$1" -vf "crop=$2,signalstats,metadata=print:key=lavfi.signalstats.YMAX:file=-" -f null - 2> /dev/null | grep -o 'YMAX=[0-9.]*' | head -1 | cut -d= -f2; }
# sweep FLAVOR BIN: shoots the sweep into $OUT/FLAVOR, one rows file regions.txt (shot list desc grid title labels)
sweep() {
  local fl=$1 bin=$2 d="$OUT/$1" s i
  rm -rf "$d"; mkdir -p "$d/sd"
  s="wait 800; hold Fx; wait 900; tap F8; wait 300; shot $d/s000.png"
  for i in $(seq 1 "$STEPS"); do s="$s; enc 1; wait 300; shot $d/s$(printf %03d "$i").png"; done
  ( cd "$d" && "$bin" sd "$s" > run.out 2> run.err ) || echo "fxpopup_sweep: $fl ui_shot exit $? (see $d/run.err)"
  : > "$d/regions.txt"
  for f in "$d"/s*.png; do
    [ -e "$f" ] || continue
    echo "$(basename "$f" .png) $(ymax "$f" 190:400:604:40) $(ymax "$f" 230:150:364:34) $(ymax "$f" 170:300:8:60) $(ymax "$f" 300:22:4:2) $(ymax "$f" 340:40:4:432)" >> "$d/regions.txt"
  done
}
# row FLAVOR NAME COLUMN: every shot of the flavor has the region
row() {
  local fl=$1 name=$2 col=$3 n miss
  n=$(wc -l < "$OUT/$fl/regions.txt" | tr -d ' ')
  miss=$(awk -v c="$col" -v m="$MINY" '$c == "" || $c < m {printf "%s ", $1}' "$OUT/$fl/regions.txt")
  checks=$((checks+1))
  if [ -z "$miss" ] && [ "$n" -gt 0 ]; then printf 'ok    %s present in %s of %s shots\n' "$name" "$n" "$n"
  else fails=$((fails+1)); printf 'FAIL  %s missing in %s of %s shots: %s\n' "$name" "$(echo "$miss" | wc -w | tr -d ' ')" "$n" "$(echo "$miss" | cut -c1-120)"; fi
}
for fl in og plus; do
  if [ $fl = og ]; then bin=$OGBIN; else bin=$PLUSBIN; fi
  sweep $fl "$bin"
  U=$(echo $fl | tr a-z A-Z)
  n=$(wc -l < "$OUT/$fl/regions.txt" | tr -d ' ')
  checks=$((checks+1))
  if [ "$n" = $((STEPS+1)) ]; then printf 'ok    FS_%s_n %s shots\n' "$U" "$n"; else fails=$((fails+1)); printf 'FAIL  FS_%s_n expected %s shots, got %s\n' "$U" $((STEPS+1)) "$n"; fi
  row $fl "FS_${U}_list the FX list" 2
  row $fl "FS_${U}_desc the description text" 3
  row $fl "FS_${U}_grid the pattern grid" 4
  row $fl "FS_${U}_title the title bar" 5
  row $fl "FS_${U}_labels the bottom labels" 6
done
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
