#!/bin/bash
# Selection test rows of run_tests.sh TIER=changed (owners @gate @og @flow @ui, the stack walker rows and the Tracker+ only rule for plus_smoke). Plan only (CHANGED_PLAN_ONLY=1):
# every row commits one touched path on a throwaway worktree of HEAD and checks the printed selection. Nothing is built or run.
#   bash synth-open/tools/run_tests_select_test.sh        Exit 0 when every row passes, 1 otherwise (rows printed as ok / FAIL)
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/rt-select.XXXXXX"); WT=$TMP/wt
cleanup() { git -C "$ROOT" worktree remove --force "$WT" > /dev/null 2>&1; rm -rf "$TMP"; }
trap cleanup EXIT
git -C "$ROOT" worktree add -q --detach "$WT" HEAD || { echo "FAIL worktree"; exit 1; }
git -C "$WT" config user.email t@t; git -C "$WT" config user.name t
for f in run_tests.sh rt_lane.sh rt_make_lock.sh; do cp "$ROOT/synth-open/tools/$f" "$WT/synth-open/tools/$f"; done   # the script under test and what it sources, committed or not
git -C "$WT" commit -qam "script under test" 2> /dev/null; true
fails=0; n=0
# row NAME PATH WANT_REGEX [NOT_REGEX]: touch PATH (append a comment line, or create it), commit, plan; the selection must match WANT and not NOT
row() {
  local name=$1 path=$2 want=$3 not=${4:-} base sel
  n=$((n+1)); base=$(git -C "$WT" rev-parse HEAD)
  mkdir -p "$WT/$(dirname "$path")"; printf '# select-test\n' >> "$WT/$path"
  git -C "$WT" add -A; git -C "$WT" commit -qm "row $name"
  rm -rf "$TMP/out"
  ( cd "$WT" && CHANGED_PLAN_ONLY=1 TIER=changed BASE=$base TOOLCHAIN=${TOOLCHAIN:-} RT_JOBS_WANT=1 bash synth-open/tools/run_tests.sh "$WT" "$TMP/out" > "$TMP/plan.log" 2>&1 )
  sel=$TMP/out/logs/selection.txt; [ -f "$sel" ] || sel=$(find "$TMP/out" -name selection.txt | head -1)
  local why=""
  [ -n "$sel" ] && [ -f "$sel" ] || why="no selection.txt (see $TMP/plan.log)"
  [ -n "$why" ] || grep -Eq -- "$want" "$sel" || why="missing /$want/"
  [ -n "$why" ] || [ -z "$not" ] || ! grep -Eq -- "$not" "$sel" || why="unexpected /$not/"
  if [ -z "$why" ]; then echo "ok    $name ($path)"; else echo "FAIL  $name ($path): $why"; [ -n "$sel" ] && sed 's/^/        /' "$sel" | head -12; cp -f "$TMP/plan.log" "${TMPDIR:-/tmp}/rt-select-last.log"; fails=$((fails+1)); fi
}
NOFB='FALLBACK to the FULL'
# rowline NAME PATH LINE WANT [NOT]: append LINE (a changed code line, not a comment) to PATH, commit, plan
rowline() { local name=$1 path=$2 line=$3; shift 3; n=$((n+1)); local base sel why=""; base=$(git -C "$WT" rev-parse HEAD)
  printf '%s\n' "$line" >> "$WT/$path"; git -C "$WT" add -A; git -C "$WT" commit -qm "row $name"; rm -rf "$TMP/out"
  ( cd "$WT" && CHANGED_PLAN_ONLY=1 TIER=changed BASE=$base TOOLCHAIN=${TOOLCHAIN:-} RT_JOBS_WANT=1 bash synth-open/tools/run_tests.sh "$WT" "$TMP/out" > "$TMP/plan.log" 2>&1 )
  sel=$(find "$TMP/out" -name selection.txt | head -1); [ -n "$sel" ] || why="no selection.txt (see $TMP/plan.log)"
  [ -n "$why" ] || grep -Eq -- "$1" "$sel" || why="missing /$1/"
  [ -n "$why" ] || [ -z "${2:-}" ] || ! grep -Eq -- "$2" "$sel" || why="unexpected /$2/"
  if [ -z "$why" ]; then echo "ok    $name ($path)"; else echo "FAIL  $name ($path): $why"; [ -n "$sel" ] && sed 's/^/        /' "$sel" | head -12; fails=$((fails+1)); fi; }
