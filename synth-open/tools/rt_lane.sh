#!/usr/bin/env bash
# run_tests lanes: per job core allocation from the orchestrator's heavy-slot pool (USER DECISION 2026-12-07, the old one ticket per
# run_tests rule is dropped). Sourced by run_tests.sh and by the make shim of rt_make_lock.sh, run by xargs for the unit compiles.
#
# A lane is a heavy-slot hold of class `lane` (1 core unless asked for more, the class never backfills past another task's waiter) that
# covers ONE job (a sim job, a smoke variant, one unit compile, the unit job batch, build_plugs, a make) and is given back the moment the
# job ends. So a run holds only the cores of the jobs it is running, a compile queued mid-run is granted once a lane ends, and the box is
# never oversubscribed: nothing of the run starts before its lane is granted.
#
#   lane_init                 sets RT_LANE_ON=1 when lanes are used, else 0 and RT_LANE_WHY. Off when: RT_LANES=0, the caller already holds
#                             a heavy-slot ticket (HEAVY_SLOT_CORES set: `heavy-slot.sh run suite -- run_tests.sh`, a TIER=rc on a quiet box,
#                             then that ticket covers the run as before), inside a lane of an outer run (RT_IN_LANE), no heavy-slot.sh (HEAVY_SLOT_BIN, default
#                             ~/prj/orchestrator/bin/heavy-slot.sh, off = none) or a heavy-slot without the `lane` class
#   lane_get CORES KEY        waits for a lane of CORES cores (RT_LANE_WAIT s, default 14400, one waiter per run, see lane_qlock, LANE_NOQ=1
#                             skips that queue) and sets LANE_FILE (its grant file, the granted
#                             cores inside) and LANE_CORES. Lanes off: returns at once with LANE_FILE empty. rc 1 = no lane (heavy-slot gave
#                             up or failed), the caller runs without one
#   lane_put                  gives the lane back (the holder sees its grant file gone within a second and heavy-slot releases the hold)
#   lane_run CORES KEY CMD..  lane_get, CMD with ORCH_JOBS=<granted cores> (nested makes and jobs.sh fan-outs take that width), lane_put
#   rt_lane.sh exec CORES KEY CMD...   lane_run for a separate process (xargs items)
#   rt_lane.sh _hold GRANT PARENT      the heavy-slot command of a lane: writes HEAVY_SLOT_CORES to GRANT, then waits until GRANT is
#                                      removed or PARENT (the shell that asked) is gone
#   lane_prefix_begin CORES   one lane of CORES (run_tests: RT_PREFIX_CORES, default 2) for the whole prefix of a run (the unit compiles, the smoke
#                             variants, build_plugs, the module fetch, the ui_shot makes): inside it (RT_IN_PREFIX=1, ORCH_JOBS=the lane cores) every
#                             lane_get returns at once with no lane and the step runs on the prefix lane, so the ~90 cached 1 s steps pay one queue
#                             cycle, not one each. Only the make shim's no-wait try for more cores (LANE_NOQ) still asks heavy-slot. Small on purpose:
#                             a yield ticket needs all its cores free at once and is never backfilled. lane_prefix_end gives it back
#   lane_base_begin CORES     the run's base: ONE heavy-slot ticket of CORES (RT_BASE_CLASS, default suite-short, so it queues and backfills exactly
#                             like the old whole run ticket) held for the whole run. The prefix runs on it as above (RT_IN_PREFIX). lane_base_slots
#                             then turns it into CORES job slots: a 1 core lane_get claims a free slot (no heavy-slot call, the job gets ORCH_JOBS=CORES
#                             as under the old ticket) and, while every slot is busy, tries every 30 s with no wait for an extra 1 core yield lane
#                             (at most RT_LANE_EXTRA, default 2, never ahead of another owner's waiter). lane_base_end gives the base back.
#                             So a run is never slower than the old wrapped run (same ticket, same width) and faster when cores sit idle
#   rt_lane_pull WT DIR       sources the newest rt_lane.sh + rt_make_lock.sh of the same RT_LANE_API among this tree's and the local INT tips'
#                             (refs/heads/release-*-int, copies in DIR), so a run from an older branch or worktree gets the current lane code
#                             with no rebase. RT_LANE_PULL=0 keeps this tree's. Sets RT_LANE_FROM
# Hand-over is the hub's (heavy-slot.sh linger/adopt, 2026-12-07 r2): a lane given back is parked a few seconds for the run's next lane, which
# adopts it with no queue cycle while no other owner could use the core. _hold notices its grant file gone within 0.2 s for that.
# Every lane is one line in $RT_LANE_DIR/lanes.tsv (key, cores, wait seconds, rc of lane_get). The heavy-slot owner is ORCH_TASK_ID, else
# rt-<run_tests pid> (RT_LANE_OWNER), so the lanes of one run are one owner and backfill past each other, never past anyone else.
RT_LANE_API=1       # the functions and variables run_tests.sh and the make shim use. A pulled copy must have the same number
RT_LANE_VERSION=4   # rt_lane_pull sources the highest version (1 = per job lanes, 2 = prefix lane, pull, 0.2 s hand-back, 3 = make try in the prefix, 4 = base + extra lanes)
RT_LANE_SELF=${RT_LANE_SELF:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/rt_lane.sh}

