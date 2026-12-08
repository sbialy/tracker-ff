#!/usr/bin/env bash
# The per job timeout of run_tests.sh (job_timeout, kill_tree, run_once, job_run): the functions are cut out of the script and run on their own.
#   T1  timeout = max(5 x the job's last seconds, 300, 1800 for the slow jobs), 3600 for a job with no history, JOB_TIMEOUT overrides, 0 = off
#   T2  a hung job is killed with its children after the timeout, logged HANG twice, rc 124
#   T3  a job that hangs once and passes on the retry logs FLAKY and rc 0
#   T4  a job that fails (rc 3) is not retried, a passing job runs once
# Prints "run_tests_timeout_test: PASS" or the failed rows and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/rt_to.XXXXXX")
trap 'if [ -s "$W/child.pid" ]; then kill -KILL "$(cat "$W/child.pid")" 2> /dev/null; fi; rm -rf "$W"' EXIT
T=$W; export T
awk '/^job_timeout\(\) \{/ { on = 1 } /^job\(\) \{/ { on = 0 } on' "$HERE/run_tests.sh" > "$W/fn.sh"
[ -s "$W/fn.sh" ] || { echo "run_tests_timeout_test: RED (no functions cut out)"; exit 1; }
now() { echo "${EPOCHREALTIME:-$(date +%s)}"; }
load1() { echo 0; }
secs() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", b - a }'; }
# shellcheck disable=SC1091
. "$HERE/rt_make_lock.sh"   # run_once frees the make lock of a killed job (no lock in this test, a no-op)
. "$W/fn.sh"
bad=0
chk() { if [ "$2" = "$3" ]; then :; else echo "FAIL $1: got '$2' want '$3'"; bad=$((bad+1)); fi; }
printf 'secs\tname\tkind\n100\tjob:slow\tsim\n10\tjob:fast\tsim\n40\tjob:mid\tsim\n20\tjob:a\tsim\n30\tjob:b\tsim\n' > "$T/prev_timings.tsv"
chk T1-slow "$(job_timeout slow)" 500
chk T1-fast "$(job_timeout fast)" 300
printf 'secs\tname\tkind\n15\tjob:capture_sim\tsim\n300\tjob:plus_smoke\tsim\n' >> "$T/prev_timings.tsv"
chk T1-slowfloor "$(job_timeout capture_sim)" 1800   # a cached last run (15 s) must not cap a cold run at 300 s
chk T1-slowlong "$(job_timeout plus_smoke)" 1800
chk T1-slowenv "$(JOB_TIMEOUT_SLOW_MIN=900 job_timeout capture_sim)" 900
chk T1-unknown "$(job_timeout nosuch)" 3600   # no row: the no history limit, not 300
rm "$T/prev_timings.tsv"; chk T1-nohist "$(job_timeout slow)" 3600
printf 'secs\tname\tkind\n' > "$T/prev_timings.tsv"
chk T1-env "$(JOB_TIMEOUT=7 job_timeout x)" 7
chk T1-off "$(JOB_TIMEOUT=0 job_timeout x)" 0
# The hang rows (T2, T3) wait for the timeout on purpose, so it is the one short limit. It scales with the host: the time of a plain
# job_run (no watchdog) is measured first, the limit is 50 x that, at least 5 s and at most 60 s, so a loaded host (forks that take
# seconds) cannot make the quick rows (the retry that must pass, the pid file write) overrun it.
p0=$(now); for _i in 1 2 3 4 5; do JOB_TIMEOUT=0 job_run probe sim 'true' > /dev/null 2>&1; done
TMO=$(awk -v a="$p0" -v b="$(now)" 'BEGIN { t = (b - a) / 5 * 50; if (t < 5) t = 5; if (t > 60) t = 60; printf "%d", t + 0.999 }')
echo "run_tests_timeout_test: hang limit $TMO s" >&2
export JOB_TIMEOUT=$TMO
# T2: a hang with a child process (its pid is read back, the check is by pid, never by name)
o=$(job_run hangs sim 'sleep 300 & echo $! > "$T/child.pid"; sleep 301' 2>&1)
chk T2-rc "$(echo "$o" | grep '^### rc=' | tail -1)" '### rc=124'
chk T2-hangs "$(echo "$o" | grep -c '^### HANG')" 2
echo "$o" | grep -q "^### HANG hangs again after $TMO s, RED\$" || { echo "FAIL T2: no RED line"; bad=$((bad+1)); }
for _i in $(seq 1 50); do { [ -s "$T/child.pid" ] && kill -0 "$(cat "$T/child.pid")" 2> /dev/null; } || break; sleep 0.1; done   # up to 5 s for the kill to land
if [ -s "$T/child.pid" ] && kill -0 "$(cat "$T/child.pid")" 2> /dev/null; then echo "FAIL T2: a child of the hung job is still running"; bad=$((bad+1)); fi
# T3: hangs once, passes the second time
o=$(job_run flaky sim 'if [ -e "$T/seen" ]; then echo second; else : > "$T/seen"; sleep 300; fi' 2>&1)
chk T3-rc "$(echo "$o" | grep '^### rc=' | tail -1)" '### rc=0'
echo "$o" | grep -q '^### FLAKY flaky ' || { echo "FAIL T3: no FLAKY line"; bad=$((bad+1)); }
# T4: a plain failure is run once, a pass is run once
o=$(job_run bad sim 'echo once >> "$T/count"; exit 3' 2>&1)
chk T4-rc "$(echo "$o" | grep '^### rc=' | tail -1)" '### rc=3'
chk T4-once "$(wc -l < "$T/count" | tr -d ' ')" 1
o=$(job_run ok sim 'true' 2>&1); chk T4-ok "$(echo "$o" | grep '^### rc=' | tail -1)" '### rc=0'
chk T4-nohang "$(echo "$o" | grep -c 'HANG\|FLAKY')" 0
# T5: a job that ends long before its timeout is never called a HANG (the watchdog killed with its sleep first once: it then ran its own kill, 4 false FLAKY in the first gate run)
# (a limit of 60 s: the race is the watchdog subshell outliving its job, not the length of the limit, and a quick job must not depend on the host speed)
nh=0; for i in $(seq 1 15); do o=$(JOB_TIMEOUT=60 job_run quick sim 'true' 2>&1); case $o in *HANG*|*FLAKY*) nh=$((nh+1));; esac; done
chk T5-nofalsehang "$nh" 0
[ "$bad" -eq 0 ] && { echo "run_tests_timeout_test: PASS"; exit 0; }
echo "run_tests_timeout_test: RED ($bad failing)"; exit 1
