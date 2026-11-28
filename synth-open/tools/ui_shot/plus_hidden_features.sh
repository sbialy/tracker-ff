#!/bin/bash
# plus_hidden_features.sh [SIM]   (parity R1 rows 23 and 24)  SIM FIGURES ONLY, no device
# Config > Features lists Developer mode and Demo start only with /.develop on the card (or while the row is on), like the original Tracker. A replay
# flow cannot show the hidden case: replay --serve writes /.develop on every sim card (plus_flows.sh *_develop.flow, *_features.flow). This is a direct run
# of the sim on a card WITHOUT /.develop, UISHOT_TRACE_PARITY=1 prints "featrows DEVL DEMOL DEVON DEMOON DEVMODE" (host_poke.cpp):
#   NODEV   no /.develop   GREEN: the last featrows line is 0 0 0 0 0 (neither row listed)
#   WITHDEV with /.develop GREEN: the last featrows line is 1 1 0 0 1 (both rows listed, off, devMode on from the card file)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
A="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_hidden_features.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$A" ] || { echo "plus_hidden_features: no $A" >&2; exit 2; }
fails=0
run() {   # run NAME WANT [develop]
    local name="$1" want="$2" sd="$WORK/sd-$1"
    rm -rf "$sd"; mkdir -p "$sd"; [ -z "${3:-}" ] || : > "$sd/.develop"
    rm -f "$WORK/poke" "$WORK/poke.out"; : > "$WORK/poke"
    UISHOT_TRACE_PARITY=1 UISHOT_POKE="$WORK/poke" "$A" "$sd" "wait 1500" > "$WORK/$name.log" 2>&1 || { echo "FAIL  $name (ui_shot rc)"; tail -3 "$WORK/$name.log"; fails=$((fails+1)); return; }
    local got; got="$(awk '/^featrows /{l=$2 " " $3 " " $4 " " $5 " " $6} END{print l}' "$WORK/poke.out")"
    [ "$got" = "$want" ] && echo "ok    $name: featrows $got" || { echo "FAIL  $name: featrows '$got', want '$want'"; fails=$((fails+1)); }
}
run nodev "0 0 0 0 0"
run withdev "1 1 0 0 1" develop
[ "$fails" = 0 ] && echo "plus_hidden_features: GREEN" || { echo "plus_hidden_features: RED ($fails)"; exit 1; }