lane_init() {
  RT_LANE_ON=0; RT_LANE_WHY=
  HEAVY_SLOT_BIN=${HEAVY_SLOT_BIN:-$HOME/prj/orchestrator/bin/heavy-slot.sh}
  if [ "${RT_LANES:-1}" = 0 ]; then RT_LANE_WHY="RT_LANES=0"
  elif [ -n "${HEAVY_SLOT_CORES:-}" ]; then RT_LANE_WHY="the caller holds a heavy-slot ticket of $HEAVY_SLOT_CORES cores, it covers the whole run"
  elif [ -n "${RT_IN_LANE:-}" ]; then RT_LANE_WHY="inside a lane of an outer run_tests, its lane covers this run"
  elif [ "$HEAVY_SLOT_BIN" = off ] || [ ! -x "$HEAVY_SLOT_BIN" ]; then RT_LANE_WHY="no heavy-slot.sh ($HEAVY_SLOT_BIN)"
  else
    "$HEAVY_SLOT_BIN" status lane > /dev/null 2>&1
    if [ $? = 2 ]; then RT_LANE_WHY="heavy-slot.sh has no lane class"; else RT_LANE_ON=1; fi
  fi
  RT_LANE_DIR=${RT_LANE_DIR:-${TMPDIR:-/tmp}}
  RT_LANE_OWNER=${ORCH_TASK_ID:-rt-$$}
  export RT_LANE_ON RT_LANE_DIR RT_LANE_OWNER RT_LANE_SELF HEAVY_SLOT_BIN
}

lane_now() { echo "${EPOCHREALTIME:-$(date +%s)}"; }

# One waiting ticket per run: the lane_gets of one run queue on RT_LANE_DIR/q.lock and only its holder waits in heavy-slot (each heavy-slot
# waiter polls the machine-wide state mutex, 15 lane waiters of two runs saturated it and releases failed). The lock names its holder's pid,
# a dead holder's lock is taken over (under q.lock.reap, the pid read again inside), a lock with no pid for 20 s too.
lane_qlock() {  # PID
  local d=$RT_LANE_DIR/q.lock p n=0
  until mkdir "$d" 2> /dev/null; do
    p=$(cat "$d/pid" 2> /dev/null)
    if { [ -n "$p" ] && ! kill -0 "$p" 2> /dev/null; } || { [ -z "$p" ] && [ "$n" -ge 40 ]; }; then
      if mkdir "$d.reap" 2> /dev/null; then
        [ "$(cat "$d/pid" 2> /dev/null)" = "$p" ] && { rm -f "$d/pid"; rmdir "$d" 2> /dev/null; }
        rmdir "$d.reap"
      fi
      n=0; continue
    fi
    [ -n "$p" ] && n=0 || n=$((n + 1))
    sleep 0.5
  done
  echo "$1" > "$d/pid"
}
lane_qunlock() { rm -f "$RT_LANE_DIR/q.lock/pid"; rmdir "$RT_LANE_DIR/q.lock" 2> /dev/null; return 0; }

lane_get() {  # CORES KEY
  LANE_FILE=; LANE_CORES=; LANE_XMARK=
  [ "${RT_LANE_ON:-0}" = 1 ] || return 0
  [ -n "${RT_IN_PREFIX:-}" ] && [ -z "${LANE_NOQ:-}" ] && return 0   # a prefix step runs on the prefix lane
  if [ -n "${RT_BASE_DIR:-}" ] && [ -z "${LANE_NOQ:-}" ] && [ "${1:-1}" = 1 ]; then lane_base_get "${2:-job}"; return $?; fi
  lane_hs "$@"
}

lane_tsv() { printf '%s\t%s\t%s\t%s\n' "$1" "$2" "$(awk -v a="$3" -v b="$(lane_now)" 'BEGIN { printf "%.1f", b - a }')" "$4" >> "$RT_LANE_DIR/lanes.tsv"; }

