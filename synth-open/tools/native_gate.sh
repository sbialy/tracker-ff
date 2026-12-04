#!/bin/bash
# The native 12.3 gate, replacement of container_gate.sh (OrbStack, GCC 10.3, retired). USER RULE 2026-12-02: every Mac build is the native
# ~/prj/poly/agt/12.3.rel1, MK66 and IMX alike, IMX images with IMX_GCC12=1. No container, no GCC 10.3.
#
#   synth-open/tools/native_gate.sh [-o OUTDIR] REV [REV...]
#
# Same contract as container_gate.sh: a REV is checked out into a scratch git worktree of its own (the caller's tree is never touched),
# six steps per rev in the same order: plus, mini, ratchet (make stack-ratchet-release), margin (stack-margin on the image the ratchet
# built, no second make original), lint (make lint-delta-release), ptfx. Plus and Mini run with IMX_GCC12=1. Output dir:
# ~/.cache/poly-container-gate/<stamp>.XXXX/ (same place and format as before, bin/tip-gate.sh in the orchestrator reads it), results.tsv has
# one line per step: rev (first 7 chars), step (plus mini ratchet margin lint ptfx), rc, wall seconds. rc 0 = pass, HANG = no progress for
# GATE_HANG_MIN minutes (the lane was killed). Exit 0 GREEN (every line rc 0, "GATE GREEN (...) <outdir>"), 1 RED ("GATE RED (...) <outdir>"),
# 3 BLOCKED (toolchain missing or the wrong version, no heavy-slot within the wait), 2 usage.
#
# Until the IMX_GCC12 knob is on the rev (poly-imx-gcc12-r4b), plus and mini fail on 12.3 at startup_mimxrt1051.cpp:651 ("arrays of
# functions are not meaningful"): a red plus/mini on a rev without the knob is expected, it is not worked around with another compiler.
#
# Queue: heavy-slot class compile (GATE_CLASS) then orch-jobs tokens, in the foreground, no bypass. Never wrap this script in a second
# heavy-slot ticket (it would wait on itself), GATE_HELD=1 is the one exception (the caller holds the ticket, this run does not queue).
# Two lanes per rev run side by side in two worktrees: A = plus, ratchet, margin. B = mini, lint, ptfx.
#
# env: GATE_REPO (default ~/prj/poly), GATE_TC (toolchain prefix, default $GATE_REPO/agt/12.3.rel1/bin/arm-none-eabi-), GATE_J (make -j of lane A,
#      default the orch-jobs grant, else the CPU count, lane B takes half), GATE_JOBS_WANT (orch-jobs tokens, default 8), GATE_HANG_MIN (default 15),
#      GATE_HANG_SEC (overrides GATE_HANG_MIN, a test shortens it), GATE_MAX_MIN (hard cap, default 150), GATE_STEPS (subset, default
#      "plus mini ratchet margin lint ptfx"), GATE_SLOT_WAIT (queue wait seconds, default 7200), GATE_CLASS (heavy-slot class, default compile),
#      GATE_HELD=1, GATE_STAGE (output root), GATE_LINT_BASE (default origin/main of GATE_REPO), ORCH (orchestrator dir).
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
self=$here/$(basename "$0")
REPO=${GATE_REPO:-$HOME/prj/poly}
TC=${GATE_TC:-$REPO/agt/12.3.rel1/bin/arm-none-eabi-}
JOBS_WANT=${GATE_JOBS_WANT:-8}
HANG_MIN=${GATE_HANG_MIN:-15}
HANG_SEC=${GATE_HANG_SEC:-$((HANG_MIN * 60))}
MAX_MIN=${GATE_MAX_MIN:-150}
STEPS=${GATE_STEPS:-plus mini ratchet margin lint ptfx}
SLOT_WAIT=${GATE_SLOT_WAIT:-7200}
CLASS=${GATE_CLASS:-compile}
LINT_BASE=${GATE_LINT_BASE:-origin/main}
ORCH=${ORCH:-$HOME/prj/orchestrator}
export PATH="/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin:$PATH"

log() { echo "[gate $(date +%T)] $*"; }
killtree() { # PID: children first, then the process itself
  local c
  for c in $(pgrep -P "$1" 2>/dev/null); do killtree "$c"; done
  kill -TERM "$1" 2>/dev/null
}
want() { case " $STEPS " in *" $1 "*) return 0;; esac; return 1; }

