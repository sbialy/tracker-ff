#!/bin/bash
# engine_alias_sim.sh MODEL [SIM]   (engine id alias PR-4, design ~/prj/poly/build/poly-engine-id-design-1211/DESIGN.md)  SIM FIGURES ONLY, no device
# A .patch with a foreign engine id loads as the right engine of this unit, on the real UI code and the real oxide.plg, dtype.plg and phz.plg:
#   MODEL og    the original Tracker sim with the MK66 plugin bank (ui-shot-bridge, the real plugins under Unicorn)
#   MODEL plus  the Tracker+ sim, the stock stack over the closed libPolySynth in the plus_synth guest (ui-shot-plus-console-bridge)
#   MODEL mini  the same on the Mini sim (ui-shot-mini-console-bridge)
# Every patch here is SYNTHETIC: the sim saves its own default patch of each engine (so the bytes are ours) and this script rewrites field 1 of that
# copy. No upstream preset or wav is read, written or kept (DO NOT SHIP).
#   A1  `08 64` OXIDE patch in Patches/OXIDE/ (the tracker-ce factory id) loads, rc 1, the engine's values equal the saved ones, the file is unchanged
#   A2  the same patch saved again is an FF file: `08 91 01`, the same parameters as the patch the sim saved first
#   A3  `08 82 01` OT3 D-Type patch in Patches/DTYPE/ loads as D-Type (not PHZ), values equal, file unchanged, and its next save is `08 a2 01`
#   A4  a PHZ patch (`08 82 01` too) in Patches/PHZ/ still loads as PHZ, file unchanged
#   A5  a patch saved by 2.0 / 2.1 (the sim's own OXIDE and D-Type saves) loads unchanged, file unchanged
#   A6  `08 64` in Patches/FAT/ (another engine's folder) and `08 82 01` D-Type bytes in Patches/OXIDE/ stay refused (rc 0): no alias for a wrong folder
#   A7  an OXIDE-sized patch with 12 parameters and `08 64` in Patches/OXIDE/ still loads (the folder names the engine, the count gate is for files without one)
# Output: ok / FAIL lines, last line "engine_alias_sim: GREEN" or "RED (n failing)". Exit 0 green, 1 red, 2 no sim, SKIP (exit 0) without the plugins.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
MODEL="${1:-og}"
. "$HERE/smoke_defaults.sh"
KIT_SYNTH="${KIT_SYNTH:-$(smoke_card_dir)/Plugins/Synth}"
for e in oxide dtype phz; do
    [ -s "$KIT_SYNTH/$e.plg" ] || { echo "engine_alias_sim: SKIP (no $e.plg in KIT_SYNTH $KIT_SYNTH)"; exit 0; }
done
case "$MODEL" in
    og)   BIN="${2:-$ROOT/build/ui-shot-bridge/ui_shot}"; PLUS=0 ;;
    plus) BIN="${2:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"; PLUS=1 ;;
    mini) BIN="${2:-$ROOT/build/ui-shot-mini-console-bridge/ui_shot}"; PLUS=1 ;;
    *) echo "engine_alias_sim: MODEL og, plus or mini" >&2; exit 2 ;;
esac
if [ "$MODEL" = og ] && [ ! -x "$BIN" ] && [ -z "${2:-}" ]; then   # the og bridge flavour is built by the first sim that needs it (run_tests make lock)
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" >/dev/null 2>&1 || { echo "engine_alias_sim: SKIP (no bridge environment)"; exit 0; }
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" "${BRIDGE_ARGS[@]}" OUT="$ROOT/build/ui-shot-bridge" > "$ROOT/build/ui-shot-bridge.make.log" 2>&1 \
        || { tail -30 "$ROOT/build/ui-shot-bridge.make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "engine_alias_sim: no $BIN (build the sim first)" >&2; exit 2; }
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
if [ "$PLUS" = 1 ]; then
    HARN="${HARNESS:-$(dirname "$BIN")/plus-synth/harness.elf}"
    [ -s "$HARN" ] || { echo "engine_alias_sim: no guest harness $HARN (set HARNESS)" >&2; exit 2; }
    export UISHOT_PLUS_SYNTH="$HARN"