row gate-script        synth-open/tools/native_gate.sh         'NO JOB RUNS synth-open/tools/native_gate'  "$NOFB"
row gate-boot          synth-open/tools/boot_gate_select_test.sh        'NO JOB RUNS synth-open/tools/boot_gate_select'      "$NOFB"
row gate-fault         synth-open/tools/fault_restart/run_one.sh        'NO JOB RUNS synth-open/tools/fault_restart'         "$NOFB"
row gate-stack         synth-open/tools/stack/stack_depth.py            'NO JOB RUNS synth-open/tools/stack/stack_depth'     "$NOFB"
row tuning-degree      core/libs/NewDisplay/trackerControl.h            'tuning_degree_label_sim <-'                         "$NOFB"
row og-mk66            platforms/mk66/source/BatteryImpl.cpp            'NO JOB RUNS platforms/mk66/source/BatteryImpl.cpp: MK66' "$NOFB|plus_smoke <-|mini_smoke <-"
row flow-file          synth-open/tools/ui_shot/flows/mini_only_4fx.flow 'NO JOB RUNS .*mini_only_4fx.flow'                     "$NOFB"
row ui-default         core/interface/core/interfaceFxDescZData.h       'fx34_ui_sim <- UI default owner'              "$NOFB|plus_smoke <-"
row ui-default-screens core/interface/core/interfaceFxDescZData.h       'screens_play_sim <- '                                "$NOFB|plus_smoke <-"   # the broad screens_play_sim line selects it beside the @ui default owner
row ui-default-mini    core/interface/core/interfaceFxDescZData.h       'mini_smoke <- core/ or IMX'                         "$NOFB|plus_smoke <-"
row plus-not-selected  core/interface/core/interfaceFxDescZData.h       'plus_smoke not selected: no Tracker\+-only path'
row plus-ifdef         core/interface/core/interfacePopups.cpp          'plus_smoke <- Tracker\+-only code changed'          "$NOFB"
row imx-platform       platforms/imx/source/RadioImpl.cpp               'plus_smoke <- Tracker\+-only code changed' "$NOFB"   # no host sim compiles platforms/imx, make plus and make mini do (the container gate): the platform sources are owned (covers @img), the IMX smoke jobs run, no full suite fallback
row plus-harness       synth-open/tools/ui_shot/host_poke.cpp           'plus_smoke <- '   # the harness selects every ui_shot sim, plus_smoke among them
row plus-sim-script    synth-open/tools/ui_shot/plus_smoke.sh           'plus_smoke <-'                                      "$NOFB"
row smoke-host-test    synth-open/tools/host_smoke_test.cpp             'host_smoke_test.cpp -> .*smoke'                     "$NOFB|NO JOB RUNS"   # the smoke set owns it (covers @smoke)
row select-test-self   synth-open/tools/run_tests_select_test.sh        'run_tests_select_test.sh -> run_tests_select_test' "$NOFB|NO JOB RUNS"   # its own unit job
row wdog-header        core/include/ff_wdog.h                           'parts_sim <- core/include/ff_wdog.h'                 "$NOFB"
row wdog-owners        core/include/ff_wdog.h                           'tsp_sim <- core/include/ff_wdog.h'                   "$NOFB"
row wdog-og            core/include/ff_wdog.h                           'NO JOB RUNS core/include/ff_wdog.h: MK66'            "$NOFB"
row seam-header        core/include/ff_host_seam.h                      'isr_share_sim <- core/include/ff_host_seam.h'        "$NOFB"
row seam-race          core/include/ff_host_seam.h                      'midi_isr_race_sim <- core/include/ff_host_seam.h'    "$NOFB"
row parts-sim-script   synth-open/tools/ui_shot/parts_sim.sh            'parts_sim <- '                                       "$NOFB|NO JOB RUNS"
row psyn-guest         core/synth/psyn/psyn_plugin.h                       'psyn_guest_test <- '                                 "$NOFB"
rowline ucc-line       synth-open/tools/run_tests.sh 'ucc select_test_dummy -std=c++20 -O1 synth-open/tools/select_test_dummy.cpp' 'run_tests.sh'  'FALLBACK to the FULL'
row shared-core-stays  core/AudioEngine/mtAudioEngine.cpp               'FALLBACK to the FULL'
echo "run_tests_select_test: $((n-fails)) of $n rows ok"
[ "$fails" = 0 ]
