#!/usr/bin/env bash
# The host test suite of a tracker-ff tree (Mac or Linux, nothing here touches a device or builds a firmware image):
#   - run_smoke.sh in 5 variants (the five built-in engines, TRIM=1, PLUGENG=1: a run time plugin engine stand-in)
#   - plug/build_plugs.sh: the two worked examples of docs/plugin_sdk.md, built and run in the emulator
#   - the plugin host unit tests (plug_*_test.cpp, sat_softknee_test.cpp, seq_tick_test.cpp, kern_*_test.cpp), the index and logo tests against the pinned modules
# Ends with one verdict line: "RESULT: GREEN" (exit 0) or "RESULT: RED (...)" (exit 1). Logs in OUTDIR/logs.
#
# Tiers: TIER=unit (unit tests only), TIER=sim (unit + sims), TIER=all (default, everything but the mutation jobs, see MUT), TIER=rc (= all with
# MUT=1, the release candidate kit), TIER=changed (merge rounds, below).
# Mutation jobs (capture_sim_mut_*, *_mutant, they run a sim against a deliberately broken build and need it RED) are 69 % of the full suite's job-seconds.
# Every tier skips them and prints "mutation jobs skipped: N (set MUT=1 or TIER=rc)", MUT=1 or TIER=rc runs them (TIER=changed MUT=1 the ones whose
# covered code or sim changed, and the plain TIER=changed line lists how many of the skipped ones cover a changed path). Which tier a brief uses: a feature or fix round TIER=changed, a merge round TIER=changed with BASE = the INT tip before the
# merge, a release candidate kit TIER=rc once, a plain full check TIER=all. Only a full run (all, rc) writes timings.tsv, unit, sim and changed write
# timings.<tier>.tsv and keep timings.tsv.
#
# TIER=changed (merge rounds): `TIER=changed BASE=<rev> synth-open/tools/run_tests.sh` runs the unit tier, a fixed smoke set (one smoke variant and
# the jobs of SMOKE_JOBS below: boot, project save and load, audio render, sequencer playback) and only the sim jobs that cover a path of
# `git diff BASE HEAD`. Every job lists what it covers right above it (`covers 'jobname-glob' 'path-glob'...`, plus the script paths in its own command),
# the selection and the reason of each line (path -> job) is printed first and written to OUTDIR/logs/selection.txt. It falls back to the FULL suite
# (TIER=all without the mutation jobs, and says why) when a changed path is shared core with no precise owner (core/AudioEngine, core/libs/Audio,
# core/include except ff_hooks.h, ff_wdog.h and ff_host_seam.h (those two have covers lines and an @og owner), the sequencer core, linker scripts, makefiles and flag files,
# a Makefile diff that touches flags, run_tests.sh outside its job, covers and ucc lines: the unit tier compiles and runs every ucc line anyway) or when a path matches no job and is not docs. A change to the ui_shot harness (ui_shot_main.cpp, host_*, the ui_shot
# Makefile and bridge_env.sh) selects every ui_shot sim job except the mutation jobs. core/include/ff_hooks.h selects the jobs that own the headers the
# changed hooks name (an #include or a namespace::), else the same all ui_shot sims. A ui_shot script that no job runs (UNRUN_SCRIPTS) selects the smoke
# set and prints "NO JOB RUNS <path>". When core/ or an IMX sim input changes, mini_smoke (the Mini sim, step 11 is imx_check.sh, the real compiler's
# -Werror=extra pass) runs too, on the host like the RC kit runs them. plus_smoke (the Tracker+ sim) runs only when the diff touches Tracker+-only code
# (plus_only_path: Plus build and linker files, the Plus sim tools, files with TRACKER_MINI ifdefs), TIER=all and TIER=rc always run it. Owners for paths
# no sim runs: @gate (native_gate*, boot_gate*, fault_restart), @og (platforms/mk66, only make original-release compiles it), @flow (ui_shot
# .flow files) print "NO JOB RUNS" and keep the unit tier and smoke set, @ui is the default owner of a core/interface file no covers line names
# (UI_DEFAULT_JOBS). A docs-only diff (*.md, docs/, ref/, README,
# CHANGELOG) runs the unit tier only. Plugin and engine paths add build_plugs and every smoke variant. The command a merge brief uses, in the merge
# worktree after the merge commit (BASE = the INT tip before the merge):
#   TIER=changed BASE=<int-tip-before-merge> TOOLCHAIN=$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi- bash synth-open/tools/run_tests.sh
# Fail safe: a sim job that no covers line names has no owner entry. It runs in every TIER=changed (a new job never falls out of the selection silently)
# and the selection prints "unowned jobs (no covers entry, they run): N of M sim jobs: <names>", the target is 0 (add the covers line with the job).
# Per job timeout: every job is killed after max(5 x its seconds in the last full run, the floor) (3600 s without history), logged "### HANG", run once more.
# The floor is 300 s x the load factor at the job's start: max(1, 1 min load average / cores), at most 6 (so 300 s on a quiet box, 1800 s from load 6 x cores up).
# A job that is only slow on a crowded box is then not killed, a real hang still is. JOB_TIMEOUT_LOAD=0 keeps the floor fixed, JOB_TIMEOUT_LOAD_CAP is the 6.
# A retry that passes ends the run "RESULT: FLAKY" (exit 2, not GREEN), a second hang is RED and frees its width slot. JOB_TIMEOUT=<s> or 0 (off),
# JOB_TIMEOUT_MULT, JOB_TIMEOUT_MIN and JOB_TIMEOUT_NOHIST change the limits. synth-open/tools/run_tests_timeout_test.sh tests the mechanism.
# GATE LEDGER (rt_ledger.sh, USER DECISION 2026-12-06): a run that ends RESULT: GREEN on a work tree equal to HEAD appends one line to RT_CACHE/gate-ledger.tsv,
# keyed by `git rev-parse HEAD^{tree}` and the lock key (tier, BASE tree, job count, boot gate PASS and SKIP counts, toolchain, date). A merge round whose tree
# is already there at the same or a wider tier may cite the line instead of running the suite again: `synth-open/tools/gate_ledger.sh check TIER [BASE]` answers
# (exit 0 HIT with the line to cite, exit 1 MISS = run the suite). Fail closed on both sides: no line for a FLAKY or RED run, a changed or untracked file, an
# unpinned PLUGDIR, NO_BUILD_PLUGS, CHANGED_NOFALLBACK, skipped CHIP variants or a script from another tree, and no hit on any doubt. This script never reads
# the ledger, a run is always a real run. The line before the verdict says "gate ledger: GREEN line written" or "gate ledger: no line (why)".
# BOOT GATE (Renode, poly-devtools tools/renode-gate, jobs boot_plus boot_mini boot_mk66, tier "boot", synth-open/tools/boot_gate_job.sh): the linked axf of an
# image run from reset with the SDRAM unmapped, FAIL on any SDRAM access before the app initialised it (the beta 1 Mini flash hang class, 14-21 s per image
# quiet, 36-52 s under load). Which tier runs it (USER DECISION 2026-12-01: merge and fix rounds run only the related tests, the full suite before a release):
#   TIER=unit, TIER=sim   never (fast loops)
#   TIER=changed          only the images a changed path can break (boot_images below), 0 jobs for a pure UI or sequencer edit. A fallback to the full suite
#                         (the sim jobs) keeps the same per image selection, it does not widen it to all three
#   TIER=all, TIER=rc     all three (the full suite is the pre release run). TIER=rc also REQUIRES them: a missing Renode, devtools checkout or axf is BLOCKED (RED)
#                         there, in every other tier it is a loud SKIP (banner before the RESULT line, never RED, never counted as a pass)
#   AXF_DIR=<native_gate.sh -o dir>/<sha7>  (env) hands the IMX axf of a native gate run to boot_plus and boot_mini, so a run on an INT tree (no axf of its own) checks
#                         them instead of SKIP (AXF_PLUS / AXF_MINI / AXF_MK66 name single files, see boot_gate_job.sh)
# Selection rules, per changed path (boot_images, in the order they are tried, docs and */test/* never select):
#   platforms/imx/**            plus mini (platforms/imx/**/TrackerPlus/* or *-PLUS*: plus only, TrackerMini: mini only)
#   platforms/mk66/**           mk66 (linker scripts, teensy_core startup and usb included)
#   core/makefile synth-open/engines.mk, Makefile with a flags/sources/includes diff (the FB regex below)   plus mini mk66 (every image is built with them)
#   config/ff_release.mk        mk66 (the release flavour of the original Tracker, FF_RELEASE_ARGS)
#   other *.ld *.lds, *startup*, *ResetISR*, *crt0*   plus mini mk66, except the plugin and host tool link scripts (synth-open/plug, synth-open/modit, synth-open/tools)
#   a source (.c .cpp .h .hpp .inc .S) of core/ synth/ synth-open/ (not synth-open/tools, synth-open/plug/, engines/ = host tools and plugin modules, not image
#     code) whose DIFF LINES (added or removed, not the whole file: EXTERNAL_RAM alone is in 100+ UI files) carry
#       a section or placement attribute: EXTERNAL_RAM __NOINIT __SECTION __BSS __DATA DMAMEM .noinit section( init_priority init_array constructor  -> plus mini mk66
#       an IMX only memory: SRAM_DTC SRAM_OC SRAM_L SRAM_ITC OCRAM DTCM ITCM                                                                          -> plus mini
#       a global object with a constructor (a column 0 line "[static] Type name(...);" "Type name{...};" "Type name = ...;" with a capitalised type)  -> plus mini mk66
#     Over selection (a column 0 function declaration returning a class looks like a global object) costs 15 s, a miss costs a flash that hangs: the rule errs wide.
# Everything else (core UI, sequencer, effector, FileManager, synth, tests, tools, docs) selects no image. The selection prints "boot gate images: ..." and each
# selected job with the first path that asked for it. synth-open/tools/boot_gate_select_test.sh proves the rules on BASE pairs.
# CHANGED_NOFALLBACK=1 runs the would-be selection of a fallback anyway and CHANGED_PLAN_ONLY=1 stops after the selection: both are for
# measuring and checking only, never in a merge brief.
#
#   synth-open/tools/run_tests.sh [WORKTREE [OUTDIR]]
#     WORKTREE  the tree to test, default the one this script is in
#     OUTDIR    logs, the example plugins and the fetched modules, default WORKTREE/build/tests (git-ignored)
#   Environment:
#     TOOLCHAIN       Arm GNU prefix (.../bin/arm-none-eabi-) for build_plugs.sh. Default: WORKTREE/agt/12.3.rel1/bin/arm-none-eabi-, else arm-none-eabi-gcc
#                     on PATH, else agt/12.3.rel1 of the main checkout or of ~/prj/poly (a worktree has no agt/)
#     PY              a python3 with unicorn, capstone and numpy (the emulators). Default: the pinned ~/prj/poly/build/pyenv/bin/python,
#                     made once by `sh synth-open/tools/pyenv.sh` (a missing one stops the run at once). An explicit PY wins
#     PLUGDIR         the shipped plugins (.plg, .plgi) for the index and logo tests. Default: the pinned modules of
#                     engines/external.lock.json in OUTDIR/modules, taken from the shared cache (RT_CACHE/modules/<lock key>, every file
#                     sha256 checked), else from the local module builds (external.py fetch --from-local), else from the release assets.
#                     A PLUGDIR given here is checked against the lock before any job starts and a difference is RED at once
#                     (rt_modules.sh). PLUGDIR_UNPINNED=1: go on with a folder that differs (a rebuilt, not yet pinned module), never
#                     with TIER=rc
#     NO_BUILD_PLUGS  set: skip build_plugs.sh (run_host_tests.sh)
#     CHIP_PLUGIN_SRC engine_chip.cpp of tracker-engines-os (CHIP is chip.plg): adds run_smoke.sh variants that link that engine and the
#                     Polyend voice natively into the smoke harness (not ui_shot) and list CHIP as a plugin engine at stored 6 (the engine
#                     tests of CHIP, all-engine loops with it). Default: the file at the pinned tag of the engines-os set (external.py
#                     source). Without a checkout of that repository the CHIP variants are skipped and the run says so
#     UNICORN_DIR BRIDGE_AXF  the emulator bridge build of ui_shot (ui_shot/bridge_env.sh): the sims that run plugin bytes (septfx_sim,
#                     fx34_compat_sim) build it. Default: the pinned Unicorn wheel unpacked into build/unicorn and this tree's release axf
#                     (make original-release, run here with TOOLCHAIN when the axf is missing)
#     ENG CARD        the bridge_check leg: a poly-engines checkout (default ~/prj/poly-engines) and the pinned emu card (default
#                     ~/prj/poly/build/emu/current/card). Without either the leg prints SKIP and the reason and passes
#     EXT_MODULE      "module.plg IMAGE_CRC RUN_ADDRESS": ext_loader_test also loads that extension module (pack_ext.py output)
#     SMOKE_ARCH      run_smoke.sh architecture, default arm64 here (native on Apple silicon). x86_64 runs under Rosetta
#     RT_CACHE        the shared content keyed caches (see below), default build/test-cache of the main checkout, off = none
#     RT_JOBS_WANT    the most job tokens the run takes, default 6 (see "Width W" below). JOBS: the sim jobs at a time, default W
#     RT_LANES        0 = no per job lanes (rt_lane.sh): the run holds W job tokens for its whole length as before. Lanes are off by
#                     themselves when the caller holds a heavy-slot ticket (HEAVY_SLOT_CORES set) or there is no heavy-slot with a lane class.
#                     RT_SMOKE_CORES (2), RT_PLUGS_CORES (2), RT_MAKE_CORES (4): the lane cores of a smoke variant, build_plugs, a make.
#                     RT_BASE_CORES (default W): the run's base, one ticket of class RT_BASE_CLASS (suite-short) held for the whole run (the prefix
#                     runs on it, then its cores are the job slots), RT_LANE_EXTRA (2): extra 1 core yield lanes a run takes by a no-wait try
#                     while every slot is busy. RT_BASE_CORES=0: no base, every job queues its own lane.
#                     The lane code is the newest of this tree's and the local INT tips' rt_lane.sh (rt_lane_pull, RT_LANE_PULL=0 = this tree's)
#     RT_STANDIN      <dir> with card/ (Plugins/Synth/*.plg) and ptfx/ (ot_*.ptfx): internal stand-ins for the StoreCI card legs (bridge_check, plug_guest_test, cpu_rules_guest, plus/mini_smoke
#                     KIT_SYNTH and PLUG_CARD, plus_ttype_vel_sim, the otedit sims), see ui_shot/smoke_defaults.sh. CARD, KIT_SYNTH, PLUG_CARD and PTFX_DIR still win
#     UNIT_JOBS       parallel unit test compiles, default W. CCACHE: the compiler cache of those compiles (empty = off)
set -uo pipefail
t_start=${EPOCHREALTIME:-$(date +%s)}   # the total and setup legs of timings.tsv start here
HERE=$(cd "$(dirname "$0")" && pwd)
wt=$(cd "${1:-$HERE/../..}" && pwd) || { echo "no worktree ${1:-}"; echo "RESULT: RED (no worktree)"; exit 1; }
. "$HERE/rt_modules.sh"     # the pinned module set: PLUGDIR check against the lock, shared cache, see rt_modules.sh
. "$HERE/rt_ledger.sh"      # the gate ledger: one line per GREEN run keyed by the tree, see rt_ledger.sh
. "$HERE/rt_make_lock.sh"   # the lock holder writes its pid, a waiter reaps the lock of a dead one (a HANG kill leaves it behind), see rt_make_lock.sh
. "$HERE/rt_lane.sh"        # per job cores from the heavy-slot pool (lanes), see rt_lane.sh
out=${2:-$wt/build/tests}
mkdir -p "$out" && out=$(cd "$out" && pwd)
cd "$wt" || exit 1
[ -f synth-open/tools/run_smoke.sh ] || { echo "$wt is not a tracker-ff tree"; echo "RESULT: RED (not a tree)"; exit 1; }
# the gate ledger: the tree sha when the work tree equals HEAD now, before the run builds anything (empty = no ledger line at the end), and the reasons
# a GREEN run of this call would not be the plain pinned run (LEDGER_WHY, each one keeps the line out)
LEDGER_START=$(rt_ledger_tree "$wt"); LEDGER_WHY=
ledger_no() { LEDGER_WHY=${LEDGER_WHY:+$LEDGER_WHY, }$1; }
[ "$HERE" = "$wt/synth-open/tools" ] || ledger_no "the script is not the one of the tree under test"
[ -z "${NO_BUILD_PLUGS:-}" ] || ledger_no "NO_BUILD_PLUGS"
[ -z "${CHANGED_NOFALLBACK:-}" ] || ledger_no "CHANGED_NOFALLBACK"
[ -z "${CHIP_PLUGIN_SRC:-}" ] || ledger_no "CHIP_PLUGIN_SRC from the caller"

if [ -z "${TOOLCHAIN:-}" ]; then
  if [ -x "$wt/agt/12.3.rel1/bin/arm-none-eabi-gcc" ]; then TOOLCHAIN=$wt/agt/12.3.rel1/bin/arm-none-eabi-
  elif command -v arm-none-eabi-gcc > /dev/null; then TOOLCHAIN=$(dirname "$(command -v arm-none-eabi-gcc)")/arm-none-eabi-
  else
    # a worktree has no agt/: the toolchain sits in the main checkout (the parent of the shared .git dir), then in ~/prj/poly
    gcd=$(git -C "$wt" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)
    for d in "${gcd:+$(dirname "$gcd")}" "$HOME/prj/poly"; do
      [ -n "$d" ] && [ -x "$d/agt/12.3.rel1/bin/arm-none-eabi-gcc" ] && { TOOLCHAIN=$d/agt/12.3.rel1/bin/arm-none-eabi-; break; }
    done
  fi
fi
export TOOLCHAIN=${TOOLCHAIN:-}
if [ -z "${CHIP_PLUGIN_SRC:-}" ]; then
  if python3 -I engines/external.py source engines-os "$out/src" engine_chip.cpp chip_voice.cpp chip_share.h > "$out/chip_src.log" 2>&1; then CHIP_PLUGIN_SRC=$out/src/engine_chip.cpp
  else echo "CHIP plugin source: not available, the CHIP smoke variants are skipped ($(tail -1 "$out/chip_src.log"))"; ledger_no "no CHIP source, the CHIP smoke variants were skipped"; fi
fi
export CHIP_PLUGIN_SRC=${CHIP_PLUGIN_SRC:-}
PY=${PY:-$(sh "$HERE/pyenv.sh" python)} || { echo "RESULT: RED (no python)"; exit 1; }
export PY
export SMOKE_ARCH=${SMOKE_ARCH:-arm64}
# RT_CACHE: the content keyed caches the worktrees of one checkout share (default build/test-cache of the main checkout): the engines_para_check
# pass (engines_para_check.sh), the release axf of the bridge build (ui_shot/bridge_env.sh), the old firmware hosts of fx34_compat_sim, the ui_shot runs of capture_sim.sh (capture-runs/, keyed by binary, mutated script and card
# folder: the 26 mutant jobs read the base run's runs and compute only the rows their mutation changes, CAP_RUN_CACHE=0 turns that one off). off = none
RT_CACHE_DIR=${RT_CACHE:-$(cd "$(git rev-parse --git-common-dir)/.." && pwd)/build/test-cache}; export RT_CACHE=$RT_CACHE_DIR
[ "$RT_CACHE_DIR" = off ] && RT_CACHE_DIR=$out/cache-off
echo "tree $wt ($(git rev-parse --short HEAD 2>/dev/null || echo '?'))"
echo "out $out"
echo "toolchain ${TOOLCHAIN:-none} ($( [ -n "$TOOLCHAIN" ] && "${TOOLCHAIN}gcc" -dumpversion 2>/dev/null))"
echo "python $PY"
echo "shared cache $RT_CACHE"

L=$out/logs
T=$(mktemp -d "${TMPDIR:-/tmp}/tff_tests.XXXXXX")
trap 'rm -rf "$T"' EXIT
# BSD sed first: flow_sim (and flow_plus_sim, flow_mini_sim, which run it) expects the macOS sed result of s/ \+/ /g (BSD leaves a run of spaces alone, GNU collapses it,
# the expected grid text holds the double spaces). tables_sim is portable since it uses sed -i.bak. Every Claude
# Code Bash call has GNU sed first on PATH. A dir holding only `sed -> /usr/bin/sed` goes at the front (never /usr/bin itself: bash 3.2 would
# win and break declare -A). Only on macOS, where /usr/bin/sed is the BSD one.
if [ "$(uname -s)" = Darwin ] && [ -x /usr/bin/sed ]; then mkdir -p "$T/bsdsed" && ln -s /usr/bin/sed "$T/bsdsed/sed" && export PATH="$T/bsdsed:$PATH"; fi
mkdir -p "$T/lanes"; RT_LANE_DIR=$T/lanes
# the lane code of the newest INT tip (same API), so a run from an older branch or worktree gets the current lanes with no rebase
declare -F rt_lane_pull > /dev/null && rt_lane_pull "$wt" "$T"
lane_init
# Timings: every leg's wall seconds go to $L/timings.tsv, longest first (seconds, name, kind, start, end, 1 min load average at the start).
# Each job log also has a "### start" and an "### end" line. With JOBS > 1 the sim jobs start longest first by the last run's timings.tsv
# (TIMINGS=file names another one, sims it does not list start first in the listed order), without one in the listed order.
prev_tsv=${TIMINGS:-$L/timings.tsv}; [ -f "$prev_tsv" ] && cp "$prev_tsv" "$T/prev_timings.tsv"
TIER=${TIER:-all}; PLUGDIR_SET=${PLUGDIR:+1}
TIER_ASKED=$TIER   # the gate ledger names the tier the caller asked for (rc and a changed run that falls back rewrite TIER below)
MUT=${MUT:-0}; RC_RUN=0
[ "$TIER" = rc ] && { TIER=all; MUT=1; RC_RUN=1; }   # TIER=rc: the release candidate kit run = TIER=all MUT=1 (every mutation job too)
case "$TIER" in unit|sim|all) ;; changed) git rev-parse --verify -q "${BASE:-}^{commit}" > /dev/null || { echo "TIER=changed needs BASE=<rev>"; echo "RESULT: RED (no BASE)"; exit 1; };;
  *) echo "TIER=$TIER: unit, sim, changed, all or rc"; echo "RESULT: RED (bad TIER)"; exit 1;; esac
# A PLUGDIR from the caller is compared with the lock here, before anything is built: a stale or half filled folder used to cost a whole
# queued run (late RED plug jobs, or GREEN on bytes the lock does not pin). A folder that matches seeds the shared cache.
RT_MOD_CACHE=$RT_CACHE_DIR; [ "$RT_CACHE" = off ] && RT_MOD_CACHE=
if [ -n "${PLUGDIR:-}" ]; then
  [ -d "$PLUGDIR" ] || { echo "PLUGDIR $PLUGDIR is not a folder. Unset PLUGDIR to take the pinned set from the shared cache"; echo "RESULT: RED (no PLUGDIR folder)"; exit 1; }
  if pc=$(rt_modules_check engines/external.py "$PLUGDIR" 2>&1); then
    echo "PLUGDIR $PLUGDIR: $(echo "$pc" | tail -1)"; rt_modules_seed engines/external.py "$RT_MOD_CACHE" engines/external.lock.json "$PLUGDIR"
  elif [ "${PLUGDIR_UNPINNED:-}" = 1 ] && [ "$RC_RUN" != 1 ]; then
    echo "PLUGDIR $PLUGDIR DIFFERS FROM THE LOCK in $(echo "$pc" | grep -c 'FAILED') files, PLUGDIR_UNPINNED=1: the run goes on with unpinned modules"; echo "$pc" | head -5
    ledger_no "unpinned modules (PLUGDIR_UNPINNED=1)"
  else
    echo "$pc" | head -12
    echo "PLUGDIR $PLUGDIR does not match engines/external.lock.json. Unset PLUGDIR to take the pinned set from the shared cache, or set PLUGDIR_UNPINNED=1 for a rebuilt module (not with TIER=rc)"
    echo "RESULT: RED (PLUGDIR differs from the lock)"; exit 1
  fi
