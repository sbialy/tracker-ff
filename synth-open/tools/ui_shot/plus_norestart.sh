#!/bin/bash
# plus_norestart.sh [SIM]   (parity R1 row 22 stop-gap)  SIM FIGURES ONLY, no device
# Tracker+ and the Mini have no restart path (Platform::setRestartOnPowerOff does nothing there), so the Record shortcut of the original Tracker
# (Record held in the first seconds after power on writes /.autorestart) must not write that file, nothing would ever read it back. Direct run with
# Record held at power on (UISHOT_REC_BOOT=1, the key window of the restart mode):
#   GREEN: the card has no /.autorestart afterwards (before the change the shortcut wrote it)
# Not a replay flow: the replay server holds no key at power on.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
A="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_norestart.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
[ -x "$A" ] || { echo "plus_norestart: no $A" >&2; exit 2; }
sd="$WORK/sd"; mkdir -p "$sd"
UISHOT_REC_BOOT=1 "$A" "$sd" "wait 2000" > "$WORK/log" 2>&1 || { echo "FAIL  ui_shot rc"; tail -3 "$WORK/log"; exit 1; }
if [ -e "$sd/.autorestart" ]; then echo "FAIL  /.autorestart written (the Record shortcut is live on this build)"; exit 1; fi
echo "ok    no /.autorestart after Record at power on"; echo "plus_norestart: GREEN"
