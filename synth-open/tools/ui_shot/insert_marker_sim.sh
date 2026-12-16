#!/bin/bash
# insert_marker_sim.sh
#
# The crash marker of the staggered insert start (/Plugins/.loading, plug_host.cpp apply) on the real UI and plugin host code of this tree
# (ui_shot, the PLUG_HOST configuration) on the Mac. Host only: no device, every scenario has its own SD card folder and the virtual clock.
# On the unit a console `reboot` a few seconds after a project load with Tape and BBD inserts came back in plugin safe mode "BBD crashed":
# the marker stays on the card until 3 s of clean running after the LAST start, and a clean reboot did not remove it.
#   1  clean reboot (the console's reboot, Platform::resetMCU) while the second insert started: the marker is gone, the next boot is NOT safe
#   2  the same start ends without a clean reboot (a crash, a power cut): the marker stays and the next boot enters safe mode naming it
#   3  the project load with the inserts ran its course (marker removed after 3 s), a reboot later is clean as before
# A run of ui_shot is one power cycle: the SD folder is the card, a second run on it is the next boot. The poke output (host_poke.cpp) names
# the safe state and the reason, /Plugins/host.txt carries it too.
# Ends with "RESULT: GREEN (n checks)" (exit 0) or "RESULT: RED (n failing of m)" (exit 1). Variables: PLG_DIR (folder with the Master .plg
# files bbd.plg and tape.plg, default build/poly-merge-oscscan-env-21/plugdir of the main tree), UI_SHOT_BIN.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
MASTER="${PLG_DIR:-$HOME/prj/poly/build/poly-merge-oscscan-env-21/plugdir}"
[ -f "$MASTER/bbd.plg" ] && [ -f "$MASTER/tape.plg" ] || { echo "insert_marker_sim.sh: set PLG_DIR to a folder with bbd.plg and tape.plg" >&2; exit 2; }
[ -x "$BIN" ] || { echo "insert_marker_sim.sh: build $BIN first (make -C synth-open/tools/ui_shot OUT=build/ui-shot)" >&2; exit 2; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/insert_marker_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
# the uids the plugin index lists (host.txt "plugin NAME uid X"), read in stage after the priming run
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
stage() {
    local sd="$1"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    cp "$MASTER/bbd.plg" "$MASTER/tape.plg" "$sd/Plugins/Master/"
    "$BIN" "$sd" "wait 100" >/dev/null 2>&1 || { echo "priming run failed"; exit 2; }   # a first power up writes the Workspace project
    local tape bbd
    tape="$(sed -n 's/^plugin Tape uid \([0-9a-f]*\) .*/\1/p' "$sd/Plugins/host.txt" | head -1)"
    bbd="$(sed -n 's/^plugin BBD uid \([0-9a-f]*\) .*/\1/p' "$sd/Plugins/host.txt" | head -1)"
    [ -n "$tape" ] && [ -n "$bbd" ] || { echo "no Tape or BBD in the plugin index"; exit 2; }
    printf 'tffplug 1\nformat 2\nmixer 10\nslot 1 %s 00010000 Tape\nslot 2 %s 00010000 BBD\n' "$tape" "$bbd" >"$sd/Workspace/plugins.txt"
}
boot() {   # boot SD SCRIPT: one power cycle, the host.txt of its end is kept in $WORK/host.txt
    UISHOT_NO_SETTLE=1 "$BIN" "$1" "$2" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; fails=$((fails+1)); }
    cp "$1/Plugins/host.txt" "$WORK/host.txt" 2>/dev/null || : >"$WORK/host.txt"
}
safe() { sed -n 's/.*safe \([01]\) \(.*\), nvm commands.*/\1 \2/p' "$WORK/host.txt" | head -1; }
marker() { [ -e "$1/Plugins/.loading" ] && echo set || echo none; }
check() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "expected: $2
      got:      $3"; fi; }

# Power on (the script clock starts about 3 s into the power cycle): inserts start at 5,000 and 5,250 ms of the cycle, the marker goes 3,000 ms after the last
echo "### scenario 1: clean reboot while the inserts of the project start"
sd="$WORK/s1"; stage "$sd"
boot "$sd" "wait 4000; reboot"
check "1 the reboot command ran" "1" "$(grep -c 'reboot requested' "$WORK/out.txt")"
check "1 the clean reboot removed the marker" "none" "$(marker "$sd")"
boot "$sd" "wait 300"
check "1 the next boot is not safe" "0 " "$(safe)"

echo "### scenario 2: the same start without a clean reboot (crash)"
sd="$WORK/s2"; stage "$sd"
boot "$sd" "wait 4000"
check "2 the marker stays (nothing cleaned it)" "set" "$(marker "$sd")"
boot "$sd" "wait 300"
check "2 the next boot is safe and names the insert" "1 Safe mode: BBD crashed" "$(safe)"

echo "### scenario 3: a reboot after the start finished clean"
sd="$WORK/s3"; stage "$sd"
boot "$sd" "wait 7500; reboot"
check "3 the marker went after 3 s of clean running" "none" "$(marker "$sd")"
boot "$sd" "wait 300"
check "3 the next boot is not safe" "0 " "$(safe)"

if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