# ---------------------------------------------------------------------------------------------------------------------------------------
# inner mode: runs under heavy-slot and orch-jobs, builds every rev of $out/revs.txt in scratch worktrees
# ---------------------------------------------------------------------------------------------------------------------------------------
if [ "${1:-}" = __inner ]; then
  out=$2
  J=${GATE_J:-${ORCH_JOBS:-$(sysctl -n hw.ncpu)}}; case $J in ''|*[!0-9]*|0) J=4;; esac
  JB=$(( (J + 1) / 2 ))
  work=$out/work
  mkdir -p "$work"
  LANES=()
  # shellcheck disable=SC2329  # runs from the traps
  cleanup() {
    local p
    for p in "${LANES[@]:-}"; do [ -n "$p" ] && killtree "$p"; done
    for d in "$work"/*; do [ -d "$d" ] && git -C "$REPO" worktree remove --force "$d" >/dev/null 2>&1; done
    rm -rf "$work"; git -C "$REPO" worktree prune >/dev/null 2>&1
  }
  trap 'cleanup; exit 143' TERM INT HUP
  trap cleanup EXIT

  # step LANE NAME DIR CMD...: log to <out>/<sha7>/NAME.log, one results.tsv line, never aborts the run
  step() {
    local lane=$1 n=$2 dir=$3 s e rc; shift 3
    echo "$R7 $n" > "$out/cur-$lane"
    echo "### $R7 $n start $(date +%T) load $(sysctl -n vm.loadavg | awk '{print $2}')"
    s=$(date +%s)
    ( cd "$dir" && "$@" ) > "$out/$R7/$n.log" 2>&1; rc=$?
    e=$(date +%s)
    printf '%s\t%s\t%s\t%s\n' "$R7" "$n" "$rc" "$((e - s))" >> "$out/results.tsv"
    echo "### $R7 $n rc=$rc wall=$((e - s))s"
    rm -f "$out/cur-$lane"
    return 0
  }
  keep() { # files: images of the step, with their sha256
    local f
    for f in "$@"; do [ -f "$f" ] && { cp "$f" "$out/$R7/"; (cd "$out/$R7" && shasum -a 256 "$(basename "$f")" >> sha256.txt); }; done
  }

  while IFS= read -r rev; do
    R7=${rev:0:7}; mkdir -p "$out/$R7"; : > "$out/$R7/sha256.txt"
    a=$work/$R7-a; b=$work/$R7-b
    echo "### $R7 worktree $(date +%T)"
    for d in "$a" "$b"; do
      want_lane=1
      [ "$d" = "$b" ] && ! want mini && ! want lint && ! want ptfx && want_lane=0
      [ "$want_lane" = 1 ] || continue
      git -C "$REPO" worktree add -q --detach "$d" "$rev" >/dev/null 2>&1 && [ "$(git -C "$d" rev-parse HEAD)" = "$rev" ] \
        || { printf '%s\tworktree\t1\t0\n' "$R7" >> "$out/results.tsv"; continue 2; }
      mkdir -p "$d/agt"; ln -s "$REPO/agt/12.3.rel1" "$d/agt/12.3.rel1"
    done
    tag=$(git -C "$a" rev-parse --short=7 HEAD)
    { "${TC}gcc" --version | head -1; make --version | head -1; python3 --version; cppcheck --version 2>&1; echo "j=$J jb=$JB ncpu=$(sysctl -n hw.ncpu)"; } > "$out/$R7/versions.txt" 2>&1

    # lane B: mini, lint and ptfx next to lane A (own worktree, own build dirs)
    (
      want mini && { step B mini "$b" make mini NPROC="$JB" TOOLCHAIN="$TC" IMX_GCC12=1; keep "$b"/build/TrackerMini_*.ptf "$b"/platforms/imx/build-MINI/TrackerMini.axf; }
      want lint && step B lint "$b" make lint-delta-release LINT_BASE="$LINT_BASE" NPROC="$JB" TOOLCHAIN="$TC"
      want ptfx && { step B ptfx "$b" make ptfx TOOLCHAIN="$TC"; mkdir -p "$out/$R7/ptfx"; cp "$b"/editor-fx-sdk/build/Effects/*.ptfx "$out/$R7/ptfx/" 2>/dev/null
                     (cd "$out/$R7/ptfx" 2>/dev/null && shasum -a 256 ./*.ptfx > ../ptfx-sha256.txt 2>/dev/null); }
      exit 0
    ) &
    LB=$!
    # lane A: plus, then the release image of the ratchet and the margin gate on it
    (
      want plus && { step A plus "$a" make plus NPROC="$J" TOOLCHAIN="$TC" IMX_GCC12=1; keep "$a"/build/TrackerPlus_*.ptf "$a"/platforms/imx/build-PLUS/TrackerPlus.axf; }
      if want ratchet; then
        step A ratchet "$a" make stack-ratchet-release OUT_DIR="$a/build/gate" BUILD_TAG="$tag" NPROC="$J" TOOLCHAIN="$TC"
        keep "$a"/build/gate/PolyendTracker_*.ptf; cp "$a"/build/gate/stack-ratchet-build.log "$out/$R7/ratchet-build.log" 2>/dev/null
      fi
      if want margin; then
        # stack-margin-release would rebuild the image the ratchet just built: a rule added with a second -f runs the gate alone, with the
        # RELEASE_ARGS of the rev's own Makefile (so it works on any rev)
        # shellcheck disable=SC2016  # the $(MAKE) is for the generated makefile
        printf 'stack-margin-built:\n\t$(MAKE) --no-print-directory stack-margin $(RELEASE_ARGS)\n' > "$out/margin-built-$R7.mk"
        step A margin "$a" make -f Makefile -f "$out/margin-built-$R7.mk" stack-margin-built OUT_DIR="$a/build/gate" BUILD_TAG="$tag" NPROC="$J" TOOLCHAIN="$TC"
        cp "$a"/build/gate/stack-margin.txt "$a"/build/gate/stack-margin.json "$out/$R7/" 2>/dev/null
      fi
      exit 0
    ) &
    LA=$!
    LANES=("$LA" "$LB")

    # watchdog: any file under the run dir (step logs, both worktrees) changing counts as progress
    t0=$(date +%s); stamp=$out/.hbstamp; touch "$stamp"; hung=0
    while kill -0 "$LA" 2>/dev/null || kill -0 "$LB" 2>/dev/null; do
      sleep 5
      now=$(date +%s)
      if [ -n "$(find "$out" -type f -newer "$stamp" -print -quit 2>/dev/null)" ]; then
        touch "$stamp"
      else
        age=$(( now - $(stat -f %m "$stamp") ))
        if [ "$age" -gt "$HANG_SEC" ]; then echo "### HANG: no progress for ${age} s (limit ${HANG_SEC} s)"; hung=1; break; fi
      fi
      if [ $((now - t0)) -gt $((MAX_MIN * 60)) ]; then echo "### HANG: hard cap of $MAX_MIN min reached"; hung=1; break; fi
    done
    if [ "$hung" = 1 ]; then
      killtree "$LA"; killtree "$LB"; sleep 1; kill -KILL "$LA" "$LB" 2>/dev/null
      for lane in A B; do
        if [ -f "$out/cur-$lane" ]; then
          read -r hr hs < "$out/cur-$lane"; printf '%s\t%s\tHANG\t%s\n' "$hr" "$hs" "$(( $(date +%s) - t0 ))" >> "$out/results.tsv"
          rm -f "$out/cur-$lane"
        fi
      done
    fi
    wait "$LA" 2>/dev/null; wait "$LB" 2>/dev/null
    LANES=()
    sysctl -n vm.loadavg > "$out/$R7/loadavg-end.txt"
    for d in "$a" "$b"; do [ -d "$d" ] && git -C "$REPO" worktree remove --force "$d" >/dev/null 2>&1; done
    echo "### $R7 done $(date +%T)"
  done < "$out/revs.txt"
  echo "### all done"
  exit 0
fi

# ---------------------------------------------------------------------------------------------------------------------------------------
# outer mode
# ---------------------------------------------------------------------------------------------------------------------------------------
HS_PID='' out='' TAILER='' wait_start=$(date +%s)
revs=()
# shellcheck disable=SC2329  # runs from the traps
on_signal() { # signal-number: kill our own heavy-slot waiter (its runner cleans the worktrees), write what happened to results.tsv, exit 128+n
  trap '' TERM INT HUP
  log "signal $1: stopping the heavy-slot waiter and the gate run"
  if [ -n "$HS_PID" ] && kill -0 "$HS_PID" 2>/dev/null; then
    kill -TERM "$HS_PID" 2>/dev/null
    local i=0; while kill -0 "$HS_PID" 2>/dev/null && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    kill -KILL "$HS_PID" 2>/dev/null
  fi
  [ -n "${caff_pid:-}" ] && kill "$caff_pid" 2>/dev/null
  [ -n "$TAILER" ] && kill "$TAILER" 2>/dev/null
  if [ -n "$out" ] && [ -d "$out" ]; then
    # results.tsv records the interrupt: one TERM line per step that was running (rev, step, TERM, seconds it had run), else one
    # line for the phase it was in (queue = still waiting for the slot, run = between steps)
    local now f n=0 hr hs ph=queue; now=$(date +%s)
    for f in "$out"/cur-*; do
      [ -f "$f" ] || continue
      read -r hr hs < "$f"; printf '%s\t%s\tTERM\t%s\n' "$hr" "$hs" "$((now - $(stat -f %m "$f")))" >> "$out/results.tsv"; n=$((n + 1))
    done
    if [ "$n" = 0 ]; then
      grep -q '^### ' "$out/run.log" 2>/dev/null && ph=run
      hr=${revs[0]:-0000000}; printf '%s\t%s\tTERM\t%s\n' "${hr:0:7}" "$ph" "$((now - wait_start))" >> "$out/results.tsv"
    fi
    rm -rf "$out"/cur-* "$out/.hbstamp" "$out/work"
  fi
  exit $((128 + $1))
}
trap 'on_signal 15' TERM; trap 'on_signal 2' INT; trap 'on_signal 1' HUP
dest=
if [ "${1:-}" = -o ]; then dest=${2:-}; shift 2 || true; fi
[ $# -ge 1 ] || { sed -n 3,5p "$0"; exit 2; }
blocked() { echo "BLOCKED: $*" >&2; exit 3; }

# 1. revs, resolved in the checkout this script lives in first (so HEAD and branch names mean this worktree's), then in GATE_REPO
for r in "$@"; do
  full=$(git -C "$root" rev-parse --verify -q "$r^{commit}" 2>/dev/null || git -C "$REPO" rev-parse --verify -q "$r^{commit}") || { echo "unknown rev: $r" >&2; exit 2; }
  revs+=("$full")
done

# 2. probes, before any work and before any queue ticket: the one toolchain of the rule, native 12.3
log "probe: toolchain ${TC}gcc"
[ -x "${TC}gcc" ] || blocked "${TC}gcc is missing (the rule is the native ~/prj/poly/agt/12.3.rel1, nothing else substitutes)"
ver=$("${TC}gcc" -dumpfullversion 2>/dev/null || "${TC}gcc" -dumpversion 2>/dev/null)
case $ver in 12.3*) ;; *) blocked "${TC}gcc is gcc ${ver:-?}, the gate needs 12.3 (Arm GNU Toolchain 12.3.rel1)";; esac
file "${TC}gcc" 2>/dev/null | grep -q arm64 || blocked "${TC}gcc is not a native arm64 binary (an x86_64 toolchain hangs under Rosetta)"
for t in git make python3 cppcheck; do command -v "$t" >/dev/null 2>&1 || blocked "$t is not on the PATH"; done
git -C "$REPO" rev-parse --verify -q "$LINT_BASE^{commit}" >/dev/null || blocked "lint base $LINT_BASE does not exist in $REPO"

# 3. output dir on the internal disk (a stalled external volume must not stop a run), -o DEST gets a copy at the end
stage_root=${GATE_STAGE:-$HOME/.cache/poly-container-gate}
mkdir -p "$stage_root" || exit 1
out=$(mktemp -d "$stage_root/$(date +%Y%m%d-%H%M%S).XXXX") || exit 1
printf '%s\n' "${revs[@]}" > "$out/revs.txt"
echo "native ${TC}gcc $ver" > "$out/toolchain.txt"
: > "$out/results.tsv"

# 4. the queue: heavy-slot (class compile), then orch-jobs tokens, then the run, all in the foreground
log "native gate, gcc $ver, class $CLASS, steps: $STEPS, out $out"
jobs_cmd=(bash "$self" __inner "$out")
if "$ORCH/bin/orch-jobs.sh" 2>&1 | grep -q 'run --want'; then
  jobs_cmd=("$ORCH/bin/orch-jobs.sh" run --want "$JOBS_WANT" --wait 1800 -- bash "$self" __inner "$out")
fi
export GATE_REPO="$REPO" GATE_TC="$TC" GATE_HANG_SEC="$HANG_SEC" GATE_MAX_MIN="$MAX_MIN" GATE_STEPS="$STEPS" GATE_LINT_BASE="$LINT_BASE"
wait_start=$(date +%s)
log "waiting in the heavy-slot queue ($CLASS), no bypass"
# heavy-slot runs in the background and this shell waits on it, so a TERM/INT/HUP reaches the trap at once (a foreground child would defer it
# until the queue wait ends). The trap sends TERM to the heavy-slot process itself: it drops its queue ticket or hold and TERMs the runner.
caffeinate -ims -w $$ &
caff_pid=$!
if [ "${GATE_HELD:-0}" = 1 ]; then
  log "GATE_HELD=1: the caller holds the $CLASS ticket, not queueing again"
  "${jobs_cmd[@]}" > "$out/run.log" 2>&1 &
else
  "$ORCH/bin/heavy-slot.sh" run "$CLASS" --wait "$SLOT_WAIT" -- "${jobs_cmd[@]}" > "$out/run.log" 2>&1 &
fi
HS_PID=$!
# progress to the caller: the runner writes its step lines to run.log
tail -n +1 -f "$out/run.log" 2>/dev/null &
TAILER=$!
wait "$HS_PID"
qrc=$?
sleep 1
kill "$caff_pid" 2>/dev/null
kill "$TAILER" 2>/dev/null
[ "$qrc" = 3 ] && ! grep -q '^### ' "$out/run.log" && blocked "no heavy-slot ($CLASS) within ${SLOT_WAIT}s, nothing ran"
log "queue wait + run took $(( $(date +%s) - wait_start )) s"
rm -rf "$out/work" "$out"/cur-* "$out/.hbstamp"

# 5. verdict (the copy to DEST runs in the background of a bounded wait: an external volume that stalls must not hold the verdict back)
copy_out() {
  [ -n "$dest" ] || return 0
  ( mkdir -p "$dest" && cp -R "$out/." "$dest/" && echo ok > "$out/.copied" ) > /dev/null 2>&1 &
  local i; for i in $(seq 1 60); do [ -f "$out/.copied" ] && { log "copied to $dest"; return 0; }; sleep 2; done
  log "WARN: the copy to $dest did not finish in 120 s (stalled volume?), the run dir stays at $out"
}
echo "== results.tsv (rev step rc wall_s)"
[ -s "$out/results.tsv" ] || { echo "no results.tsv, the run produced nothing (see $out/run.log)"; echo "GATE RED (0 steps reported) $out"; exit 1; }
sort -k1,1 -s "$out/results.tsv" > "$out/results.sorted" && cat "$out/results.sorted"
cp "$out/results.sorted" "$out/results.tsv"; rm -f "$out/results.sorted"
for r in "${revs[@]}"; do
  [ -s "$out/${r:0:7}/sha256.txt" ] && { echo "== images ${r:0:7}"; cat "$out/${r:0:7}/sha256.txt"; }
done
bad=$(awk -F'\t' '$3 != "0"' "$out/results.tsv" | wc -l | tr -d ' ')
want_n=$(( $(echo "$STEPS" | wc -w) * ${#revs[@]} ))
have_n=$(wc -l < "$out/results.tsv" | tr -d ' ')
if [ "$bad" = 0 ] && [ "$have_n" -ge "$want_n" ] && ! grep -q '^$' "$out/results.tsv" && ! awk -F'\t' '$3==""' "$out/results.tsv" | grep -q .; then
  copy_out; echo "GATE GREEN ($have_n steps rc 0) $out"; exit 0
fi
copy_out; echo "GATE RED ($bad failing, $have_n of $want_n steps reported) $out"; exit 1
