#!/usr/bin/env bash
# boot_gate_select_test.sh - the TIER=changed selection of the Renode boot gate jobs (boot_plus boot_mini boot_mk66, rules in the run_tests.sh header).
# Each case commits one synthetic change on top of this tree's HEAD in a scratch worktree (BASE = HEAD before it) and reads the planner's
# "boot gate images:" line (CHANGED_PLAN_ONLY=1, nothing runs). CHANGED_NOFALLBACK=1 keeps the per image selection visible when another rule of the file would
# fall back to the full suite. Needs no Renode and no axf. Last line: PASS or FAIL.   bash synth-open/tools/boot_gate_select_test.sh
set -u
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/bgsel.XXXXXX"); wt=$tmp/t
cleanup() { git -C "$root" worktree remove --force "$wt" > /dev/null 2>&1; rm -rf "$tmp"; }
trap cleanup EXIT
git -C "$root" worktree add -q --detach "$wt" HEAD || { echo "FAIL: no scratch worktree"; exit 1; }
base=$(git -C "$wt" rev-parse HEAD); fails=0; n=0
git_() { git -C "$wt" -c user.name=t -c user.email=t@t "$@"; }
# case "name" "expected images" "file>>text" ["file>>text"...]   (text appended, \n expanded); expected "none" = no boot job
runcase() {
  local name=$1 want=$2 spec f t got nofb=${NOFB-1}; shift 2; n=$((n+1))
  git_ reset -q --hard "$base"
  for spec in "$@"; do f=${spec%%>>*}; t=${spec#*>>}; [ -f "$wt/$f" ] || { echo "FAIL  $name: no such file $f"; fails=$((fails+1)); return; }
    printf "$t" >> "$wt/$f"; done
  git_ commit -qam "case $n" || { echo "FAIL  $name: nothing to commit"; fails=$((fails+1)); return; }
  got=$(cd "$wt" && env ORCH_JOBS=2 ORCH_JOBS_HELD=1 TIER=changed BASE=$base CHANGED_PLAN_ONLY=1 ${nofb:+CHANGED_NOFALLBACK=1} bash synth-open/tools/run_tests.sh "$wt" "$tmp/out" 2>&1 \
    | sed -n 's/^boot gate images[^:]*: *//p' | sed 's/ (a path.*//; s/ *$//')
  [ -n "$got" ] || got="(no line)"
  if [ "$got" = "$want" ]; then echo "ok    $name -> $got"; else echo "FAIL  $name: wanted '$want', got '$got'"; fails=$((fails+1)); fi
}
UI=core/interface/configEditor/configMenu.cpp
SEQ=core/source/mtSequencer.cpp
runcase "core UI edit (indented code)"            "none"           "$UI>>\n    int bootGateProbe = 0; (void)bootGateProbe;\n"
runcase "core sequencer edit (indented code)"     "none"           "$SEQ>>\n    int bootGateProbe = 0; (void)bootGateProbe;\n"
runcase "core UI comment + docs"                  "none"           "$UI>>\n// note\n" "README.md>>\nnote\n"
runcase "docs only"                               "none"           "README.md>>\nnote\n"
runcase "host tool and plugin link script"        "none"           "synth-open/plug/plug.ld>>\n/* c */\n" "synth-open/tools/run_smoke.sh>>\n# c\n"
runcase "platforms/imx source"                    "plus mini"      "platforms/imx/startup/startup_mimxrt1051.cpp>>\n// c\n"
runcase "platforms/imx shared linker script"      "plus mini"      "platforms/imx/linker/linkerScript.ld>>\n/* c */\n"
runcase "platforms/imx Mini memory map"           "mini"           "platforms/imx/linker/TrackerMini/memory.ld>>\n/* c */\n"
runcase "platforms/imx Plus memory map"           "plus"           "platforms/imx/linker/TrackerPlus/memory.ld>>\n/* c */\n"
runcase "platforms/imx makefile"                  "plus mini"      "platforms/imx/makefile>>\n# c\n"
runcase "platforms/mk66 teensy linker script"     "mk66"           "platforms/mk66/3rdparty/teensy_core/mk66fx1m0.ld>>\n/* c */\n"
runcase "platforms/mk66 usbaudio source"          "mk66"           "$(git -C "$wt" ls-files 'platforms/mk66/usbaudio/*.c*' | head -1)>>\n// c\n"
runcase "core + platforms/imx"                    "plus mini"      "$UI>>\n    int bootGateProbe = 0;\n" "platforms/imx/startup/startup_mimxrt1051.cpp>>\n// c\n"
runcase "core UI + platforms/mk66 + imx"          "plus mini mk66" "platforms/mk66/makefile>>\n# c\n" "platforms/imx/makefile>>\n# c\n"
runcase "core EXTERNAL_RAM placement"             "plus mini mk66" "$UI>>\nEXTERNAL_RAM static int gBootGateBuf[4];\n"
runcase "core __NOINIT placement"                 "plus mini mk66" "$UI>>\n    __NOINIT(BANK_DTC) static int gx;\n"
runcase "core SRAM_DTC placement (IMX memory)"    "plus mini"      "$UI>>\n    static int gx SRAM_DTC;\n"
runcase "core global object with a ctor"          "plus mini mk66" "$UI>>\nstatic Widget gBootGateWidget;\n"
runcase "core global object with args"            "plus mini mk66" "$UI>>\nWidgetList gBootGateList(4);\n"
runcase "core function local object"              "none"           "$UI>>\n    Widget w(4);\n    static Widget lw;\n"
runcase "Makefile flags"                          "plus mini mk66" "Makefile>>\nCFLAGS += -DBOOT_GATE_PROBE\n"
runcase "Makefile comment"                        "none"           "Makefile>>\n# a note about the gates\n"
runcase "config/ff_release.mk"                    "mk66"           "config/ff_release.mk>>\n# c\n"
runcase "core/makefile"                           "plus mini mk66" "core/makefile>>\n# c\n"
# without CHANGED_NOFALLBACK a shared core path falls back to the full suite: the images stay per path (core/makefile selects all, a core UI edit none)
NOFB= runcase "fallback keeps the per path images (core/makefile)"  "plus mini mk66" "core/makefile>>\n# c\n"
NOFB= runcase "fallback keeps the per path images (sequencer)"      "none"           "$SEQ>>\n    int bootGateProbe = 0;\n"
echo "$((n-fails)) of $n cases ok"
[ "$fails" -eq 0 ] && { echo "PASS"; exit 0; }
echo "FAIL"; exit 1