else
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" >/dev/null 2>&1 || { echo "engine_alias_sim: SKIP (no bridge environment)"; exit 0; }
    export BRIDGE=1 UNICORN_DIR BRIDGE_AXF
fi
WORK="$(mktemp -d "${TMPDIR:-/tmp}/engine_alias_sim.XXXXXX")"
[ "${KEEP:-0}" = 1 ] && echo "work $WORK" || trap 'rm -rf "$WORK"' EXIT
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
expect() { if [ "$2" = "$3" ]; then ok "$1"; else fail "$1"; printf '      expected: %s\n      got:      %s\n' "$2" "$3"; fi; }

card() {   # card DIR: the three plugins
    rm -rf "$1"; mkdir -p "$1/Plugins/Synth"
    for e in oxide dtype phz; do cp "$KIT_SYNTH/$e.plg" "$KIT_SYNTH/$e.plgi" "$1/Plugins/Synth/" 2>/dev/null; done
}
sim() {   # sim NAME CARD SCRIPT: poke answers in $WORK/NAME.poke.out
    rm -f "$WORK/$1.poke" "$WORK/$1.poke.out"
    (cd "$WORK" && UISHOT_POKE="$WORK/$1.poke" ASAN_OPTIONS=detect_leaks=0 timeout 600 "$BIN" "$2" "wait 800; instr 64; tap Params; wait 1500; $3" >"$WORK/$1.log" 2>&1) \
        || { echo "      ($1: ui_shot exited, log tail:)"; tail -3 "$WORK/$1.log"; }
    touch "$WORK/$1.poke.out"
}
vals() { grep '^patchvals' "$WORK/$1.poke.out" | sed -n "${2:-1}p" | sed 's/.* v //'; }   # the Nth patchvals answer of a run
rcof() { grep "^synthlib load part 0 $2 rc=" "$WORK/$1.poke.out" | tail -1 | sed 's/.*rc=//'; }
head3() { xxd -l 3 -p "$1" 2>/dev/null; }
sha() { shasum -a 256 "$1" 2>/dev/null | cut -c1-16; }
PYH="$WORK/h.py"
cat > "$PYH" <<'PY'
import sys
# h.py f6 FILE - -: sha of the parameters;  h.py head SRC DST HEXHEAD: DST = HEXHEAD + SRC without its own `08 <varint>` head;  h.py thin SRC DST N: keep N field 6 entries (drop the rest)
def var(d, i):
    n = s = 0
    while True:
        b = d[i]; i += 1; n |= (b & 0x7f) << s; s += 7
        if b < 0x80: return n, i
def split(d):
    i = 0
    tag, i = var(d, 0); assert tag == 8
    _, i = var(d, i)
    return d[i:]
cmd, src, dst, arg = sys.argv[1:5]
d = open(src, 'rb').read()
if cmd == 'f6':   # the parameters: every top level field 6 entry, as bytes (a save may add a wave pin, field 101, that the first save did not have)
    body, out, i = split(d), b'', 0
    while i < len(body):
        s = i; tag, i = var(body, i); wt = tag & 7
        if wt == 0: _, i = var(body, i)
        elif wt == 2: ln, i = var(body, i); i += ln
        elif wt == 5: i += 4
        elif wt == 1: i += 8
        if tag >> 3 == 6: out += body[s:i]
    import hashlib; print(hashlib.sha256(out).hexdigest()[:16]); sys.exit(0)
body = split(d)
if cmd == 'head':
    open(dst, 'wb').write(bytes.fromhex(arg) + body)