fi
# only a full run (all, rc) replaces timings.tsv, every partial tier keeps it (the full run's longest first order) and writes timings.<tier>.tsv
[ "$TIER" != all ] && [ -f "$L/timings.tsv" ] && cp "$L/timings.tsv" "$T/keep_timings.tsv"
[ "$TIER" = all ] && [ -f "$L/timings.tsv" ] && cp "$L/timings.tsv" "$T/prev_full_timings.tsv"
rm -rf "$L"; mkdir -p "$L" "$out/plugins"
[ -f "$T/keep_timings.tsv" ] && cp "$T/keep_timings.tsv" "$L/timings.tsv"
now() { echo "${EPOCHREALTIME:-$(date +%s)}"; }
load1() { { sysctl -n vm.loadavg 2> /dev/null || echo "{ $(cut -d' ' -f1 /proc/loadavg 2> /dev/null) }"; } | awk '{print $2}'; }
rt_ncpu() { sysctl -n hw.ncpu 2> /dev/null || getconf _NPROCESSORS_ONLN 2> /dev/null || nproc 2> /dev/null || echo 4; }
secs() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", b - a }'; }
# phase NAME KIND ... phase_end NAME: a timed leg that is not a job (a build, a smoke variant), one line in $L/phases.raw
phase() { printf -v "ph_s_$1" '%s' "$(now)"; printf -v "ph_l_$1" '%s' "$(load1)"; printf -v "ph_k_$1" '%s' "$2"; }
phase_end() { local s=ph_s_$1 l=ph_l_$1 k=ph_k_$1 e; e=$(now)
  printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$(secs "${!s}" "$e")" "$1" "${!k}" "${!s}" "$e" "${!l}" >> "$L/phases.raw"; }
phase total run; phase setup setup; ph_s_total=$t_start; ph_s_setup=$t_start   # from the script start (CHIP source, pyenv check)
bad=0
ORCH_JOBS_IN=${ORCH_JOBS:-}
DO_SMOKE=1; DO_SMOKE_ALL=1; DO_PLUGS=1; DO_MODS=1; DO_MK_PLAIN=1; DO_MK_EXT=1; DO_MK_MSC=1; DO_MK_PLUSBR=1; DO_MK_MINIBR=1   # legs of the run, TIER=changed narrows them
[ "$TIER" = unit ] && { DO_SMOKE=0; DO_PLUGS=0; DO_MODS=0; DO_MK_PLAIN=0; DO_MK_EXT=0; DO_MK_MSC=0; DO_MK_PLUSBR=0; DO_MK_MINIBR=0; }
# The jobs that read the BRIDGE=1 Tracker+ or Mini sim (build/ui-shot-plus-console-bridge, build/ui-shot-mini-console-bridge) without building it themselves, and the
# two smoke jobs that build it: the sims start together in the pool, so a job that read the binary or its plus-synth/harness.elf while plus_smoke or mini_smoke was
# still building them saw no binary (exit 2, ff_logo_shots RED) or a half written harness (engine_switch_sim, 44 FAIL lines), and engine_switch_sim_mini passed with
# a SKIP. Every selected job of a list below makes the run build that flavour first (the ui_shot_make_plain way, before any sim starts, plus_smoke.sh and
# mini_smoke.sh BUILD_ONLY=1), a new job that reads one of the two binaries is added here
BRIDGE_PLUS_JOBS="plus_smoke engine_switch_sim ff_logo_shots isr_share_sim_plus master_djf_modfx_sim_plus render_sim_plus engine_alias_sim_plus fx_mute_sim_plus"
BRIDGE_MINI_JOBS="mini_smoke engine_switch_sim_mini ff_logo_shots master_djf_modfx_sim_mini render_sim_mini engine_alias_sim_mini fx_mute_sim_mini"
# Width W (jobs.sh): ORCH_JOBS when set, else the orchestrator's `orch-jobs.sh n` (free machine-wide job tokens and load), else the CPU
# count, capped by RT_JOBS_WANT (default 6). With the orchestrator the run holds W job tokens for its whole length: a holder process
# outside this shell's job table takes them (`orch-jobs.sh run`, at most RT_JOBS_WAIT s, default 300, then width 1) and lets them go
# within a second of this shell's end, a killed run included. W is the sim pool (JOBS), the unit compiles (UNIT_JOBS), the smoke
# variants at a time and every make -j below, and ORCH_JOBS=W with ORCH_JOBS_HELD=1 goes to every child, so a sim's own make or a
# nested jobs.sh takes no tokens of its own. JOBS and UNIT_JOBS still win. A caller that wraps this script in its own `orch-jobs.sh run`
# sets ORCH_JOBS_HELD=1 too (the grant is then used as is).
if [ "$RT_LANE_ON" = 1 ]; then
  # Lanes (USER DECISION 2026-12-07, rt_lane.sh): no whole run ticket and no whole run job tokens. Every job (a sim job, the unit job batch,
  # a smoke variant, one unit compile, build_plugs, a make) waits for its own heavy-slot lane (class lane, 1 core unless it needs more) and
  # gives it back when it ends. W is the most jobs at a time (RT_JOBS_WANT, default 6), heavy-slot decides when each one starts.
  W=${RT_JOBS_WANT:-6}; case $W in ''|*[!0-9]*|0) W=6;; esac
  export ORCH_JOBS=1 ORCH_JOBS_HELD=1   # anything of the run outside a lane (setup, the module fetch) is width 1, a lane exports its own cores
  JOBS_ASKED=${JOBS:-}; JOBS_FIXED=1; JOBS=${JOBS:-$W}
  echo "tier $TIER, $JOBS parallel sim jobs"
  echo "job lanes: up to $JOBS jobs at a time, each on its own heavy-slot lane (1 core, smoke ${RT_SMOKE_CORES:-2}, build_plugs ${RT_PLUGS_CORES:-2}, make ${RT_MAKE_CORES:-4}) given back when the job ends, owner $RT_LANE_OWNER, load $(load1)"
  echo "lane code: ${RT_LANE_FROM:-this tree (version 1)}"
else
echo "job lanes off: $RT_LANE_WHY"
JW=$(sh "$HERE/jobs.sh" n "${RT_JOBS_WANT:-6}")
# The holder writes the grant once, then re-asks `orch-jobs.sh grow` every 60 s (up to RT_JOBS_WANT, idle cores and free tokens permitting, never
# while another task waits for tokens) and rewrites $T/grant when it grew. The sim pool re-reads the file, so a run that started at width 2 on a
# busy box widens when the box frees up. Only growth: a hold cannot shed tokens under its owner. JOBS set by the caller stays fixed.
# A run that got no tokens within RT_JOBS_WAIT starts at width 1 without a hold (jobs.sh sets ORCH_JOBS_UNHELD): its holder then re-asks for a real
# hold every 60 s and widens from the hold it gets (jobs.sh hold). A caller's own grant (ORCH_JOBS_HELD) is never touched.
( sh "$HERE/jobs.sh" run "$JW" -- sh "$HERE/jobs.sh" hold "$T/grant" "$$" "${RT_JOBS_WANT:-6}" > "$T/grant.log" 2>&1 < /dev/null & )
gw=$(now); gwn=0
while [ ! -s "$T/grant" ] && [ "$gwn" -lt $(( (${RT_JOBS_WAIT:-300} + 30) * 10 )) ]; do
  [ "$gwn" -eq 20 ] && echo "waiting for job tokens (want $JW)"; sleep 0.1; gwn=$((gwn+1)); done
W=$(cat "$T/grant" 2> /dev/null); case ${W:-x} in *[!0-9]*|''|0) W=1;; esac
export ORCH_JOBS=$W ORCH_JOBS_HELD=1
[ -n "${JOBS:-}" ] && JOBS_FIXED=1 || JOBS_FIXED=   # a JOBS from the caller stays; else the pool follows the grant when it grows
JOBS=${JOBS:-$W}
echo "tier $TIER, $JOBS parallel sim jobs"
echo "job width $W (wanted $JW, ORCH_JOBS before the run ${ORCH_JOBS_IN:-unset}, grant wait $(secs "$gw" "$(now)") s, load $(load1))$(grep -h 'orch-jobs:' "$T/grant.log" 2> /dev/null | sed 's/^/, /' | tr -d '\n')"

fi
phase_end setup
# The serial prefix runs side by side: the unit test compiles start in the background here, beside the smoke variants, the plugin build and
# the module fetch, and are waited for before the sim jobs start (their output is printed then, in order). The firmware name checks are queued
# unit jobs below (they write nothing into the tree, poly-test-speed-r2).
# job name tier command: tier unit, unitmod (unit with the shipped plugins) or sim. The log number is the listed position (the fold order).
# With JOBS > 1 every job is queued: run_queue starts the sim jobs (SQ) longest first, JOBS at a time, and runs the unit jobs (UQ) in this
# shell while all JOBS slots are busy. JOBS=1 runs each job where it is listed.
SQ=(); UQ=(); MUT_SKIPPED=(); MUT_SELECTED_SKIPPED=(); declare -A SQ_TIER SQ_CMD SQ_FILE
# a mutation job runs a sim against a deliberately broken build or input and must see it RED (capture_sim_mut_*, *_mutant): they are 69 % of the
# job-seconds of the full suite. every tier skips them unless MUT=1 (TIER=rc sets it), TIER=changed MUT=1 runs the ones whose code or sim changed
is_mut() { case $1 in *_mut_*|*_mutant) return 0;; esac; return 1; }
# Per job timeout: max(JOB_TIMEOUT_MULT (5) x the job's seconds in the last full run (timings.tsv, a job with no row or no timings.tsv at all gets JOB_TIMEOUT_NOHIST, 3600 s), JOB_TIMEOUT_MIN
# (300) s, JOB_TIMEOUT_SLOW_MIN 1800 s for the slow jobs listed in job_timeout). A job past it is killed with its whole process tree (it stops holding a width slot), logged "### HANG", and run ONCE more. A retry that passes is
# reported FLAKY, not GREEN (RESULT: FLAKY, exit 2), a retry that hangs again is RED. JOB_TIMEOUT=0 turns the timeout off. Only a hang is retried, a plain RED is not.
# The JOB_TIMEOUT_MIN floor grows with the machine load when the job starts (job_timeout_load): at load 150-249 on 10 cores the fixed 300 s killed seven
# different healthy jobs in two runs (all passed on the retry, the runs ended FLAKY and were queued again). Only the floor is scaled: 5 x the own time, the slow
# floor and the no history limit stay, and a fixed JOB_TIMEOUT is used as given.
job_timeout_load() {  # -> the factor of the floor: max(1, load1 / cores), at most JOB_TIMEOUT_LOAD_CAP (6). JOB_TIMEOUT_LOAD=0 or an unreadable load: 1
  [ "${JOB_TIMEOUT_LOAD:-1}" = 0 ] && { echo 1.00; return; }
  awk -v l="$(load1)" -v c="$(rt_ncpu)" -v cap="${JOB_TIMEOUT_LOAD_CAP:-6}" 'BEGIN { f = 1
    if (l ~ /^[0-9]+(\.[0-9]+)?$/ && c ~ /^[0-9]+$/ && c > 0) f = l / c
    if (cap !~ /^[0-9]+(\.[0-9]+)?$/ || cap < 1) cap = 1
    if (f > cap) f = cap; if (f < 1) f = 1; printf "%.2f\n", f }'
}
job_timeout() {  # name -> seconds
  local own slow
  [ "${JOB_TIMEOUT:-}" = 0 ] && { echo 0; return; }
  [ -n "${JOB_TIMEOUT:-}" ] && { echo "$JOB_TIMEOUT"; return; }
  # no history (first run of a tree, or a new job): a long sim must not be killed at 300 s, the hang limit is JOB_TIMEOUT_NOHIST (default 3600 s)
  [ -s "$T/prev_timings.tsv" ] || { echo "${JOB_TIMEOUT_NOHIST:-3600}"; return; }
  own=$(awk -F'\t' -v n="job:$1" '$2 == n && $1 ~ /^[0-9.]+$/ { print $1; exit }' "$T/prev_timings.tsv")
  [ -n "$own" ] || { echo "${JOB_TIMEOUT_NOHIST:-3600}"; return; }
  # a slow job (solo time over 200 s in timings.tsv) gets a higher floor: its last run can be a run cache hit (capture_sim 13-20 s warm, 293 s cold), and
  # 5 x that hit hung the cold run at 600 s under load 200+ (rc=124 2026-12-02). JOB_TIMEOUT_SLOW_MIN (1800 s) is the floor of these jobs.
  slow=0
  case $1 in capture_sim|capture_sim_mut_*|plus_smoke|mini_smoke|synth_rec_sim|plug_parity_ui_*|bridge_check|stereo_pairs_sim|microtune_sim|microtune_*_sim|tape_range_sim|*_otedit_stereo|synth_nna_sim|patch_slots_sim|uninit_equiv) slow=${JOB_TIMEOUT_SLOW_MIN:-1800};; esac
  awk -v o="$own" -v m="${JOB_TIMEOUT_MULT:-5}" -v lo="${JOB_TIMEOUT_MIN:-300}" -v lf="$(job_timeout_load)" -v sl="$slow" 'BEGIN { t = o * m; lo = lo * lf; if (t < lo) t = lo; if (t < sl) t = sl; printf "%d\n", t + 0.5 }'
}
kill_tree() {  # pid: the process and all its descendants (no process group needed). The parent goes FIRST: a subshell whose child dies first runs its next command
  local c kids; kids=$(pgrep -P "$1" 2> /dev/null); kill -KILL "$1" 2> /dev/null
  for c in $kids; do kill_tree "$c"; done; return 0
}
run_once() {  # command timeout_s: the job in a subshell with a watchdog, rc 124 when the watchdog killed it
  local p w rc hang="$T/hang.$BASHPID.$RANDOM"
  ( eval "$1" ) & p=$!
  if [ "$2" -gt 0 ]; then ( sleep "$2"; : > "$hang"; kill_tree "$p" ) > /dev/null 2>&1 < /dev/null & w=$!; fi
  wait "$p"; rc=$?
  if [ -e "$hang" ]; then wait "$w" 2> /dev/null; rm -f "$hang"; rt_lock_reap_dead "$T/make.lock"; return 124; fi   # the watchdog fired: let it finish killing the job's children (they hold the log open), free the make lock if the killed job held it
  if [ -n "${w:-}" ]; then kill_tree "$w"; wait "$w" 2> /dev/null; fi
  if [ -e "$hang" ]; then rm -f "$hang"; rt_lock_reap_dead "$T/make.lock"; return 124; fi
  return $rc
}
job_run() {  # name tier command logfile
  local s rc tmo; s=$(now); tmo=$(job_timeout "$1")
  echo "### run $1"; echo "### start $s load $(load1)"; run_once "$3" "$tmo"; rc=$?
  if [ "$rc" = 124 ]; then
    echo "### HANG $1 killed after ${tmo} s (timeout max(${JOB_TIMEOUT_MULT:-5} x last run, ${JOB_TIMEOUT_MIN:-300} s x the load factor at its start)), one retry"
    tmo=$(job_timeout "$1"); echo "### retry $1 at load $(load1), timeout ${tmo} s"   # the retry takes the load as it is now
    run_once "$3" "$tmo"; rc=$?
    if [ "$rc" = 124 ]; then echo "### HANG $1 again after ${tmo} s, RED"
    elif [ "$rc" = 0 ]; then echo "### FLAKY $1 passed on the retry after a HANG"; fi
  fi
  echo "### end $(now) secs $(secs "$s" "$(now)") tier $2"; echo "### rc=$rc"
}
job() {
  local name=$1 tier=$2 cmd=$3 f
  [ -z "${PLAN:-}" ] || { plan_job "$name" "$tier" "$cmd"; return 0; }
  if [ "$tier" = sim ] && is_mut "$name" && [ "$MUT" != 1 ]; then   # mutants run only with MUT=1 or TIER=rc, in every tier
    MUT_SKIPPED+=("$name"); [ "$TIER" != changed ] || [ -z "${SEL[$name]:-}" ] || MUT_SELECTED_SKIPPED+=("$name"); return 0; fi
  case "$TIER:$tier" in unit:sim) return 0;; unit:unitmod|changed:unitmod) [ -n "${PLUGDIR_SET:-}" ] || return 0;; changed:sim) [ -n "${SEL[$name]:-}" ] || return 0;; esac
  # boot gate jobs: never in unit or sim, changed = the images a path selected, all (= rc, and a changed run that fell back) = all three unless the run came from changed
  case "$TIER:$tier" in unit:boot|sim:boot) return 0;; changed:boot) [ -n "${SEL[$name]:-}" ] || return 0;; all:boot) [ -z "${BOOT_BY_SEL:-}" ] || [ -n "${SEL[$name]:-}" ] || return 0;; esac
  case $name in septfx_sim|fx34_compat_sim|ce11_ptfx_sim) NEED_BRIDGE=1;; esac   # both make the same build/ui-shot-bridge, see the prebuild before run_queue
  nj=$((nj+1)); f=$(printf '%s/jobs/%03d-%s.log' "$L" "$nj" "$name")
  if [ "$JOBS" -gt 1 ]; then
    if [ "$tier" = sim ] || [ "$tier" = boot ]; then SQ+=("$name"); else UQ+=("$name"); fi
    SQ_TIER[$name]=$tier; SQ_CMD[$name]=$cmd; SQ_FILE[$name]=$f
  else
    job_run "$name" "$tier" "$cmd" > "$f" 2>&1 < /dev/null
  fi
}
echo "job timeout floor ${JOB_TIMEOUT_MIN:-300} s x load factor $(job_timeout_load) now (load $(load1) on $(rt_ncpu) cores, at most ${JOB_TIMEOUT_LOAD_CAP:-6}, taken again at every job start)$([ -z "${JOB_TIMEOUT:-}" ] || echo ", JOB_TIMEOUT=$JOB_TIMEOUT is fixed")"
run_unit() { local n=${UQ[$ui]}; ui=$((ui+1)); job_run "$n" "${SQ_TIER[$n]}" "${SQ_CMD[$n]}" > "${SQ_FILE[$n]}" 2>&1 < /dev/null; }
lane_job() {  # name: one queued sim job on its own lane (lanes off: the job as before), run as a background job of run_queue
  local n=$1 rc; lane_get 1 "$n"
  [ -z "${LANE_FILE:-}" ] || { echo "### lane $LANE_CORES core(s)"; export ORCH_JOBS=$LANE_CORES RT_IN_LANE=1; }
  job_run "$n" "${SQ_TIER[$n]}" "${SQ_CMD[$n]}"; rc=$?
  lane_put; return $rc
}
run_queue() {  # the queued jobs, sims longest first by the last timings.tsv
  local order=() n; ui=0
  if [ -s "$T/prev_timings.tsv" ] && [ "${#SQ[@]}" -gt 0 ]; then
    mapfile -t order < <(printf '%s\n' "${SQ[@]}" | awk -F'\t' 'NR == FNR { if ($1 ~ /^[0-9.]+$/ && sub(/^job:/, "", $2)) t[$2] = $1; next }
      { k = ($0 in t); printf "%d\t%012.1f\t%06d\t%s\n", k, k ? 1e9 - t[$0] : 0, FNR, $0 }' "$T/prev_timings.tsv" - | sort | cut -f4)
    echo "sim job order (longest first by $prev_tsv): ${order[*]}"
  else
    order=(${SQ[@]+"${SQ[@]}"}); [ "${#order[@]}" -eq 0 ] || echo "sim job order: listed (no timings.tsv from an earlier run)"
  fi
  # lanes: the unit jobs run as one batch on one lane (a background job like a sim), not in this shell between sims
  if [ "$RT_LANE_ON" = 1 ] && [ "${#UQ[@]}" -gt 0 ]; then
    # inside the batch RT_LANE_ON=0: a unit job (run_tests_make_lock_test, the shim tests) must not take lanes of its own
    ( lane_get 1 unit_jobs; [ -z "${LANE_FILE:-}" ] || export ORCH_JOBS=$LANE_CORES RT_IN_LANE=1; export RT_LANE_ON=0
      while [ "$ui" -lt "${#UQ[@]}" ]; do run_unit; done; lane_put ) &
    ui=${#UQ[@]}
  fi
  for n in ${order[@]+"${order[@]}"}; do
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do
      if [ -z "$JOBS_FIXED" ]; then g=$(cat "$T/grant" 2> /dev/null); case ${g:-x} in *[!0-9]*|''|0) ;; *) [ "$g" -le "$JOBS" ] || { echo "job width grew $JOBS -> $g"; JOBS=$g; } ;; esac; fi
      [ "$(jobs -rp | wc -l)" -lt "$JOBS" ] && break
      if [ "$ui" -lt "${#UQ[@]}" ]; then run_unit; else wait -n 2> /dev/null || sleep 0.2; fi
    done
    lane_job "$n" > "${SQ_FILE[$n]}" 2>&1 < /dev/null &
  done
  while [ "$ui" -lt "${#UQ[@]}" ]; do run_unit; done
}