# lane_base_get KEY: a free base slot (mkdir claim, a dead claimer's slot is taken back), else every 30 s one no-wait try for an extra lane
lane_base_get() {
  local k=$1 s i n p t=0 x
  s=$(lane_now); n=$(cat "$RT_BASE_DIR/n" 2> /dev/null); case ${n:-x} in *[!0-9]*|''|0) n=1;; esac
  while :; do
    i=1
    while [ "$i" -le "$n" ]; do
      if mkdir "$RT_BASE_DIR/s.$i" 2> /dev/null; then
        echo "${BASHPID:-$$}" > "$RT_BASE_DIR/s.$i/pid"; LANE_FILE=$RT_BASE_DIR/s.$i; LANE_CORES=$n; lane_tsv "$k" base "$s" 0; return 0
      fi
      p=$(cat "$RT_BASE_DIR/s.$i/pid" 2> /dev/null)
      [ -n "$p" ] && ! kill -0 "$p" 2> /dev/null && rm -rf "$RT_BASE_DIR/s.$i" && continue   # claim it on the next pass
      i=$((i + 1))
    done
    if [ "$t" -le 0 ] && [ "${RT_LANE_EXTRA:-2}" -gt 0 ] && [ -d "$RT_BASE_DIR" ]; then
      t=150; x=$(ls -d "$RT_BASE_DIR"/x.* 2> /dev/null | wc -l | tr -d ' ')
      if [ "$x" -lt "${RT_LANE_EXTRA:-2}" ] && LANE_NOQ=1 RT_LANE_WAIT=0 LANE_QUIET=1 lane_hs 1 "$k" && [ -n "${LANE_FILE:-}" ]; then
        LANE_XMARK=$(mktemp -d "$RT_BASE_DIR/x.XXXXXX"); return 0
      fi
    fi
    sleep 0.2; t=$((t - 1))
  done
}

lane_hs() {  # CORES KEY: a lane straight from heavy-slot (class LANE_CLASS, default lane)
  LANE_FILE=; LANE_CORES=
  local c=${1:-1} k=${2:-job} f s n=0 extra=() rc=0 me=${BASHPID:-$$}
  case $c in ''|*[!0-9]*|0) c=1;; esac
  [ "$c" -gt 1 ] && extra=(--cores "$c")
  f=$(mktemp "$RT_LANE_DIR/lane.XXXXXX") || return 1
  rm -f "$f"; s=$(lane_now)
  [ -n "${LANE_NOQ:-}" ] || lane_qlock "$me"
  # double fork: the holder is never in the caller's job table (the run_tests pool counts `jobs -r` as running jobs)
  ( ( ORCH_TASK_ID=$RT_LANE_OWNER HEAVY_SLOT_POLL=${RT_LANE_POLL:-10} "$HEAVY_SLOT_BIN" run "${LANE_CLASS:-lane}" ${extra[@]+"${extra[@]}"} --wait "${RT_LANE_WAIT:-14400}" \
        --key "run_tests:$k" -- bash "$RT_LANE_SELF" _hold "$f" "$me" > "$f.log" 2>&1 < /dev/null
      echo "$?" > "$f.rc" ) > /dev/null 2>&1 < /dev/null & )
  until [ -s "$f" ]; do
    [ -e "$f.rc" ] && { rc=1; break; }
    sleep 0.2; n=$((n + 1))
  done
  [ -n "${LANE_NOQ:-}" ] || lane_qunlock
  [ "$rc" != 0 ] && [ -n "${LANE_QUIET:-}" ] && return 1     # a no-wait try for an extra lane that found no core: nothing to log
  lane_tsv "$k" "$c" "$s" "$rc"
  if [ "$rc" != 0 ]; then
    echo "lane: no $c core lane for $k (heavy-slot rc $(cat "$f.rc" 2> /dev/null): $(tail -1 "$f.log" 2> /dev/null)), running without one" >&2
    return 1
  fi
  LANE_FILE=$f; LANE_CORES=$(cat "$f" 2> /dev/null); case ${LANE_CORES:-x} in *[!0-9]*|''|0) LANE_CORES=$c;; esac
  return 0
}

lane_put() {
  [ -n "${LANE_XMARK:-}" ] && rmdir "$LANE_XMARK" 2> /dev/null; LANE_XMARK=
  [ -n "${LANE_FILE:-}" ] || return 0
  case $LANE_FILE in */base/s.*) rm -rf "$LANE_FILE";; *) rm -f "$LANE_FILE";; esac
  LANE_FILE=; LANE_CORES=
  return 0
}

