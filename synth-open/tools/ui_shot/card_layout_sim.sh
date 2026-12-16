#!/bin/bash
# card_layout_sim.sh: boot the real UI code (ui_shot, host only, no device) on five staged SD cards and read back which card folders the
# firmware's own scans used (CardLayout.h, ref plan build/poly-ce11-layout-plan-210/REPORT.md round R1):
#   old    the old FF root layout (/Themes /Fonts /Effects /Envelopes /Patches)
#   ce     a CE 1.1 prepared card: the sd-card/System tree of the tag v1.1.1 plus a .ptfx and an envelope wav
#   dot    the same tree under /.system
#   mixed  /System with only Themes, everything else in the old root
#   empty  a card with no folders at all
# Per card: "poke cardlayout" (themes, fonts, effects the scans list, an FNV of the envelope bank the boot read) and "synthlib save|load"
# (the patch folder as the Synth screen uses it). The write checks list the staged card afterwards (the patch file lands where it should and
# nothing is created under /System).
#   synth-open/tools/ui_shot/card_layout_sim.sh [UI_SHOT_BIN]      default build/ui-shot/ui_shot (OG), the Plus flavour: pass its binary
# Exit 0 when every check passes.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
[ -x "$BIN" ] || { echo "card_layout_sim: no binary $BIN (make -C synth-open/tools/ui_shot)" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/card_layout_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
CE_TAG="${CE_TAG:-v1.1.1}"
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
expect() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "expected: $2
      got:      $3"; fi; }
has() { case "$3" in *"$2"*) pass "$1" ;; *) fail "$1" "wanted [$2] in: $3" ;; esac; }
hasnot() { case "$3" in *"$2"*) fail "$1" "did not want [$2] in: $3" ;; *) pass "$1" ;; esac; }

# fixtures: the CE tree, one wav, one ptfx
CE="$WORK/ce_tree"; mkdir -p "$CE"
git -C "$ROOT" archive "$CE_TAG" sd-card/System 2>/dev/null | tar -x -C "$CE" || { echo "card_layout_sim: git archive $CE_TAG failed" >&2; exit 2; }
CE="$CE/sd-card/System"
python3 -I - "$WORK" <<'PY'
import struct, sys, math
w = sys.argv[1]
n = 600
data = b''.join(struct.pack('<h', int(12000 * math.sin(2 * math.pi * i / 100))) for i in range(n))
hdr = b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 1, 44100, 88200, 2, 16) + b'data' + struct.pack('<I', len(data))
open(w + '/env.wav', 'wb').write(hdr + data)
def ptfx(name):
    h = bytearray(472)
    struct.pack_into('<IHH', h, 0, 0x58465450, 1, 0)
    h[8:8 + len(name)] = name.encode()
    struct.pack_into('<I', h, 0x40, 472)
    return bytes(h)
open(w + '/a.ptfx', 'wb').write(ptfx('Layout A'))
PY

card() {   # card KIND DIR
    local kind="$1" sd="$2"
    rm -rf "$sd"; mkdir -p "$sd"
    case "$kind" in
        old)
            mkdir -p "$sd/Themes" "$sd/Fonts" "$sd/Effects" "$sd/Envelopes" "$sd/Patches"
            cp "$CE/Themes/Amiga.json" "$sd/Themes/OldTheme.json"; cp "$CE/Fonts/New.ptfont" "$sd/Fonts/OldFont.ptfont"
            cp "$WORK/a.ptfx" "$sd/Effects/old_a.ptfx"; cp "$WORK/env.wav" "$sd/Envelopes/001.wav" ;;
        ce|dot)
            local root=/System; [ "$kind" = dot ] && root=/.system
            mkdir -p "$sd$root"; cp -R "$CE/." "$sd$root/"
            cp "$WORK/a.ptfx" "$sd$root/Effects/${kind}_a.ptfx"; cp "$WORK/env.wav" "$sd$root/Envelopes/001.wav" ;;
        mixed)
            mkdir -p "$sd/System/Themes" "$sd/Fonts" "$sd/Effects" "$sd/Envelopes"
            cp "$CE/Themes/Crimson.json" "$sd/System/Themes/MixTheme.json"; cp "$CE/Fonts/New.ptfont" "$sd/Fonts/MixFont.ptfont"
            cp "$WORK/a.ptfx" "$sd/Effects/mix_a.ptfx"; cp "$WORK/env.wav" "$sd/Envelopes/001.wav" ;;
        empty) ;;
    esac
}
run() {   # run SD "script"  -> $WORK/poke.out
    local sd="$1" script="$2"
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" timeout 240 "$BIN" "$sd" "$script" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; fails=$((fails+1)); }
    [ -f "$WORK/poke.out" ] || : >"$WORK/poke.out"
}
field() { grep '^cardlayout' "$WORK/poke.out" | head -1 | sed -n "s/.* $1 \[\{0,1\}\([^]]*\).*/\1/p"; }
SAVE='wait 200; poke cardlayout; poke synthlib save 0 LayoutPatch; wait 100; poke synthlib load 0 LayoutPatch'
patches_of() { (cd "$1" && find . -iname 'LayoutPatch*' 2>/dev/null | sort | tr '\n' ' '); }
envfnv_empty=""