define_jobs() {
 covers '@smoke' 'synth-open/*.cpp' 'synth-open/*.h' 'synth-open/*.txt' 'synth-open/modit/*' 'synth-open/ot/*' 'synth-open/tools/run_smoke.sh' 'synth-open/tools/host_smoke_test.cpp'
 covers '@build_plugs' 'synth-open/plug/*' 'synth-open/plug_*' 'engines/*' 'Makefile'
 # the static stack walker and its tables: the gate itself (make stack-margin-release, native_gate.sh) is their check, no sim runs them
 covers '@gate' 'synth-open/tools/stack/*'
 # the flash ledger rows: flash_ledger.py in the native gate checks them (growth against the budget), no sim reads the file
 covers '@gate' 'synth-open/flash_ledger.tsv'
 # hand run Renode rows (renode_rows/fat_m3: two Mini hook images, drive.sh, analyze.py) and the ui_shot README: no job runs them, a change selects the unit tier
 # and the smoke set and a "NO JOB RUNS" line instead of the full suite fallback (parts_sim.sh is a job since review 2.1 round 8)
 covers '@unrun' 'synth-open/tools/renode_rows/*' 'synth-open/tools/ui_shot/README.md'
 covers 'check_ptf_name_test|release_gate_tail_test|package_zip_test|tail_pad_test|ff_flags_check' 'synth-open/tools/check_ptf*' 'synth-open/tools/release_gate*' 'synth-open/tools/flash_ledger*' 'synth-open/tools/package_zip*' 'synth-open/tools/tail_pad*' 'synth-open/tools/check_ext*'
 job check_ptf_name_test unit 'bash synth-open/tools/check_ptf_name_test.sh | tail -1'
 job release_gate_tail_test unit 'bash synth-open/tools/release_gate_tail_test.sh | tail -1'
 job package_zip_test unit 'bash synth-open/tools/package_zip_test.sh | tail -1 | grep -q PASS$'
 job tail_pad_test unit 'python3 -I synth-open/tools/tail_pad_test.py | tail -1'
 # the imx_check gcc result cache (host only): a header under a skipped folder or outside the hashed roots never gets a tree key entry, an edit of it is a miss
 covers 'imx_gcc_pass_test' 'synth-open/tools/ui_shot/imx_gcc_pass.py' 'synth-open/tools/ui_shot/imx_gcc_pass_test.sh'
 job imx_gcc_pass_test unit 'bash synth-open/tools/ui_shot/imx_gcc_pass_test.sh | tail -1 | grep -q PASS$'
 covers 'flash_delta_test' 'synth-open/tools/flash_delta*' 'synth-open/tools/flash_ledger*'
 job flash_delta_test unit 'o=$(python3 -I synth-open/tools/flash_delta_test.py 2>&1); echo "$o" | tail -3; echo "$o" | tail -1 | grep -q "all passed$"'
 job check_static_init_test unit 'python3 -I synth-open/tools/check_static_init_test.py | tail -1'
 covers 'run_tests_make_lock_test' 'synth-open/tools/rt_make_lock.sh' 'synth-open/tools/run_tests_make_lock_test.sh'
 job run_tests_make_lock_test unit 'o=$(bash synth-open/tools/run_tests_make_lock_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 covers 'run_tests_ledger_test' 'synth-open/tools/rt_ledger.sh' 'synth-open/tools/gate_ledger.sh' 'synth-open/tools/run_tests_ledger_test.sh'
 job run_tests_ledger_test unit 'o=$(bash synth-open/tools/run_tests_ledger_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 covers 'run_tests_modules_test' 'synth-open/tools/rt_modules.sh' 'synth-open/tools/run_tests_modules_test.sh'
 job run_tests_modules_test unit 'o=$(bash synth-open/tools/run_tests_modules_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 covers 'sdk_version_check' 'synth-open/tools/sdk_version_check.sh'
 job sdk_version_check unit 'bash synth-open/tools/sdk_version_check.sh --selftest && bash synth-open/tools/sdk_version_check.sh "$wt"'
 job run_tests_timeout_test unit 'o=$(bash synth-open/tools/run_tests_timeout_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 job jobs_hold_test unit 'o=$(bash synth-open/tools/jobs_hold_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 job run_tests_select_test unit 'o=$(bash synth-open/tools/run_tests_select_test.sh 2>&1); rc=$?; echo "$o" | tail -3; [ $rc = 0 ]'
 covers 'rt_lane_test' 'synth-open/tools/rt_lane.sh' 'synth-open/tools/rt_lane_test.sh'
 job rt_lane_test unit 'o=$(bash synth-open/tools/rt_lane_test.sh 2>&1); echo "$o" | tail -12; echo "$o" | tail -1 | grep -q "PASS$"'
 job icons_inflate_test unit 'bash synth-open/tools/icons_inflate_test.sh | tail -1'
 job font_inflate_test unit 'bash synth-open/tools/font_inflate_test.sh | tail -1'
 job logo_inflate_test unit 'bash synth-open/tools/logo_inflate_test.sh | tail -1'
 job fxdesc_test unit 'bash synth-open/tools/fxdesc_test.sh | tail -1'
 job randname_test unit 'bash synth-open/tools/randname_test.sh | tail -1'
 job playorder_test unit 'bash synth-open/tools/playorder_test.sh | tail -1'
 job fxnames_test unit 'bash synth-open/tools/fxnames_test.sh | tail -1'
 covers 'table_maps_test' 'core/source/tableMaps.h' 'synth-open/tools/table_maps_test.*'
 job table_maps_test unit 'bash synth-open/tools/table_maps_test.sh | tail -1'
 covers 'ff_ifdef_ratchet|ff_flags_check' 'synth-open/tools/ff_ifdef_baseline.txt' 'synth-open/tools/ff_flags*' 'synth-open/lto_keep.txt'
 job ff_ifdef_ratchet unit 'python3 -I synth-open/tools/ff_ifdef_ratchet.py'
 job ff_flags_check unit 'bash synth-open/tools/ff_flags_check.sh ${rl:+"$rl"}'
 # the quick plugin host unit tests are queued unit jobs too (with JOBS > 1 they run while the sim jobs fill every slot)
 for t in plug_bank_test plug_ui_nav_test plug_defer_test sat_softknee_test plug_sidecar_test plug_mtff_test plug_mtff_mk66_test plug_work_test plug_scan_cache_test synth_order_test plug_transport_test plug_files_test wave_name_test sample_slot_test wave_pin_codec_test wave_clamp_test; do
   job "$t" unit "\"\$T/$t\""
 done
 # the Strum ramp depth: depth 0 == STRUM_RAMP=0, depth 100 == the ramp before the depth (digests over every input)
 covers 'strum_depth_test' 'synth-open/strum_depth.h' 'synth-open/tools/run_strum_depth_test.sh'
 job strum_depth_test sim 'bash synth-open/tools/run_strum_depth_test.sh "$wt"'
 # EXT_MODULE="module.plg IMAGE_CRC RUN_ADDRESS" (synth-open/plug/pack_ext.py prints them) adds the real module checks
 read -r -a ext_args <<< "${EXT_MODULE:-}"
 job ext_loader_test unit '"$T/ext_loader_test" ${ext_args[@]+"${ext_args[@]}"}'
 # build/extras.plg of make original-release (the release card modules): loaded as two builds of its ABI (two region addresses, two image service
 # tables), every relocation checked, the MOD/IT tenant inside its sub-slot (the ABI against ext_abi.h is check_ext.py's, in make original and the release gate)
 job ext_loader_test_extras unit 'if [ -f build/extras.plg ]; then "$T/ext_loader_test" build/extras.plg rel; fi'
 # the recovery console and the status line of a refused module (with EXT_MODULE also over the real file)
 job ext_recovery_test unit '"$T/ext_recovery_test" ${ext_args[@]+"${ext_args[@]}"}'
 covers 'plug_bank_test|plug_ui_nav_test|plug_defer_test|sat_softknee_test|plug_sidecar_test|plug_mtff_test*|plug_work_test|plug_scan_cache_test|synth_order_test|plug_transport_test|plug_files_test|wave_name_test|wave_clamp_test|plug_index_test|plug_logo_test|plug_abi_ids_test|plug_load_imx|ext_loader_test*|ext_recovery_test|synth_types_test' 'synth-open/tools/plug_stub/*' 'core/synth/synth_types.h'
 # the sample slot cache rule (PLUG_EXT_SAMPLE on both platforms) and the field 101 codec of Tracker+ and Mini (delta round 2, findings 8 13 16)
 covers 'sample_slot_test|wave_pin_codec_test' 'synth-open/sample_slot.h' 'synth-open/wave_pin_codec.h'
 job plug_index_test unitmod '"$T/plug_index_test" "$PLUGDIR"'
 # the IMX plugin loader (synth-open/plug_load.h, port plan P5): tilt.c built --cpu cm7 and cm4f, loaded by the IMX host (both) and by
 # the MK66 host (cm4f only), then run under Unicorn on the M7 model at an IMX SDRAM address: the output must equal the MK66 run
 job plug_load_imx sim 'for c in cm7 cm4f; do (cd synth-open && "$PY" -I plug/build_plug.py --id org.example.fx.tilt --kind master --version 1.0.0 --cpu $c --out "$T/tilt_$c.plg" plug/examples/tilt.c) > "$L/tilt_$c.build.log" 2>&1 || { echo "BUILD FAIL tilt_$c.plg"; exit 1; }; done
   r=0; "$T/plug_load_test_imx" "$T/tilt_cm7.plg" "$T/tilt_cm4f.plg" || r=1; "$T/plug_load_test_mk66" "$T/tilt_cm7.plg" "$T/tilt_cm4f.plg" || r=1
   m=$("$PY" -I synth-open/plug/emu_plug.py "$T/tilt_cm4f.plg" --blocks 16 --param 1=4 2>&1 | grep "^output checksum")
   i=$("$PY" -I synth-open/plug/emu_plug.py "$T/tilt_cm7.plg" --imx --base 0x80100000 --blocks 16 --param 1=4 2>&1 | grep "^output checksum")
   echo "mk66 cm4f: $m"; echo "imx cm7: $i"; [ -n "$m" ] && [ "$m" = "$i" ] || r=1; exit $r'
 job synth_types_test unit '"$T/synth_types_test"'
 covers 'engineset_test' 'core/synth/synth_engineset.h'
 job engineset_test unit '"$T/engineset_test"'
 # the engine id alias resolver (synth-open/engine_alias.h): alias rows, resolve order, the head rewrite and the rewritten stream, synthetic patches only
 covers 'engine_alias_test' 'synth-open/engine_alias.h'
 job engine_alias_test unit '"$T/engine_alias_test"'
 covers 'stereo_mirror_gate_test' 'core/AudioEngine/stereoMirrorGate.h' 'core/AudioEngine/AudioVoice.*'
 job stereo_mirror_gate_test unit '"$T/stereo_mirror_gate_test"'
 # review 2.1 round 6 plugin loaders: the IMX synth attach checks, descriptor bounds, CPU rules, bank name and padding (host, plain and
 # with ASan/UBSan), and the source rows of the firmware only fixes (audio lock scope and crash marker of the IMX attach, wave list boot, Shift safe start)
 covers 'plug_loader_checks_test*' 'synth-open/plug_synth_check.h' 'synth-open/plug_desc_check.h' 'synth-open/plug_cpu_rules.h' 'synth-open/plug_bank.h' 'synth-open/plug_load.h'
 job plug_loader_checks_test unit '"$T/plug_loader_checks_test"'
 job plug_loader_checks_test_san unit '"$T/plug_loader_checks_test_san"'
 covers 'loader_src_check' 'core/synth/Synth.cpp' 'synth-open/plug_host.cpp' 'synth-open/plug_host.h' 'synth-open/plug_synth.cpp'
 job loader_src_check unit 'python3 -I synth-open/tools/loader_src_check.py'
 covers 'seq_tick_test' 'core/source/internalTickClock.h'
 covers 'crash_report_test' 'core/include/CrashReport.h' 'core/source/CrashReport.cpp'
 job crash_report_test unit '"$T/crash_report_test"'
 covers 'card_layout_test' 'core/include/CardLayout.h' 'core/source/CardLayout.cpp'
 job card_layout_test unit '"$T/card_layout_test"'
 covers 'psyn_io_test' 'core/synth/engines/PsynCardIo.h' 'core/synth/engines/PsynIds.h' 'core/synth/Synth.cpp'
 job psyn_io_test unit '"$T/psyn_io_test"'
 covers 'psyn_ids_test' 'core/synth/engines/PsynIds.h' 'core/synth/engines/PsynSynthVoice.*' 'core/synth/psyn/*'
 job psyn_ids_test unit '"$T/psyn_ids_test"'
covers 'psyn_life_test' 'core/synth/engines/PsynSynthVoice.*' 'core/synth/engines/PsynIds.h' 'core/synth/psyn/*' 'core/synth/synth_types.h'
job psyn_life_test unit '"$T/psyn_life_test"'
job host_readfile_test unit '"$T/host_readfile_test"'
job ext_abi_const_test unit 'o=$(bash synth-open/tools/ext_abi_const_test.sh 2>&1); rc=$?; echo "$o" | tail -2; [ $rc = 0 ]'
job smoke_standin_test unit 'o=$(bash synth-open/tools/smoke_standin_test.sh 2>&1); rc=$?; echo "$o" | tail -2; [ $rc = 0 ]'
 covers 'seq_random_test' 'core/source/seqRandom.h'
 job seq_tick_test unit '"$T/seq_tick_test" 1'
 job seq_random_test unit '"$T/seq_random_test"'
 covers 'seq_patch_roll_test' 'core/source/seqPatchRoll.h'
 job seq_patch_roll_test unit '"$T/seq_patch_roll_test"'
 covers 'seq_slice_test' 'core/source/seqSlice.h'
 job seq_slice_test unit '"$T/seq_slice_test"'
 job linein_ring_test unit '"$T/linein_ring_test"'
 covers 'tape_fx_test|tape_fx_sim|tape_range_sim' 'core/source/tapeFx.h' 'synth-open/tools/ui_shot/tape_curve_check.py'
 job tape_fx_test unit '"$T/tape_fx_test"'
 covers 'kern_*' 'synth-open/tools/kern_host/*'
 job kern_sample_read_test unit '"$T/kern_sample_read_test"'
 job kern_env_steady_test unit '"$T/kern_env_steady_test"'
 job kern_gain_copy_test unit '"$T/kern_gain_copy_test"'
 job kern_record_queue_test sim 'sh synth-open/tools/kern_record_queue_test.sh'
 job kern_synth_part_test unit '"$T/kern_synth_part_test" full'
 # send ducking (duck_math.h, effect_duck.h) on the real AudioStream and mixer: model, thresholds, off, dry path untouched. Needs the host copy of
 # libs/Audio that make -C synth-open/tools/ui_shot generates (build/ui-shot/gen)
 covers 'duck_test' 'core/libs/Audio/duck_math.h'
 job duck_test sim 'sh synth-open/tools/duck_test.sh'
 # the stream commit race (review 2.1 R2-9): the real VoiceStreamManager.cpp, a note on in the modelled audio interrupt during a ring copy, MK66 and IMX
 covers 'vsm_commit_race_test' 'core/AudioEngine/VoiceStreamManager.*'
 job vsm_commit_race_test sim 'bash synth-open/tools/vsm_commit_race_test.sh'
 # the input limit of AudioMixer (mixer.h kMaxInputs): 13 on the original, 21 on Tracker+/Mini, ASan, an over-limit mixer must not compile
 job mixer_inputs_test sim 'sh synth-open/tools/mixer_inputs_test.sh'
job svf_tail_test sim 'sh synth-open/tools/svf_tail_test.sh'
 # FX mute sleep and USB audio 8+3 mono in the real engine (ui_shot): the sleep states of the Mixer Mute, the tap and interleave bit exact against the Stems tap points
 covers 'fx_mute_sim*|fx_mute_tail_sim|usb_multich_sim|umc_automute_sim' 'platforms/mk66/usbaudio/*' 'core/interface/sampleRecorder/*' 'core/source/programIn.*' 'core/libs/Audio/fx_mute_gate.h' 'core/libs/Audio/effect_polyverb.*' 'core/libs/Audio/effect_shortDelay.*'
 job fx_mute_sim sim 'bash synth-open/tools/ui_shot/fx_mute_sim.sh "$wt/build/ui-shot/ui_shot" "$out/fx-mute-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the same on the stock Tracker+ and Mini compile (BRIDGE=1, no FEATURE_SYNTH_OPEN, so no NULL is silence rule: the plain Plus / Mini sims keep the open stack and prove nothing for it). The tail sim: a muted reverb rings and then falls silent
 job fx_mute_sim_plus sim 'b="$wt/build/ui-shot-plus-console-bridge/ui_shot"; if [ -x "$b" ]; then bash synth-open/tools/ui_shot/fx_mute_sim.sh "$b" "$out/fx-mute-sim-plus" | tail -3; r=${PIPESTATUS[0]}; bash synth-open/tools/ui_shot/fx_mute_tail_sim.sh "$b" "$out/fx-mute-tail-plus" | tail -3; test $r = 0 -a "${PIPESTATUS[0]}" = 0; else echo "fx_mute_sim_plus: SKIP (no Tracker+ sim built)"; fi'
 job fx_mute_sim_mini sim 'b="$wt/build/ui-shot-mini-console-bridge/ui_shot"; if [ -x "$b" ]; then bash synth-open/tools/ui_shot/fx_mute_sim.sh "$b" "$out/fx-mute-sim-mini" | tail -3; r=${PIPESTATUS[0]}; bash synth-open/tools/ui_shot/fx_mute_tail_sim.sh "$b" "$out/fx-mute-tail-mini" | tail -3; test $r = 0 -a "${PIPESTATUS[0]}" = 0; else echo "fx_mute_sim_mini: SKIP (no Mini sim built)"; fi'
 job fx_mute_tail_sim sim 'bash synth-open/tools/ui_shot/fx_mute_tail_sim.sh "$wt/build/ui-shot/ui_shot" "$out/fx-mute-tail-og" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the M8 style sample play modes (1-Shot Rev, Pingpong Rev, Oscillator, Repitch Steps) rendered by the real audio engine: mirror, pitch, length, tempo change mid note, stereo, step FX Reverse
 job m8_modes_sim sim 'bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
# Repitch BPM (G14), the Pingpong glide limit, the velocity tracking and the Oscillator Rev period and Keep rows, Repitch Steps with the Finetune FX and the Oscillator Pingpong period on the Tracker+ and Mini sims: the same bpm, bpmrt, pscale, vtrk, oscx and tail rows as on the Tracker (three-sim parity)
 job m8_modes_sim_bpm_plus sim 'ONLY="bpm bpmrt pscale vtrk oscx tail" bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS m8_modes_sim.sh > "$L/m8_modes_sim_bpm_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/m8_modes_sim_bpm_plus.log" | head -12; tail -1 "$L/m8_modes_sim_bpm_plus.log"; exit $mrc'
 job m8_modes_sim_bpm_mini sim 'ONLY="bpm bpmrt pscale vtrk oscx tail" bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI m8_modes_sim.sh > "$L/m8_modes_sim_bpm_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/m8_modes_sim_bpm_mini.log" | head -12; tail -1 "$L/m8_modes_sim_bpm_mini.log"; exit $mrc'
# Oscillator Scan mutants: the scan rows against a deliberately wrong scenario (SCAN_MUTANT in m8_modes_sim.sh) must be RED on the row that owns it (MUT=1 or TIER=rc)
 job m8_modes_sim_mut_ident sim 'o=$(SCAN_MUTANT=ident ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-ident" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: an unmodulated Oscillator renders the same as before (single cycle, C5)"'
 job m8_modes_sim_mut_noenv sim 'o=$(SCAN_MUTANT=noenv ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-noenv" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: the level follows the window while it sweeps"'
 job m8_modes_sim_mut_pitch sim 'o=$(SCAN_MUTANT=pitch ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-pitch" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: 523.25 Hz in the first half of the sweep"'
 job m8_modes_sim_mut_noclamp sim 'o=$(SCAN_MUTANT=noclamp ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-noclamp" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: the window stops at End"'
 job m8_modes_sim_mut_step sim 'o=$(SCAN_MUTANT=step ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-step" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: a DC step between two cycles"'
 job m8_modes_sim_mut_nofx sim 'o=$(SCAN_MUTANT=nofx ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-nofx" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: the Position step FX"'
 job m8_modes_sim_mut_nolfo sim 'o=$(SCAN_MUTANT=nolfo ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-nolfo" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: the LFO of the Wavetable Position slot"'
 job m8_modes_sim_mut_start sim 'o=$(SCAN_MUTANT=start ONLY=scan bash synth-open/tools/ui_shot/m8_modes_sim.sh "$wt/build/ui-shot/ui_shot" "$out/m8-modes-sim-mut-start" || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  Scan: the Start marker and value are gone"'
 # instrument modulators round 1: tracking, Exp up / Exp down / Drunk, the project.mtff instr.N.mods line (core/source/instrMods.h)
 job mods_sim unit 'bash synth-open/tools/mods_sim.sh "$wt" | tail -2; test "${PIPESTATUS[0]}" = 0'
 # Drive modes (gapfill-g4): the Sin, Fold and Wrap shapes of the overdrive stage (host clang), the Drive row, the sound and the project.mtff instr.N.drive key on all three trackers, a project on Clip equal to the tree before (bit exact)
 job drive_sim unit 'bash synth-open/tools/drive_sim.sh | tail -1 | grep -q GREEN'
 job drive_sim_ui sim 'bash synth-open/tools/ui_shot/drive_sim_ui.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job drive_sim_ui_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS drive_sim_ui.sh > "$L/drive_sim_ui_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/drive_sim_ui_plus.log" | head -12; tail -3 "$L/drive_sim_ui_plus.log"; exit $mrc'
 job drive_sim_ui_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI drive_sim_ui.sh > "$L/drive_sim_ui_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/drive_sim_ui_mini.log" | head -12; tail -3 "$L/drive_sim_ui_mini.log"; exit $mrc'
 job drive_clip_bitexact sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/drive_clip_bitexact.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
# Free routing modulators (gapfill-g10): 4 typeless slots per sample instrument (instrMods.h, project.mtff instr.N.mod.K), the engine sums, every destination's sound,
# mod of mod, the file lines on all three trackers, and a project without slots equal to the tree before (bit exact, saved file byte equal)
job mods_free_sim_ui sim 'bash synth-open/tools/ui_shot/mods_free_sim_ui.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job mods_free_sim_ui_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS mods_free_sim_ui.sh > "$L/mods_free_sim_ui_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/mods_free_sim_ui_plus.log" | head -12; tail -3 "$L/mods_free_sim_ui_plus.log"; exit $mrc'
job mods_free_sim_ui_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI mods_free_sim_ui.sh > "$L/mods_free_sim_ui_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/mods_free_sim_ui_mini.log" | head -12; tail -3 "$L/mods_free_sim_ui_mini.log"; exit $mrc'
job mods_free_bitexact sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/mods_free_bitexact.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job mods_page_sim sim 'bash synth-open/tools/ui_shot/mods_page_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job mods_page_sim_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS mods_page_sim.sh > "$L/mods_page_sim_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/mods_page_sim_plus.log" | head -12; tail -3 "$L/mods_page_sim_plus.log"; exit $mrc'
job mods_page_sim_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI mods_page_sim.sh > "$L/mods_page_sim_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/mods_page_sim_mini.log" | head -12; tail -3 "$L/mods_page_sim_mini.log"; exit $mrc'
job trig_env_sim sim 'bash synth-open/tools/ui_shot/trig_env_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job trig_env_sim_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS trig_env_sim.sh > "$L/trig_env_sim_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/trig_env_sim_plus.log" | head -12; tail -3 "$L/trig_env_sim_plus.log"; exit $mrc'
job trig_env_sim_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI trig_env_sim.sh > "$L/trig_env_sim_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/trig_env_sim_mini.log" | head -12; tail -3 "$L/trig_env_sim_mini.log"; exit $mrc'
job volume_recover_sim sim 'bash synth-open/tools/ui_shot/volume_recover_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job volume_recover_sim_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS volume_recover_sim.sh > "$L/volume_recover_sim_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/volume_recover_sim_plus.log" | head -12; tail -3 "$L/volume_recover_sim_plus.log"; exit $mrc'
job volume_recover_sim_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI volume_recover_sim.sh > "$L/volume_recover_sim_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/volume_recover_sim_mini.log" | head -12; tail -3 "$L/volume_recover_sim_mini.log"; exit $mrc'
job symtab_cut_test sim 'bash synth-open/tools/ui_shot/symtab_cut_test.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job modfx_sim unit 'bash synth-open/tools/modfx_sim.sh | tail -1 | grep -q PASS$' # m8g-modfx: the ModFX DSP and the FX ids 61 62
 # m8g-modfx: a project without FX 61 plays bit for bit what the merge-base played (host sim, its own base ui_shot built in a temporary worktree)
 job modfx_off_bitexact sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/modfx_off_bitexact.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job djf_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/djf_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job djf_off_bitexact sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/djf_off_bitexact.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # Track EQ (G5): the kernel, the 7 band types against an RBJ reference, the cap (host clang)
 job eq_sim unit 'bash synth-open/tools/eq_sim.sh "$out/eq-sim" | tail -1 | grep -q ^GREEN'
 # per track EQ wired through the real firmware code: flat bit exact, the band cap in the audio and the menu, project.mtff, linked pair
 job eq_wire_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/eq_wire_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job eq_wire_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS eq_wire_sim.sh > "$L/eq_wire_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/eq_wire_plus_sim.log" | head -12; tail -3 "$L/eq_wire_plus_sim.log"; exit $mrc'
 job eq_wire_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI eq_wire_sim.sh > "$L/eq_wire_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/eq_wire_mini_sim.log" | head -12; tail -3 "$L/eq_wire_mini_sim.log"; exit $mrc'
 # the send effect step FX XDT..VRE (gapfill-g12): each moves its parameter, Stop puts the project values back, freeze holds the tail, OG / Tracker+ / Mini
 job send_fx_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/send_fx_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job send_fx_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS send_fx_sim.sh > "$L/send_fx_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/send_fx_plus_sim.log" | head -12; tail -3 "$L/send_fx_plus_sim.log"; exit $mrc'
 job send_fx_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI send_fx_sim.sh > "$L/send_fx_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/send_fx_mini_sim.log" | head -12; tail -3 "$L/send_fx_mini_sim.log"; exit $mrc'
 # the flow step FX HOP, RMX and INS (m8g-flow) on the real sequencer: the jump into the next pass, the stop, the play head set by another track, the note on the next track, the grid cells. Tracker+ and Mini on their simulators
 job flow_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/flow_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job flow_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS flow_sim.sh > "$L/flow_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/flow_plus_sim.log" | head -12; tail -3 "$L/flow_plus_sim.log"; exit $mrc'
 job flow_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI flow_sim.sh > "$L/flow_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/flow_mini_sim.log" | head -12; tail -3 "$L/flow_mini_sim.log"; exit $mrc'
 # groove tables (m8g-groove): step lengths, skip, GRV FX, the swing untouched (grv_sim.sh)
 job grv_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/grv_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # Track Settings Groove column (2.1, CHANGELOG T5, the Project Settings Groove group is gone): presets into a groove slot, saved grv lines, step timing, user lines kept, stale stamp (groove_rows_sim.sh)
 job groove_rows_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/groove_rows_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job tsp_test unit '"$T/tsp_test"'
 job mod_import_guard_test unit '"$T/mod_import_guard_test"'
 job auto_drive_key_test unit '"$T/auto_drive_key_test"'
 job tsp_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tsp_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job midi_learn_test unit '"$T/midi_learn_test"'
 job learn_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/learn_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job render_sim sim 'bash synth-open/tools/ui_shot/render_sim.sh "$wt/build/ui-shot/ui_shot" | tail -3; test "${PIPESTATUS[0]}" = 0'
 job usb_multich_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/usb_multich_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job umc_automute_sim sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" bash synth-open/tools/ui_shot/umc_automute_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # Config > Features and Config > USB (USB audio, USB drive, Audio mode, Restart now, Storage) on the real UI with the goldens. features.sh needs the EXTHOOKS=1 build
# (its Features list has no USB drive row), usb_menu_sim.sh and usb_msc_sim.sh the EXTHOOKS=1 USB_MSC=1 build (the drive rows and the lend of the card)
 covers 'features_sim|usb_menu_sim|usb_msc_sim' 'platforms/mk66/usbmsc/*' 'platforms/mk66/usbaudio/*' 'platforms/mk66/3rdparty/teensy_core/usb_*'
 job features_sim sim 'bash synth-open/tools/ui_shot/features.sh "$out/ui-shot-ext/ui_shot" "$out/features-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # ALCO's wave file rows on the bridge build (the real alco.plg): hidden without /Waves, Sine, names, Missing, stored paths, byte equal goldens
 job wave_label_sim sim 'PLG_DIR="$PLUGDIR" bash synth-open/tools/ui_shot/wave_label_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # OXIDE's Tape File row on the bridge build (the real oxide.plg): not listed on a card with Plugins/Synth only, listed with the Waves/ of the zip, and the three texts that tell the user to copy Waves/
 job oxide_tapefile_sim sim 'PLG_DIR="$PLUGDIR" bash synth-open/tools/ui_shot/oxide_tapefile_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job usb_menu_sim sim 'bash synth-open/tools/ui_shot/usb_menu_sim.sh "$out/ui-shot-msc/ui_shot" "$out/usb-menu-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
 job usb_msc_sim sim 'bash synth-open/tools/ui_shot/usb_msc_sim.sh "$out/ui-shot-msc/ui_shot" "$out/usb-msc-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # MOD import, IT import and IT export (modit.plg): the built in code and the module path (renamed sources behind modit_dispatch.cpp and the image
 # forwarders, EXT=1) against the same goldens, the popups and the first use load on the real Project screen, the module binding checks of the gate and package
 covers 'modit_*|ext_tenants_sim' 'synth-open/modit/*' 'core/Exporter/*'
 job modit_golden_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/modit_golden_sim.sh | tail -9; test "${PIPESTATUS[0]}" = 0'
 job modit_golden_sim_ext sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXT=1 bash synth-open/tools/ui_shot/modit_golden_sim.sh | tail -9; test "${PIPESTATUS[0]}" = 0'
 # the same goldens in develop mode with the console module loaded beside extras.plg (the console slot and the release region together)
 job modit_golden_sim_console sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXT=1 HOSTCON=1 bash synth-open/tools/ui_shot/modit_golden_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the device vs host import differences, pinned in a seeded sim
 job modit_seeded_sim sim 'BIN_PREBUILT=1 BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/modit_seeded_sim.sh | tail -4; test "${PIPESTATUS[0]}" = 0'
 # the theme and self test tenants of extras.plg (custom theme via the module, fallback without it, self test start or its popup), against the resident build
 job ext_tenants_sim sim 'EXT_BIN="$out/ui-shot-ext/ui_shot" PLAIN_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/ext_tenants_sim.sh | tail -12; test "${PIPESTATUS[0]}" = 0'
 job ext_texts_sim sim 'EXT_BIN="$out/ui-shot-ext/ui_shot" PLAIN_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/ext_texts_sim.sh | tail -12; test "${PIPESTATUS[0]}" = 0'
 job modit_popup_sim sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" bash synth-open/tools/ui_shot/modit_popup_sim.sh | tail -16; test "${PIPESTATUS[0]}" = 0'
 job modit_pack_test sim 'bash synth-open/tools/modit_pack_test.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # what a synth part does with its notes: the per note ids (S-ID1..S-ID6), the queued note on, the render hashes of the same pitch class (SAN=address,undefined runs the sanitizer build)
 covers 'synth_nna_sim' 'synth-open/open_*' 'core/synth/*' 'core/libs/NewDisplay/*' 'core/interface/instrumentEditor/*' 'synth-open/plug/ours/*' 'synth-open/plug/build_ours.py' 'synth-open/tools/ui_shot/goldens/synth_nna/*'
 job synth_nna_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_nna_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the Sample Loader enters a folder while its list is drawn: no NULL row text reaches cList::update (SLB1..SLB5, own binary)
 covers 'sample_loader_browse_sim' 'core/interface/sampleImporter/*'
 job sample_loader_browse_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/sample_loader_browse_sim.sh | tail -7; test "${PIPESTATUS[0]}" = 0'
 # the nine Sample Editor effects as card files (-DFW_SE_PTFX, the pinned se_*.ptfx of $PLUGDIR) against the stock build: every effect applied through the UI
 # equals the built in one, a card without the files shows Missing: <name> and Apply is a no-op (SE1..SE8, the card files' own bytes on the
 # emulator bridge build)
 job septfx_sim sim 'o=$(UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" PTFX_DIR="$PLUGDIR" bash synth-open/tools/ui_shot/septfx_sim.sh 2>&1); rc=$?; echo "$o" | tail -4; [ $rc = 0 ] || echo "$o"; [ $rc = 0 ]'
 # the CE 1.1 .ptfx effects (Convolution Reverb, Speech Gen, Cross-Mod, built from the MIT sources into CE11_PTFX_DIR) through the real loader of the original: listing, Apply, damaged files. SKIP without the effect files
 covers 'ce11_ptfx_sim' 'core/effector/ptfx_*' 'core/effector/mtEffectModular.*' 'core/interface/sampleEditor/*' 'synth-open/tools/ui_shot/ce11_ptfx_sim.sh'
 job ce11_ptfx_sim sim 'bash synth-open/tools/ui_shot/ce11_ptfx_sim.sh | tail -4; test "${PIPESTATUS[0]}" = 0'
 # the MIDI remote key and pad state in the real Keys, ButtonsBaseImpl and midiRemote.cpp (host stand-ins, ASan and UBSan)
 covers 'remote_held_test|midi_pc_sim|midi_isr_*|imx_midi_*|imx_din_out_sim|synth_mpe_*' 'core/source/midiRemote.*' 'core/source/mtMidi*' 'core/source/mtPadBoard.*' 'core/source/mtKeyboardManager.*'
 job remote_held_test sim 'bash synth-open/tools/remote_held/remote_held_test.sh'
 # FX3 and FX4 playback (the 4 FX project switch): ranks 2 and 3 on sample, MIDI and synth tracks, the priority FX2 > FX1 > FX4 > FX3, the pairs
 covers 'fx34_*|fx_columns_sim' 'core/source/fx34.*' 'core/source/mtRoll.h'
 covers 'fx34_ui_sim' 'core/libs/NewDisplay/horizontalTracker.cpp' 'core/libs/NewDisplay/horizotnalTrackerControl.h' 'synth-open/tools/ui_shot/goldens/fx34/*'
 job fx34_play_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx34_play_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'patch_slots_sim' 'core/synth/*' 'synth-open/open_*' 'core/source/seqPatchRoll.h' 'core/interface/instrumentEditor/SynthEditor_slotdelete.inc'
 job patch_slots_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/patch_slots_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the stale ui_shot guard every ui_shot sim sources after its no-binary check (ui_shot/ui_shot_fresh.sh): a change to it selects every sim job
 covers '*_sim|regress_crashes' 'synth-open/tools/ui_shot/ui_shot_fresh.sh'
 # Fork ports 2.1.0: Micro-tune bend range and bend reset (fx_microtune_sim: OG and the Plus and Mini sims), MIDI Glide, Play Thru Loop, default pattern length
 covers 'fx_microtune_*|fx_glide_*|slice_loop_*|pat_length_*' 'core/source/mtSequencer_glide.inc' 'core/libs/Audio/play_memory*' 'core/FileManager/mtff_codec.h' 'core/FileManager/projectSidecar.cpp'
 job fx_microtune_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx_microtune_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job fx_microtune_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS fx_microtune_sim.sh > "$L/fx_microtune_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/fx_microtune_plus_sim.log" | head -12; tail -3 "$L/fx_microtune_plus_sim.log"; exit $mrc'
 job fx_microtune_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI fx_microtune_sim.sh > "$L/fx_microtune_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/fx_microtune_mini_sim.log" | head -12; tail -3 "$L/fx_microtune_mini_sim.log"; exit $mrc'
 job fx_glide_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx_glide_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job slice_loop_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/slice_loop_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job pat_length_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/pat_length_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job transpose_row_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/transpose_row_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # DJ Filter and ModFX on the Master: the page, the project.mtff keys djf.knob djf.res modfx.type modfx.send, the defaults and the load rules
 job master_djf_modfx_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/master_djf_modfx_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the same page and keys on the Tracker+ and the Mini sims (the same screen, places and keys, USER RULE parity)
 job master_djf_modfx_sim_plus sim 'BIN="$wt/build/ui-shot-plus-console-bridge/ui_shot" bash synth-open/tools/ui_shot/master_djf_modfx_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job master_djf_modfx_sim_mini sim 'BIN="$wt/build/ui-shot-mini-console-bridge/ui_shot" bash synth-open/tools/ui_shot/master_djf_modfx_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the whole render_sim on the Tracker+ and the Mini bridge sims (the shipped IMX stack, no AUDIO_NULL_IS_SILENCE): the Render Options bypass of the Delay, Reverb and ModFX is bit exact there too (poly-rel210-rendersim-imx)
 job render_sim_plus sim 'bash synth-open/tools/ui_shot/render_sim.sh "$wt/build/ui-shot-plus-console-bridge/ui_shot" | tail -3; test "${PIPESTATUS[0]}" = 0'
 job render_sim_mini sim 'bash synth-open/tools/ui_shot/render_sim.sh "$wt/build/ui-shot-mini-console-bridge/ui_shot" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # synth automation on the part's Pan, Gain and sends (ModKind kPart): the slot output reaches the engine's kAuto source, Off and a project load clear it
 job part_auto_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/part_auto_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # FX3 and FX4 of a pattern step (the 4 FX project switch): the sidecar files, undo, Parts, Save As, the stale rule, the cap. The compat sim builds ui_shot
 # of release-1.4.0-int and of tracker-ff-v1.3.0 from git archives into build/rel140-4fx/ the first time (about 2 minutes)
 job fx34_store_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx34_store_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the card layout (CE 1.1 /System or /.system, the old FF root, mixed, empty): card_layout_sim stages five cards and reads the scans and the patch folder back
 covers 'card_layout_sim' 'core/include/CardLayout.h' 'core/source/CardLayout.cpp' 'core/source/ThemeManager.cpp' 'core/libs/NewDisplay/snapshots.cpp' 'core/source/mtWavetableEnvelopes.cpp' 'core/effector/ptfx_manager.cpp' 'core/synth/Synth.cpp' 'synth-open/tools/ui_shot/card_layout_sim.sh'
 job card_layout_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/card_layout_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job save_fail_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/save_fail_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job fx34_compat_sim sim 'o=$(FX34_CACHE=${FX34_CACHE:-$RT_CACHE_DIR/fx34-hosts} bash synth-open/tools/ui_shot/fx34_compat_sim.sh 2>&1); rc=$?; echo "$o" | tail -3; [ $rc = 0 ] || echo "$o"; [ $rc = 0 ]'
 # the pattern editor side: FX bank, edit operations that carry FX3 and FX4, the cap popup, V and m marks and columns, the V/m move, byte equal goldens
 job fx34_ui_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx34_ui_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # which FX column a held button, Delete and paste act on (a Mic/Vol view paste crossed m and V before 4be287d)
 job fx_columns_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/fx_columns_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'parts_format_test' 'core/source/parts_format.h'
 job parts_format_test unit '"$T/parts_format_test"'
 # ALCO (the pinned engines set): the project Strum ramp depth, ALCO Chord Osc A and B, ALCO B and sub in the ramp (engines_para_check.sh, exit 2 = skipped, says why)
 job engines_para_check sim 'bash synth-open/tools/engines_para_check.sh "$PLUGDIR" "$out/engines-para"; erc=$?; [ "$erc" -eq 2 ] && exit 0; exit "$erc"'
 # every synth .plg of the pinned emu card through the firmware path on the bridge build, run by run against poly-engines emu_render.py
 # (ui_shot/bridge_check.sh --quick, emu parity T7, it replaced twin_render_check). Without a poly-engines checkout (ENG, default
 # ~/prj/poly-engines) or a pinned emu card (CARD, default ~/prj/poly/build/emu/current/card) the leg says SKIP and why, rc 0
 covers 'septfx_sim|fx34_compat_sim|wave_label_sim|oxide_tapefile_sim|bridge_check|microtune_chip_sim|microtune_scl_chip_sim|synth_part_arm|engines_para_check|imx_plug_test|plug_guest_test|cpu_rules_guest|plus_ttype_vel_sim*' 'Makefile'
 bc_eng=${ENG:-$HOME/prj/poly-engines}; . "$HERE/ui_shot/smoke_defaults.sh"; bc_card=${CARD:-$(smoke_card_dir)}   # RT_STANDIN=<dir> (card/ ptfx/) is the internal stand-in when StoreCI hangs
 if [ ! -f "$bc_eng/tools/emu_render.py" ]; then job bridge_check sim 'echo "bridge_check: SKIP (no poly-engines checkout with tools/emu_render.py at $bc_eng, set ENG)"'
 elif ! ls "$bc_card"/Plugins/Synth/*.plg >/dev/null 2>&1; then job bridge_check sim 'echo "bridge_check: SKIP (no pinned emu card with Plugins/Synth/*.plg at $bc_card, set CARD or run poly-devtools tools/mirror/emu-release.sh build)"'
 else job bridge_check sim 'ENG="$bc_eng" CARD="$bc_card" bash synth-open/tools/ui_shot/bridge_check.sh --quick "$out/bridge-check" > "$L/bridge_check.log" 2>&1; brc=$?; tail -2 "$L/bridge_check.log"; exit $brc'; fi
 # IMX port P5 H8: every synth .plg of the pinned emu card loaded by plug::imx::load into the IMX SDRAM slot (plus BRIDGE objects, Unicorn at
 # 0x80000000) byte equal to the MK66 placement. ALCO (33,216 B) is over the 32 KiB slot and allowed (IMX_TOOBIG_OK), any other too big fails
 job imx_plug_test sim 'CARD="$bc_card" bash synth-open/tools/ui_shot/imx_plug_test.sh "$L" | tail -4; exit "${PIPESTATUS[0]}"'
 # IMX port P7 H5: every synth .plg of that card but chip.plg attached in the plus_synth harness guest (the image's loader and PlugSynthVoice
 # over the closed libPolySynth), one note each renders non-silent (synth-open/tools/plus_synth/plug_guest_test.sh, SKIP without the card)
 job plug_guest_test sim 'CARD="$bc_card" PY="$PY" bash synth-open/tools/plus_synth/plug_guest_test.sh "$out/plug-guest" > "$L/plug_guest_test.log" 2>&1; pgrc=$?; tail -2 "$L/plug_guest_test.log"; exit $pgrc'
 # CE .psyn host of Tracker+ and Mini (2.1.0, core/synth/engines/PsynSynthVoice.cpp) in the same guest: a third-party .psyn (PSYN, default the OXIDE.psyn
 # built from the MIT SDK source by round poly-psyn-host-210, test content outside the repo) scans, attaches, plays, saves and reloads, bad, truncated,
 # wrong-version, oversized and factory files are refused with a popup text and no fault, a missing one is Missing (psyn_guest_test.sh, SKIP without PSYN)
 covers 'psyn_guest_test' 'core/synth/engines/PsynSynthVoice.*' 'core/synth/psyn/*' 'core/synth/Synth.cpp' 'core/synth/registry.cpp'
 job psyn_guest_test sim 'PY="$PY" bash synth-open/tools/plus_synth/psyn_guest_test.sh "${PSYN:-$HOME/prj/poly/build/poly-psyn-host-210/sdk/synth-plugin-sdk/build/OXIDE.psyn}" "$out/psyn-guest" > "$L/psyn_guest_test.log" 2>&1; psrc=$?; tail -2 "$L/psyn_guest_test.log"; exit $psrc'
 # ABI 1.5 cpu_rules on the IMX plugin loader (Tracker+ and Mini): a fake engine with rules attached through PlugSynthVoice in the same guest, what the Patch Vary
 # reads follows the module rule over the host table, the table where the module has none, an ABI 1.4 engine and a detached slot (cpu_rules_guest.sh; the pinned
 # card's btype.plg is v1.4.1, no rules: the PLG_NEW rows run when a btype.plg of ABI 1.5 is given)
 job cpu_rules_guest sim 'PLG_OLD="$bc_card/Plugins/Synth/btype.plg" PLG_NEW="${PLG_NEW:-}" PY="$PY" bash synth-open/tools/plus_synth/cpu_rules_guest.sh "$out/cpu-rules-guest" > "$L/cpu_rules_guest.log" 2>&1; crrc=$?; tail -2 "$L/cpu_rules_guest.log"; exit $crrc'
 # T-Type has no Volume parameter and needs the host gain to be the note velocity: the same step (Volume FX 10, 50, 100) on the original sim and the
 # Tracker+ and Mini sims (guest harness of this tree) must give byte identical WAVs, FM4 as the control (plus_ttype_vel_sim.sh, SKIP without the card
 # or a devtools checkout with the UISHOT_PLUS guards, DEVTOOLS_DIR)
 job plus_ttype_vel_sim sim 'CARD="$bc_card" bash synth-open/tools/ui_shot/plus_ttype_vel_sim.sh > "$L/plus_ttype_vel_sim.log" 2>&1; tvrc=$?; tail -3 "$L/plus_ttype_vel_sim.log"; exit $tvrc'
 # the mutant: the harness built from a PlugSynthVoice.cpp without the no-Volume gain must make that test RED (SKIP stays green, as above)
 job plus_ttype_vel_sim_mutant sim 'o=$(TTV_MUTANT=1 CARD="$bc_card" bash synth-open/tools/ui_shot/plus_ttype_vel_sim.sh PLUS || true); echo "$o" | tail -3; echo "$o" | tail -1 | grep -Eq "^plus_ttype_vel_sim: (RED|SKIP)"'
 # parity R2 row 1: every engine param destination of the Synth Automation on the 7 stock engines of the closed lib goes through Synth::autoDrive
 # and moves the lib's final value (or the value, held at rest by a macro modifier) and comes back (plus_autoparam_sweep.sh, own sim folder when needed)
job plus_autoparam_sweep sim 'bash synth-open/tools/ui_shot/plus_autoparam_sweep.sh > "$L/plus_autoparam_sweep.log" 2>&1; swrc=$?; tail -1 "$L/plus_autoparam_sweep.log"; exit $swrc'
job mini_autoparam_sweep sim 'MODEL=mini bash synth-open/tools/ui_shot/plus_autoparam_sweep.sh > "$L/mini_autoparam_sweep.log" 2>&1; swrc=$?; tail -1 "$L/mini_autoparam_sweep.log"; exit $swrc'
 # parity R2 row 2: the automation slots of a library patch saved by the Tracker+ / Mini sim read back by the original Tracker's patch codec, and a
 # patch that codec writes loads with the same slots in the sim (plus_auto_xcompat.sh, own sim folder when needed)
job plus_auto_xcompat sim 'bash synth-open/tools/ui_shot/plus_auto_xcompat.sh > "$L/plus_auto_xcompat.log" 2>&1; xcrc=$?; tail -1 "$L/plus_auto_xcompat.log"; exit $xcrc'
job mini_auto_xcompat sim 'MODEL=mini bash synth-open/tools/ui_shot/plus_auto_xcompat.sh > "$L/mini_auto_xcompat.log" 2>&1; xcrc=$?; tail -1 "$L/mini_auto_xcompat.log"; exit $xcrc'
 # 2.1.1: the LFO shapes from Exp Up on and the per slot Retrig on the Tracker+ / Mini part destination run path (plus_auto_shapes.sh, own sim folder when needed)
job plus_auto_shapes sim 'bash synth-open/tools/ui_shot/plus_auto_shapes.sh > "$L/plus_auto_shapes.log" 2>&1; shrc=$?; grep -A1 "^FAIL" "$L/plus_auto_shapes.log" | head -12; tail -1 "$L/plus_auto_shapes.log"; exit $shrc'
job mini_auto_shapes sim 'MODEL=mini bash synth-open/tools/ui_shot/plus_auto_shapes.sh > "$L/mini_auto_shapes.log" 2>&1; shrc=$?; grep -A1 "^FAIL" "$L/mini_auto_shapes.log" | head -12; tail -1 "$L/mini_auto_shapes.log"; exit $shrc'
 # delta round 2 (findings 5 6 8 10 13): the sample pin of Tracker+ (patch field 101) with the real oxide.plg and alco.plg in the guest: a CE root
 # pick beside a same-named /Waves file, a reopen on another /Waves list (label and sound), a file copied after a failed load, a cache hit pin,
 # Init / engine change / browser Cancel, an MK66 ALCO patch with two refs saved on Tracker+ (plus_pin_sim.sh, SKIP without the plugins)
 covers 'plus_pin_sim' 'core/synth/Synth_auto_imx.inc' 'core/synth/Synth_patchfx_imx.inc' 'core/synth/Synth.cpp' 'core/synth/engines/PlugSynthVoice.cpp' 'synth-open/plug_host.cpp' 'synth-open/plug_files*.h' 'synth-open/sample_slot.h' 'synth-open/wave_pin_codec.h' 'synth-open/tools/ui_shot/host_poke.cpp'
job plus_pin_sim sim 'PLUG_CARD="${PLUG_CARD:-$bc_card/Plugins/Synth}" bash synth-open/tools/ui_shot/plus_pin_sim.sh > "$L/plus_pin_sim.log" 2>&1; pprc=$?; tail -1 "$L/plus_pin_sim.log"; exit $pprc'
 # engine id alias (design poly-engine-id-design-1211, PR-4): a .patch with a foreign engine id (tracker-ce OXIDE 08 64, OpenTracker 3 D-Type 08 82 01) loads as the
 # engine of this unit on the real UI with the real oxide, dtype and phz plugins, the file stays as it is, ours is untouched (engine_alias_sim.sh, own cards, SKIP without
 # the plugins). Synthetic patches only: the sim saves its own default patch and the script rewrites field 1. alias_guest_test is the closed library's read pattern (T-I3)
 covers 'engine_alias_sim*' 'core/synth/AliasFs.h' 'core/synth/Synth.cpp' 'synth-open/engine_alias.h' 'synth-open/tools/ui_shot/engine_alias_sim.sh' 'synth-open/plug_host.cpp'
job engine_alias_sim_og sim 'KIT_SYNTH="${KIT_SYNTH:-$bc_card/Plugins/Synth}" bash synth-open/tools/ui_shot/engine_alias_sim.sh og > "$L/engine_alias_sim_og.log" 2>&1; earc=$?; tail -1 "$L/engine_alias_sim_og.log"; exit $earc'
job engine_alias_sim_plus sim 'KIT_SYNTH="${KIT_SYNTH:-$bc_card/Plugins/Synth}" bash synth-open/tools/ui_shot/engine_alias_sim.sh plus > "$L/engine_alias_sim_plus.log" 2>&1; earc=$?; tail -1 "$L/engine_alias_sim_plus.log"; exit $earc'
job engine_alias_sim_mini sim 'KIT_SYNTH="${KIT_SYNTH:-$bc_card/Plugins/Synth}" bash synth-open/tools/ui_shot/engine_alias_sim.sh mini > "$L/engine_alias_sim_mini.log" 2>&1; earc=$?; tail -1 "$L/engine_alias_sim_mini.log"; exit $earc'
 covers 'alias_guest_test' 'synth-open/tools/plus_synth/*' 'core/synth/AliasFs.h' 'synth-open/engine_alias.h'
job alias_guest_test sim 'PY="$PY" bash synth-open/tools/plus_synth/alias_guest_test.sh "$out/alias-guest" > "$L/alias_guest_test.log" 2>&1; agrc=$?; tail -1 "$L/alias_guest_test.log"; exit $agrc'
 # parity R1 row 26: the mono OpenTracker Sample Editor effects (card .ptfx under the bridge) process both channels of a stereo sample on the
 # Tracker+ and the Mini sims, bit exact per channel against the mono runs and the same lengths on both models (plus_otedit_stereo.sh, builds its
 # own sim folder when no smoke build is there, SKIP without the effects or a devtools checkout with the UISHOT_PLUS guards)
job plus_otedit_stereo sim 'bash synth-open/tools/ui_shot/plus_otedit_stereo.sh > "$L/plus_otedit_stereo.log" 2>&1; oerc=$?; tail -1 "$L/plus_otedit_stereo.log"; exit $oerc'
job mini_otedit_stereo sim 'MODEL=mini bash synth-open/tools/ui_shot/plus_otedit_stereo.sh > "$L/mini_otedit_stereo.log" 2>&1; oerc=$?; tail -1 "$L/mini_otedit_stereo.log"; exit $oerc'
 # plugin engines on Tracker+ and Mini with the features of the original Tracker: the plus_synth guest rows (bend, tuning, Scala degrees, MIDI Chord
 # paraphony, note ids, New note action, plus_synth/plug_parity_sim.sh) and the same features through the real UI and sequencer on the plus and the
 # mini sim (MIDI Chord at Para, New note action and the NNA FX, two tracks on one pitch, MPE in per note, the Scala mirror: plug_parity_ui_sim.sh)
 # Engine switch (our open ACD FAT VAP WTFM PERC as plugins on Tracker+ and Mini, project files carry the stock numbers): pick, save, reopen, the original's sim, the base,
 # older firmware, the OG question and its immediate answer, Project Settings > Use our synths (synth-open/tools/ui_shot/engine_switch_sim.sh, builds the five plugins with TOOLCHAIN when missing, SKIPs the base and old sims that are not built)
 covers 'engine_switch_sim*' 'core/interface/configEditor/*' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h' 'core/FileManager/WorkspaceProjectLoad.cpp' 'core/FileManager/fileManagerProject.cpp' 'core/synth/synth_engineset.h' 'core/include/ff_hooks.h' 'synth-open/tools/ui_shot/goldens/engine_switch/*'
 job engine_switch_sim sim 'bash synth-open/tools/ui_shot/engine_switch_sim.sh > "$L/engine_switch_sim.log" 2>&1; esrc=$?; tail -1 "$L/engine_switch_sim.log"; exit $esrc'
 # the same on the Mini sim when an earlier job left it built (the product is the only difference of the build)
 job engine_switch_sim_mini sim 'm="$wt/build/ui-shot-mini-console-bridge/ui_shot"; if [ -x "$m" ]; then BASE_PLUS=none OLD_PLUS=none OLD_OG=none BASE_OG=none bash synth-open/tools/ui_shot/engine_switch_sim.sh "$m" > "$L/engine_switch_sim_mini.log" 2>&1; esrc=$?; tail -1 "$L/engine_switch_sim_mini.log"; exit $esrc; else echo "engine_switch_sim_mini: SKIP (no Mini sim built)"; fi'
 # the FF mark on the logos of ours (picker and patch editor, all five engines on the original, Tracker+ and Mini; needs the three sims built, RED otherwise)
 covers 'ff_logo_shots' 'core/libs/NewDisplay/*' 'core/interface/instrumentEditor/*' 'synth-open/plug/ours/*' 'synth-open/plug/build_ours.py'
 job ff_logo_shots sim 'bash synth-open/tools/ui_shot/ff_logo_shots.sh "$out/ff-logos" > "$L/ff_logo_shots.log" 2>&1; flrc=$?; tail -1 "$L/ff_logo_shots.log"; exit $flrc'
 # the plain PLATFORM=IMX host sims build the same Config and Synth files as the bridge sims: an IMX only change there must compile out of them too (round 3 regression)
 covers 'microtune_*_plus_sim|microtune_*_mini_sim|tuning_label_plus_sim|tuning_label_mini_sim|tuning_reset_plus_sim|tuning_reset_mini_sim|imx_midi_mpe_*' 'core/interface/configEditor/*' 'core/synth/Synth.*' 'core/include/ff_hooks.h'
 job plug_parity_sim sim 'PLG_DIR="$PLUGDIR" PY="$PY" OUT="$out/plug-parity" bash synth-open/tools/plus_synth/plug_parity_sim.sh > "$L/plug_parity_sim.log" 2>&1; pprc=$?; tail -1 "$L/plug_parity_sim.log"; exit $pprc'
 for p in plus mini; do
   job plug_parity_ui_$p sim 'PRODUCT='$p' PLG_DIR="$PLUGDIR" PY="$PY" OUT="$out/plug-parity-ui-'$p'" bash synth-open/tools/ui_shot/plug_parity_ui_sim.sh > "$L/plug_parity_ui_'$p'.log" 2>&1; pprc=$?; tail -1 "$L/plug_parity_ui_'$p'.log"; exit $pprc'
 done
 # the New note row of the Synth page for plugin engine parts on Tracker+ and Mini (plug_nna_page_sim.sh, the file rows use the plain sim)
 for p in plus mini; do
   job plug_nna_page_$p sim 'PRODUCT='$p' PLG_DIR="$PLUGDIR" PY="$PY" OGBIN="$wt/build/ui-shot/ui_shot" OUT="$out/plug-nna-page-'$p'" bash synth-open/tools/ui_shot/plug_nna_page_sim.sh > "$L/plug_nna_page_'$p'.log" 2>&1; pprc=$?; tail -1 "$L/plug_nna_page_'$p'.log"; exit $pprc'
 done
 # the same part path as Cortex-M4 code in the emulator (the soft clip is a fused multiply-add: the compiler decides the last bit)
 if [ -n "$TOOLCHAIN" ] && "$PY" -c 'import unicorn' 2> /dev/null; then
   job synth_part_arm sim 'PYTHON=$PY sh synth-open/tools/audio_opt/run_synth_part_arm.sh 3000'
 else echo "synth_part_arm: skipped (no TOOLCHAIN or no unicorn module in $PY)"; fi
 # the Tracker+ and Mini sims (host, the same plus_smoke.sh and mini_smoke.sh the RC kit runs, imx_check.sh is their step 11) and the real compiler's own
 # -Werror=extra pass over the IMX core compile lines, which run_tests and the native gate steps do not catch. TIER=changed selects them when core/ or the IMX
 # sim inputs change (not an owner: an unowned core path still falls back)
 covers 'plus_smoke|mini_smoke' 'synth-open/tools/ui_shot/imx_check.sh' 'synth-open/tools/ui_shot/imx_gcc_pass.py' 'synth-open/tools/ui_shot/imx_defs_exceptions.txt' 'synth-open/tools/ui_shot/imx_stub/*' 'synth-open/tools/ui_shot/imx_store_sim.sh' 'synth-open/tools/ui_shot/ext_imx_rows.sh'
 # the Tracker+ and Mini rows of save_fail_sim.sh (slot .bak B1 B2) run in plus_smoke and mini_smoke, the save_fail_sim job is the original Tracker
 covers 'plus_smoke|mini_smoke' 'synth-open/tools/ui_shot/save_fail_sim.sh'
 # IMX platform sources and the crash report context reader: no host sim compiles them, only make plus and make mini do (the container gate), so the
 # selection prints no job for them and does not fall back to the full suite. mini_smoke still runs on any platforms/imx change (imx input rule above)
 covers '@img' 'platforms/imx/source/*' 'platforms/imx/startup/*' 'platforms/imx/3rdparty/*' 'core/source/CrashContext.cpp'
 # the emulator pin parity and mirror steps (8) go stale with every commit until the pin is rebuilt: only TIER=rc (the kit re-pins first) runs them
 pin_skip=1; [ "$RC_RUN" = 1 ] && pin_skip=0
 job plus_smoke sim 'PLUS_SMOKE_NO_PIN=$pin_skip bash synth-open/tools/ui_shot/plus_smoke.sh > "$L/plus_smoke.log" 2>&1; psrc=$?; tail -3 "$L/plus_smoke.log"; exit $psrc'
 job mini_smoke sim 'MINI_SMOKE_NO_PIN=$pin_skip bash synth-open/tools/ui_shot/mini_smoke.sh > "$L/mini_smoke.log" 2>&1; msrc=$?; tail -3 "$L/mini_smoke.log"; exit $msrc'
 covers 'chord_match_test*|strum_roll_test*|strum_recog_sim|follow_chord_test*' 'core/source/mtChord*' 'core/source/mtRoll.h' 'core/source/mtFollowChord*' 'core/source/mtSequencer_chord.cpp'
 job chord_match_test unit '"$T/chord_match_test"'
 job chord_match_test_san unit '"$T/chord_match_test_san"'
 job strum_roll_test unit '"$T/strum_roll_test"'
 job strum_roll_test_san unit '"$T/strum_roll_test_san"'
 # the same on the real UI: record join and Capture write the roll of a chord as a Strum FX in the other slot (ui_shot)
 job strum_recog_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/strum_recog_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'scale_snap_*|pattern_gen_test*|microtune_*' 'core/source/scales.*' 'core/source/mtPatternGen.*' 'synth-open/tools/scale_stub/*' 'core/source/mtSequencer_snap.inc'
 job scale_snap_test unit '"$T/scale_snap_test"'
 # Scale snap and the Tape FX on the real sequencer and audio callback (plain ui_shot of this tree, built above, no plugin): the stored setting and MIDI notes,
 # the pitch of sample tracks per snap mode (voice tap), every Tape value 1-128 measured on sample and synth tracks (about 80 s for the three), the Tape rows
 job scale_snap_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/scale_snap_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job scale_snap_sample_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/scale_snap_sample_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'microtune_*|mtscala_test*' 'synth-open/tools/ui_shot/microtune_p3_lib.sh' 'core/source/mtScala.h' 'core/source/mtTuning.h' 'core/source/mtTuneScale.*'
job microtune_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_synth_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_synth_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job mtscala_test unit '"$T/mtscala_test"'
job mtscala_test_san unit '"$T/mtscala_test_san"'
 # Prepare for Oscillator (sample editor Osc Prep): detect, resample, level match and loop points on synthetic tones, noise and the point grid
 covers 'osc_prep_*' 'core/effector/osc_prep.*' 'core/effector/mtEffectOscPrep.*' 'synth-open/tools/osc_prep_test/*'
 # the effect table and the effect list (built in rows, moved .ptfx rows, card rows): septfx_sim reads every row and applies the moved ones, osc_prep_sim the last built in row
 covers 'septfx_sim|osc_prep_sim' 'core/effector/mtSampleEditorEngine.*' 'core/effector/ptfx_manager.*'
job osc_prep_test unit 'make -s -C synth-open/tools/osc_prep_test test | tail -2; test "${PIPESTATUS[0]}" = 0'
job osc_prep_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/osc_prep_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_scl_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_scl_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_scl_synth_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_scl_synth_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_scl_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh PLUS > "$L/microtune_scl_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_scl_plus_sim.log" | head -12; tail -3 "$L/microtune_scl_plus_sim.log"; exit $mrc'
job microtune_scl_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh MINI > "$L/microtune_scl_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_scl_mini_sim.log" | head -12; tail -3 "$L/microtune_scl_mini_sim.log"; exit $mrc'
job projset_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/projset_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'recjoin_cursor_sim|recjoin_kit_sim*' 'core/source/mtSequencer*' 'core/source/mtChord.*' 'core/source/mtRoll.h' 'core/source/mtConfig.cpp' 'core/source/mtStructs.h' 'core/interface/configEditor/*'
# Record join (tracker-ff#4): the rule with one and several armed tracks, kits, the Config row, no approximate chord, a triad note by note, a roll across a step boundary (C2 and C4 go RED without ce51ac5c)
job recjoin_cursor_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/recjoin_cursor_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job recjoin_kit_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/recjoin_kit_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
# the mutant: the kit rows see a pitched engine (what the 2.0.0 RC 2 code saw on a kit), so the kit triad rows must be RED
job recjoin_kit_sim_mutant sim 'o=$(RJK_MUTANT=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/recjoin_kit_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  K PERC C E G: three tracks, no chord FX"'
job tuning_label_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tuning_label_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job tuning_label_plus_sim sim 'SCRIPT=tuning_label_sim.sh bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh PLUS > "$L/tuning_label_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_label_plus_sim.log" | head -12; tail -3 "$L/tuning_label_plus_sim.log"; exit $mrc'
job tuning_label_mini_sim sim 'SCRIPT=tuning_label_sim.sh bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh MINI > "$L/tuning_label_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_label_mini_sim.log" | head -12; tail -3 "$L/tuning_label_mini_sim.log"; exit $mrc'
job tuning_reset_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tuning_reset_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job tuning_reset_plus_sim sim 'SCRIPT=tuning_reset_sim.sh bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh PLUS > "$L/tuning_reset_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_reset_plus_sim.log" | head -12; tail -3 "$L/tuning_reset_plus_sim.log"; exit $mrc'
job tuning_reset_mini_sim sim 'SCRIPT=tuning_reset_sim.sh bash synth-open/tools/ui_shot/microtune_scl_imx_sim.sh MINI > "$L/tuning_reset_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_reset_mini_sim.log" | head -12; tail -3 "$L/tuning_reset_mini_sim.log"; exit $mrc'
job microtune_names_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_names_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_names_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS microtune_names_sim.sh > "$L/microtune_names_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_names_plus_sim.log" | head -12; tail -3 "$L/microtune_names_plus_sim.log"; exit $mrc'
job microtune_names_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI microtune_names_sim.sh > "$L/microtune_names_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_names_mini_sim.log" | head -12; tail -3 "$L/microtune_names_mini_sim.log"; exit $mrc'
 covers 'tuning_degree_label_sim|tuning_degree_label_plus_sim|tuning_degree_label_mini_sim' 'core/libs/NewDisplay/tracker.cpp' 'core/libs/NewDisplay/trackerControl.h'
job tuning_degree_label_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tuning_degree_label_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job tuning_degree_label_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS tuning_degree_label_sim.sh > "$L/tuning_degree_label_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_degree_label_plus_sim.log" | head -12; tail -3 "$L/tuning_degree_label_plus_sim.log"; exit $mrc'
job tuning_degree_label_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI tuning_degree_label_sim.sh > "$L/tuning_degree_label_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/tuning_degree_label_mini_sim.log" | head -12; tail -3 "$L/tuning_degree_label_mini_sim.log"; exit $mrc'
job microtune_snap_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_snap_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_snap_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS microtune_snap_sim.sh > "$L/microtune_snap_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_snap_plus_sim.log" | head -12; tail -3 "$L/microtune_snap_plus_sim.log"; exit $mrc'
job microtune_snap_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI microtune_snap_sim.sh > "$L/microtune_snap_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_snap_mini_sim.log" | head -12; tail -3 "$L/microtune_snap_mini_sim.log"; exit $mrc'
job microtune_fine_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_fine_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_fine_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS microtune_fine_sim.sh > "$L/microtune_fine_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_fine_plus_sim.log" | head -12; tail -3 "$L/microtune_fine_plus_sim.log"; exit $mrc'
job microtune_chord_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/microtune_chord_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_chord_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS microtune_chord_sim.sh > "$L/microtune_chord_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_chord_plus_sim.log" | head -12; tail -3 "$L/microtune_chord_plus_sim.log"; exit $mrc'
job microtune_chord_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI microtune_chord_sim.sh > "$L/microtune_chord_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/microtune_chord_mini_sim.log" | head -12; tail -3 "$L/microtune_chord_mini_sim.log"; exit $mrc'
job microtune_chip_sim sim 'PLG_DIR="$PLUGDIR" bash synth-open/tools/ui_shot/microtune_chip_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
job microtune_scl_chip_sim sim 'PLG_DIR="$PLUGDIR" bash synth-open/tools/ui_shot/microtune_scl_chip_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job tape_range_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tape_range_sim.sh > "$L/tape_range_sim.out" 2>&1; r=$?; grep -A1 -E "^(FAIL|LENBAD)" "$L/tape_range_sim.out"; tail -3 "$L/tape_range_sim.out"; test "$r" = 0'
 job tape_fx_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tape_fx_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # The FX step popup with Description on, every FX, OG and Tracker+ sim (fix/fx-desc-budget guard): the display list budget (cDisplay::step3) silently drops
 # the FX list or the description text, the base build lost the list in 47 of 73 shots. ffmpeg crop + signalstats, a few seconds. It makes build/ui-shot-plus itself
 covers 'fxpopup_sweep' 'core/libs/NewDisplay/*' 'core/interface/core/interfaceFxDesc.h' 'core/interface/core/interfacePopups.*' 'core/interface/patternEditor/fPatternEdit.cpp'
 job fxpopup_sweep sim 'bash synth-open/tools/ui_shot/fxpopup_sweep.sh "$wt/build/ui-shot/ui_shot" "" "$out/fxpopup-sweep" | tail -14; test "${PIPESTATUS[0]}" = 0'
 # Tables (Table lite): N, V and the row FX on a sample track (voice tap, amp gain) and a synth part, the TBL step FX, per track position, project.mtff keys
 covers 'tables_sim' 'core/source/tables*.h' 'core/source/tables_run.inc' 'synth-open/tools/ui_shot/tables_recipes.py' 'synth-open/tools/ui_shot/tables_restart_rows.sh'
 job tables_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/tables_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the user guide recipes T1-T6 (section 21 of tables_sim.sh, sample instrument) on the Tracker+ and the Mini sim: TABLES_ONLY=recipes, the Table page goldens are OG screens
 covers 'tables_sim_plus|tables_sim_mini' 'core/source/tables*.h' 'core/source/tables_run.inc' 'synth-open/tools/ui_shot/tables_sim.sh' 'synth-open/tools/ui_shot/tables_recipes.py'
 job tables_sim_plus sim 'TABLES_ONLY=recipes bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS tables_sim.sh > "$L/tables_sim_plus.log" 2>&1; trc=$?; grep -A1 "^FAIL" "$L/tables_sim_plus.log" | head -12; tail -3 "$L/tables_sim_plus.log"; exit $trc'
 job tables_sim_mini sim 'TABLES_ONLY=recipes bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI tables_sim.sh > "$L/tables_sim_mini.log" 2>&1; trc=$?; grep -A1 "^FAIL" "$L/tables_sim_mini.log" | head -12; tail -3 "$L/tables_sim_mini.log"; exit $trc'
 # 2.1.1: the table FX of a synth part restart with the table at a new note and TBL 0 on a later note leaves nothing on (section 17 rows of tables_restart_rows.sh)
covers 'tables_restart_plus|tables_restart_mini' 'core/source/tables*.h' 'core/source/tables_run.inc' 'synth-open/tools/ui_shot/tables_sim.sh' 'synth-open/tools/ui_shot/tables_restart_rows.sh'
job tables_restart_plus sim 'TABLES_ONLY=restart bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS tables_sim.sh > "$L/tables_restart_plus.log" 2>&1; trc=$?; grep -A1 "^FAIL" "$L/tables_restart_plus.log" | head -12; tail -3 "$L/tables_restart_plus.log"; exit $trc'
job tables_restart_mini sim 'TABLES_ONLY=restart bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI tables_sim.sh > "$L/tables_restart_mini.log" 2>&1; trc=$?; grep -A1 "^FAIL" "$L/tables_restart_mini.log" | head -12; tail -3 "$L/tables_restart_mini.log"; exit $trc'
 # Linked stereo track pairs (core/source/stereoPairs.h): unlinked == the previous tip when BASE_BIN names its ui_shot, a mono sample on a pair == a centred mono track, L and R of a stereo .pti, the follower, project.mtff keys
 # MIDI input in the audio interrupt never redraws the pattern view (core/source/mtMidi.cpp midiUiUpdate): the preempt point race row
 job midi_isr_race_sim sim 'bash synth-open/tools/ui_shot/midi_isr_race_sim.sh "$wt/build/ui-shot/ui_shot" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # MIDI input caps in the audio interrupt (poly-midi-isr-harden round 2): 32 USB events and 1,000 us per block, leftovers in order (U1..U5), the external clock catch-up cap and its backlog (C1..C5)
 job midi_isr_cap_sim sim 'bash synth-open/tools/ui_shot/midi_isr_cap_sim.sh "$wt/build/ui-shot/ui_shot" | tail -4; test "${PIPESTATUS[0]}" = 0'
 # Review 2.1 round 4, state the audio interrupt shares with the main loop (preempt points inside the masked writes): Stop, MIDI learn edits, the groove slot write,
 # setRefreshBit, the MIDI remote queue (EXTHOOKS=1 sim), Synth Play pads, MPE out set
 covers 'isr_share_sim' 'core/include/ff_host_seam.h' 'core/FileManager/projectSidecar.cpp' 'core/interface/configEditor/*' 'core/interface/synthPlay/*' 'core/interface/core/interfaceInputs.cpp' 'core/source/midiLearn.h' 'core/source/midiRemote.*' 'core/source/mtMidi*' 'core/source/mtSequencer*' 'core/AudioEngine/mtAudioEngine.*'
 job isr_share_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" EXT_BIN="$out/ui-shot-ext/ui_shot" bash synth-open/tools/ui_shot/isr_share_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the Patch FX config swap of the Tracker+ (R2-8) on the BRIDGE=1 plus sim (BRIDGE_PLUS_JOBS), the plain rows again on the way
 covers 'isr_share_sim_plus' 'core/synth/Synth_patchfx_imx.inc' 'core/synth/Synth.cpp'
 job isr_share_sim_plus sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" PLUS_BIN="$wt/build/ui-shot-plus-console-bridge/ui_shot" bash synth-open/tools/ui_shot/isr_share_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # R2-14: the MK66 MIDI clock timer (priority 0) drops a USB MIDI write with no free packet instead of spinning up to 40 ms
 covers 'usb_midi_nowait_test' 'platforms/mk66/3rdparty/teensy_core/usb_midi.c' 'platforms/mk66/source/TimerImpl.cpp'
 job usb_midi_nowait_test unit 'sh synth-open/tools/usb_midi_nowait/usb_midi_nowait_test.sh | tail -1 | grep -q PASS$'
 # Review 2.1 round 5, finding 8: the second fault within 60 s halts only on the boot a fault restart began (the boot cause latch of both
 # platforms, the real ffFaultBootTake / stopAndRecord cut out of the sources), interrupts off first on the original
 covers 'fault_boot_test' 'platforms/mk66/source/PlatformImpl.cpp' 'platforms/mk66/3rdparty/teensy_core/mk20dx128.c' 'platforms/imx/source/FaultRestart.cpp' 'platforms/imx/startup/startup_mimxrt1051.cpp'
 job fault_boot_test unit 'sh synth-open/tools/fault_boot/fault_boot_test.sh | tail -1 | grep -q PASS$'
 # R2-1: Tracker+ / Mini new (std::nothrow) returns null on a full heap, never the malloc guard's spin (PlatformTrackerIMX.cpp, cut out)
 covers 'nothrow_test' 'platforms/imx/source/PlatformTrackerIMX.cpp|synth-open/plug_host.cpp|synth-open/tools/ui_shot/host_heapmodel.cpp'
 job nothrow_test unit 'sh synth-open/tools/imx_parity/nothrow_test.sh | tail -1 | grep -q PASS$'
 # R2-22: the Tracker+ / Mini fault mute ends with the cycle counter stopped (a fault before timeControl.init), output_i2s.cpp cut out
 covers 'fault_mute_test' 'platforms/imx/3rdparty/Audio/output_i2s.cpp'
 job fault_mute_test unit 'sh synth-open/tools/imx_parity/fault_mute_test.sh | tail -1 | grep -q PASS$'
 # R2-16: the Tracker+ / Mini clean reset drops the insert and module start markers first (PlatformImpl::resetMCU cut out)
 covers 'reset_clean_test' 'platforms/imx/source/PlatformImpl.cpp'
 job reset_clean_test unit 'sh synth-open/tools/imx_parity/reset_clean_test.sh | tail -1 | grep -q PASS$'
 # R2-3: Tracker+ / Mini take a lost USB bus (bus reset, detach, re-enumeration) through UsbMidiImpl::takeBusLost (composite.c cut out)
 covers 'bus_lost_test' 'platforms/imx/usb/composite.c' 'platforms/imx/source/UsbMidiImpl.*'
 job bus_lost_test unit 'sh synth-open/tools/imx_parity/bus_lost_test.sh | tail -1 | grep -q PASS$'
 # the DIN MIDI out TX ring in the audio interrupt (platforms/mk66/3rdparty/teensy_core/serial5.c, host stand-ins): full ring drops, counts, cuts the message, the next status goes through
 covers 'serial5_drop_test' 'platforms/mk66/3rdparty/teensy_core/serial5.c'
 job serial5_drop_test sim 'bash synth-open/tools/serial5_drop/serial5_drop_test.sh'
 # OG hardening helpers against fake hardware (poly-og-hw-hardening): the FT812 bring-up waits (22 min hang before, bounded and retried now) and the I2C bus clear (old 16 unpaced edges vs a stuck slave, 9 paced clocks + STOP now)
 covers 'og_hw_hardening_test' 'platforms/mk66/3rdparty/FT812/ft_boot_wait.h' 'core/include/I2cBusRecovery.h' 'core/include/HwHealth.h' 'synth-open/tools/og_hw_hardening/*'
 job og_hw_hardening_test sim 'env -u BASE bash synth-open/tools/og_hw_hardening/og_hw_hardening_test.sh | tail -14; test "${PIPESTATUS[0]}" = 0'
 covers 'stereo_pairs_sim' 'core/source/stereoPairs.h' 'core/interface/configEditor/configMenu_proj*' 'synth-open/tools/ui_shot/goldens/stereopairs/*'
 job stereo_pairs_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/stereo_pairs_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the Track Settings overview (the fourth Master stop): the script builds the plain ui_shot of its product itself
 covers 'track_settings_sim*' 'synth-open/track_ui.*' 'core/interface/masterParams/*' 'core/libs/NewDisplay/tableGrid*' 'synth-open/plug_ui_nav.h' 'synth-open/tools/ui_shot/track_settings_sim.sh'
 job track_settings_sim sim 'PRODUCT=og bash synth-open/tools/ui_shot/track_settings_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job track_settings_sim_plus sim 'PRODUCT=plus bash synth-open/tools/ui_shot/track_settings_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job track_settings_sim_mini sim 'PRODUCT=mini bash synth-open/tools/ui_shot/track_settings_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # every refusal notice clears itself (showInfoNotice, 1.5 s), the stuck modal boxes of the old showInfoPopup sites, with a negative control
 covers 'notice_clear_sim*' 'core/interface/core/interfacePopups.*' 'core/interface/configEditor/*' 'synth-open/track_ui.*' 'synth-open/tools/ui_shot/notice_clear_sim.sh' 'synth-open/tools/ui_shot/host_poke_fx34_store.cpp'
 job notice_clear_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/notice_clear_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job pattern_gen_test unit '"$T/pattern_gen_test"'
 job pattern_gen_test_san unit '"$T/pattern_gen_test_san"'
 job follow_chord_test unit '"$T/follow_chord_test"'
 job follow_chord_test_san unit '"$T/follow_chord_test_san"'
 job plug_abi_ids_test unit '"$T/plug_abi_ids_test"'
 covers 'synth_play_*|synth_rec_*|perform_pages_sim|synth_mpe_*' 'core/source/synthPlayRouter.*' 'core/source/synthPlayRec.*' 'core/interface/synthPlay/*' 'core/interface/performanceMode/*'
 job synth_play_test unit '"$T/synth_play_test"'
 job synth_play_test_san unit '"$T/synth_play_test_san"'
 # the Synth play page on the real UI, router, shim and engines: entry, 8 voices, sustain, CC 123, bend range, exit, transport gate, the stop confirm, settings
 job synth_rec_test unit '"$T/synth_rec_test"'
 job synth_rec_test_san unit '"$T/synth_rec_test_san"'
 # every screen and Config group opened stopped and while a pattern plays, F1-F8 on each (null reads: Sample Editor first opened behind the stop-the-pattern popup, Config rows without a description)
 job screens_play_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/screens_play_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
# regression checks of two ui_shot problems and the synth patch editor bounds (SampleLoad listing, an unopenable folder, the FT812 context leak, enum list out of memory, bad param and macro ids): exit code = failed checks, 99 = no ui_shot
 job regress_crashes sim 'bash synth-open/tools/ui_shot/regress_crashes.sh "$wt/build/ui-shot/ui_shot" | tail -9; test "${PIPESTATUS[0]}" = 0'
 job synth_play_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_play_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the voice line shows the degree names of an active tuning (the pattern editor's helper), RED on the 12-TET formatter, on the original, Tracker+ and Mini simulators
 covers 'synthplay_tuning_names_*' 'core/interface/synthPlay/*' 'core/source/synthPlayRouter.*' 'core/source/mtNoteName.h' 'core/source/mtTuning.h' 'core/source/mtTuneScale.*' 'core/source/mtScala.h' 'synth-open/tools/ui_shot/microtune_p3_lib.sh'
 job synthplay_tuning_names_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synthplay_tuning_names_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job synthplay_tuning_names_plus_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS synthplay_tuning_names_sim.sh > "$L/synthplay_tuning_names_plus_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/synthplay_tuning_names_plus_sim.log" | head -12; tail -3 "$L/synthplay_tuning_names_plus_sim.log"; exit $mrc'
 job synthplay_tuning_names_mini_sim sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI synthplay_tuning_names_sim.sh > "$L/synthplay_tuning_names_mini_sim.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/synthplay_tuning_names_mini_sim.log" | head -12; tail -3 "$L/synthplay_tuning_names_mini_sim.log"; exit $mrc'
 # MPE IN phase 1 on the real UI and engines: a 3 note chord with independent bends (zero-crossing pitch), pressure on one voice, the 16th note stealing, note off after stealing, master bend, zone Off equal to the firmware before MPE (golden), a 1,500 events/s burst, RPN 6 and RPN 0
 # Capture on the real UI: the ring, the take file, and the card file pool (24 slots like the unit, section 16.9): a take file that keeps a slot after it closes locked every later file open on the unit, so the sim goes RED on a leaked slot or a refused open
 covers 'capture_sim*' 'core/source/mtCapture.h' 'core/source/mtSequencer_capture*.cpp' 'core/FileManager/fileManager.h' 'core/FileManager/fileManagerPattern.cpp' 'core/FileManager/fileManagerUndo.cpp' 'core/source/parts.*' 'core/source/parts_format.h' 'synth-open/tools/ui_shot/goldens/capture/*'
 job capture_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
# the direct write rows of capture_sim.sh must go RED when the thing they guard is not done (CAP_MUTANT, see the sim): each mutant RED and its own row failing
job capture_sim_mut_off sim 'o=$(CAP_MUTANT=off CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  capture: the notes land where they were played"'
job capture_sim_mut_nopress sim 'o=$(CAP_MUTANT=nopress CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  re-press: the first press wrote 4 steps"'
job capture_sim_mut_noundo sim 'o=$(CAP_MUTANT=noundo CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  undo: one Undo takes the second press back"'
job capture_sim_mut_nopat sim 'o=$(CAP_MUTANT=nopat CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  another pattern: pattern 2 is empty"'
job capture_sim_mut_twice sim 'o=$(CAP_MUTANT=twice CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  re-press: the second press in the same pattern leaves exactly the same steps"'
job capture_sim_mut_emptynote sim 'o=$(CAP_MUTANT=emptynote CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  empty take: the press writes nothing"'
job capture_sim_mut_nocopy sim 'o=$(CAP_MUTANT=nocopy CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  copy buffer: and it holds"'
job capture_sim_mut_nohint sim 'o=$(CAP_MUTANT=nohint CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  destination: no armed track, the notes came in on"'
job capture_sim_mut_pastend sim 'o=$(CAP_MUTANT=pastend CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  take past the end of the pattern"'
job capture_sim_mut_nocollide sim 'o=$(CAP_MUTANT=nocollide CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  collision: the captured note wins"'
job capture_sim_mut_spillcap sim 'o=$(CAP_MUTANT=spillcap CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill cap:"'
job capture_sim_mut_spillundo sim 'o=$(CAP_MUTANT=spillundo CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill undo:"'
job capture_sim_mut_spillorder sim 'o=$(CAP_MUTANT=spillorder CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill order:"'
job capture_sim_mut_spillparts sim 'o=$(CAP_MUTANT=spillparts CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill while a Part plays:"'
job capture_sim_mut_spillelse sim 'o=$(CAP_MUTANT=spillelse CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill re-press:"'
job capture_sim_mut_spillsame sim 'o=$(CAP_MUTANT=spillsame CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill same pattern: the second press on pattern 1 rewrites pattern 1 and the first block"'
job capture_sim_mut_spillgrow sim 'o=$(CAP_MUTANT=spillgrow CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill same pattern, longer take: the block grows by the pattern it needs"'
job capture_sim_mut_spilloff sim 'o=$(CAP_MUTANT=spilloff CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill note off across: the OFFs of the notes of patterns 1 and 2"'
job capture_sim_mut_spillend sim 'o=$(CAP_MUTANT=spillend CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  note off past the last pattern: the OFF lands on the last step of the last pattern"'
job capture_sim_mut_nopace sim 'o=$(CAP_MUTANT=nopace CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill pace:"'
job capture_sim_mut_repundo sim 'o=$(CAP_MUTANT=repundo CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  re-press undo:"'
job capture_sim_mut_landexact sim 'o=$(CAP_MUTANT=landexact CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  landing: a note played at pos 37"'
job capture_sim_mut_landsong sim 'o=$(CAP_MUTANT=landsong CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  landing in a song: the first note is in pattern 1"'
job capture_sim_mut_nogrow sim 'o=$(CAP_MUTANT=nogrow CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  growth: the pattern doubles to the length that holds the take"'
job capture_sim_mut_nocopytrk sim 'o=$(CAP_MUTANT=nocopytrk CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill copy: a pattern with notes on other tracks"'
job capture_sim_mut_noblk sim 'o=$(CAP_MUTANT=noblk CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  spill cap:"'
job capture_sim_mut_nodouble sim 'o=$(CAP_MUTANT=nodouble CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  grow and repeat: a take to step 42 doubles the pattern to 64"'
job capture_sim_mut_norepeat sim 'o=$(CAP_MUTANT=norepeat CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  grow and repeat: a take to step 42 doubles the pattern to 64, the drum track"'
job capture_sim_mut_stoprep sim 'o=$(CAP_MUTANT=stoprep CAP_SKIP16=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/capture_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -qF "FAIL  grow, transport stopped: the pattern doubles to 64"'
 job synth_mpe_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_mpe_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the same sim with the zone forced off must go RED: a sim that cannot fail proves nothing
 job synth_mpe_sim_mutant sim 'o=$(MPE_MUTANT=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_mpe_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED"'
 job synth_mpe_sim_m9_mutant sim 'o=$(M9_MUTANT=1 UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_mpe_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -q "^FAIL  M9"'
 # the whole Synth play sim in the EXTHOOKS=1 flavour (the card file exists only there): P12 and P13 (the settings file) and the MP rows run here, the plain job above skips them
 job synth_play_sim_ext sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXTHOOKS=1 bash synth-open/tools/ui_shot/synth_play_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the same run with a seeded file that disagrees with the P12 write-back row must go RED on P12, not just anywhere
 job synth_play_sim_ext_mutant sim 'o=$(P12_MUTANT=1 UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXTHOOKS=1 bash synth-open/tools/ui_shot/synth_play_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED" && echo "$o" | grep -q "^FAIL  P12"'
 # the MPE settings (mpezone, mperange, mpepress of /Features/synthplay.cfg) written by the page, read by a new process, and no key at the defaults: the EXTHOOKS=1 flavour has the card file
 job synth_mpe_persist sim 'UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXTHOOKS=1 PERSIST_ONLY=1 bash synth-open/tools/ui_shot/synth_play_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # the same rows with the reload file cut and the encoder never back at the defaults must go RED
 job synth_mpe_persist_mutant sim 'o=$(PERSIST_MUTANT=1 UI_SHOT_BIN="$out/ui-shot-ext/ui_shot" EXTHOOKS=1 PERSIST_ONLY=1 bash synth-open/tools/ui_shot/synth_play_sim.sh || true); echo "$o" | tail -1; echo "$o" | tail -1 | grep -q "^RESULT: RED"'
 # the router host test against a router whose memberOf never finds a member: the R13 rows must fail
 job synth_mpe_router_mutant unit 'm="$T/mpe_mut"; rm -rf "${m:?}"; mkdir -p "$m" && sed "s/channel >= 2 \&\& channel <= 1 + value\[kMpeZone\]/false/" core/source/synthPlayRouter.cpp > "$m/synthPlayRouter.cpp" && ! cmp -s "$m/synthPlayRouter.cpp" core/source/synthPlayRouter.cpp && c++ -std=c++20 -O1 -DSYNTHPLAY_TEST -I core/source synth-open/tools/synth_play_test.cpp "$m/synthPlayRouter.cpp" -o "$m/t" && ! "$m/t" > "$m/out" 2>&1; test $? = 0'
 job midi_pc_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/midi_pc_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # MPE out (Project Settings > MPE out): the MIDI out byte stream of the real sequencer, Off identical to the golden, chord on member channels, stealing, Stop, 31 EDO bends against the table, M FX sum, RPN 6 and 0, the row through the UI
 covers 'mpe_out_sim|mpe_out_test|imx_midi_mpe_out_sim|imx_din_out_sim' 'core/source/mtMpeOut.h'
 job mpe_out_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/mpe_out_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 job mpe_out_test unit '"$T/mpe_out_test"'
 # pattern files and their FX3/FX4 sidecars replaced through <path>.tmp and <path>.bak (core/FileManager/fileReplace.h): a power cut at every card step
 covers 'file_replace_test' 'core/FileManager/fileReplace.h' 'core/FileManager/fileManagerPattern.cpp' 'core/FileManager/fx34_io.cpp'
 covers 'save_fail_sim' 'core/FileManager/ProjectSave.cpp' 'core/FileManager/WorkspaceProjectSave.cpp' 'core/synth/Synth.cpp' 'core/FileManager/fileReplace.h' 'core/FileManager/fileTransfer.cpp' 'core/interface/projectEditor/fProjEdit.cpp' 'core/interface/patternEditor/fPatternEdit.cpp' 'core/FileManager/fileManager.cpp' 'core/FileManager/fileManagerProject.cpp' 'core/FileManager/ProjectOpen.cpp' 'core/FileManager/WorkspaceProjectLoad.cpp' 'core/interface/core/interfaceMisc.cpp' 'core/FileManager/RecordingSave.cpp' 'core/FileManager/fileManagerWorkspace.cpp' 'synth-open/tools/ui_shot/host_platform.cpp' 'synth-open/tools/ui_shot/save_fail_sim.sh' 'core/FileManager/fileManagerPattern.cpp' 'synth-open/tools/ui_shot/host_simcard.cpp' 'core/FileManager/fileManagerInstrument.cpp' 'core/FileManager/InstrumentDelete.cpp'
 job file_replace_test unit '"$T/file_replace_test"'
 # SdCard::delete_node of both platforms cut out of each SD.cpp onto an in-memory card: the depth cap of 8 (stack_recursion.txt), the 255 byte path limit
 covers 'sd_delete_depth_test' 'platforms/mk66/3rdparty/SD/SD.cpp' 'platforms/imx/sdmmc/sd/SD.cpp' 'synth-open/tools/sd_delete_depth_test.sh' 'synth-open/tools/sd_delete_depth_test.cpp'
 job sd_delete_depth_test unit 'sh synth-open/tools/sd_delete_depth_test.sh "$T/sddel"'
 # Tracker+ and Mini: MPE in with the REAL IMX MIDI driver (usb_midi.c, UsbMidiImpl, UartMidiImpl + the Arduino MIDI library) over a byte level stub, raw bytes injected below it (usbmidi / dinmidi), the same scenario on the original, plus and mini sims, per voice bend, pressure, master bend, note off, DIN, parity
 job imx_midi_mpe_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/imx_midi_sim.sh in | tail -3; test "${PIPESTATUS[0]}" = 0'
 # MPE out on the plus and mini sims: the same mpe_out_sim.sh rows on the real UsbMidiImpl::send / usb_midi.c packet path
 job imx_midi_mpe_out_sim sim 'bash synth-open/tools/ui_shot/imx_midi_sim.sh out | tail -4; test "${PIPESTATUS[0]}" = 0'
 # DIN out on the plus and mini sims: the bytes of the real UartMidiImpl / MIDI library reach the capture sink behind MidiUart::write, decoded they equal the USB stream
 job imx_din_out_sim sim 'bash synth-open/tools/ui_shot/imx_midi_sim.sh din | tail -4; test "${PIPESTATUS[0]}" = 0'
 # the mutation proof of the four IMX MIDI sims above: the plus sim built from a copy of the real driver with ONE break each (pitch bend in, DIN in, note on USB out, note on DIN out), every one must end RED on the row that owns it, and the unbroken copy GREEN
 job imx_midi_mutants sim 'bash synth-open/tools/ui_shot/imx_midi_mutant.sh usb_in din_in usb_out din_out none | tail -12; test "${PIPESTATUS[0]}" = 0'
 # the pages of the Perform key: Performance page 1, page 2, the Synth play page (A/B) and back, the Performance state kept, Shift + Perform opens the Synth play page (not on Performance), Shift + Params is the plain Params key (screens in OUT)
 covers 'fx34_ui_sim|fx34_store_sim|stereo_pairs_sim|tables_sim|microtune_sim|mpe_out_sim|synth_nna_sim|perform_pages_sim' 'core/interface/projectEditor/*'
 job perform_pages_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/perform_pages_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 # REC on that page: a take of the master output into the free sample memory, landed as an instrument after the last used one (real UI, file manager and audio callback)
 covers 'synth_rec_sim' 'synth-open/tools/ui_shot/ab_rec_check.py'
 job synth_rec_sim sim 'UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" bash synth-open/tools/ui_shot/synth_rec_sim.sh | tail -3; test "${PIPESTATUS[0]}" = 0'
 covers 'features_test*|features_sim' 'core/source/features*.cpp' 'core/source/features.h'
 job features_test unit '"$T/features_test"'
 job features_test_san unit '"$T/features_test_san"'
 covers 'skipback_test*' 'core/source/skipback.*'
 job skipback_test unit '"$T/skipback_test"'
 job skipback_test_san unit '"$T/skipback_test_san"'
 # USB audio (Config > Features): the ring, and the descriptors served with the switch off (= the image without it) and on
 covers 'usb_audio_out_test|usb_desc_test|usb_multich_sim|umc_automute_sim' 'platforms/mk66/usbaudio/*' 'platforms/mk66/usbmsc/*' 'platforms/mk66/3rdparty/teensy_core/usb_*'
 job usb_audio_out_test unit 'bash platforms/mk66/usbaudio/test/run.sh'
 job usb_desc_test unit 'bash platforms/mk66/usbaudio/test/usb_desc_test.sh'
 # a read of uninitialised stack in the synth path (render fuzz, zero against pattern stack init, 40,000 steps): the two hashes must be equal
 covers 'uninit_equiv' 'synth-open/tools/run_refresh_equiv.sh'
 job uninit_equiv sim 'ZEROPAT=1 sh synth-open/tools/run_refresh_equiv.sh "ACD FAT VAP WTFM PERC" 40000'
# the owner map of the jobs 2.1.0 added (every sim job needs a covers line, else TIER=changed runs it on every diff and prints it as unowned)
 covers 'mixer_inputs_test' 'core/libs/Audio/mixer.*' 'core/libs/Audio/AudioStream.*' 'core/libs/Audio/dspApplyGain.*'
 covers 'svf_tail_test' 'core/libs/Audio/filter_variable.*' 'core/libs/Audio/AudioStream.*' 'synth-open/tools/svf_tail_test.*'
 covers 'm8_modes_sim*' 'synth-open/tools/ui_shot/m8_modes_check.py' 'core/AudioEngine/mtAudioUpdateHandle.cpp' 'core/AudioEngine/mtAudioNoteOnHandle.cpp' 'core/AudioEngine/mtAudioSequencer.cpp' 'core/libs/Audio/play_memory*' 'core/interface/samplePlayback/*' 'core/interface/sampleImporter/*' 'core/interface/instrumentEditor/*' 'core/FileManager/fileManagerSamples.cpp' 'core/FileManager/fileManagerInstrument.cpp' 'core/source/mtStructs.h'
 covers 'part_auto_sim|plus_autoparam_sweep|mini_autoparam_sweep|plus_auto_xcompat|mini_auto_xcompat|plus_auto_shapes|mini_auto_shapes' 'core/synth/*' 'synth-open/open_*' 'synth-open/tools/auto_xcompat_test.cpp' 'core/AudioEngine/partAuto.*' 'synth-open/tools/ui_shot/plus_auto_shapes.sh'
 covers 'screens_play_sim' 'core/interface/*' 'core/libs/NewDisplay/*' 'core/libs/FT812/*' 'synth-open/tools/ui_shot/screens_play_sim.sh'
 covers 'ext_texts_sim|ext_tenants_sim' 'core/source/extrasTexts*' 'core/source/mtRandomNameGenerator.*' 'synth-open/ext_*' 'synth-open/modit/*'
 covers 'regress_crashes' 'core/FileManager/*' 'core/interface/sampleImporter/*' 'core/interface/instrumentEditor/*' 'core/interface/projectEditor/fProjEdit.cpp' 'core/libs/FT812/*' 'synth-open/tools/ui_shot/host_fault.cpp' 'synth-open/tools/ui_shot/host_poke.cpp' 'synth-open/tools/ui_shot/regress_crashes.sh'
 covers 'projset_sim' 'synth-open/tools/ui_shot/goldens/projset/*'
 covers 'projset_sim|tuning_label_*' 'core/interface/configEditor/*' 'synth-open/open_cold.cpp' 'core/source/stereoPairs.h' 'core/source/mtTuning.h' 'core/source/mtTuneScale.*'
 covers 'plus_otedit_stereo|mini_otedit_stereo' 'core/interface/sampleEditor/*' 'synth-open/ot/*'
 covers 'plug_parity_sim|plug_parity_ui_*|plug_nna_page_*|cpu_rules_guest' 'core/synth/*' 'core/interface/synthPlay/*' 'core/interface/instrumentEditor/*' 'core/source/mtSequencer_nna.inc' 'synth-open/plug_*' 'synth-open/plug/*' 'synth-open/tools/plus_synth/*'
# the owner map of the m8g jobs (render, learn, tsp, grv, flow, djf, modfx, mods): the sources each one exercises, so a diff on them selects its own jobs and not the full suite.
# A core/interface dir keeps the UI default jobs beside the m8g job (a covers line replaces the @ui default owner, except the broad UI_BROAD_JOBS line of screens_play_sim, which @ui goes beside), shared core (core/AudioEngine, core/libs/Audio, the sequencer core) still falls back by FB_GLOBS
 covers "render_sim|render_sim_plus|render_sim_mini|${UI_DEFAULT_JOBS// /|}" 'core/interface/patternEditor/*'
 covers 'render_sim|render_sim_plus|render_sim_mini' 'core/source/features_builtin.cpp' 'core/source/features.h' 'core/Exporter/*' 'core/AudioEngine/MixerAndFxs.h' 'core/libs/Audio/effect_modfx.h' 'core/libs/Audio/mixer.*'
 covers "render_sim|render_sim_plus|render_sim_mini|${UI_DEFAULT_JOBS// /|}" 'core/interface/projectEditor/gProjEdit.cpp' 'core/interface/projectEditor/projectEditor.h'
 covers 'djf_sim|djf_off_bitexact' 'core/AudioEngine/djf_dsp.h' 'core/AudioEngine/DjFilter.*'
 covers 'learn_sim|midi_learn_test' 'core/source/midiLearn.h' 'core/source/mtMidi.cpp' 'core/interface/configEditor/*' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h'
 covers 'auto_drive_key_test' 'core/synth/autoDriveKey.h'
 covers 'mod_import_guard_test' 'core/FileManager/modImportGuard.h'
 covers 'tsp_sim|tsp_test' 'core/source/mtTranspose.h' 'core/source/parts.*' 'core/source/parts_format.h' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h'
 covers "tsp_sim|${UI_DEFAULT_JOBS// /|}" 'core/interface/songEditor/*' 'core/libs/NewDisplay/partsTable*'
 # Parts on the simulator (parts_sim.sh, review 2.1 round 8: it was a hand run script, its T1 golden went stale unseen). It needs the PARTS=0 flavour (the 1.4.0 compat
 # runs E to G), made here through the make lock, the plain one is the shared build. ff_wdog.h is the bake and Synth Play landing kick the W rows count
 covers 'parts_sim' 'core/source/parts.*' 'core/source/parts_format.h' 'core/source/mtTranspose.h' 'core/interface/songEditor/*' 'core/interface/synthPlay/*' 'core/libs/NewDisplay/partsTable*' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h' 'core/include/ff_wdog.h' 'core/include/ff_host_seam.h' 'synth-open/tools/ui_shot/goldens/parts/*'
 covers 'tsp_sim|parts_sim|synth_play_sim' 'core/include/ff_wdog.h'
 covers 'midi_isr_race_sim' 'core/include/ff_host_seam.h'
 # the two shared seam headers are compiled by the OG too (no-op macros and a declaration), a typo in them breaks make original-release only
 covers '@og' 'core/include/ff_wdog.h' 'core/include/ff_host_seam.h'
 job parts_sim sim 'make -s -C synth-open/tools/ui_shot PARTS=0 -j2 > "$L/parts_sim_make.log" 2>&1 || { tail -5 "$L/parts_sim_make.log"; exit 1; }; UI_SHOT_BIN="$wt/build/ui-shot/ui_shot" UI_SHOT_BIN0="$wt/build/ui-shot-noparts/ui_shot" bash synth-open/tools/ui_shot/parts_sim.sh "$out/parts-sim" | tail -3; test "${PIPESTATUS[0]}" = 0'
 # Song tap (2.1): a clean Song tap on the Song screen switches Patterns <-> Parts. OG is section Y of parts_sim.sh, Tracker+ and Mini run song_tap_sim.sh on their simulators
 covers 'song_tap_sim_plus|song_tap_sim_mini|parts_sim' 'core/interface/songEditor/*' 'core/interface/core/interface_parts.inc' 'core/interface/core/interfaceInputs.cpp' 'core/interface/core/interface.h' 'synth-open/tools/ui_shot/song_tap_sim.sh'
 job song_tap_sim_plus sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh PLUS song_tap_sim.sh > "$L/song_tap_sim_plus.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/song_tap_sim_plus.log" | head -12; tail -3 "$L/song_tap_sim_plus.log"; exit $mrc'
 job song_tap_sim_mini sim 'bash synth-open/tools/ui_shot/microtune_p3_imx_sim.sh MINI song_tap_sim.sh > "$L/song_tap_sim_mini.log" 2>&1; mrc=$?; grep -A1 "^FAIL" "$L/song_tap_sim_mini.log" | head -12; tail -3 "$L/song_tap_sim_mini.log"; exit $mrc'
 covers 'groove_rows_sim' 'core/interface/configEditor/*' 'core/source/groove_format.h' 'core/source/mtSequencer_groove.inc' 'core/FileManager/mtff_codec.h' 'synth-open/tools/ui_shot/groove_rows_sim.sh'
 # the mtff_sim goldens: mtff_sim.sh is a hand run script (UNRUN_SCRIPTS), so its goldens have the same owner
 covers '@unrun' 'synth-open/tools/ui_shot/goldens/mtff/*'
 covers 'grv_sim' 'core/source/groove_format.h' 'core/source/mtSequencer_groove.inc' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h'
 covers 'flow_sim|flow_plus_sim|flow_mini_sim' 'core/source/mtSequencer_flow.inc'
 covers "djf_sim|djf_off_bitexact|master_djf_modfx_sim*|${UI_DEFAULT_JOBS// /|}" 'core/interface/masterParams/*'
 covers 'master_djf_modfx_sim*|djf_off_bitexact|modfx_off_bitexact' 'core/AudioEngine/modfx_base.h' 'core/AudioEngine/mtAudioSequencer.cpp' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h' 'synth-open/tools/ui_shot/host_poke.cpp'
 covers 'djf_sim|djf_off_bitexact|master_djf_modfx_sim*' 'core/interface/projectEditor/fProjEdit.cpp'
 covers "tsp_sim|grv_sim|flow_sim|flow_plus_sim|flow_mini_sim|djf_sim|djf_off_bitexact|modfx_off_bitexact|${UI_DEFAULT_JOBS// /|}" 'core/interface/core/interfaceDefs.h' 'core/interface/core/interfaceFxDesc.h'
 covers 'tsp_sim|grv_sim|flow_sim|flow_plus_sim|flow_mini_sim|djf_sim|djf_off_bitexact|modfx_off_bitexact' 'core/source/mtSequencer_patternEdit.cpp'
 covers 'drive_sim|drive_sim_ui|drive_sim_ui_plus|drive_sim_ui_mini|drive_clip_bitexact' 'core/libs/Audio/filter_variable.*' 'core/libs/Audio/drive_shape.h' 'core/interface/instrumentEditor/*' 'core/AudioEngine/mtAudioNoteOnHandle.cpp' 'synth-open/tools/drive_*' 'synth-open/tools/ui_shot/drive_*'
covers 'mods_free_sim_ui|mods_free_sim_ui_plus|mods_free_sim_ui_mini|mods_free_bitexact' 'core/source/instrMods.h' 'core/AudioEngine/mtAudioUpdateHandle.cpp' 'core/AudioEngine/mtAudioNoteOnHandle.cpp' 'core/FileManager/mtff_codec.h' 'synth-open/tools/ui_shot/mods_free_*'
covers 'trig_env_sim|trig_env_sim_plus|trig_env_sim_mini|mods_page_sim|mods_page_sim_plus|mods_page_sim_mini' 'core/source/instrMods.h' 'core/AudioEngine/mtAudioUpdateHandle.cpp' 'core/AudioEngine/mtAudioEngine.cpp' 'core/FileManager/mtff_codec.h' 'synth-open/tools/ui_shot/trig_env_sim.sh' 'synth-open/tools/ui_shot/host_poke.cpp'
covers 'volume_recover_sim|volume_recover_sim_plus|volume_recover_sim_mini' 'core/source/instrMods.h' 'core/AudioEngine/mtAudioUpdateHandle.cpp' 'core/AudioEngine/mtAudioEngine.cpp' 'synth-open/tools/ui_shot/volume_recover_sim.sh'
covers 'symtab_cut_test' 'synth-open/tools/ui_shot/symtab_cut_test.sh' 'synth-open/tools/ui_shot/host_heapmodel.cpp' 'synth-open/tools/ui_shot/host_symtab.py' 'synth-open/tools/ui_shot/Makefile'
covers 'mods_page_sim|mods_page_sim_plus|mods_page_sim_mini|tables_sim' 'core/interface/instrumentEditor/*' 'synth-open/tools/ui_shot/mods_page_sim.sh' 'synth-open/tools/ui_shot/goldens/modspage/*'
covers 'mods_sim|drive_sim_ui|drive_clip_bitexact' 'core/source/instrMods.h' 'core/source/mtEnvelopeGenerator.*' 'core/FileManager/projectSidecar.*' 'core/FileManager/mtff_codec.h' 'synth-open/tools/mods_test.cpp'
 covers 'modfx_sim|modfx_off_bitexact' 'synth-open/tools/modfx_test.cpp'
 covers 'eq_sim|eq_wire_sim|eq_wire_plus_sim|eq_wire_mini_sim' 'core/libs/Audio/track_eq.*' 'core/libs/Audio/effect_bitDepth.*' 'synth-open/tools/eq_sim_test.cpp' 'synth-open/tools/eq_sim.sh' 'synth-open/tools/ui_shot/eq_wire_sim.sh'
 covers 'send_fx_sim|send_fx_plus_sim|send_fx_mini_sim' 'core/AudioEngine/send_fx.h' 'core/libs/Audio/effect_polyverb.*' 'core/libs/Audio/Polyverb/reverb.h' 'core/libs/Audio/effect_shortDelay.*' 'core/libs/Audio/modfx_core.h' 'core/libs/Audio/effect_modfx.h' 'core/source/mtSequencer_fx_ff.inc' 'synth-open/tools/ui_shot/send_fx_sim.sh'
 job plug_logo_test unitmod '"$T/plug_logo_test" "$PLUGDIR"/*.plgi'
 # the Renode boot gate, one job per image (tier boot, selection rules in boot_images): TIER=rc requires all three (BOOT_REQUIRE), the other tiers SKIP loudly when Renode, the devtools checkout or the axf is missing
 job boot_plus boot 'BOOT_REQUIRE=$RC_RUN bash synth-open/tools/boot_gate_job.sh plus "$wt" "$L/boot-gate-out"'
 job boot_mini boot 'BOOT_REQUIRE=$RC_RUN bash synth-open/tools/boot_gate_job.sh mini "$wt" "$L/boot-gate-out"'
 job boot_mk66 boot 'BOOT_REQUIRE=$RC_RUN bash synth-open/tools/boot_gate_job.sh mk66 "$wt" "$L/boot-gate-out"'
}

# ---- TIER=changed: which jobs a diff needs ------------------------------------------------------------------------------------------------
# `covers 'jobname-glob|other' 'path-glob'...` (right above the jobs it names) says which changed paths a job exercises. Beside it a job covers
# the script and tool paths its own command names. @smoke (all smoke variants) and @build_plugs are owners too. define_jobs runs twice: once with
# PLAN=1 (job and covers only record) and once for real. Unit jobs always run, so a path owned only by a unit job needs nothing more.
SMOKE_JOBS="perform_pages_sim stereo_pairs_sim tables_sim fx34_store_sim scale_snap_sample_sim"
# boot and UI navigation (perform_pages_sim), real loader + project.mtff save and load + audio callback render (stereo_pairs_sim), sequencer playback
# with synth parts and the voice tap (tables_sim, scale_snap_sample_sim), project save, Save As, sidecars and undo (fx34_store_sim)
declare -A PJ_TIER PJ_CMD SEL; PJ_NAMES=(); COV=(); CVP=()
covers() { [ -n "${PLAN:-}" ] || return 0; local pat=$1; shift; local g; for g in "$@"; do CVP+=("$pat"$'\t'"$g"); done; }
plan_job() {  # name tier cmd
  local name=$1 tier=$2 cmd=$3 t d base
  PJ_NAMES+=("$name"); PJ_TIER[$name]=$tier; PJ_CMD[$name]=$cmd
  for t in $(printf '%s\n' "$cmd" | grep -oE '(synth-open|platforms|core|engines)/[A-Za-z0-9_./-]+'); do
    COV+=("$name"$'\t'"$t"); d=${t%/*}
    case $t in *.sh|*.py) case $d in synth-open/tools/ui_shot|synth-open/tools|synth-open) ;; *) COV+=("$name"$'\t'"$d/*");; esac;; esac
  done
  if [[ $cmd =~ \"\$T/([a-z0-9_]+)\" ]]; then base=${BASH_REMATCH[1]%_san}; COV+=("$name"$'\t'"synth-open/tools/$base.cpp"); fi
}
# shellcheck disable=SC2053  # the right-hand sides are globs on purpose
glob_hit() { local g r=1; set -f; for g in $1; do [[ $2 == $g ]] && { r=0; break; }; done; set +f; return $r; }   # $1 = globs, $2 = a path
FB_GLOBS="core/AudioEngine/* core/libs/Audio/* core/include/* core/source/mtSequencer.cpp core/source/mtSequencer.h core/source/mtSequencer_ff.inc
  core/source/mtSequencer_fx_ff.inc core/source/Tracker.cpp core/source/TrackerImpl.h core/source/mtStructs.* core/source/feature_flags.h
  *.ld *.lds makefile */makefile *.mk config/* synth-open/engines.mk synth-open/tools/run_smoke.sh
  synth-open/tools/jobs.sh synth-open/tools/pyenv.sh engines/external.lock.json .github/* .gitignore .gitattributes"
# the ui_shot harness (the one binary every ui_shot sim runs): a change selects every ui_shot sim job except the mutation jobs, not the full suite
HARNESS_GLOBS="synth-open/tools/ui_shot/ui_shot_main.cpp synth-open/tools/ui_shot/host_* synth-open/tools/ui_shot/eve_model.* synth-open/tools/ui_shot/gen_overlay.py
  synth-open/tools/ui_shot/Makefile synth-open/tools/ui_shot/bridge_env.sh synth-open/tools/ui_shot/ui_shot.sh synth-open/tools/ui_shot/png_*.py synth-open/tools/ui_shot/imx_stub/*"
# ui_shot scripts that no job of this file runs (checked by hand, flows, devtools or the smoke scripts): a change to one selects the smoke set and a
# line naming it, it no longer forces the full suite. A new script not listed here still falls back (wire it with a job or add it here)
UNRUN_SCRIPTS="mutant_check chance_fx_sim chord_capture_sim duck_sim export_bpm_sim ext_imx_rows ext_inert follow_chord_sim fw_engine_mismatch_sim fx34_off_bitexact groove_sim
  idea_gen_sim imx_midi_mpe_sim imx_store_sim insert_defer_sim insert_marker_sim master_fx_sim midi_in_latency_sim model_rest_sim morph_sim mtff_sim parts_polymeter_sim
  perf_hole_repro plug_tempo_sim plus_duck_ab plus_duck_synth_ab plus_flows plus_fx4_sim plus_mtff_sim plus_plug_ab plus_remote_sim polymeter_sim power_off_repro
  projset_sim seed_sim sidecar_path_sim skipback_sim snap_fx_sim stereo_edit_sim stereo_fx_sweep stereo_io_sim stereo_sends_sim
  strum_depth_render_check synth_noteoff_check synth_order_sim ui_niceties_sim ui_remote_sim vary_sim workspace_backup_sim"
# paths no host sim can run, each with its own owner instead of the full suite fallback: @gate = the native and boot gate files and the fault_restart tools (the
# gate itself is their check), @og = the MK66 platform sources (only make original-release compiles them), @flow = a ui_shot .flow file (plus_flows.sh runs it by
# hand), @ui = the UI default owner for a core/interface file no covers line names, the broad screens_play_sim line (UI_BROAD_JOBS) not counted (the UI sims in UI_DEFAULT_JOBS, plus both smokes through imx)
GATE_GLOBS="synth-open/tools/native_gate* synth-open/tools/boot_gate* synth-open/tools/fault_restart/*"
OG_GLOBS="platforms/mk66/*"
FLOW_GLOBS="synth-open/tools/ui_shot/flows/*.flow"
UI_DEFAULT_JOBS="perform_pages_sim synth_play_sim fx34_ui_sim projset_sim plug_parity_sim plug_parity_ui_* plug_nna_page_*"
# jobs whose covers line spans every core/interface file (screens_play_sim renders all pages): they run on any core/interface change but never replace the @ui default owner
UI_BROAD_JOBS="screens_play_sim"
# Tracker+-only code (USER DECISION 2026-12-01): plus_smoke is selected in TIER=changed only when the diff touches one of these. The Mini and the OG never
# run Plus-gated code. Files: the Plus linker and build files, the Plus sim tools, and any core/ or platforms/imx/ file that names the product in an ifdef
# (TRACKER_MINI: the else side of #ifdef and the body of #ifndef are Tracker+ only, PLUS_SYNTH_HARNESS) and the ui_shot harness files with UISHOT_PLUS code. TIER=all and TIER=rc always run plus_smoke
PLUS_ONLY_GLOBS="platforms/imx/linker/* platforms/imx/makefile synth-open/tools/ui_shot/plus_* synth-open/tools/plus_synth/*"
PLUS_GATE_RE='TRACKER_MINI|TRACKER_PLUS|PLUS_SYNTH_HARNESS|UISHOT_PLUS'
# shellcheck disable=SC2053
plus_only_path() {  # $1 = a changed path, 0 when it holds Tracker+-only code at BASE or at HEAD
  glob_hit "$PLUS_ONLY_GLOBS" "$1" && return 0
  case $1 in core/*|platforms/imx/*|synth-open/tools/ui_shot/*) ;; *) return 1;; esac   # ui_shot: the harness files with Plus-only sim code (UISHOT_PLUS)
  git grep -qE "$PLUS_GATE_RE" "$BASE" -- "$1" 2> /dev/null && return 0
  git grep -qE "$PLUS_GATE_RE" HEAD -- "$1" 2> /dev/null
}
DOC_GLOBS="*.md docs/* ref/* README* CHANGELOG* LICENSE*"
PLUG_GLOBS="engines/* synth-open/plug/* synth-open/plug_*"
# the jobs that own a path: the script paths of their own command (COV) and the covers lines (CVP), @-names are legs
# shellcheck disable=SC2053
cov_owners() {
  local p=$1 row j g pat n out=""
  for row in "${COV[@]}"; do j=${row%%$'\t'*}; g=${row#*$'\t'}; [[ $p == $g ]] && out="$out $j"; done
  for row in "${CVP[@]}"; do pat=${row%%$'\t'*}; g=${row#*$'\t'}; [[ $p == $g ]] || continue
    case $g in synth-open/\*.*) [[ ${p#synth-open/} == */* ]] && continue;; esac   # synth-open/*.cpp is the top level only
    case $pat in @*) out="$out $pat"; continue;; esac
    for j in "${PJ_NAMES[@]}"; do for n in ${pat//|/ }; do [[ $j == $n ]] && out="$out $j"; done; done
  done
  echo "$out"
}
# core/include/ff_hooks.h: the owners of the features whose hooks the diff changed. Every hunk must name a header (an #include "x.h" or a
# namespace x:: that a header defines) that a job owns, else this prints nothing (the caller then runs every ui_shot sim minus the mutation jobs)
hook_owners() {
  local n lines code t h hs out="" any=0 hdrs=""
  for n in $(git diff -U0 --no-renames "$BASE" HEAD -- core/include/ff_hooks.h | awk '/^@@/ { n++ } END { for (i = 1; i <= n; i++) print i }'); do
    lines=$(git diff -U0 --no-renames "$BASE" HEAD -- core/include/ff_hooks.h | awk -v n="$n" '/^@@/ { k++; next } k == n && /^[+-]/ && !/^(\+\+\+|---)/ { sub(/^[+-]/, ""); sub(/\/\/.*/, ""); print }')
    code=$(printf '%s\n' "$lines" | grep -E '[A-Za-z0-9_]' | grep -Ev '^[[:space:]]*(/?\*|#endif|#else)')
    [ -n "$code" ] || continue   # a hunk of comments and blank lines
    hs=$(printf '%s\n' "$code" | grep -oE '#include "[A-Za-z0-9_.]+"' | sed 's/#include "//; s/"$//' | while read -r t; do git ls-files -- "core/source/$t" "core/include/$t" "core/interface/*/$t"; done)
    for t in $(printf '%s\n' "$code" | grep -oE '\b[a-z][A-Za-z0-9_]*::' | sed 's/:://' | sort -u); do
      hs="$hs $(git grep -lE "namespace[[:space:]]+$t\b" HEAD -- 'core/source/*.h' 'core/include/*.h' 'synth-open/*.h' | sed 's/^HEAD://')"; done
    hs=$(printf '%s\n' $hs | grep -v '^core/include/' | sort -u | tr '\n' ' ')
    [ -n "$hs" ] || return 0
    for h in $hs; do t=$(cov_owners "$h"); [ -n "${t// /}" ] || return 0; out="$out $t"; hdrs="$hdrs $h"; done
    any=1
  done
  [ "$any" = 1 ] || return 0
  HOOK_HDRS=$(printf '%s\n' $hdrs | sort -u | tr '\n' ' '); printf '%s' "$HOOK_HDRS" >&2
  printf '%s\n' $out | sort -u | tr '\n' ' '
}
# every ui_shot sim job except the mutation jobs (the harness changed, not a feature)
select_ui_shot_sims() {  # reason
  local j; for j in "${PJ_NAMES[@]}"; do [ "${PJ_TIER[$j]}" = sim ] || continue; is_mut "$j" && continue
    [[ ${PJ_CMD[$j]} == *ui_shot* || ${PJ_CMD[$j]} == *ui-shot* ]] && [ -z "${SEL[$j]:-}" ] && SEL[$j]="$1"; done
  return 0
}
# BOOT GATE selection: the images (plus mini mk66) whose boot a changed path can break, empty for everything else. The rules are in the header comment.
boot_images() {  # path
  local p=$1 dl
  case $p in *.md|docs/*|ref/*|README*|CHANGELOG*|LICENSE*|*/test/*|*/tests/*|synth-open/tools/*|synth-open/plug/*|synth-open/modit/*|engines/*|editor*|scripts/*|releases/*|licenses/*) return 0;; esac
  case $p in
    platforms/imx/*/TrackerPlus/*|platforms/imx/*build-PLUS*) echo plus; return 0;;
    platforms/imx/*/TrackerMini/*|platforms/imx/*build-MINI*) echo mini; return 0;;
    platforms/imx/*) echo plus mini; return 0;;
    platforms/mk66/*) echo mk66; return 0;;
    config/ff_release.mk) echo mk66; return 0;;
    core/makefile|synth-open/engines.mk) echo plus mini mk66; return 0;;
    Makefile)
      dl=$(git diff -U0 "$BASE" HEAD -- Makefile | grep -E '^[+-][^+-]')
      if grep -Eq <<< "$dl" "$FLAGS_DIFF_RE"; then echo plus mini mk66; fi; return 0;;
    *.ld|*.lds|*startup*|*ResetISR*|*crt0*) echo plus mini mk66; return 0;;
  esac
  case $p in core/*|synth/*|synth-open/*) ;; *) return 0;; esac
  case $p in *.c|*.cpp|*.h|*.hpp|*.inc|*.S|*.s) ;; *) return 0;; esac
  dl=$(git diff -U0 --no-renames "$BASE" HEAD -- "$p" | grep -E '^[+-]' | grep -Ev '^(\+\+\+|---)')
  [ -n "$dl" ] || return 0
  local re_any='EXTERNAL_RAM|__NOINIT|__SECTION|__BSS|__DATA|DMAMEM|\.noinit|section[[:space:]]*\(|init_priority|init_array|constructor'
  local re_imx='SRAM_DTC|SRAM_OC|SRAM_L|SRAM_ITC|OCRAM|DTCM|ITCM'
  local re_obj='^[+-](static[[:space:]]+)?[A-Z][A-Za-z0-9_:]*(<[^>]*>)?[[:space:]]+[A-Za-z_][A-Za-z0-9_]*(\[[^]]*\])*[[:space:]]*(\(.*\)|\{.*\}|=[^;]*)?;'
  if grep -Eq "$re_any" <<< "$dl" || grep -Eq "$re_obj" <<< "$dl"; then echo plus mini mk66; return 0; fi
  if grep -Eq "$re_imx" <<< "$dl"; then echo plus mini; fi
  return 0
}
FLAGS_DIFF_RE='(^|[ \t=:(])-[IDOWfm][A-Za-z0-9_]|FLAGS|DEFINES|_ARGS|SRC|OBJ|LDSCRIPT|\.ld|\.mk|\.cpp|\.c([^a-z]|$)|\.S([^a-z]|$)|include|^[+-][[:space:]]*-'
# shellcheck disable=SC2053
plan_changed() {
  local files p j n pat g dl owners fb o bi fbr=() unowned=() unowned_jobs=() docs=0 total=0 sel_n=0 line plug=0 allsmoke=0 row harness=0 imx=0 unrun=() hk hb gate=() og=() flow=() uidef="" plusonly=() pj
  local SELOUT=$L/selection.txt
  mapfile -t files < <(git diff --no-renames --name-only "$BASE" HEAD --)
  : > "$SELOUT"
  say() { echo "$*" | tee -a "$SELOUT"; }
  say "TIER=changed BASE=$(git rev-parse --short "$BASE") HEAD=$(git rev-parse --short HEAD): ${#files[@]} changed paths"
  for p in "${files[@]}"; do
    total=$((total+1)); owners=""; fb=""
    if glob_hit "$DOC_GLOBS" "$p" && ! glob_hit "synth-open/tools/*" "$p"; then docs=$((docs+1)); say "  $p -> docs (unit tier only)"; continue; fi
    if [ "$p" != core/include/ff_hooks.h ] && glob_hit "$FB_GLOBS" "$p"; then fb="shared core or build input with no precise owner"; fi
    # shared headers with precise owners (covers lines name their sims, @og the OG build): no fallback to the full suite (review 2.1 round 8)
    case $p in core/include/ff_wdog.h|core/include/ff_host_seam.h) fb="";; esac
    case $p in core/*|platforms/imx/*|synth-open/tools/ui_shot/plus_*|synth-open/tools/ui_shot/mini_*|synth-open/tools/ui_shot/imx_*|synth-open/tools/ui_shot/host_*|synth-open/tools/ui_shot/ui_shot_main.cpp|synth-open/tools/ui_shot/Makefile|synth-open/tools/ui_shot/bridge_env.sh) imx=1;; esac
    if [ "$p" = Makefile ]; then
      dl=$(git diff -U0 "$BASE" HEAD -- Makefile | grep -E '^[+-][^+-]')   # (a variable: grep -q in a pipe plus pipefail misses)
      if grep -Eq <<< "$dl" "$FLAGS_DIFF_RE"; then fb="Makefile diff touches flags, sources or includes"; fi
    fi
    if [ "$p" = synth-open/tools/run_tests.sh ]; then
      dl=$(git diff -U0 "$BASE" HEAD -- "$p" | grep -E '^[+-][^+-]')
      if grep -Evq '^[+-][[:space:]]*(job |covers |ucc |#|$)' <<< "$dl"; then fb="run_tests.sh changed outside its job, covers and comment lines"
      else
        for j in $(git diff -U0 "$BASE" HEAD -- "$p" | grep -E '^\+[[:space:]]*job ' | awk '{print $2}'); do SEL[$j]="run_tests.sh job line"; owners="$owners $j"; done
        [ -n "$owners" ] || owners="(run_tests.sh comment lines)"
      fi
    fi
    glob_hit "$PLUG_GLOBS Makefile" "$p" && plug=1
    owners="$owners $(cov_owners "$p")"
    bi=$(boot_images "$p"); for o in $bi; do owners="$owners boot_$o"; done
    # a platform build file (linker script, startup, makefile) only changes that platform's images: the boot jobs own it, no fallback to the full suite
    if [ -n "$fb" ] && [ -n "$bi" ] && [[ $p == platforms/* ]]; then fb=""; fi
    if glob_hit "$HARNESS_GLOBS" "$p"; then owners="$owners @harness"; fi
    if [[ $p == synth-open/tools/ui_shot/*.sh && " ${UNRUN_SCRIPTS//$'\n'/ } " == *" $(basename "$p" .sh) "* ]]; then owners="$owners @unrun"; fi
    glob_hit "$GATE_GLOBS" "$p" && owners="$owners @gate"
    glob_hit "$OG_GLOBS" "$p" && owners="$owners @og"
    glob_hit "$FLOW_GLOBS" "$p" && owners="$owners @flow"
    plus_only_path "$p" && plusonly+=("$p")
    if [ "$p" = core/include/ff_hooks.h ]; then
      hk=$(hook_owners 2> "$T/hook_hdrs"); HOOK_HDRS=$(cat "$T/hook_hdrs")
      if [ -n "${hk// /}" ]; then owners="$owners $hk"; say "  $p: hooks of ${HOOK_HDRS}-> ${hk}"; else owners="$owners @harness"; say "  $p: the diff names no header a job owns, every ui_shot sim runs (minus the mutation jobs)"; fi
    fi
    # the UI default owner: no covers line names this file, a broad owner (UI_BROAD_JOBS, screens_play_sim covers all of core/interface/*) does not count as naming it, @ui is added beside it
    if [[ $p == core/interface/* ]] && [ -z "$fb" ]; then named=" $owners "; for bj in $UI_BROAD_JOBS; do named=${named// $bj / }; done; [ -z "${named// /}" ] && owners="$owners @ui"; fi
    owners=$(printf '%s\n' $owners | sort -u | tr '\n' ' '); owners=${owners# }; [ -n "${owners// /}" ] || owners=""
    for o in $owners; do case $o in @smoke) allsmoke=1; plug=1;; @build_plugs) plug=1;; @harness) harness=1; hb=$p;; @unrun) unrun+=("$p");; @gate) gate+=("$p");; @og) og+=("$p");; @flow) flow+=("$p");; @ui) uidef="${uidef:-$p}";; *) { [ "${PJ_TIER[$o]:-}" = sim ] || [ "${PJ_TIER[$o]:-}" = boot ]; } && [ -z "${SEL[$o]:-}" ] && SEL[$o]="$p";; esac; done
    if [ -n "$fb" ]; then fbr+=("$p: $fb"); say "  $p -> FALLBACK ($fb)${owners:+, would select: $(echo $owners | cut -d' ' -f1-3)}"
    elif [ -z "$owners" ]; then unowned+=("$p"); fbr+=("$p: no job covers it and it is not docs"); say "  $p -> FALLBACK (no job covers it and it is not docs)"
    else n=$(echo $owners | wc -w | tr -d " "); [ "$n" -le 4 ] && say "  $p -> $owners" || say "  $p -> $(echo $owners | cut -d' ' -f1-3) ... ($n jobs)"; fi
  done
  if [ ${#fbr[@]} -gt 0 ] && [ -z "${CHANGED_NOFALLBACK:-}" ]; then
    say "FALLBACK to the FULL suite (TIER=all), reasons:"; for line in "${fbr[@]}"; do say "  - $line"; done
    bimgs=""; for j in plus mini mk66; do [ -n "${SEL[boot_$j]:-}" ] && bimgs="$bimgs $j"; done
    say "boot gate images (they stay per path in the fallback): ${bimgs# }$([ -n "$bimgs" ] || echo none) (a path selects an image only when it can break boot)"
    TIER=all; BOOT_BY_SEL=1; DO_SMOKE=1; DO_SMOKE_ALL=1; return 0
  fi
  [ ${#fbr[@]} -eq 0 ] || say "CHANGED_NOFALLBACK=1: the fallback reasons above are ignored (measuring only)"
  if [ "$docs" -eq "$total" ]; then
    say "boot gate images: none (a path selects an image only when it can break boot)"; say "DOCS ONLY: unit tier only (no smoke, no sims)"; DO_SMOKE=0; DO_SMOKE_ALL=0; DO_PLUGS=0; DO_MODS=0; DO_MK_PLAIN=0; DO_MK_EXT=0; DO_MK_MSC=0; DO_MK_PLUSBR=0; DO_MK_MINIBR=0; return 0
  fi
  for j in $SMOKE_JOBS; do [ -n "${SEL[$j]:-}" ] || SEL[$j]="smoke set"; done
  # fail safe: a sim job that no covers line names has no owner entry and always runs here, it is never silently skipped (add its covers line instead)
  for j in "${PJ_NAMES[@]}"; do [ "${PJ_TIER[$j]}" = sim ] || continue; is_mut "$j" && continue; hk=0
    for row in "${CVP[@]}"; do pat=${row%%$'\t'*}; case $pat in @*) continue;; esac; for n in ${pat//|/ }; do [[ $j == $n ]] && hk=1; done; done
    [ "$hk" = 1 ] && continue
    unowned_jobs+=("$j"); [ -n "${SEL[$j]:-}" ] || SEL[$j]="no covers entry (fail safe, always runs)"
  done
  say "unowned jobs (no covers entry, they run): ${#unowned_jobs[@]} of $(for j in "${PJ_NAMES[@]}"; do [ "${PJ_TIER[$j]}" = sim ] && ! is_mut "$j" && echo "$j"; done | wc -l | tr -d ' ') sim jobs${unowned_jobs[*]:+: ${unowned_jobs[*]}}"
  bimgs=""; for j in plus mini mk66; do [ -n "${SEL[boot_$j]:-}" ] && bimgs="$bimgs $j"; done
  say "boot gate images: ${bimgs# }${bimgs:+}$([ -n "$bimgs" ] || echo none) (a path selects an image only when it can break boot)"
  [ "$harness" = 0 ] || select_ui_shot_sims "ui_shot harness ($hb), mutation jobs left out"
  # the Tracker+ and Mini sims and imx_check (the real compiler's -Werror=extra pass) when core/ or the IMX build inputs change
  # plus_smoke only when the diff touches Tracker+-only code (plus_only_path, USER DECISION 2026-12-01), mini_smoke on every core/ or IMX sim input change
  [ "$imx" = 0 ] || { [ -n "${SEL[mini_smoke]:-}" ] || SEL[mini_smoke]="core/ or IMX sim input changed (imx_check)"
    [ ${#plusonly[@]} -eq 0 ] || [ -n "${SEL[plus_smoke]:-}" ] || SEL[plus_smoke]="Tracker+-only code changed (${plusonly[0]}${plusonly[1]:+ and $(( ${#plusonly[@]} - 1 )) more})"; }
  [ "$imx" = 0 ] || [ ${#plusonly[@]} -gt 0 ] || say "plus_smoke not selected: no Tracker+-only path in the diff (TIER=all and TIER=rc run it)"
  [ -z "$uidef" ] || for j in "${PJ_NAMES[@]}"; do [ "${PJ_TIER[$j]}" = sim ] || continue; is_mut "$j" && continue
    for pj in $UI_DEFAULT_JOBS; do [[ $j == $pj ]] && [ -z "${SEL[$j]:-}" ] && SEL[$j]="UI default owner ($uidef)"; done; done
  for p in ${gate[@]+"${gate[@]}"}; do say "  NO JOB RUNS $p: gate or boot gate file, unit tier and smoke set only, the gate itself is the check (bash synth-open/tools/native_gate.sh <rev>)"; done
  for p in ${og[@]+"${og[@]}"}; do say "  NO JOB RUNS $p: MK66 platform source, only make original-release compiles it (the OG image build and the native gate check it)"; done
  for p in ${flow[@]+"${flow[@]}"}; do say "  NO JOB RUNS $p: ui_shot flow file, run it with the flow runner (bash synth-open/tools/ui_shot/plus_flows.sh)"; done
  for p in ${unrun[@]+"${unrun[@]}"}; do say "  NO JOB RUNS $p: smoke set only, run it by hand if the change matters (bash $p)"; done
  DO_SMOKE=1; DO_SMOKE_ALL=$allsmoke; DO_PLUGS=$plug; DO_MODS=0; DO_MK_PLAIN=0; DO_MK_EXT=0; DO_MK_MSC=0; DO_MK_PLUSBR=0; DO_MK_MINIBR=0
  [ "$plug" = 1 ] && DO_MODS=1 && DO_SMOKE_ALL=1
  say "selected sim jobs (job <- first reason):"
  for j in "${PJ_NAMES[@]}"; do [ -n "${SEL[$j]:-}" ] || continue; sel_n=$((sel_n+1)); say "  $j <- ${SEL[$j]}"
    case ${PJ_CMD[$j]} in *build/ui-shot/*) DO_MK_PLAIN=1;; esac; case ${PJ_CMD[$j]} in *ui-shot-ext*) DO_MK_EXT=1;; esac
    case " $BRIDGE_PLUS_JOBS " in *" $j "*) DO_MK_PLUSBR=1;; esac; case " $BRIDGE_MINI_JOBS " in *" $j "*) DO_MK_MINIBR=1;; esac
    case ${PJ_CMD[$j]} in *ui-shot-msc*) DO_MK_MSC=1;; esac; case ${PJ_CMD[$j]} in *PLUGDIR*|*bc_card*|*CARD=*) DO_MODS=1;; esac
  done
  say "plus: unit tier, $([ "$DO_SMOKE_ALL" = 1 ] && echo 'all smoke variants' || echo 'one smoke variant (plain, 5 engines)')$([ "$DO_PLUGS" = 1 ] && echo ', build_plugs')$([ "$DO_MODS" = 1 ] && echo ', fetched modules'), $sel_n sim jobs"
  say "ui_shot builds: plain=$DO_MK_PLAIN ext=$DO_MK_EXT msc=$DO_MK_MSC bridge plus=$DO_MK_PLUSBR mini=$DO_MK_MINIBR"
}
if [ "$TIER" = changed ]; then
  set -f; PLAN=1; define_jobs > /dev/null 2>&1; PLAN=; echo "### TIER=changed selection"; plan_changed; set +f
  [ "$TIER" = all ] && echo "tier changed -> all (fallback, reasons in $L/selection.txt)"
  [ -z "${CHANGED_PLAN_ONLY:-}" ] || { echo "CHANGED_PLAN_ONLY: selection written, nothing run"; exit 0; }
fi

# the base (rt_lane.sh lane_base_begin, 2026-12-07 r2): ONE ticket of RT_BASE_CORES (default W) of class suite-short, held for the whole run. It
# queues and backfills exactly like the old `heavy-slot.sh run suite-short -- run_tests.sh`, so a lane run is never slower than that: the
# prefix (unit compiles, smoke, build_plugs, modules, ui_shot makes) runs on it at its width, then its cores are the sim job slots, and up to
# RT_LANE_EXTRA (2) extra 1 core yield lanes come on top while cores sit idle (a no-wait try, never ahead of another owner's waiter). Pure per
# job lanes (RT_BASE_CORES=0) were measured 2026-12-07 at load 230: 1 of ~200 sims done in 27 min (each 1 core lane queued behind every other
# owner's 4 core compile) while the wrapped run on the same tip finished
W_RUN=$W
if [ "$RT_LANE_ON" = 1 ] && declare -F lane_base_begin > /dev/null && [ "${RT_BASE_CORES:-$W}" != 0 ]; then
  BC=${RT_BASE_CORES:-$W}; case $BC in ''|*[!0-9]*) BC=$W;; esac
  phase base_wait setup; lane_base_begin "$BC"; phase_end base_wait
  if [ -n "${LANE_BASE:-}" ]; then
    W=$LANE_BASE_CORES; [ -n "$JOBS_ASKED" ] || JOBS=$((W + ${RT_LANE_EXTRA:-2}))
    echo "base: $W cores (class ${RT_BASE_CLASS:-suite-short}) for the whole run, the prefix on it, then $W sim slots and up to ${RT_LANE_EXTRA:-2} extra 1 core lanes while cores are idle, $JOBS jobs at a time"
  else echo "base: not granted, every job takes its own lane"; fi
fi
UJ=${UNIT_JOBS:-$W}
echo "### host unit tests (compiles in the background)"
# the host unit tests: every test binary is one queued compile (ucc NAME FLAGS AND SOURCES, the binary is $T/NAME), run UJ at a time by
# xargs -P, each source compiled with ccache when it is installed (CCACHE=, empty, turns it off), then linked
CCACHE=${CCACHE-$(command -v ccache 2> /dev/null)}; export CCACHE_BASEDIR=${CCACHE_BASEDIR:-$wt} CCACHE_NOHASHDIR=${CCACHE_NOHASHDIR:-1}
mkdir -p "$T/ucc" "$T/uobj"; nucc=0
ucc() {  # ucc NAME ARGS...: the sources (*.cpp) are compiled one by one with -c, every other argument goes to the compiles and the link
  local n=$1 a i=0 fl=() src=() objs=(); shift
  for a in "$@"; do case $a in *.cpp) src+=("$a");; *) fl+=("$a");; esac; done
  nucc=$((nucc+1))
  { printf 'cd %q || exit 1\n{ ' "$wt"
    for a in "${src[@]}"; do i=$((i+1)); objs+=("$T/uobj/$n.$i.o"); printf '%s c++ %s -c %q -o %q && ' "${CCACHE:-}" "$(printf '%q ' "${fl[@]}")" "$a" "$T/uobj/$n.$i.o"; done
    printf 'c++ %s %s -o %q; } > %q 2>&1 || echo "BUILD FAIL %s"\n' "$(printf '%q ' "${fl[@]}")" "$(printf '%q ' "${objs[@]}")" "$T/$n" "$L/$n.build.log" "$n"
  } > "$T/ucc/$(printf '%03d' "$nucc")-$n.sh"
}
{
phase unit_builds build
python3 -I synth-open/tools/oxide_tape.py check > "$L/oxide_tape.log" 2>&1 || { echo "FAIL oxide_tape check (releases/oxide-tape vs the script), see $L/oxide_tape.log"; echo 1 > "$T/units.bad"; }
python3 -I synth-open/tools/waves_curated.py check > "$L/waves_curated.log" 2>&1 || { echo "FAIL waves_curated check (releases/waves vs MANIFEST.txt), see $L/waves_curated.log"; echo 1 > "$T/units.bad"; }
TESTS="plug_bank_test plug_index_test plug_logo_test plug_ui_nav_test plug_defer_test sat_softknee_test plug_work_test plug_scan_cache_test synth_order_test plug_transport_test plug_files_test wave_name_test sample_slot_test wave_pin_codec_test wave_clamp_test"
for t in $TESTS; do
  ucc "$t" -std=c++20 -O1 -Wall -I synth-open synth-open/tools/$t.cpp
done
ucc plug_sidecar_test -std=c++20 -O1 -Wall -I synth-open -I synth-open/tools/plug_stub synth-open/tools/plug_sidecar_test.cpp
# MPE out: the allocator of core/source/mtMpeOut.h against a recording sink, random streams (stuck notes, over the member count, bends)
ucc mpe_out_test -std=c++20 -O1 -Wall -Wextra synth-open/tools/mpe_out_test.cpp
# a file replaced through <path>.tmp and <path>.bak (core/FileManager/fileReplace.h), power cut at every card step
ucc file_replace_test -std=c++20 -O1 -Wall -Wextra -I core/FileManager synth-open/tools/file_replace_test.cpp
# project.mtff: the codec and the file rules on an in-memory card (power loss at every step), unknown lines kept, stale stamp, nested paths
ucc plug_mtff_test -std=c++20 -O1 -Wall -Wextra -I synth-open -I synth-open/tools/plug_stub synth-open/tools/plug_mtff_test.cpp
# the same test on the MK66 layout of Mtff (no synth.N.auto.K fields: the Tracker+ / Mini lines are unknown lines there)
# the Scala (.scl) parser of the tuning: good files and every reject, plain and under the sanitizers (microtuning phase 2)
MS=(-std=c++20 -O1 -Wall -Wextra -I core/source synth-open/tools/mtscala_test.cpp)
ucc mtscala_test "${MS[@]}"
ucc mtscala_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${MS[@]}"
ucc plug_mtff_mk66_test -std=c++20 -O1 -Wall -Wextra -DMTFF_NO_SYNTH_AUTO -I synth-open -I synth-open/tools/plug_stub synth-open/tools/plug_mtff_test.cpp
# the integer sequencer clock against the stock double accumulator (core/source/internalTickClock.h), 1 simulated minute per run here
# the IMX plugin loader test, both hosts (job plug_load_imx), and the run time engine list of the stock (Tracker+ and Mini) synth path,
# IMX port P7 H6 (core/synth/synth_types.h)
ucc plug_load_test_imx -std=c++20 -O1 -Wall -Wextra -DPLATFORM_IMX -I synth-open synth-open/tools/plug_load_test.cpp
ucc plug_load_test_mk66 -std=c++20 -O1 -Wall -Wextra -I synth-open synth-open/tools/plug_load_test.cpp
ucc synth_types_test -std=c++20 -O1 -Wall -Wextra -Werror -I core/synth synth-open/tools/synth_types_test.cpp
# the engine switch maps (core/synth/synth_engineset.h): stored numbers, .patch ids and the one byte patch file rewrite
ucc engineset_test -std=c++20 -O1 -Wall -Wextra -Werror -I core/synth synth-open/tools/engineset_test.cpp
ucc engine_alias_test -std=c++20 -O1 -Wall -Wextra -Werror -I synth-open synth-open/tools/engine_alias_test.cpp
ucc stereo_mirror_gate_test -std=c++20 -O1 -Wall -Wextra -Werror synth-open/tools/stereo_mirror_gate_test.cpp
# the plugin loader checks of review 2.1 round 6 (plug_synth_check.h, plug_desc_check.h, plug_cpu_rules.h, plug_bank.h, plug_load.h)
PLC=(-std=c++20 -O1 -Wall -Wextra -Werror -I synth-open synth-open/tools/plug_loader_checks_test.cpp)
ucc plug_loader_checks_test "${PLC[@]}"
ucc plug_loader_checks_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${PLC[@]}"
ucc seq_tick_test -std=c++20 -O2 -Wall -I core/source synth-open/tools/seq_tick_test.cpp
# the sequencer's private random generator of the seeded random takes (core/source/seqRandom.h)
ucc seq_random_test -std=c++20 -O2 -Wall -Wextra -I core/source synth-open/tools/seq_random_test.cpp
# the Random FX roll among the filled patch slots (core/source/seqPatchRoll.h)
ucc seq_patch_roll_test -std=c++20 -O2 -Wall -Wextra -I core/source synth-open/tools/seq_patch_roll_test.cpp
# the Slice step FX pick with no slices (core/source/seqSlice.h, review 2.1 R2-32), UBSan aborts on a modulo by 0
ucc seq_slice_test -std=c++20 -O1 -Wall -Wextra -Werror -fsanitize=integer-divide-by-zero -fno-sanitize-recover=all -I core/source synth-open/tools/seq_slice_test.cpp
# the crash report writer (core/source/CrashReport.cpp): content, once only, 20 file cap, unknown cause, failed write
ucc crash_report_test -std=c++20 -O1 -Wall -Wextra -DCRASHREPORT_HOST -I core/include -I core/source synth-open/tools/crash_report_test.cpp core/source/CrashReport.cpp
# the card Io of the CE .psyn host (core/synth/engines/PsynCardIo.h, Synth.cpp) over the IMX listDirContents contract (2.1 delta review
# finding 1) and the .psyn stored numbers kept on the card (PsynIds.h, finding 2)
# the two SD card layouts (core/source/CardLayout.cpp): /System, /.system and the old root folders, per category, over a card double
ucc card_layout_test -std=c++20 -O1 -Wall -Wextra -Werror -I core/include synth-open/tools/card_layout_test.cpp core/source/CardLayout.cpp
ucc psyn_io_test -std=c++20 -O1 -Wall -Wextra -Werror -I core/include -I core/synth/engines synth-open/tools/psyn_io_test.cpp
ucc psyn_ids_test -std=c++20 -O1 -Wall -Wextra -Werror -I core/synth/engines synth-open/tools/psyn_ids_test.cpp
# the record lifetime of the .psyn host (PsynSynthVoice.cpp itself, fake plugins through the PSYN_UNIT_HOST entry, review round 1 findings 3,
# 4, 11, 14 and 15). The lib headers are 32 bit: tiny optional as x64 and static_assert off, as the ui_shot host build does
ucc psyn_life_test -std=c++20 -O1 -Wall -Wextra -Wno-unused-parameter -DTINY_OPTIONAL_x64 '-D_GLIBCXX_THROW_OR_ABORT(x)=__builtin_abort()' '-Dstatic_assert(...)=' -DPLATFORM_IMX -DFEATURE_SYNTH -DPLUS_SYNTH_HARNESS -DFF_PSYN_GUEST -DPSYN_UNIT_HOST -I synth/include -I util/include -I util/3rdparty -I core/config -I core/synth -I core/include -I synth-open -I synth-open/ot -I synth-open/plug -I core/synth/engines synth-open/tools/psyn_life_test.cpp core/synth/engines/PsynSynthVoice.cpp
# the checked whole-file read of the ui_shot ELF loaders (loadAxf, plusproxy), a directory or a failed ftell no longer reaches vector::resize (review 2.1 round 8)
ucc host_readfile_test -std=c++20 -O1 -Wall -Wextra -I synth-open/tools/ui_shot synth-open/tools/host_readfile_test.cpp
ucc linein_ring_test -std=c++20 -O2 -Wall -Wextra -include algorithm -I core/libs/Audio synth-open/tools/linein_ring_test.cpp
# the Tape FX arithmetic (Stop 1-64, Start 65-128) and the id 51 load migration (core/source/tapeFx.h)
ucc tape_fx_test -std=c++20 -O2 -Wall -I core/source synth-open/tools/tape_fx_test.cpp
# the CPU kernels of core/libs/Audio (the firmware includes the very headers the tests include): old loop against new loop, bit for bit
ucc kern_sample_read_test -std=c++20 -O2 -Wall -I core/libs/Audio synth-open/tools/kern_sample_read_test.cpp
ucc kern_env_steady_test -std=c++20 -O2 -Wall -I synth-open/tools/kern_host -I core/libs/Audio synth-open/tools/kern_env_steady_test.cpp
ucc kern_gain_copy_test -std=c++20 -O2 -Wall -I synth-open/tools/kern_host -I core/libs/Audio synth-open/tools/kern_gain_copy_test.cpp
ucc kern_synth_part_test -std=c++20 -O2 -ffp-contract=fast -Wall -I core/libs/Audio synth-open/tools/kern_synth_part_test.cpp
# the Parts sidecar codec and song order (core/source/parts_format.h)
ucc parts_format_test -std=c++20 -O1 -Wall -I core/source synth-open/tools/parts_format_test.cpp
ucc ext_loader_test -std=c++20 -O1 -Wall -I synth-open -I core/include synth-open/tools/ext_loader_test.cpp
ucc ext_recovery_test -std=c++20 -O1 -Wall -Wextra -I synth-open -I core/include synth-open/tools/ext_recovery_test.cpp
# the chord matcher and the chord names of the chord capture (core/source/mtChord.cpp), plain and with ASan/UBSan
CM=(-std=c++20 -O1 -Wall -I core/source synth-open/tools/chord_match_test.cpp core/source/mtChord.cpp)
ucc chord_match_test "${CM[@]}"
ucc chord_match_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${CM[@]}"
# the hand roll of a recognised chord: the Strum FX value and its slot (core/source/mtRoll.h, header only), plain and with ASan/UBSan
SR=(-std=c++20 -O1 -Wall -Wextra -I core/source synth-open/tools/strum_roll_test.cpp)
ucc strum_roll_test "${SR[@]}"
ucc strum_roll_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${SR[@]}"
# the scale snap function (core/source/scales.cpp, per track snap at playback): every note x root x scale x mode against a brute force
SS=(-std=c++20 -O1 -Wall -DFEATURE_FF_CORE -DAUDIO_CORE_RAM= -I synth-open/tools/scale_stub -I core/source synth-open/tools/scale_snap_test.cpp core/source/scales.cpp)
ucc scale_snap_test "${SS[@]}"
# the pattern idea generator of the Fill dialog (core/source/mtPatternGen.cpp, needs scales.cpp), plain and with ASan/UBSan
PG=(-std=c++20 -O1 -Wall -Wextra -I synth-open/tools/kern_host -I core/source synth-open/tools/pattern_gen_test.cpp core/source/mtPatternGen.cpp core/source/scales.cpp)
ucc pattern_gen_test "${PG[@]}"
ucc pattern_gen_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${PG[@]}"
FC=(-std=c++20 -O1 -Wall -I core/source synth-open/tools/follow_chord_test.cpp core/source/mtFollowChord.cpp)
ucc follow_chord_test "${FC[@]}"
ucc follow_chord_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${FC[@]}"
# the extension ids of the plugin ABI: all distinct, PLUG_EXT_CHORD off the 5 of PLUG_EXT_FILES (host level 2 line)
ucc plug_abi_ids_test -std=c++20 -O1 -Wall -I synth-open synth-open/tools/plug_abi_ids_test.cpp
# the Features registry and its file parser (core/source/features.cpp), plain and with ASan/UBSan
# the Synth play page's voice router (core/source/synthPlayRouter.cpp): notes, velocity curves, the 8 note table, sustain, CC 123 / 120 / 121, exit cleanup, bend, filters
SPT=(-std=c++20 -O1 -Wall -Wextra -DSYNTHPLAY_TEST -I core/source synth-open/tools/synth_play_test.cpp core/source/synthPlayRouter.cpp)
ucc synth_play_test "${SPT[@]}"
ucc synth_play_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${SPT[@]}"
# the Synth play page REC capture (core/source/synthPlayRec.cpp): the mono mix, whole blocks, the stop at the capacity, the trailing silence trim
SRT=(-std=c++20 -O1 -Wall -Wextra -DSYNTHPLAYREC_TEST -I core/source synth-open/tools/synth_rec_test.cpp core/source/synthPlayRec.cpp)
ucc synth_rec_test "${SRT[@]}"
ucc synth_rec_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${SRT[@]}"
FT=(-std=c++20 -O1 -Wall -DFEATURE_EXT_HOOKS -DFEATURES_TEST -I core/source -I core/include synth-open/tools/features_test.cpp core/source/features.cpp)
ucc features_test "${FT[@]}"
ucc features_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${FT[@]}"
# Skip-back: the SDRAM ring of the master output and its WAV save (core/source/skipback.cpp), plain and with ASan/UBSan
SB=(-std=c++20 -O1 -Wall -Wextra -DFEATURE_EXT_HOOKS -DSKIPBACK_TEST -I core/source synth-open/tools/skipback_test.cpp core/source/skipback.cpp)
ucc skipback_test "${SB[@]}"
ucc skipback_test_san -g -fsanitize=address,undefined -fno-sanitize-recover=all "${SB[@]}"
# MIDI learn: the scaling and routing of core/source/midiLearn.h and its learn.map lines in project.mtff
ucc midi_learn_test -std=c++20 -O1 -Wall -Wextra -I synth-open -I synth-open/tools/plug_stub synth-open/tools/midi_learn_test.cpp
# transpose (core/source/mtTranspose.h, m8g-tsp)
ucc tsp_test -std=c++20 -O1 -Wall -I core/source synth-open/tools/tsp_test.cpp
# MOD import playlist guard (core/FileManager/modImportGuard.h, review finding 25)
ucc auto_drive_key_test -std=c++20 -O1 -Wall -Wextra -I core/synth synth-open/tools/auto_drive_key_test.cpp
ucc mod_import_guard_test -std=c++20 -O1 -Wall -Wextra -I core/FileManager synth-open/tools/mod_import_guard_test.cpp
if [ "$RT_LANE_ON" = 1 ]; then ls "$T"/ucc/*.sh | xargs -P "$UJ" -n 1 bash "$HERE/rt_lane.sh" exec 1 unit_compile bash   # one lane per compile
else ls "$T"/ucc/*.sh | xargs -P "$UJ" -n 1 bash; fi
phase_end unit_builds
} > "$T/units.out" 2>&1 < /dev/null &
units_pid=$!
echo "### smoke"
# the variants run side by side (each builds into its own temp dir and only reads the tree), smoke.log is their logs in the listed order
[ "$DO_SMOKE" = 0 ] || {
# Only the five built-in engines can be linked in (engines.mk), every other engine is a plugin (CHIP too since 1.3.0).
# PLUGENG=1 adds a run time plugin engine (a 100 engine library, missing numbers, names.txt).
smv=("|ACD FAT VAP WTFM" "TRIM=1|ACD FAT VAP WTFM PERC" "TRIM=1 PLUGENG=1|ACD FAT VAP WTFM PERC" "|ACD FAT VAP WTFM PERC" "PLUGENG=1|ACD FAT VAP WTFM PERC")
[ "$DO_SMOKE_ALL" = 0 ] && smv=("|ACD FAT VAP WTFM PERC")   # TIER=changed without a plugin or engine path: the plain 5 engine variant only
[ "$DO_SMOKE_ALL" = 0 ] || [ -z "${CHIP_PLUGIN_SRC:-}" ] || smv+=("TRIM=1 CHIP|ACD FAT VAP WTFM PERC" "TRIM=1 PLUGENG=1 CHIP|ACD FAT VAP WTFM PERC")
smp=(); i=0
for v in "${smv[@]}"; do
  e=${v%%|*}; s=${v#*|}; i=$((i+1))
  case $e in
    *CHIP) e=${e% CHIP}; sv=smoke_chip_$(echo "$e" | tr -c 'A-Za-z0-9\n' '_'); hdr="### env $e CHIP_PLUGIN_SRC | $s";;
    *) sv=smoke_$(echo "${e:-plain}_$s" | tr -c 'A-Za-z0-9\n' '_'); hdr="### env $e | $s";;
  esac
  while [ "$(for p in ${smp[@]+"${smp[@]}"}; do kill -0 "$p" 2> /dev/null && echo; done | wc -l)" -ge "$W" ]; do sleep 0.2; done
  ( echo "$hdr"; phase "$sv" smoke
    lane_run "${RT_SMOKE_CORES:-2}" "$sv" env $e sh synth-open/tools/run_smoke.sh "$s"; echo "### rc=$?"; phase_end "$sv" ) > "$T/smoke.$i.log" 2>&1 < /dev/null &
  smp+=($!)
done
wait "${smp[@]}"
for j in $(seq 1 "$i"); do cat "$T/smoke.$j.log"; done; } > "$L/smoke.log" 2>&1
[ "$DO_SMOKE" = 0 ] || { grep -c '^### rc=0' "$L/smoke.log" | sed 's/^/smoke variants rc=0: /'; grep '^### rc=' "$L/smoke.log" | grep -v 'rc=0' | sed 's/^/smoke NONZERO /'; }

if [ -z "${NO_BUILD_PLUGS:-}" ] && [ "$DO_PLUGS" != 0 ]; then
  echo "### build_plugs"
  if [ -z "$TOOLCHAIN" ]; then
    echo "build_plugs: no toolchain (set TOOLCHAIN)"; bprc=1
  elif ! "$PY" -c 'import unicorn' 2> /dev/null; then
    echo "build_plugs: $PY has no unicorn module (set PY)"; bprc=1
  else
    phase build_plugs build+run
    (lane_run "${RT_PLUGS_CORES:-2}" build_plugs bash synth-open/plug/build_plugs.sh "$out/plugins") > "$L/build_plugs.log" 2>&1; bprc=$?
    phase_end build_plugs
  fi
  echo "build_plugs rc=$bprc"
  [ "$bprc" -eq 0 ] || { echo "build_plugs FAILED"; bad=$((bad+1)); }
fi

# the shipped plugins the index and logo tests read: $PLUGDIR, else the pinned modules (engines/external.lock.json) from the shared cache,
# the local module builds or the release assets, in that order (rt_modules.sh, build_plugs.sh builds only the SDK examples)
if [ -z "${PLUGDIR:-}" ] && [ "$DO_MODS" != 0 ]; then
  PLUGDIR=$out/modules; PLUGDIR_SET=1; phase fetch_modules setup
  rt_modules_resolve engines/external.py "$RT_MOD_CACHE" engines/external.lock.json "$PLUGDIR" "$L/fetch_modules.log" ||
    { echo "the pinned modules are NOT AVAILABLE (cache, local builds, release assets), see $L/fetch_modules.log"; bad=$((bad+1)); }
  phase_end fetch_modules
fi
echo "plugins for the index and logo tests: ${PLUGDIR:-none (unit tier)}"

# Tiers (TIER): unit = the firmware name checks and the host unit tests only (no smoke, no plugin build, no ui_shot, about two minutes),
# sim = unit + the ui_shot sims and the other heavy host legs, all (default) = everything. JOBS (default W): sim jobs run in parallel, each
# writes its own log ($L/jobs/NNN-name.log, folded into plug_tests.log in the listed order) and its own output dir. ui_shot builds a sim
# starts itself are serialised by a make lock (a PATH shim), so two sims never build one OUT dir at once. JOBS=1 is the old sequential run.
mkdir -p "$L/jobs" "$T/bin"; nj=0
REAL_MAKE=$(command -v make)
rt_write_make_shim "$T/bin/make" "$REAL_MAKE" "$T/make.lock"
export PATH="$T/bin:$PATH"
exec 3>&1
{
 # sim tier: every ui_shot flavour the run_tests sims share is built once here, before any sim starts. A sim of the plain flavour gets
 # the binary as UI_SHOT_BIN and runs no make of its own. Sims that build a flavour of their own go through the make lock below
 if [ "$DO_MK_PLAIN" != 0 ]; then
  phase ui_shot_make_plain build
  make -s -C synth-open/tools/ui_shot -j"$W" > "$L/ui_shot_make.log" 2>&1
  phase_end ui_shot_make_plain
 fi
 if [ "$DO_MK_EXT" != 0 ]; then
  # a build left from an older tree has no fxmute poke
  phase ui_shot_make_ext build
  make -s -C synth-open/tools/ui_shot EXTHOOKS=1 OUT="$out/ui-shot-ext" -j"$W" > "$L/ui_shot_ext_make.log" 2>&1
  phase_end ui_shot_make_ext
 fi
 if [ "$DO_MK_MSC" != 0 ]; then
  phase ui_shot_make_msc build
  make -s -C synth-open/tools/ui_shot EXTHOOKS=1 USB_MSC=1 OUT="$out/ui-shot-msc" -j"$W" > "$L/ui_shot_msc_make.log" 2>&1
  phase_end ui_shot_make_msc
 fi
 # the two BRIDGE=1 flavours the bridge jobs read (BRIDGE_PLUS_JOBS, BRIDGE_MINI_JOBS): built here, one after the other, never by a sim of the pool
 if [ "$DO_MK_PLUSBR" != 0 ]; then
  phase bridge_make_plus build
  BUILD_ONLY=1 bash synth-open/tools/ui_shot/plus_smoke.sh > "$L/bridge_make_plus.log" 2>&1 || { echo "bridge_make_plus FAILED, see $L/bridge_make_plus.log"; bad=$((bad+1)); }
  phase_end bridge_make_plus
 fi
 if [ "$DO_MK_MINIBR" != 0 ]; then
  phase bridge_make_mini build
  BUILD_ONLY=1 bash synth-open/tools/ui_shot/mini_smoke.sh > "$L/bridge_make_mini.log" 2>&1 || { echo "bridge_make_mini FAILED, see $L/bridge_make_mini.log"; bad=$((bad+1)); }
  phase_end bridge_make_mini
 fi
 # the background leg of the prefix (the unit compiles) ends before any job starts
 wait "$units_pid"
 ! declare -F lane_base_slots > /dev/null || lane_base_slots   # the prefix ended: the base cores become the sim job slots
 W=$W_RUN
 { cat "$T/units.out"; } >&3
 bad=$((bad + $(cat "$T/units.bad" 2> /dev/null || echo 0)))
 # inode and mtime of the three ui_shot binaries the sims share, to see after the pool whether a relink happened under a running sim
 relink_sig() { ls -li "$1/ui_shot" 2> /dev/null | awk '{ print $1, $6, $7, $8 }'; }
 for f in ui-shot ui-shot-ext ui-shot-msc; do [ "$f" = ui-shot ] && d="$wt/build/ui-shot" || d="$out/$f"; relink_sig "$d" > "$T/relink.$f"; done
 phase jobs_wall run
 # one define list (config/ff_release.mk): the sim flavours against the release list, and a release build log of this tree when there is one
 rl=$(ls -t "$wt"/build/poly-release*.log 2>/dev/null | head -1)
 # our feature conditionals in stock files may only go down (core/include/ff_hooks.h is the way in)
 # the firmware name and table checks (host scripts that write nothing into the tree), queued unit jobs like the rest
 define_jobs
} > "$L/plug_tests.log" 2>&1
[ "${#MUT_SKIPPED[@]}" -eq 0 ] || echo "mutation jobs skipped: ${#MUT_SKIPPED[@]} (set MUT=1 or TIER=rc to run them)$([ "$TIER" = changed ] && echo ", ${#MUT_SELECTED_SKIPPED[@]} of them cover a changed path: ${MUT_SELECTED_SKIPPED[*]}")"
[ "$MUT" != 1 ] || echo "mutation jobs run (MUT=1$([ "$RC_RUN" = 1 ] && echo ', TIER=rc'))"
# The two sims that run plugin bytes (septfx_sim, fx34_compat_sim) both make the same build/ui-shot-bridge. After a clean build it is stale for both:
# one relinks it while the other runs it (Abort trap: 6, RED under load, GREEN alone). Build it once here, before the parallel jobs start, so their
# own make is a no-op. A failed prebuild is only logged, the sims then fail with their own message (kept in the job log).
if [ "${NEED_BRIDGE:-}" = 1 ] && [ "$JOBS" -gt 1 ] && [ -z "${UI_SHOT_BIN:-}${UI_SHOT_BIN_BRIDGE:-}" ] && [ -z "${PLAN:-}" ]; then
  phase bridge_prebuild build
  ( . "$wt/synth-open/tools/ui_shot/bridge_env.sh" && bridge_env "$wt" &&
    make -s -C "$wt/synth-open/tools/ui_shot" -j"$(sh "$wt/synth-open/tools/jobs.sh" n)" "${BRIDGE_ARGS[@]}" OUT="$wt/build/ui-shot-bridge" ) > "$L/bridge_prebuild.log" 2>&1 \
    && echo "bridge prebuild: build/ui-shot-bridge up to date before the parallel sims" \
    || echo "bridge prebuild FAILED (the sims report their own error), see $L/bridge_prebuild.log"
  phase_end bridge_prebuild
fi
run_queue
wait
! declare -F lane_base_end > /dev/null || lane_base_end   # the base goes back once the last job ended
phase_end jobs_wall
# a ui_shot binary relinked while sims ran it (the link is atomic since poly-test-speed-r3, so this is information, not a failure)
if [ "$DO_MK_PLAIN$DO_MK_EXT$DO_MK_MSC" != 000 ]; then
  for f in ui-shot ui-shot-ext ui-shot-msc; do [ "$f" = ui-shot ] && d="$wt/build/ui-shot" || d="$out/$f"
    [ "$(relink_sig "$d")" = "$(cat "$T/relink.$f" 2> /dev/null)" ] && echo "ui_shot binary $f: not relinked during the pool" || echo "ui_shot binary $f: RELINKED during the pool"
  done
fi
cat "$L"/jobs/*.log >> "$L/plug_tests.log" 2>/dev/null
grep -E '^### (run|rc)' "$L/plug_tests.log" | paste - -

# verdict: every smoke variant and every test built and rc 0 (build_plugs too unless skipped)
bad=$((bad + $(cat "$L/smoke.log" "$L/plug_tests.log" 2> /dev/null | grep '^### rc=' | grep -vc '^### rc=0$')))
nb=$(grep -c '^### rc=' "$L/plug_tests.log")
for f in "$L"/*.build.log; do [ -s "$f" ] && grep -q 'error' "$f" && { echo "BUILD ERROR $f"; bad=$((bad+1)); }; done
nsmoke=5; [ -z "${CHIP_PLUGIN_SRC:-}" ] || nsmoke=7; [ "$DO_SMOKE_ALL" != 0 ] || nsmoke=1
[ "$DO_SMOKE" = 0 ] || [ "$(grep -c '^### rc=0$' "$L/smoke.log")" -eq "$nsmoke" ] || { echo "smoke: not $nsmoke variants"; bad=$((bad+1)); }
phase_end total
TSV=$L/timings.tsv; [ "$TIER" = all ] || TSV=$L/timings.$TIER.tsv   # a partial run (unit, sim, changed) never replaces the full run's timings.tsv
{ printf 'secs\tname\tkind\tstart\tend\tload1\n'
  { cat "$L/phases.raw"
    for f in "$L"/jobs/*.log; do [ -f "$f" ] || continue
      awk -v n="$(basename "$f" .log | cut -d- -f2-)" '$1 == "###" && $2 == "start" { s = $3; l = $5 }
        $1 == "###" && $2 == "end" { printf "%s\tjob:%s\t%s\t%s\t%s\t%s\n", $5, n, $7, s, $3, l }' "$f"
    done
    # a full run without the mutation jobs keeps their rows of the last full run (the longest first order of the next RC run needs them)
    [ "$TIER:${#MUT_SKIPPED[@]}" = all:0 ] || [ ! -s "$T/prev_full_timings.tsv" ] || for m in "${MUT_SKIPPED[@]}"; do awk -F'\t' -v n="job:$m" '$2 == n' "$T/prev_full_timings.tsv"; done
  } | sort -t "$(printf '\t')" -k1,1 -g -r; } > "$TSV"
if [ "$RT_LANE_ON" = 1 ]; then
  echo "job lanes at the end: $(awk -F'\t' '{ n++; w += $3; if ($3 > m) { m = $3; k = $1 } if ($4 != 0) f++ } END { printf "%d lanes, %.0f s waited in all, longest wait %.0f s (%s), %d without a lane", n, w, m, k, f }' "$T/lanes/lanes.tsv" 2> /dev/null)"
else
echo "job width at the end: $(cat "$T/grant" 2> /dev/null) (started at $W, pool $JOBS$([ -z "$JOBS_FIXED" ] || echo ", fixed by JOBS"))$(grep -h '^grow to' "$T/grant.log" 2> /dev/null | sed 's/^/, /' | tr -d '\n')"
fi
echo "timings: $TSV (longest: $(sed -n 2,6p "$TSV" | awk -F'\t' '{printf "%s %ss, ", $2, $1}'))"
nhang=$(grep -c '^### HANG .* RED$' "$L/plug_tests.log" 2> /dev/null); flaky=$(grep -h '^### FLAKY ' "$L/plug_tests.log" 2> /dev/null | awk '{print $3}' | tr '\n' ' ')
[ "$nhang" -eq 0 ] || echo "HANG jobs (killed twice by the job timeout): $(grep -h '^### HANG .* RED$' "$L/plug_tests.log" | awk '{print $3}' | tr '\n' ' ')"
[ -z "$flaky" ] || echo "FLAKY jobs (hung once, passed on the retry): $flaky"
# the boot gate: a SKIP (no Renode, no devtools checkout, no axf) checked nothing, say so right above the verdict, a pass count only counts PASS lines
bgs=$(grep -h '^BOOT_GATE SKIP' "$L/plug_tests.log" 2> /dev/null)
bgp=$(grep -h '^BOOT_GATE PASS' "$L/plug_tests.log" 2> /dev/null | awk '{print $3}' | tr '\n' ' ')
[ -z "$bgs" ] || { echo "!!! BOOT GATE SKIPPED, the Renode boot check did NOT run for these images (this is not a pass):"; echo "$bgs" | sed 's/^/!!!   /'; }
[ -z "$bgp$bgs" ] || echo "boot gate: PASS ${bgp:-none}, SKIP $(echo "$bgs" | grep -c .)$([ -z "$bgs" ] || echo " (see the !!! lines)"), jobs boot_* in $L/jobs"
if [ "$bad" -eq 0 ] && [ "$nb" -ge 10 ]; then
  [ -z "$flaky" ] || { echo "RESULT: FLAKY (green after a retry: $flaky)"; exit 2; }
  # only here, on the GREEN path: one gate ledger line for this tree (or the reason there is none), never a change of the verdict
  rt_ledger_record "$RT_MOD_CACHE" "$wt" "$TIER_ASKED" "${BASE:-}" "$MUT" "$nb" "$(echo "$bgp" | wc -w | tr -d ' ')" "$(echo "$bgs" | grep -c .)" "$(rt_ledger_tcver "$TOOLCHAIN")" "$LEDGER_START" "$LEDGER_WHY"
  echo "RESULT: GREEN"; exit 0
fi
echo "RESULT: RED ($bad failing, $nb tests ran)"; exit 1
