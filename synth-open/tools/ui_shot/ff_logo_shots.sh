#!/bin/bash
# ff_logo_shots.sh [OUT_DIR]   (engine switch: the FF baked into the logo bitmaps of our engines, core/libs/images/*_L2.h, made by synth-open/tools/ff_logo/gen.py)
# Host only, no device. Screenshots of the picker (Synth page, Model column) and the Edit Patch page for each of ACD FAT VAP WTFM PERC on the
# original (the built in engines, all marked), Tracker+ and Mini (the -FF plugins marked, the closed library's engines not), plus a picker shot of the
# stock engines on Tracker+ and Mini, and checks the shots differ in the right places:
#   - the editor logo of ours carries the FF suffix inside the pill (the box right of every stock name, 7 x 13 px at the right end of the logo's name
#     row, is pill white on a stock logo and has the FF strokes in it on ours)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)". OUT_DIR default build/ff-logos. PNGs are the evidence, read them.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
OUT="${1:-$ROOT/build/ff-logos}"
PLUS="${PLUS:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
MINI="${MINI:-$ROOT/build/ui-shot-mini-console-bridge/ui_shot}"
OG="${OG:-$ROOT/build/ui-shot/ui_shot}"
PY="${PY:-$HOME/prj/poly/build/pyenv/bin/python}"
OURS_DIR="${OURS_DIR:-$ROOT/build/engine-switch-ours}"
if [ ! -s "$OURS_DIR/percff.plgi" ]; then
    TOOLCHAIN="${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}" python3 "$ROOT/synth-open/plug/build_ours.py" "$OURS_DIR" >/dev/null 2>&1 \
        || { echo "ff_logo_shots: build_ours.py failed" >&2; exit 2; }
fi
mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/ff_logo_shots.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
ENG=(ACD FAT VAP WTFM PERC)

# shoot BIN FLAVOUR TAG SCRIPT: one run, the PNGs named in the script are written where it says
shoot() {
    local bin="$1" flavour="$2" tag="$3" script="$4" sd="$WORK/sd-$2-$3" h
    rm -rf "$sd"; mkdir -p "$sd"
    if [ "$flavour" != og ]; then mkdir -p "$sd/Plugins/Synth" "$sd/Plugins/Master"; cp "$OURS_DIR"/*.plg "$OURS_DIR"/*.plgi "$sd/Plugins/Synth/"; fi
    h="$(dirname "$bin")/plus-synth/harness.elf"
    (cd "$WORK" && env ${h:+UISHOT_PLUS_SYNTH="$h"} ASAN_OPTIONS=detect_leaks=0 timeout 300 "$bin" "$sd" "$script" >"$WORK/$flavour-$tag.log" 2>&1) \
        || { echo "ui_shot failed ($flavour $tag)"; tail -3 "$WORK/$flavour-$tag.log"; }
}
# a PNG of a region: the 800x480 picture as raw RGB through python (no Pillow: the decoder of make_plgi.py is pure python, so use zlib here)
region_sum() {   # region_sum PNG X0 Y0 X1 Y1 -> sum of the red channel in the box
    "$PY" -I - "$@" <<'PYX'
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()
pos, idat, w = 8, b'', 0
while pos < len(d):
    n, t = struct.unpack('>I4s', d[pos:pos + 8]); body = d[pos + 8:pos + 8 + n]
    if t == b'IHDR': w, h, bd, ct = struct.unpack('>IIBB', body[:10]); ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    if t == b'IDAT': idat += body
    pos += 12 + n
raw = zlib.decompress(idat); st = w * ch; rows = []; prev = bytearray(st); p = 0
for y in range(h):
    f = raw[p]; line = bytearray(raw[p + 1:p + 1 + st]); p += 1 + st
    for i in range(st):
        a = line[i - ch] if i >= ch else 0; b = prev[i]; c = prev[i - ch] if i >= ch else 0
        if f == 1: line[i] = (line[i] + a) & 255
        elif f == 2: line[i] = (line[i] + b) & 255
        elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
        elif f == 4:
            pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    rows.append(line); prev = line
x0, y0, x1, y1 = map(int, sys.argv[2:6])
print(sum(rows[y][x * ch] for y in range(y0, y1) for x in range(x0, x1)))
PYX
}

for flavour in og plus mini; do
    case $flavour in og) bin="$OG";; plus) bin="$PLUS";; mini) bin="$MINI";; esac
    [ -x "$bin" ] || { echo "ff_logo_shots: no $bin" >&2; fails=$((fails+1)); continue; }
    for e in "${ENG[@]}"; do
        if [ $flavour = og ]; then pick="pickmodel $e"; else pick="pickmodel $e-FF"; fi
        shoot "$bin" $flavour "$e" "wait 500; instr 64; tap Params; wait 1500; $pick; wait 1200; shot $OUT/$flavour-picker-$e.png; tap F8; wait 2000; shot $OUT/$flavour-editor-$e.png"
        for k in picker editor; do
            [ -s "$OUT/$flavour-$k-$e.png" ] && pass "$flavour $k $e: shot written" || fail "$flavour $k $e: no shot" "$OUT/$flavour-$k-$e.png"
        done
    done
done
# stock engines on Tracker+ and Mini: the same pages, ACD and FAT of the closed library, no mark
for flavour in plus mini; do
    case $flavour in plus) bin="$PLUS";; mini) bin="$MINI";; esac
    [ -x "$bin" ] || continue
    for e in ACD FAT; do
        shoot "$bin" $flavour "stock-$e" "wait 500; instr 64; tap Params; wait 1500; pickmodel $e; wait 1200; shot $OUT/$flavour-picker-stock-$e.png; tap F8; wait 2000; shot $OUT/$flavour-editor-stock-$e.png"
    done
done
# the editor FF: the box x 152..158, y 63..75 of the Edit Patch page (logo left edge 62, top 48, FF of ACD at logo x 89..95 on rows 15..26). A stock logo is white there
# (all pill), ours has the second F's stem and bars in it: the red channel sum of the box (7 x 13 px, white = 23205) drops below 17000
for flavour in og plus mini; do
    [ -s "$OUT/$flavour-editor-ACD.png" ] || continue
    ours=$(region_sum "$OUT/$flavour-editor-ACD.png" 152 63 159 76)
    if [ $flavour = og ]; then
        [ "$ours" -lt 17000 ] && pass "og editor ACD: the FF is in the logo (box sum $ours)" || fail "og editor ACD: no FF in the logo" "box sum $ours"
    else
        stock=$(region_sum "$OUT/$flavour-editor-stock-ACD.png" 152 63 159 76)
        [ "$ours" -lt 17000 ] && [ "$stock" -gt 22000 ] && pass "$flavour editor: ACD-FF has the FF ($ours), stock ACD has none ($stock)" \
            || fail "$flavour editor: FF of ours / stock" "ours $ours stock $stock"
    fi
done
if [ $fails -eq 0 ]; then echo "RESULT: GREEN ($checks checks, shots in $OUT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
