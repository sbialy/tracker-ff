#!/usr/bin/env bash
# The make lock of run_tests.sh: one ui_shot build at a time across the parallel sims. Sourced by run_tests.sh, by the make shim it writes
# and by run_tests_make_lock_test.sh (portable bash 3.2, BSD tools, no flock).
#
# The lock is the directory LOCK (mkdir is the atomic step). The holder writes its pid into LOCK/pid. A lock whose holder died (a HANG kill
# is SIGKILL, no trap runs) would stall every later build until its job timeout, so a waiter reaps it:
#   - LOCK/pid names a dead process (kill -0 fails), at once
#   - LOCK/pid is missing for RT_LOCK_GRACE seconds (default 10, the holder died between mkdir and its pid write, or an old format lock)
# A reap runs under the mutex LOCK.reap and re-reads the pid inside it, so two waiters never remove a lock a third one just took.
# A live pid is never reaped (a pid reused by an unrelated process keeps the lock until that process ends, the job timeout is the limit).
# RT_LOCK_POLL (default 0.2) is the sleep between two tries.

rt_lock_pid() { cat "$1/pid" 2> /dev/null | tr -dc '0-9'; }   # LOCK -> pid or empty

# rt_lock_reap LOCK EXPECT_PID: remove the lock when its pid file still says EXPECT_PID and that process is dead. EXPECT_PID empty means "no
# pid file", the lock goes only when there is still none. rc 0 = removed, 1 = left alone.
rt_lock_reap() {
  local lock=$1 want=${2:-} cur n=0 rc=1
  until mkdir "$lock.reap" 2> /dev/null; do   # a stuck mutex (its owner was killed inside these few lines) is taken over after 5 s
    n=$((n + 1)); [ "$n" -gt 25 ] && { rmdir "$lock.reap" 2> /dev/null; n=0; }
    sleep "${RT_LOCK_POLL:-0.2}"
  done
  cur=$(rt_lock_pid "$lock")
  if [ -d "$lock" ] && [ "$cur" = "$want" ] && { [ -z "$cur" ] || ! kill -0 "$cur" 2> /dev/null; }; then
    rm -f "$lock/pid"; rmdir "$lock" 2> /dev/null && rc=0
  fi
  rmdir "$lock.reap" 2> /dev/null
  return $rc
}

# rt_lock_acquire LOCK: wait for the lock, reaping a dead holder, then write our pid. $$ is the pid of the shell that runs the build.
rt_lock_acquire() {
  local lock=$1 p nopid=0 grace polls
  grace=${RT_LOCK_GRACE:-10}; polls=$(awk -v g="$grace" -v s="${RT_LOCK_POLL:-0.2}" 'BEGIN { n = int(g / s + 0.999); if (n < 1) n = 1; print n }')
  until mkdir "$lock" 2> /dev/null; do
    p=$(rt_lock_pid "$lock")
    if [ -n "$p" ]; then
      nopid=0
      if ! kill -0 "$p" 2> /dev/null; then rt_lock_reap "$lock" "$p"; continue; fi
    else
      nopid=$((nopid + 1))
      if [ "$nopid" -ge "$polls" ]; then nopid=0; rt_lock_reap "$lock" ""; continue; fi
    fi
    sleep "${RT_LOCK_POLL:-0.2}"
  done
  echo "$$" > "$lock/pid"
}

rt_lock_release() { rm -f "$1/pid"; rmdir "$1" 2> /dev/null; return 0; }

# rt_lock_reap_dead LOCK: the cleanup after a killed job. Removes the lock when its holder is provably dead (a pid file naming a dead process,
# the kill has a moment to land), leaves a lock with a live or unknown holder alone (a waiter's grace rule handles that).
rt_lock_reap_dead() {
  local lock=$1 p i
  [ -d "$lock" ] || return 0
  p=$(rt_lock_pid "$lock"); [ -n "$p" ] || return 0
  for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do kill -0 "$p" 2> /dev/null || break; sleep 0.1; done
  kill -0 "$p" 2> /dev/null || rt_lock_reap "$lock" "$p" || true
  return 0
}

# rt_write_make_shim FILE REAL_MAKE LOCK: the `make` that run_tests.sh puts first in PATH. A recursive make of the holder (RT_MAKE_HELD) passes
# through, every other make takes the lock for its run.
rt_write_make_shim() {
  local file=$1 real=$2 lock=$3 self
  self=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/rt_make_lock.sh
  cat > "$file" << MK
#!/usr/bin/env bash
# run_tests make lock: one ui_shot build at a time across parallel sims (a recursive make of the holder passes through), see rt_make_lock.sh
[ -n "\${RT_MAKE_HELD:-}" ] && exec "$real" "\$@"
. "$self"
rt_lock_acquire "$lock"
args=("\$@")
# run_tests lanes (rt_lane.sh): the make runs on RT_MAKE_CORES cores (default 4). A make inside a job's lane TRIES once for the missing
# cores as one more lane (RT_MAKE_LANE_WAIT s, default 0 = no wait) and else builds on the job's own cores: a job that waits for more
# while holding its lane stalls the run once its sibling jobs hold every core (2026-12-07, 10 lanes held at load 6). A make outside any
# lane holds nothing yet, so it waits for all of them.
# The -j of the command line is set to the cores held, so the build never runs wider than what heavy-slot granted.
if [ "\${RT_LANE_ON:-0}" = 1 ] && [ -f "\${RT_LANE_SELF:-}" ]; then
  . "\$RT_LANE_SELF"
  want=\${RT_MAKE_CORES:-4}; have=0; [ -n "\${RT_IN_LANE:-}" ] && have=\${ORCH_JOBS:-1}
  [ "\$have" -ge 1 ] && RT_LANE_WAIT=\${RT_MAKE_LANE_WAIT:-0}
  # inside a lane the try goes straight to heavy-slot (LANE_NOQ): a job holding a lane never waits on the run's lane queue
  [ "\$want" -gt "\$have" ] && { [ "\$have" -ge 1 ] && LANE_NOQ=1; lane_get \$((want - have)) make; }
  w=\$((have + \${LANE_CORES:-0})); [ "\$w" -ge 1 ] || w=1
  i=0; for a in "\$@"; do case \$a in -j[0-9]*) args[\$i]=-j\$w;; esac; i=\$((i + 1)); done
  RT_MAKE_HELD=1 ORCH_JOBS=\$w "$real" "\${args[@]}"; rc=\$?
  lane_put
else
  RT_MAKE_HELD=1 "$real" "\$@"; rc=\$?
fi
rt_lock_release "$lock"; exit \$rc
MK
  chmod +x "$file"
}
