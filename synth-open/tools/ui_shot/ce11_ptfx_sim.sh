#!/bin/bash
# ce11_ptfx_sim.sh [WORKDIR]
#
# The three CE 1.1 effects (Convolution Reverb, Sample Cross-Mod, Speech Gen: .ptfx with file and text parameters, host table with five more
# functions) in the BRIDGE=1 sim of the ORIGINAL (ui_shot, nothing here touches a device). The real loader, the real scan list, mtEffectModular and the
# editor engine run, the Thumb code of each effect runs under Unicorn behind the image's own s_ptfxHostApi (the five new host functions answered natively,
# gen_overlay.py BRIDGE_PTFX_LOADER). On the original there is no picker and no keyboard: the effects are listed from the effects folder, a file parameter
# says "Needs a Tracker+ or Mini", a text parameter keeps its default.
#
#   CP1  card with the three files: three more rows after the built in ones, named by the header
#   CP2  each effect: select, Apply (the host holds an apply the unit time of its row), leave the editor: no crash, a sample is there
#        (Convolution Reverb and Cross-Mod without a file leave the sample as it was: no impulse response, no modulator, they pass the sound)
#   CP3  Speech Gen speaks its default text: the sample is a new one (not the sine of `sampletone`)
#   CP4  damaged files (bad parameter type, cut inside the code, scratch size over the limit, empty, bad magic): not listed, the intact ones still load and apply, no crash
#   CP5  an effect with the 'IMX only' flag is not listed on the original
#   CP6  Convolution Reverb IR value says Select... on a fresh start and after Speech Gen (R2b, the text slot is not a file)
#
# Needs the three files (CE11_PTFX_DIR, default build/ce11-ptfx under the tree, or /tmp/ce11out of the port round) and what bridge_env.sh finds.
# Without the files the script says SKIP and exits 0. BIN_CARD overrides the binary. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/ce11_ptfx_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"

PTFX="${CE11_PTFX_DIR:-}"
for d in "$ROOT/build/ce11-ptfx" /tmp/ce11out; do [ -n "$PTFX" ] || { [ -f "$d/convolution_reverb.ptfx" ] && PTFX="$d"; }; done
if [ -z "$PTFX" ] || [ ! -f "$PTFX/convolution_reverb.ptfx" ] || [ ! -f "$PTFX/cross_mod.ptfx" ] || [ ! -f "$PTFX/speech_gen.ptfx" ]; then
    echo "ce11_ptfx_sim.sh: SKIP (no folder with convolution_reverb, cross_mod and speech_gen .ptfx: CE11_PTFX_DIR)"
    exit 0
fi
JOBS="$(sh "$HERE/../jobs.sh" n)"
BIN_CARD="${BIN_CARD:-${UI_SHOT_BIN_BRIDGE:-}}"
if [ -z "${BIN_CARD:-}" ]; then
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" || exit 2
    BIN_CARD="$ROOT/build/ui-shot-bridge/ui_shot"
    make -s -C "$HERE" -j"$JOBS" "${BRIDGE_ARGS[@]}" OUT="${BIN_CARD%/ui_shot}" >"$WORK/make_card.log" 2>&1 || { tail -30 "$WORK/make_card.log"; exit 2; }
fi
[ -x "$BIN_CARD" ] || { echo "ce11_ptfx_sim.sh: no ui_shot at $BIN_CARD" >&2; exit 99; }

fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }

# a primed card with the files named in $2 (name=file, default the three) copied from $PTFX
card() {
    local sd="$1"; shift
    rm -rf "$sd"; mkdir -p "$sd"
    "$BIN_CARD" "$sd" "wait 100" >/dev/null 2>&1 || return 1
    mkdir -p "$sd/Effects"
    local f; for f in "$@"; do cp "$PTFX/$f" "$sd/Effects/"; done
}
run() {
    local sd="$1" script="$2" rc
    rm -f "$sd.poke.out"
    UISHOT_POKE="$sd.poke" timeout 240 "$BIN_CARD" "$sd" "$script" >"$sd.log" 2>&1
    rc=$?
    cat "$sd.poke.out" 2>/dev/null
    return $rc
}
rowmv() { local r="$1" s out=""; while [ "$r" -gt 0 ]; do s=$(( r > 5 ? 5 : r )); out="${out}enc $s; wait 100; "; r=$(( r - s )); done; printf '%s' "$out"; }
OPEN='wait 300; sampletone 0; instr 0; tap SampleEdit; wait 800; tap F8;'
apply_row() { printf '%s %s wait 300; tap F6; wait 500; tap F8; wait 12000; tap Pattern; wait 500; poke samplestat 0' "$OPEN" "$(rowmv "$1")"; }
rows_of() { grep '^seeffects' | head -1; }
stat_of() { grep '^samplestat' | head -1; }
field()   { sed -n "s/.* $1 \([^ ]*\).*/\1/p" <<<"$2"; }
ORIG="samplestat 0 len 176400 peak 12000 sum 0 fnv a1547f2d80ecfe65"
ALL="convolution_reverb.ptfx cross_mod.ptfx speech_gen.ptfx"

# CP1
card "$WORK/sd" $ALL || { echo "no card"; exit 2; }
b="$(run "$WORK/sd" "$OPEN wait 300; poke seeffects" | rows_of)"
if [[ "$b" == *"|Osc Prep|Convolution Reverb|Sample Cross-Mod|Speech Gen]" ]]; then ok "CP1 the three CE 1.1 effects are listed after the built in rows"; else fail "CP1 rows [$b]"; fi
FIRST=$(sed -n 's/^seeffects rows \([0-9]*\) .*/\1/p' <<<"$b"); FIRST=$(( FIRST - 3 ))

