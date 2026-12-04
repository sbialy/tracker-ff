#!/bin/bash
# jobs.sh hold against a fake orch-jobs.sh (ORCH_JOBS_BIN): the run_tests token holder.
#   H1  no tokens within RT_JOBS_WAIT: the holder starts at width 1 (ORCH_JOBS_UNHELD) and, once the fake hub has tokens, takes a real hold and
#       widens the grant file (the run_tests pool re-reads it)
#   H2  a caller that holds its own grant (ORCH_JOBS_HELD before run): the hub's run is never called, the grant stays as it was
#   H3  tokens at the start: the grant is the hold's, `grow` raises it, no re-request is made
# Prints "jobs_hold_test: PASS" or the failed rows and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/jobs_hold.XXXXXX")
trap 'kill $(jobs -p) 2> /dev/null; rm -rf "$W"' EXIT
FAKE=$W/orch-jobs.sh
cat > "$FAKE" <<'EOF'
#!/bin/sh
# fake hub: tokens exist while $FAKE_DIR/free exists, a grow answers 5 once $FAKE_DIR/grow exists
echo "$*" >> "$FAKE_DIR/calls"
case $1 in
  run) shift; while [ "$1" != -- ]; do shift; done; shift
       [ -f "$FAKE_DIR/free" ] || exit 3
       ORCH_JOBS=3 ORCH_JOBS_HOLD=1 exec "$@" ;;
  grow) [ -n "${ORCH_JOBS_HOLD:-}" ] || exit 2
        if [ -f "$FAKE_DIR/grow" ]; then echo 5; exit 0; fi; echo 3; exit 1 ;;
  n) echo 1 ;;
esac
EOF
chmod +x "$FAKE"
export FAKE_DIR=$W ORCH_JOBS_BIN=$FAKE JOBS_HOLD_TICK=1 RT_JOBS_WAIT=1
bad=0
fail() { echo "jobs_hold_test: FAIL $*"; bad=1; }
unset ORCH_JOBS ORCH_JOBS_HELD ORCH_JOBS_UNHELD
waitfor() {  # waitfor FILE VALUE SECONDS
  local i=0; while [ "$i" -lt $(( $3 * 5 )) ]; do [ "$(cat "$1" 2> /dev/null)" = "$2" ] && return 0; sleep 0.2; i=$((i + 1)); done; return 1; }

# H1
sleep 25 & P=$!
( sh "$HERE/jobs.sh" run 6 -- sh "$HERE/jobs.sh" hold "$W/g1" "$P" 6 > "$W/g1.log" 2>&1 & )
waitfor "$W/g1" 1 8 || fail "H1 the start grant is not 1 ($(cat "$W/g1" 2> /dev/null))"
sleep 2.5; [ "$(cat "$W/g1")" = 1 ] || fail "H1 the grant moved without tokens"
: > "$W/free"
waitfor "$W/g1" 3 8 || fail "H1 the grant did not widen once tokens were free ($(cat "$W/g1" 2> /dev/null))"
: > "$W/grow"
waitfor "$W/g1" 5 8 || fail "H1 the new hold did not grow ($(cat "$W/g1" 2> /dev/null))"
kill "$P" 2> /dev/null; wait "$P" 2> /dev/null
sleep 2
pgrep -f "jobs.sh hold $W/g1" > /dev/null && fail "H1 a holder outlived the run"

# H2
rm -f "$W/free" "$W/grow" "$W/calls"
sleep 6 & P=$!
( ORCH_JOBS_HELD=1 ORCH_JOBS=2 sh "$HERE/jobs.sh" run 6 -- sh "$HERE/jobs.sh" hold "$W/g2" "$P" 6 > "$W/g2.log" 2>&1 & )
waitfor "$W/g2" 2 5 || fail "H2 the caller's grant was not used ($(cat "$W/g2" 2> /dev/null))"
touch "$W/free"; sleep 3
[ "$(cat "$W/g2")" = 2 ] || fail "H2 the grant of a caller that holds its own tokens changed"
grep -q '^run' "$W/calls" 2> /dev/null && fail "H2 the hub's run was called under ORCH_JOBS_HELD"
kill "$P" 2> /dev/null; wait "$P" 2> /dev/null

# H3
rm -f "$W/grow" "$W/calls"; : > "$W/free"
sleep 8 & P=$!
( sh "$HERE/jobs.sh" run 6 -- sh "$HERE/jobs.sh" hold "$W/g3" "$P" 6 > "$W/g3.log" 2>&1 & )
waitfor "$W/g3" 3 5 || fail "H3 the hold's grant is not 3 ($(cat "$W/g3" 2> /dev/null))"
: > "$W/grow"
waitfor "$W/g3" 5 5 || fail "H3 grow did not raise the grant ($(cat "$W/g3" 2> /dev/null))"
[ "$(grep -c '^run' "$W/calls")" = 1 ] || fail "H3 the hub's run was called $(grep -c '^run' "$W/calls") times, once is the hold"
kill "$P" 2> /dev/null; wait "$P" 2> /dev/null

[ "$bad" = 0 ] && { echo "jobs_hold_test: PASS"; exit 0; }
exit 1
