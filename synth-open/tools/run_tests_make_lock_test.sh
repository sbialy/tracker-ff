#!/usr/bin/env bash
# The make lock of run_tests.sh (rt_make_lock.sh, the make shim it writes): a lock left by a killed holder must not stall the later builds.
#   L1  a free lock is taken (pid file written) and released (directory gone)
#   L2  a stale lock whose pid is dead is reaped, the build proceeds
#   L3  a lock whose holder is alive makes the build wait, and it proceeds once the holder is gone
#   L4  a lock with no pid file is reaped only after the grace, not before
#   L5  the cleanup after a kill (rt_lock_reap_dead) removes a dead holder's lock and leaves a live or unknown one
#   L6  the shim run_tests.sh writes: serialises two makes, passes a recursive make (RT_MAKE_HELD) through, reaps a stale lock, keeps the exit code
#   L7  run_tests.sh writes the shim through rt_write_make_shim and the hang path calls rt_lock_reap_dead
# Prints "run_tests_make_lock_test: PASS" or the failed rows and exits 1. Waits are polls with a ceiling (30 s), never one fixed sleep.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/rt_ml.XXXXXX")
BG=""
trap 'exec 2> /dev/null; for p in $BG; do kill -KILL "$p" 2> /dev/null; done; rm -rf "$W"' EXIT
# shellcheck disable=SC1091
. "$HERE/rt_make_lock.sh"
export RT_LOCK_POLL=0.05 RT_LOCK_GRACE=2
bad=0
chk() { if [ "$2" = "$3" ]; then :; else echo "FAIL $1: got '$2' want '$3'"; bad=$((bad+1)); fi; }
fail() { echo "FAIL $1"; bad=$((bad+1)); }
wait_for() {  # cond-command: up to 30 s
  local i; for i in $(seq 1 300); do eval "$1" && return 0; sleep 0.1; done; return 1
}
dead_pid() { local p; p=$(sh -c 'echo $$'); echo "$p"; }   # a pid that existed a moment ago and is gone
live_pid() { sleep 120 & BG="$BG $!"; echo $!; }
# bash 3.2: $(live_pid) would run in a subshell and lose BG, the callers use LP=$! style instead
mklock() {  # dir [pid]
  mkdir "$1"; if [ $# -gt 1 ]; then echo "$2" > "$1/pid"; fi
}

# L1
L=$W/l1.lock
( rt_lock_acquire "$L"; echo "$(cat "$L/pid")" > "$W/l1.pid"; rt_lock_release "$L" )
[ -s "$W/l1.pid" ] || fail "L1: no pid written"
[ ! -e "$L" ] || fail "L1: lock left after release"

# L2: stale lock, dead pid
L=$W/l2.lock; D=$(dead_pid); mklock "$L" "$D"
kill -0 "$D" 2> /dev/null && fail "L2: the dead pid is alive"
( rt_lock_acquire "$L"; echo got > "$W/l2.got"; rt_lock_release "$L" ) &
bgp=$!; BG="$BG $bgp"
wait_for '[ -e "$W/l2.got" ]' || fail "L2: stale lock with a dead pid not reaped within 30 s"
wait "$bgp" 2> /dev/null

# L3: live holder
L=$W/l3.lock; sleep 120 & HP=$!; BG="$BG $HP"; mklock "$L" "$HP"
( rt_lock_acquire "$L"; echo got > "$W/l3.got"; rt_lock_release "$L" ) &
bgp=$!; BG="$BG $bgp"
sleep 1.5
[ ! -e "$W/l3.got" ] || fail "L3: took the lock of a live holder"
[ "$(cat "$L/pid")" = "$HP" ] || fail "L3: the live holder's pid file was touched"
{ kill -KILL "$HP"; wait "$HP"; } 2> /dev/null
wait_for '[ -e "$W/l3.got" ]' || fail "L3: did not proceed after the holder died"
wait "$bgp" 2> /dev/null

# L4: no pid file, grace 2 s (RT_LOCK_GRACE): not reaped in the first second, reaped after
L=$W/l4.lock; mklock "$L"
( rt_lock_acquire "$L"; echo got > "$W/l4.got"; rt_lock_release "$L" ) &
bgp=$!; BG="$BG $bgp"
sleep 0.5
[ ! -e "$W/l4.got" ] || fail "L4: reaped a lock with no pid file before the grace"
wait_for '[ -e "$W/l4.got" ]' || fail "L4: lock with no pid file never reaped"
wait "$bgp" 2> /dev/null

# L5: cleanup after a kill
L=$W/l5a.lock; D=$(dead_pid); mklock "$L" "$D"; rt_lock_reap_dead "$L"
[ ! -e "$L" ] || fail "L5: dead holder's lock not removed"
L=$W/l5b.lock; sleep 120 & HP=$!; BG="$BG $HP"; mklock "$L" "$HP"; rt_lock_reap_dead "$L"
[ -d "$L" ] || fail "L5: live holder's lock removed"
L=$W/l5c.lock; mklock "$L"; rt_lock_reap_dead "$L"
[ -d "$L" ] || fail "L5: lock with no pid file removed by the cleanup"
rt_lock_reap_dead "$W/nolock.lock"   # no lock at all: a no-op
# a reap whose pid file changed meanwhile leaves the lock (the waiter saw a dead pid, a new holder took it)
L=$W/l5d.lock; D=$(dead_pid); sleep 120 & HP=$!; BG="$BG $HP"; mklock "$L" "$HP"
rt_lock_reap "$L" "$D" && fail "L5: reaped a lock whose holder changed"
[ -d "$L" ] || fail "L5: lock of the new holder removed"

# L6: the shim
cat > "$W/fakemake" << 'FM'
#!/bin/sh
# a make that records its start and end, takes a moment, and exits with the rc in FAKE_RC (default 0)
echo "start $$" >> "$FAKE_LOG"; sleep "${FAKE_SLEEP:-0.5}"; echo "end $$" >> "$FAKE_LOG"; exit "${FAKE_RC:-0}"
FM
chmod +x "$W/fakemake"; export FAKE_LOG=$W/fake.log
SH=$W/shim; LK=$W/shim.lock
rt_write_make_shim "$SH" "$W/fakemake" "$LK"
[ -x "$SH" ] || fail "L6: no shim written"
# two makes at once do not overlap: start end start end
: > "$FAKE_LOG"
"$SH" a & p1=$!; "$SH" b & p2=$!; BG="$BG $p1 $p2"; wait "$p1" "$p2"
chk L6-serial "$(awk '{ printf "%s ", $1 }' "$FAKE_LOG")" "start end start end "
[ ! -e "$LK" ] || fail "L6: lock left after the makes"
# a recursive make of the holder passes through without the lock
: > "$FAKE_LOG"; mkdir "$LK"; echo "$$" > "$LK/pid"   # held by us (alive)
RT_MAKE_HELD=1 "$SH" x; chk L6-held "$(wc -l < "$FAKE_LOG" | tr -d ' ')" 2
rm -rf "$LK"
# the exit code of make comes back, the lock is released
FAKE_RC=3 "$SH" y; chk L6-rc "$?" 3; [ ! -e "$LK" ] || fail "L6: lock left after a failing make"
# a stale lock (dead pid) of a killed holder: the build proceeds
: > "$FAKE_LOG"; D=$(dead_pid); mklock "$LK" "$D"
"$SH" z & p1=$!; BG="$BG $p1"
wait_for '[ "$(grep -c "^end" "$FAKE_LOG")" = 1 ]' || fail "L6: stale lock stalled the shim"
wait "$p1" 2> /dev/null; [ ! -e "$LK" ] || fail "L6: lock left after the stale-lock make"
# a live holder: the shim waits (nothing started after 1.5 s), then runs when the holder is gone
: > "$FAKE_LOG"; sleep 120 & HP=$!; BG="$BG $HP"; rm -rf "$LK"; mklock "$LK" "$HP"
"$SH" w & p1=$!; BG="$BG $p1"
sleep 1.5; chk L6-wait "$(wc -l < "$FAKE_LOG" | tr -d ' ')" 0
{ kill -KILL "$HP"; wait "$HP"; } 2> /dev/null
wait_for '[ "$(grep -c "^end" "$FAKE_LOG")" = 1 ]' || fail "L6: shim did not run after the holder died"
wait "$p1" 2> /dev/null

# L7: run_tests.sh uses it
grep -q 'rt_write_make_shim "\$T/bin/make"' "$HERE/run_tests.sh" || fail "L7: run_tests.sh does not write the make shim through rt_write_make_shim"
grep -q 'rt_lock_reap_dead' "$HERE/run_tests.sh" || fail "L7: the hang path of run_tests.sh does not reap the lock of a killed holder"
grep -q 'mkdir "\$T/make.lock"' "$HERE/run_tests.sh" && fail "L7: run_tests.sh still has its own mkdir lock loop"

[ "$bad" -eq 0 ] && { echo "run_tests_make_lock_test: PASS"; exit 0; }
echo "run_tests_make_lock_test: RED ($bad failing)"; exit 1