elif cmd == 'thin':
    keep, out, i = int(arg), b'', 0
    while i < len(body):
        s = i; tag, i = var(body, i); wt = tag & 7
        if wt == 0: _, i = var(body, i)
        elif wt == 2: ln, i = var(body, i); i += ln
        elif wt == 5: i += 4
        elif wt == 1: i += 8
        if tag >> 3 == 6:
            if keep == 0: continue
            keep -= 1
        out += body[s:i]
    open(dst, 'wb').write(d[:len(d) - len(body)] + out)
PY

# the engines, as the Model list names them (og and plus alike)
OX=OXIDE; DT=DTYPE; PZ=PHZ
SET='poke synthparam 0 Cutoff 1500'

# G: the sim saves its own default patch of each engine, with one value changed (so a load that does nothing cannot pass), and prints the values
G="$WORK/g"; card "$G"
sim g "$G" "pickmodel $OX; wait 800; $SET; poke synthlib save 0 SRCO; poke patchvals 0; pickmodel $DT; wait 800; $SET; poke synthlib save 0 SRCD; poke patchvals 0; pickmodel $PZ; wait 800; $SET; poke synthlib save 0 SRCP; poke patchvals 0"
VO="$(vals g 1)"; VD="$(vals g 2)"; VP="$(vals g 3)"
SRCO="$G/Patches/OXIDE/SRCO.patch"; SRCD="$G/Patches/$DT/SRCD.patch"; SRCP="$G/Patches/$PZ/SRCP.patch"
[ -s "$SRCO" ] && [ -s "$SRCD" ] && [ -s "$SRCP" ] || { echo "engine_alias_sim: the sim saved no patch ($SRCO $SRCD $SRCP)"; ls -R "$G/Patches" 2>&1 | head; exit 2; }
expect "G the sim's own saves carry our ids (OXIDE 08 91 01, D-Type 08 a2 01, PHZ 08 82 01)" "089101 08a201 088201" "$(head3 "$SRCO") $(head3 "$SRCD") $(head3 "$SRCP")"

# A1 the factory id 0x64
C="$WORK/a1"; card "$C"; mkdir -p "$C/Patches/OXIDE"
python3 -I "$PYH" head "$SRCO" "$C/Patches/OXIDE/F64.patch" 0864
S1="$(sha "$C/Patches/OXIDE/F64.patch")"
sim a1 "$C" "pickmodel $OX; wait 800; poke synthlib load 0 F64; poke patchvals 0; poke synthlib save 0 RESAVE"
expect "A1 08 64 in Patches/OXIDE loads (rc 1)" "1" "$(rcof a1 F64)"
expect "A1 ... the engine holds the values the patch was saved with" "$VO" "$(vals a1 1)"
expect "A1 ... the file on the card is unchanged" "$S1" "$(sha "$C/Patches/OXIDE/F64.patch")"
expect "A2 the patch saved after it is an FF file, 08 91 01" "089101" "$(head3 "$C/Patches/OXIDE/RESAVE.patch")"
expect "A2 ... with the same parameters as the patch the sim saved first" "$(python3 -I "$PYH" f6 "$SRCO" - -)" "$(python3 -I "$PYH" f6 "$C/Patches/OXIDE/RESAVE.patch" - -)"

# A3 OT3 D-Type 0x82 in the D-Type folder (the closed lib and the open store both file it under Patches/<name>/)
C="$WORK/a3"; card "$C"; mkdir -p "$C/Patches/$DT"
python3 -I "$PYH" head "$SRCD" "$C/Patches/$DT/OT3.patch" 088201
S3="$(sha "$C/Patches/$DT/OT3.patch")"
sim a3 "$C" "pickmodel $DT; wait 800; poke synthlib load 0 OT3; poke patchvals 0; poke synthlib save 0 RESAVE"
expect "A3 08 82 01 in Patches/$DT loads as D-Type (rc 1)" "1" "$(rcof a3 OT3)"
expect "A3 ... with D-Type's values, not PHZ's" "$VD" "$(vals a3 1)"
expect "A3 ... the file on the card is unchanged" "$S3" "$(sha "$C/Patches/$DT/OT3.patch")"
expect "A3 ... its next save is 08 a2 01" "08a201" "$(head3 "$C/Patches/$DT/RESAVE.patch")"

