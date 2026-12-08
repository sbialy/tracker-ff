#!/bin/bash
# plus_auto_xcompat.sh [SIM]   (parity R2 row 2)  SIM FIGURES ONLY, no device. MODEL=mini runs it on the Tracker Mini sim (default plus)
# The Synth Automation slots of a library patch between the Tracker+ / Mini and the original Tracker, through the original Tracker's own patch
# codec (synth-open/open_patchio.cpp, built here as auto_xcompat_test):
#   X1  the sim sets slot 1 of Synth 1 (WTFM) to an LFO on the engine param Shape 1 (amount 70) and slot 2 to an Envelope on M2 (amount -40)
#       and saves the patch XA (synthlib save): the library writes Patches/WTFM/XA.patch and the slots go into its field 64. The original
#       Tracker's codec reads both slots back field for field and its re-encode gives the same bytes
#   X2  that codec writes XB from XA with slot 1 Off and slot 3 an LFO on Cutoff (amount 35), as the original Tracker saves it. The sim loads
#       XB (synthlib load): slot 1 Off, slot 2 the M2 envelope, slot 3 the LFO on Cutoff resolved to its param of the stock WTFM
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "plus_auto_xcompat defaults: DEVTOOLS_DIR=${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"; exit 0; }
MODEL="${MODEL:-plus}"
A="${1:-$ROOT/build/ui-shot-$MODEL-console-bridge/ui_shot}"
if [ ! -x "$A" ] && [ -z "${1:-}" ]; then
    # no smoke build here (a fresh worktree under run_tests.sh): a sim folder of its own, as plus_otedit_stereo.sh does
    D="${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"
    grep -q UISHOT_PLUS "$D/firmware/include/UsbTest.h" 2>/dev/null || { echo "plus_auto_xcompat: SKIP (no devtools checkout with the UISHOT_PLUS guards, set DEVTOOLS_DIR)"; exit 0; }
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" || { echo "plus_auto_xcompat: no bridge environment" >&2; exit 1; }
    mkdir -p "$ROOT/build"; OUTB="$ROOT/build/ui-shot-$MODEL-console-bridge-xcompat"; prod=""; [ "$MODEL" = mini ] && prod="PRODUCT=MINI"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX $prod CONSOLE=1 "${BRIDGE_ARGS[@]}" DEVTOOLS_DIR="$D" OUT="$OUTB" >"$OUTB.make.log" 2>&1 \
        || { tail -20 "$OUTB.make.log"; echo "plus_auto_xcompat: $MODEL sim build failed" >&2; exit 1; }
    A="$OUTB/ui_shot"
fi
[ -x "$A" ] || { echo "plus_auto_xcompat: no $A" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_auto_xcompat.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
OG="$WORK/auto_xcompat_test"
c++ -std=c++20 -O1 -I "$ROOT/synth-open" -I "$ROOT/synth-open/ot" -I "$ROOT/synth/include" -I "$ROOT/core/synth" -I "$ROOT/util/include" \
    "$ROOT/synth-open/tools/auto_xcompat_test.cpp" "$ROOT/synth-open/open_patchio.cpp" -o "$OG" 2>"$WORK/cc.log" || { cat "$WORK/cc.log"; echo "plus_auto_xcompat: codec build failed" >&2; exit 2; }
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
expect() { if [ "$2" = "$3" ]; then ok "$1"; else fail "$1"; printf '      expected: %s\n      got:      %s\n' "$2" "$3"; fi; }
SD="$WORK/sd"
"$A" "$SD" "wait 100" >/dev/null 2>&1
sim() { rm -f "$WORK/poke.out"; printf '%s\n' "$@" > "$WORK/poke"; UISHOT_POKE="$WORK/poke" timeout 120 "$A" "$SD" "wait 3000; tap Pattern; wait 2000" >"$WORK/log" 2>&1; }

sim 'pat 500 synthauto 0 set 0 1 0 4 Shape_1 2 6 70' 'pat 600 synthauto 0 set 1 2 1 1 - 1 6 -40 60 20 300 400' 'pat 800 synthlib save 0 XA'
XA="$SD/Patches/WTFM/XA.patch"
[ -s "$XA" ] || fail "X1 $MODEL: the library wrote no Patches/WTFM/XA.patch"
expect "X1 $MODEL: the original Tracker's codec reads the two slots the sim saved and writes the same bytes again" \
    "slot 0 type 1 kind 0 index 4 nth 0 amount 70 name Shape_1|slot 1 type 2 kind 1 index 1 nth 0 amount -40 name -|resave same" \
    "$("$OG" dec "$XA" | sed 's/ bytes [0-9]*$//' | paste -sd'|' -)"

"$OG" set "$XA" "$WORK/xb.tmp" 2 1 0 16 Cutoff 35 && "$OG" off "$WORK/xb.tmp" "$SD/Patches/WTFM/XB.patch" 0 || fail "X2 $MODEL: the codec did not write XB"
sim 'pat 800 synthlib load 0 XB' 'pat 1200 synthauto 0'
got="$(grep '^synthauto part 0 ' "$WORK/poke.out" | tail -1 | awk '{print $4}')"
expect "X2 $MODEL: the sim loads the slots the original Tracker's codec wrote (slot 1 Off, slot 2 the M2 envelope, slot 3 the LFO on Cutoff)" \
    "0|2:1:1:1|1:0:16:16:0:Cutoff" "$(sed 's/^slots_//' <<<"$got" | awk -F, '{split($1,a,":"); split($2,b,":"); print a[1] "|" b[1] ":" b[2] ":" b[3] ":" b[4] "|" $3}')"
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
