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
# Every lane is one line in $RT_LANE_DIR/lanes.tsv (key, cores, wait seconds, rc of lane_get). The heavy-slot owner is ORCH_TASK_ID, else
# rt-<run_tests pid> (RT_LANE_OWNER), so the lanes of one run are one owner and backfill past each other, never past anyone else.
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
  LANE_FILE=; LANE_CORES=
  [ "${RT_LANE_ON:-0}" = 1 ] || return 0
  local c=${1:-1} k=${2:-job} f s n=0 extra=() rc=0 me=${BASHPID:-$$}
  case $c in ''|*[!0-9]*|0) c=1;; esac
  [ "$c" -gt 1 ] && extra=(--cores "$c")
  f=$(mktemp "$RT_LANE_DIR/lane.XXXXXX") || return 1
  rm -f "$f"; s=$(lane_now)
  [ -n "${LANE_NOQ:-}" ] || lane_qlock "$me"
  # double fork: the holder is never in the caller's job table (the run_tests pool counts `jobs -r` as running jobs)
  ( ( ORCH_TASK_ID=$RT_LANE_OWNER HEAVY_SLOT_POLL=${RT_LANE_POLL:-10} "$HEAVY_SLOT_BIN" run lane ${extra[@]+"${extra[@]}"} --wait "${RT_LANE_WAIT:-14400}" \
        --key "run_tests:$k" -- bash "$RT_LANE_SELF" _hold "$f" "$me" > "$f.log" 2>&1 < /dev/null
      echo "$?" > "$f.rc" ) > /dev/null 2>&1 < /dev/null & )
  until [ -s "$f" ]; do
    [ -e "$f.rc" ] && { rc=1; break; }
    sleep 0.2; n=$((n + 1))
  done
  [ -n "${LANE_NOQ:-}" ] || lane_qunlock
  printf '%s\t%s\t%s\t%s\n' "$k" "$c" "$(awk -v a="$s" -v b="$(lane_now)" 'BEGIN { printf "%.1f", b - a }')" "$rc" >> "$RT_LANE_DIR/lanes.tsv"
  if [ "$rc" != 0 ]; then
    echo "lane: no $c core lane for $k (heavy-slot rc $(cat "$f.rc" 2> /dev/null): $(tail -1 "$f.log" 2> /dev/null)), running without one" >&2
    return 1
  fi
  LANE_FILE=$f; LANE_CORES=$(cat "$f" 2> /dev/null); case ${LANE_CORES:-x} in *[!0-9]*|''|0) LANE_CORES=$c;; esac
  return 0
}

lane_put() {
  [ -n "${LANE_FILE:-}" ] || return 0
  rm -f "$LANE_FILE"; LANE_FILE=; LANE_CORES=
  return 0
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
      while [ -e "$g" ] && kill -0 "$p" 2> /dev/null; do sleep 1; done
      rm -f "$g"; exit 0 ;;
    *) sed -n '2,25p' "$0" >&2; exit 2 ;;
  esac
fi