# A4 PHZ keeps 0x82
C="$WORK/a4"; card "$C"; mkdir -p "$C/Patches/$PZ"; cp "$SRCP" "$C/Patches/$PZ/P1.patch"
S4="$(sha "$C/Patches/$PZ/P1.patch")"
sim a4 "$C" "pickmodel $PZ; wait 800; poke synthlib load 0 P1; poke patchvals 0"
expect "A4 a PHZ patch (08 82 01) in Patches/$PZ loads as PHZ (rc 1)" "1" "$(rcof a4 P1)"
expect "A4 ... with its values" "$VP" "$(vals a4 1)"
expect "A4 ... file unchanged" "$S4" "$(sha "$C/Patches/$PZ/P1.patch")"

# A5 files saved by 2.0 / 2.1 (the sim's own saves): load unchanged
C="$WORK/a5"; card "$C"; mkdir -p "$C/Patches/OXIDE" "$C/Patches/$DT"; cp "$SRCO" "$C/Patches/OXIDE/"; cp "$SRCD" "$C/Patches/$DT/"
S5="$(sha "$C/Patches/OXIDE/SRCO.patch") $(sha "$C/Patches/$DT/SRCD.patch")"
sim a5 "$C" "pickmodel $OX; wait 800; poke synthlib load 0 SRCO; poke patchvals 0; pickmodel $DT; wait 800; poke synthlib load 0 SRCD; poke patchvals 0"
expect "A5 a 2.1 saved OXIDE patch loads (rc 1) with its values" "1 $VO" "$(rcof a5 SRCO) $(vals a5 1)"
expect "A5 a 2.1 saved D-Type patch loads (rc 1) with its values" "1 $VD" "$(rcof a5 SRCD) $(vals a5 2)"
expect "A5 both files unchanged" "$S5" "$(sha "$C/Patches/OXIDE/SRCO.patch") $(sha "$C/Patches/$DT/SRCD.patch")"

# A6 no alias for a wrong folder
C="$WORK/a6"; card "$C"; mkdir -p "$C/Patches/FAT" "$C/Patches/OXIDE"
python3 -I "$PYH" head "$SRCO" "$C/Patches/FAT/F64.patch" 0864
python3 -I "$PYH" head "$SRCD" "$C/Patches/OXIDE/OT3.patch" 088201
sim a6 "$C" "poke synthlib engine 0 1; wait 500; poke synthlib load 0 F64; pickmodel $OX; wait 800; poke synthlib load 0 OT3"
expect "A6 08 64 in Patches/FAT is refused (rc 0)" "0" "$(rcof a6 F64)"
expect "A6 08 82 01 D-Type bytes in Patches/OXIDE are refused (rc 0)" "0" "$(rcof a6 OT3)"

# A7 the folder names the engine: 12 parameters, 08 64 in Patches/OXIDE
C="$WORK/a7"; card "$C"; mkdir -p "$C/Patches/OXIDE"
python3 -I "$PYH" thin "$SRCO" "$WORK/thin.patch" 12 && python3 -I "$PYH" head "$WORK/thin.patch" "$C/Patches/OXIDE/T12.patch" 0864
sim a7 "$C" "pickmodel $OX; wait 800; poke synthlib load 0 T12"
expect "A7 a 12 parameter 08 64 patch in Patches/OXIDE loads (rc 1)" "1" "$(rcof a7 T12)"

if [ "$fails" = 0 ]; then echo "engine_alias_sim: GREEN ($MODEL)"; exit 0; fi
echo "engine_alias_sim: RED ($fails failing, $MODEL)"; exit 1
