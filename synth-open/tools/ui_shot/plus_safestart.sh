#!/bin/bash
# plus_safestart.sh [SIM]   (parity R1 row 29)  SIM FIGURES ONLY, no device
# Safe start (Shift held in the key window of the power on) keeps the plugin synth engines of the card from loading, on Tracker+ and the Mini as on the
# original Tracker. A card project has the PLK engine (stored 18, 4 voices) on Synth 1, saved as P29S and reopened. UISHOT_TRACE_PARITY prints
# "pmiss MISSING SAFE" (host_poke.cpp): Synth 1 is a Missing part and the plugin host is in safe mode.
#   HELD  (UISHOT_SHIFT_BOOT=1)  GREEN: the last line is "pmiss 1 1" (Missing, safe)
#   FREE  (no Shift)             GREEN: the last line has SAFE 0 (the control: no safe mode, so the engine is not refused. That PLK then attaches is
#                                the replay flow plus_only_strumid.flow, a direct run has no audio callback to attach it)
# This is a direct run and not a replay flow: the replay server (devtools host/ui_shot/host_serve.cpp) has no Shift at power on, its Shift presses come
# after the plugin host's 4 s key window.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
A="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_safestart.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$A" ] || { echo "plus_safestart: no $A" >&2; exit 2; }
fails=0
run() {   # run NAME ENV...: one card, one run, the last pmiss line
    local name="$1"; shift
    local sd="$WORK/sd-$name" poke="$WORK/poke-$name"
    rm -rf "$sd"; mkdir -p "$sd"
    printf '%s\n' 'pat 500 ptype 0 18' 'pat 500 pvoices 0 4' 'pat 1000 fmsave - P29S' 'pat 6000 fmopen - P29S' > "$poke"
    env UISHOT_TRACE_PARITY=1 UISHOT_POKE="$poke" "$@" "$A" "$sd" "audio 1; wav $WORK/$name.wav; wait 12000; wav off" > "$WORK/$name.log" 2>&1 || { echo "FAIL  $name (ui_shot rc)"; tail -3 "$WORK/$name.log"; fails=$((fails+1)); return; }
    awk '/^pmiss /{l=$2 " " $3} END{print l}' "$poke.out" > "$WORK/$name.last"
    grep -q "^fmopen .*started=1" "$poke.out" || { echo "FAIL  $name (no fmopen)"; fails=$((fails+1)); return; }
}
run held UISHOT_SHIFT_BOOT=1
run free UISHOT_X=1
h="$(cat "$WORK/held.last" 2>/dev/null)"; f="$(cat "$WORK/free.last" 2>/dev/null)"
[ "$h" = "1 1" ] && echo "ok    held: pmiss $h (Missing, safe)" || { echo "FAIL  held: pmiss '$h', want '1 1'"; fails=$((fails+1)); }
[ "${f#* }" = "0" ] && echo "ok    free: pmiss $f (not safe)" || { echo "FAIL  free: pmiss '$f', want SAFE 0"; fails=$((fails+1)); }
[ "$fails" = 0 ] && echo "plus_safestart: GREEN" || { echo "plus_safestart: RED ($fails)"; exit 1; }