lane_base_begin() {  # CORES
  LANE_BASE=; LANE_BASE_CORES=
  [ "${RT_LANE_ON:-0}" = 1 ] || return 0
  LANE_CLASS=${RT_BASE_CLASS:-suite-short} lane_hs "${1:-6}" base
  [ -n "${LANE_FILE:-}" ] || return 0
  LANE_BASE=$LANE_FILE LANE_BASE_CORES=$LANE_CORES LANE_PREFIX_JOBS=${ORCH_JOBS:-}; LANE_FILE=; LANE_CORES=
  export ORCH_JOBS=$LANE_BASE_CORES ORCH_JOBS_HELD=1 RT_IN_LANE=1 RT_IN_PREFIX=1
}
lane_base_slots() {
  [ -n "${LANE_BASE:-}" ] || return 0
  export ORCH_JOBS=$LANE_PREFIX_JOBS; unset RT_IN_LANE RT_IN_PREFIX
  RT_BASE_DIR=$RT_LANE_DIR/base; mkdir -p "$RT_BASE_DIR"; echo "$LANE_BASE_CORES" > "$RT_BASE_DIR/n"; export RT_BASE_DIR
}
lane_base_end() {
  [ -n "${LANE_BASE:-}" ] || return 0
  rm -f "$LANE_BASE"; LANE_BASE=; unset RT_BASE_DIR
}

lane_prefix_begin() {  # CORES
  LANE_PREFIX=; LANE_PREFIX_CORES=
  [ "${RT_LANE_ON:-0}" = 1 ] || return 0
  lane_get "${1:-6}" prefix
  [ -n "${LANE_FILE:-}" ] || return 0
  LANE_PREFIX=$LANE_FILE LANE_PREFIX_CORES=$LANE_CORES LANE_PREFIX_JOBS=${ORCH_JOBS:-}; LANE_FILE=; LANE_CORES=
  export ORCH_JOBS=$LANE_PREFIX_CORES ORCH_JOBS_HELD=1 RT_IN_LANE=1 RT_IN_PREFIX=1
}
lane_prefix_end() {
  [ -n "${LANE_PREFIX:-}" ] || return 0
  rm -f "$LANE_PREFIX"; LANE_PREFIX=
  export ORCH_JOBS=$LANE_PREFIX_JOBS; unset RT_IN_LANE RT_IN_PREFIX
}

rt_lane_pull() {  # WT DIR
  local wt=$1 d=$2 r f api v best=$RT_LANE_VERSION from= mine=$RT_LANE_VERSION
  RT_LANE_FROM="this tree (version $mine)"
  [ "${RT_LANE_PULL:-1}" = 1 ] || { RT_LANE_FROM="$RT_LANE_FROM, RT_LANE_PULL=0"; return 0; }
  mkdir -p "$d" || return 0
  for r in $(git -C "$wt" for-each-ref --format='%(refname:short)' 'refs/heads/release-*-int' 2> /dev/null); do
    f=$d/rt_lane.$(echo "$r" | tr -c 'A-Za-z0-9.\n' _).sh
    git -C "$wt" show "refs/heads/$r:synth-open/tools/rt_lane.sh" > "$f" 2> /dev/null || continue
    api=$(sed -n 's/^RT_LANE_API=\([0-9]*\).*/\1/p' "$f" | head -1); v=$(sed -n 's/^RT_LANE_VERSION=\([0-9]*\).*/\1/p' "$f" | head -1)
    [ "${api:-x}" = "$RT_LANE_API" ] && [ "${v:-0}" -gt "$best" ] && { best=$v; from=$r; }
  done
  [ -n "$from" ] || return 0
  mkdir -p "$d/pulled" && cp "$d/rt_lane.$(echo "$from" | tr -c 'A-Za-z0-9.\n' _).sh" "$d/pulled/rt_lane.sh" &&
    git -C "$wt" show "refs/heads/$from:synth-open/tools/rt_make_lock.sh" > "$d/pulled/rt_make_lock.sh" 2> /dev/null || return 0
  . "$d/pulled/rt_make_lock.sh"
  RT_LANE_SELF=$d/pulled/rt_lane.sh; . "$RT_LANE_SELF"
  RT_LANE_FROM="$from (version $best, this tree has $mine)"
}

lane_run() {  # CORES KEY CMD...
  local c=$1 k=$2 rc; shift 2
  lane_get "$c" "$k"
  if [ -n "${LANE_FILE:-}" ]; then ( export ORCH_JOBS=$LANE_CORES ORCH_JOBS_HELD=1 RT_IN_LANE=1; "$@" ); rc=$?
  else "$@"; rc=$?; fi
  lane_put
  return $rc
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
  case ${1:-} in
    exec) shift; c=$1 k=$2; shift 2; [ "${1:-}" = -- ] && shift; lane_run "$c" "$k" "$@"; exit $? ;;
    _hold)
      g=$2 p=$3
      echo "${HEAVY_SLOT_CORES:-1}" > "$g.tmp" && mv "$g.tmp" "$g"
      while [ -e "$g" ] && kill -0 "$p" 2> /dev/null; do sleep 0.2; done   # 0.2 s: the hub parks the lane for the run's next one
      rm -f "$g"; exit 0 ;;
    *) sed -n '2,35p' "$0" >&2; exit 2 ;;
  esac
fi
