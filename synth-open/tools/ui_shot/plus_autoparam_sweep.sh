#!/bin/bash
# plus_autoparam_sweep.sh [SIM]   (parity R2 row 1)  SIM FIGURES ONLY, no device. MODEL=mini runs it on the Tracker Mini sim (default plus)
# Every engine param destination of the Synth Automation picker, on each of the 7 stock engines of the closed library (Synth::kSynthTypes,
# switched with the synthlib engine poke), goes through the run path itself: Synth::autoDrive with +0.5 and -0.5 of the param range (what
# partauto::tick hands it for an LFO slot), then an empty Drive (the slot let go). The "synthauto 0 sweep" poke (host_poke.cpp) reads the
# lib's final value (Patch::getParamFinalValue, what the voices get) and the param value.
#   GREEN per engine: at least one destination, every destination moved (final value) or held (the value moved, the final value is held at
#   rest by a macro modifier: the stock M7 Velocity on Volume) and every one is back at its base after the empty Drive.
# Runs without --wav: no audio callback, so the poke is the only caller of autoDrive.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "plus_autoparam_sweep defaults: DEVTOOLS_DIR=${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"; exit 0; }
MODEL="${MODEL:-plus}"
A="${1:-$ROOT/build/ui-shot-$MODEL-console-bridge/ui_shot}"
if [ ! -x "$A" ] && [ -z "${1:-}" ]; then
    # no smoke build here (a fresh worktree under run_tests.sh): a sim folder of its own, as plus_otedit_stereo.sh does
    D="${DEVTOOLS_DIR:-$(smoke_devtools_dir || true)}"
    grep -q UISHOT_PLUS "$D/firmware/include/UsbTest.h" 2>/dev/null || { echo "plus_autoparam_sweep: SKIP (no devtools checkout with the UISHOT_PLUS guards, set DEVTOOLS_DIR)"; exit 0; }
    . "$HERE/bridge_env.sh"
    bridge_env "$ROOT" || { echo "plus_autoparam_sweep: no bridge environment" >&2; exit 1; }
    mkdir -p "$ROOT/build"; OUTB="$ROOT/build/ui-shot-$MODEL-console-bridge-sweep"; prod=""; [ "$MODEL" = mini ] && prod="PRODUCT=MINI"
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX $prod CONSOLE=1 "${BRIDGE_ARGS[@]}" DEVTOOLS_DIR="$D" OUT="$OUTB" >"$OUTB.make.log" 2>&1 \
        || { tail -20 "$OUTB.make.log"; echo "plus_autoparam_sweep: $MODEL sim build failed" >&2; exit 1; }
    A="$OUTB/ui_shot"
fi
[ -x "$A" ] || { echo "plus_autoparam_sweep: no $A" >&2; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_autoparam_sweep.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
"$A" "$WORK/sd" "wait 100" >/dev/null 2>&1
# engine N at T, the sweep 1 s later (a fresh patch settles its final values in that time)
t=500
for i in 0 1 2 3 4 5 6; do printf 'pat %d synthlib engine 0 %d\npat %d synthauto 0 sweep\n' "$t" "$i" "$((t + 1000))"; t=$((t + 1500)); done > "$WORK/poke"
UISHOT_POKE="$WORK/poke" timeout 300 "$A" "$WORK/sd" "wait 3000; tap Pattern; wait 12000" >"$WORK/log" 2>&1
lines="$(grep '^synthsweep' "$WORK/poke.out" 2>/dev/null)"
fails=0
n=0
while read -r _ _ _ _ dn _ mv _ hd _ bk rest; do
    n=$((n + 1))
    if [ "${dn:-0}" -gt 0 ] && [ $((mv + hd)) = "$dn" ] && [ "$bk" = "$dn" ]; then
        printf 'ok    %s engine %d: %d destinations, %d moved, %d held by a macro modifier, %d back%s\n' "$MODEL" "$((n - 1))" "$dn" "$mv" "$hd" "$bk" "${rest:+ ($rest)}"
    else
        printf 'FAIL  %s engine %d: %d destinations, %d moved, %d held, %d back: %s\n' "$MODEL" "$((n - 1))" "$dn" "$mv" "$hd" "$bk" "$rest"; fails=$((fails + 1))
    fi
done <<<"$lines"
[ "$n" = 7 ] || { echo "FAIL  $MODEL: $n sweep reads of 7"; tail -3 "$WORK/log"; fails=$((fails + 1)); }
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