for kind in empty old ce dot mixed; do
    sd="$WORK/card_$kind"; card "$kind" "$sd"
    run "$sd" "$SAVE"
    line="$(grep '^cardlayout' "$WORK/poke.out" | head -1)"
    root="$(echo "$line" | sed -n 's/^cardlayout root \([^ ]*\) .*/\1/p')"
    themes="$(echo "$line" | sed -n 's/.* themes \[\([^]]*\)\].*/\1/p')"
    fonts="$(echo "$line" | sed -n 's/.* fonts \[\([^]]*\)\].*/\1/p')"
    fx="$(echo "$line" | sed -n 's/.* effects \[\([^]]*\)\].*/\1/p')"
    env="$(echo "$line" | sed -n 's/.* env \([0-9a-f]*\).*/\1/p')"
    saved="$(grep '^synthlib save' "$WORK/poke.out" | head -1)"; loaded="$(grep '^synthlib load' "$WORK/poke.out" | head -1)"
    pl="$(patches_of "$sd")"
    echo "-- $kind: root=$root themes=[$themes] fonts=[$fonts] fx=[$fx] env=$env patches=[$pl]"
    [ -n "$line" ] || { fail "$kind: the cardlayout poke answered" "no line: $(cat "$WORK/out.txt" "$WORK/err.txt" | tail -3)"; continue; }
    has "$kind: patch saved rc=1" "rc=1" "$saved"; has "$kind: patch loaded rc=1" "rc=1" "$loaded"
    case "$kind" in
        empty)
            expect "empty: no system root" "-" "$root"
            expect "empty: no custom theme" "" "$themes"; expect "empty: no .ptfx" "" "$fx"
            envfnv_empty="$env"
            has "empty: patch in the old /Patches" "./Patches/" "$pl"
            [ ! -e "$sd/System" ] && [ ! -e "$sd/.system" ] && pass "empty: /System and /.system not created" || fail "empty: /System or /.system created" "$(ls -a "$sd")" ;;
        old)
            expect "old: no system root" "-" "$root"
            has "old: theme from /Themes" "OldTheme" "$themes"; has "old: font from /Fonts" "OldFont" "$fonts"
            has "old: effect from /Effects" "old_a.ptfx" "$fx"
            [ -n "$envfnv_empty" ] && [ "$env" != "$envfnv_empty" ] && pass "old: envelope bank read from /Envelopes" || fail "old: envelope bank unchanged" "$env"
            has "old: patch in /Patches" "./Patches/" "$pl"
            [ ! -e "$sd/System" ] && [ ! -e "$sd/.system" ] && pass "old: /System and /.system not created" || fail "old: /System or /.system created" "$(ls -a "$sd")" ;;
        ce|dot)
            want=/System; [ "$kind" = dot ] && want=/.system
            expect "$kind: system root" "$want" "$root"
            has "$kind: CE theme listed" "Amiga" "$themes"; has "$kind: CE font listed" "New" "$fonts"
            has "$kind: effect from the system root" "${kind}_a.ptfx" "$fx"
            [ -n "$envfnv_empty" ] && [ "$env" != "$envfnv_empty" ] && pass "$kind: envelope bank read from the system root" || fail "$kind: envelope bank unchanged" "$env"
            has "$kind: patch in <root>/Synths/Patches" ".${want}/Synths/Patches/" "$pl"
            [ ! -e "$sd/Patches" ] && [ ! -e "$sd/Themes" ] && pass "$kind: no old folders created" || fail "$kind: old folders created" "$(ls -a "$sd")" ;;
        mixed)
            expect "mixed: system root" "/System" "$root"
            has "mixed: theme from /System/Themes" "MixTheme" "$themes"; has "mixed: font from the old /Fonts" "MixFont" "$fonts"
            has "mixed: effect from the old /Effects" "mix_a.ptfx" "$fx"
            [ -n "$envfnv_empty" ] && [ "$env" != "$envfnv_empty" ] && pass "mixed: envelope bank read from the old /Envelopes" || fail "mixed: envelope bank unchanged" "$env"
            has "mixed: patch under /System/Synths/Patches (root exists, no old /Patches)" "./System/Synths/Patches/" "$pl" ;;
    esac
done

# the old card with a patch already in /Patches/<ENGINE> keeps using it after a CE system folder appears with no Synths/Patches yet
sd="$WORK/card_oldpatch"; card old "$sd"; mkdir -p "$sd/System"
run "$sd" "$SAVE"
pl="$(patches_of "$sd")"
has "System without Synths/Patches: old /Patches still used" "./Patches/" "$pl"

echo "card_layout_sim: $checks checks, $fails failing ($BIN)"
[ "$fails" -eq 0 ] && { echo "RESULT: GREEN"; exit 0; } || { echo "RESULT: RED ($fails failing)"; exit 1; }
