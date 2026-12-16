#!/bin/bash
# smoke_standin_test.sh (review 2.1 round 8): the RT_STANDIN stand-in defaults of the card legs. A worker session whose /Volumes/StoreCI hangs sets RT_STANDIN=<dir>
# (card/ ptfx/) and the StoreCI-bound legs (plus_smoke, mini_smoke KIT_SYNTH and PLUG_CARD, plus_ttype_vel_sim, otedit sims, plug_guest_test, bridge_check, the run_tests
# card jobs incl. cpu_rules_guest --plg-old) must read the stand-in, never build/emu. Rows: the two helper functions, and that no leg still hard-codes the StoreCI path.
# Pure shell, nothing built. Exit 0 green.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/ui_shot/smoke_defaults.sh"
fails=0; n=0
chk() { n=$((n+1)); if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: got [$2] want [$3]"; fails=$((fails+1)); fi; }
T=$(mktemp -d "${TMPDIR:-/tmp}/smoke-standin.XXXXXX"); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/card/Plugins/Synth" "$T/ptfx"
chk "card default off the stand-in"   "$(unset RT_STANDIN; smoke_card_dir)"  "$HOME/prj/poly/build/emu/current/card"
chk "ptfx default off the stand-in"   "$(unset RT_STANDIN; smoke_ptfx_dir)"  "$HOME/prj/poly/build/release-2.0.0-int/effects"
chk "card from RT_STANDIN"            "$(RT_STANDIN=$T smoke_card_dir)"      "$T/card"
chk "ptfx from RT_STANDIN"            "$(RT_STANDIN=$T smoke_ptfx_dir)"      "$T/ptfx"
chk "RT_STANDIN without card/ falls back" "$(RT_STANDIN=$T/none smoke_card_dir)" "$HOME/prj/poly/build/emu/current/card"
# no leg may default straight onto build/emu/current/card or build/release-2.0.0-int (the call of the helper replaces it)
for f in ui_shot/plus_smoke.sh ui_shot/mini_smoke.sh ui_shot/plus_ttype_vel_sim.sh ui_shot/plus_otedit_stereo.sh ui_shot/bridge_check.sh plus_synth/plug_guest_test.sh run_tests.sh; do
  bad=$(grep -nE '(:-|=)"?\$HOME/prj/poly/build/(emu/current/card|release-2.0.0-int)' "$HERE/$f" | grep -v 'smoke_defaults' | head -1)
  chk "$f has no hard coded StoreCI default" "$bad" ""
done
# the fault_restart rows export NM for mkresc_imx.sh
for f in fault_restart/imx_run_one.sh fault_restart/run_one.sh fault_restart/wdog_run_one.sh; do
  chk "$f exports NM" "$(grep -c 'export NM=' "$HERE/$f")" "1"
done
echo "smoke_standin_test: $((n-fails)) of $n rows ok"
[ "$fails" = 0 ]