# CP2 and CP3
for spec in "0:Convolution Reverb" "1:Sample Cross-Mod" "2:Speech Gen"; do
    IFS=: read -r k name <<<"$spec"
    out="$(run "$WORK/sd" "$(apply_row $(( FIRST + k )))")"; rc=$?
    s="$(stat_of <<<"$out")"
    if [ $rc -ne 0 ]; then fail "CP2 $name: ui_shot exit $rc (crash?)"
    elif [ -z "$s" ]; then fail "CP2 $name: no sample result"
    else ok "CP2 $name: select and Apply run, no crash ($s)"; fi
    if [ "$k" = 2 ]; then
        [ -n "$s" ] && [ "$s" != "$ORIG" ] && ok "CP3 Speech Gen made a new sample from its default text" || fail "CP3 Speech Gen [$s]"
    fi
done

# CP4 damaged files, written next to an intact Cross-Mod
card "$WORK/sd_bad" cross_mod.ptfx || exit 2
python3 -I - "$PTFX" "$WORK/sd_bad/Effects" <<'PY'
import sys, struct
src, dst = sys.argv[1], sys.argv[2]
d = open(src + '/convolution_reverb.ptfx', 'rb').read()
b = bytearray(d); b[0x58 + 0x1E] = ord('z'); open(dst + '/bad_type.ptfx', 'wb').write(b)            # unknown parameter type
open(dst + '/cut_code.ptfx', 'wb').write(d[:472 + 100])                                              # header whole, code cut
b = bytearray(d); struct.pack_into('<I', b, 0x3C, 0x7FFFFFF0); open(dst + '/big_scratch.ptfx', 'wb').write(b)   # scratch over the limit
open(dst + '/empty.ptfx', 'wb').write(b'')
b = bytearray(d); b[0:4] = b'JUNK'; open(dst + '/bad_magic.ptfx', 'wb').write(b)
PY
out="$(run "$WORK/sd_bad" "$OPEN wait 300; poke seeffects")"; rc=$?
b="$(rows_of <<<"$out")"
if [ $rc -eq 0 ] && [[ "$b" == *"|Osc Prep|Sample Cross-Mod]" ]]; then ok "CP4 bad type, cut code, big scratch, empty and bad magic are not listed, the intact Cross-Mod is"; else fail "CP4 rows (exit $rc) [$b]"; fi
out="$(run "$WORK/sd_bad" "$(apply_row 18)")"; rc=$?
[ $rc -eq 0 ] && [ -n "$(stat_of <<<"$out")" ] && ok "CP4 the intact Cross-Mod next to the damaged files applies, no crash" || fail "CP4 apply (exit $rc)"

# CP5: the IMX only flag (the value is read from tracker_plugin.h)
flag="$(grep -E 'PTFX_FLAG_IMX_ONLY *=' "$ROOT/core/effector/tracker_plugin.h" | head -1 | sed -E 's/.*= *(0x[0-9A-Fa-f]+|[0-9]+).*/\1/')"
if [ -n "$flag" ]; then
    card "$WORK/sd_imx" cross_mod.ptfx || exit 2
    python3 -I - "$PTFX" "$WORK/sd_imx/Effects" "$flag" <<'PY'
import sys, struct
src, dst, flag = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
b = bytearray(open(src + '/convolution_reverb.ptfx', 'rb').read()); f = struct.unpack_from('<H', b, 6)[0]
struct.pack_into('<H', b, 6, f | flag); open(dst + '/imx_only.ptfx', 'wb').write(b)
PY
    b="$(run "$WORK/sd_imx" "$OPEN wait 300; poke seeffects" | rows_of)"
    [[ "$b" == *"|Osc Prep|Sample Cross-Mod]" ]] && ok "CP5 an effect flagged IMX only is not listed on the original" || fail "CP5 rows [$b]"
else fail "CP5 PTFX_FLAG_IMX_ONLY not found in tracker_plugin.h"; fi

# CP6: the file slot of an effect starts empty. Speech Gen leaves its default text in slot 0 (get_text_param), Convolution Reverb has its IR file in
# the same slot: its value must say "Select...", not the text of the effect before (the 2.1.0 device row R2b). Fresh start and after Speech Gen.
card "$WORK/sd6" $ALL || exit 2
FILEROW=$(( FIRST + 0 )); TEXTROW=$(( FIRST + 2 ))
v1="$(run "$WORK/sd6" "$OPEN $(rowmv "$FILEROW") wait 300; tap F6; wait 500; poke sevalue 0" | sed -n 's/^sevalue 0 \[\(.*\)\]$/\1/p' | head -1)"
v2="$(run "$WORK/sd6" "$OPEN $(rowmv "$TEXTROW") wait 300; tap F6; wait 500; poke sevalue 0; tap F6; wait 500; $(rowmv $(( TEXTROW - FILEROW )) | sed 's/enc /enc -/g') wait 300; tap F6; wait 500; poke sevalue 0" | sed -n 's/^sevalue 0 \[\(.*\)\]$/\1/p' | tail -1)"
[ "$v1" = "Select..." ] && ok "CP6 Convolution Reverb IR says Select... on a fresh start" || fail "CP6 fresh start IR value [$v1]"
[ "$v2" = "Select..." ] && ok "CP6 Convolution Reverb IR says Select... after Speech Gen (not its text)" || fail "CP6 after Speech Gen IR value [$v2]"

if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
