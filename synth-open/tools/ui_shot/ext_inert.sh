#!/usr/bin/env bash
# ext_inert.sh UI_PLAIN UI_EXT OUTDIR [MODULE.plg]
# The runtime extension hooks (EXTHOOKS=1 build) leave the UI as it is when no module runs: the same screens as a plain ui_shot,
# without develop mode, in develop mode with no module, with a module the image refuses (the host image id is 0, so any real module
# is "another image", and the host slot is not the address the module was linked for, which the loader checks first), and with the crash marker of a last boot (skipped, marker removed). The status line of each develop boot is
# checked too. Exit 0 when every case passes.
# A features build (Config > Features, restartmode prints " cfg ") has one more row on the Config screen: its config.png is
# compared with goldens/features/ext-config{,-develop}.png instead of the plain build (UPDATE=1 writes them).
set -uo pipefail
# the unlimited host heap: the develop mode Config shows "free heap", and the goldens below were recorded with the host stub (40000 B). The
# device heap model (the default of the original's sim since 10862559) reads a build dependent number there
export UISHOT_HEAP=host
P=$1; X=$2; O=$3; MOD=${4:-}; mkdir -p "$O"; rc=0
G=$(cd "$(dirname "$0")" && pwd)/goldens/features
rm -rf "$O/probe"; FEAT=0; "$X" "$O/probe" "restartmode" 2>&1 | grep -q " cfg " && FEAT=1
# Capture is on by default on every card and image of the 2.0.0 release (Config > Features, no /.develop gate), so the hooks flavour boots with it
# on: button 3 reads "Capture" where a plain ui_shot (no feature table, Capture off) reads "Fill". The hooks runs switch it off with the sim command
# so the screens compare the hooks and nothing else (the Capture feature itself is covered by features.sh and capture_sim.sh)
SCRIPT='wait 500;shot S/pattern.png;tap Config;wait 800;shot S/config.png;tap Master;wait 800;shot S/master.png;tap Pattern;wait 500;pad 2;wait 1000;shot S/pad.png'
run() {  # name binary develop(0|1) module(0|1) marker(0|1)
  local d=$O/$1; rm -rf "$d"; mkdir -p "$d/sd" "$d/shots"
  [ "$3" = 1 ] && : > "$d/sd/.develop"
  if [ "$4" = 1 ] || [ "$5" = 1 ]; then mkdir -p "$d/sd/Plugins/Ext"; fi
  [ "$4" = 1 ] && cp "$MOD" "$d/sd/Plugins/Ext/module.plg"
  [ "$5" = 1 ] && echo ext > "$d/sd/Plugins/Ext/.loading"
  local script=${SCRIPT//S\//$d/shots/}; [ "$2" = "$X" ] && script="capture 0;$script"
  timeout 300 "$2" "$d/sd" "$script" > "$d/log.txt" 2>&1; echo "exit $?" >> "$d/log.txt"
}
same() {  # case reference
  local bad=0 ref
  for f in pattern config master pad; do
    ref=$O/$2/shots/$f.png
    if [ $FEAT = 1 ] && [ $f = config ]; then
      ref=$G/ext-config$([ "$2" = ref-develop ] && echo -develop).png
      [ "${UPDATE:-}" = 1 ] && cp "$O/$1/shots/$f.png" "$ref"
    fi
    cmp -s "$O/$1/shots/$f.png" "$ref" || { bad=1; echo "    $f.png differs from $ref"; }
  done
  grep -q "exit 0" "$O/$1/log.txt" || { bad=1; echo "    ui_shot did not exit 0: $(tail -2 "$O/$1/log.txt" | tr '\n' ' ')"; }
  return $bad
}
verdict() {  # name ok(0|1) text
  if [ "$2" = 0 ]; then echo "PASS $1: $3"; else echo "FAIL $1: $3"; rc=1; fi
}
status() { cat "$O/$1/sd/Plugins/Ext/status.txt" 2>/dev/null | tr -d '\n'; }

run ref-plain   "$P" 0 0 0
run ref-develop "$P" 1 0 0
run off         "$X" 0 0 0
run none        "$X" 1 0 0
same off ref-plain;   verdict off $? "no develop mode: screens identical to plain ui_shot, no status file ($( [ -e "$O/off/sd/Plugins/Ext/status.txt" ] && echo present || echo absent))"
same none ref-develop; verdict none $? "develop mode, no module: screens identical to plain develop mode (no Ext folder, nothing written)"
if [ -n "$MOD" ]; then
  run refused "$X" 1 1 0
  same refused ref-develop; r=$?; s=$(status refused); case $s in "refused: linked for another address"*|"refused: built for another firmware image"*) ;; *) r=1;; esac
  verdict refused $r "develop mode, module of another image: same screens, status \"$s\""
  [ -e "$O/refused/sd/Plugins/Ext/.loading" ] && verdict refused-marker 1 "marker left on the card" || verdict refused-marker 0 "no crash marker left"
  run crashed "$X" 1 1 1
  same crashed ref-develop; r=$?; s=$(status crashed); case $s in "skipped: the module crashed the last boot"*) ;; *) r=1;; esac
  [ -e "$O/crashed/sd/Plugins/Ext/.loading" ] && r=1
  # the boot that skips writes the crash report (ext_loader.h crashReport): the host slot tail holds no fault record
  grep -q "^fault record: none" "$O/crashed/sd/Plugins/Ext/crash.txt" 2>/dev/null || r=1
  [ -e "$O/refused/sd/Plugins/Ext/crash.txt" ] && r=1
  verdict crashed $r "marker of a crashed boot: module skipped, marker removed, crash.txt written, same screens, status \"$s\""
fi
echo "RESULT: $([ $rc = 0 ] && echo GREEN || echo RED)"
exit $rc
