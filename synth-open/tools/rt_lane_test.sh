#!/usr/bin/env bash
# rt_lane.sh (the per job heavy-slot lanes of run_tests.sh) against a fake heavy-slot.sh (HEAVY_SLOT_BIN):
#   L1  lane_init: off under a caller's heavy-slot ticket (HEAVY_SLOT_CORES), inside an outer run's lane (RT_IN_LANE), with RT_LANES=0, without a lane class (status rc 2), on otherwise
#   L2  lane_run: the command runs on a granted lane (ORCH_JOBS = the lane cores, RT_IN_LANE=1) and the lane is given back when it ends
#   L3  lane_get waits while heavy-slot has no core free and returns once it grants, nothing runs before the grant
#   L4  heavy-slot gives no lane (rc 3): lane_get rc 1, the command still runs, lanes.tsv says so
#   L5  a lane whose asking shell is killed (SIGKILL, no trap) is given back by its holder
#   L6  the make shim: inside a 1 core lane it tries once (--wait 0) for 3 more cores and runs -j4, or -j1 at once when none are free, outside a lane 4 cores and -j4, lanes off = untouched
#   L7  lanes off: lane_run runs the command at once and calls no heavy-slot
#   L8  one waiting heavy-slot ticket per run (the run's queue lock), a dead holder's queue lock is taken over
#   L9  the prefix lane: one lane of N cores, inside it ORCH_JOBS=N and no heavy-slot call per step, only the make shim's no-wait try, given back by lane_prefix_end
#   L11 the base: one suite-short ticket for the whole run, the prefix on it, then its cores are job slots (no heavy-slot call, ORCH_JOBS = the
#       base), an extra 1 core lane only by a no-wait try while every slot is busy (at most RT_LANE_EXTRA), a freed slot goes to the next job
#   L10 rt_lane_pull: sources a higher RT_LANE_VERSION of the same RT_LANE_API from a release-*-int branch, never another API, a lower version or with RT_LANE_PULL=0
# Prints "rt_lane_test: PASS" or the failed rows and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/rt_lane_test.XXXXXX")
# the lane holders are detached and write their .rc a moment after the test returns, so the cleanup retries quietly
trap 'for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do rm -rf "$W" 2> /dev/null && break; sleep 0.25; done' EXIT
unset RT_LANE_ON RT_LANE_DIR RT_LANE_OWNER RT_IN_LANE RT_IN_PREFIX RT_BASE_DIR LANE_NOQ LANE_QUIET LANE_CLASS RT_LANE_EXTRA RT_LANE_PULL HEAVY_SLOT_CORES HEAVY_SLOT_PARENT ORCH_JOBS ORCH_JOBS_HELD RT_LANES RT_MAKE_CORES RT_MAKE_HELD
FAKE=$W/heavy-slot.sh
cat > "$FAKE" <<'EOF'
#!/usr/bin/env bash
# fake heavy-slot: `status lane` exits 2 while $FAKE_DIR/nolane exists. `run lane [--cores N] [--wait S] ... -- CMD` logs "run N wait S",
# exits 1 at once with --wait 0 while $FAKE_DIR/block exists, else waits while it exists, exits 3 when $FAKE_DIR/refuse exists, else runs CMD with HEAVY_SLOT_CORES=N and logs "end N" after it
case $1 in
  status) [ -e "$FAKE_DIR/nolane" ] && exit 2; exit 0 ;;
  run) shift; k=$1; c=1 w=1800; while [ "$1" != -- ]; do [ "$1" = --cores ] && c=$2; [ "$1" = --wait ] && w=$2; shift; done; shift
       echo "run $c wait $w class $k" >> "$FAKE_DIR/calls"
       [ -e "$FAKE_DIR/block" ] && [ "$w" = 0 ] && exit 1
       while [ -e "$FAKE_DIR/block" ]; do sleep 0.1; done
       [ -e "$FAKE_DIR/refuse" ] && exit 3
       HEAVY_SLOT_CORES=$c "$@"; echo "end $c" >> "$FAKE_DIR/calls" ;;
esac
EOF
chmod +x "$FAKE"
export FAKE_DIR=$W HEAVY_SLOT_BIN=$FAKE RT_LANE_POLL=0.1
bad=0
fail() { echo "rt_lane_test: FAIL $*"; bad=1; }
waitfor() { local i=0; while [ "$i" -lt $(( $2 * 10 )) ]; do eval "$1" && return 0; sleep 0.1; i=$((i + 1)); done; return 1; }
. "$HERE/rt_lane.sh"
mkdir -p "$W/lanes"

# L1
( HEAVY_SLOT_CORES=6 RT_LANE_DIR=$W/lanes; lane_init; [ "$RT_LANE_ON" = 0 ] && [[ $RT_LANE_WHY == *"heavy-slot ticket of 6"* ]] ) || fail "L1 lanes on under a caller's ticket"
( RT_LANES=0 RT_LANE_DIR=$W/lanes; lane_init; [ "$RT_LANE_ON" = 0 ] ) || fail "L1 lanes on with RT_LANES=0"
( RT_IN_LANE=1 RT_LANE_DIR=$W/lanes; lane_init; [ "$RT_LANE_ON" = 0 ] ) || fail "L1 lanes on inside a lane of an outer run"
: > "$W/nolane"; ( RT_LANE_DIR=$W/lanes; lane_init; [ "$RT_LANE_ON" = 0 ] && [[ $RT_LANE_WHY == *"no lane class"* ]] ) || fail "L1 lanes on without a lane class"; rm -f "$W/nolane"
( HEAVY_SLOT_BIN=off RT_LANE_DIR=$W/lanes; lane_init; [ "$RT_LANE_ON" = 0 ] ) || fail "L1 lanes on with HEAVY_SLOT_BIN=off"
RT_LANE_DIR=$W/lanes; lane_init
[ "$RT_LANE_ON" = 1 ] || fail "L1 lanes off with a lane class ($RT_LANE_WHY)"

# L2
o=$(lane_run 1 k2 sh -c 'echo "$ORCH_JOBS $RT_IN_LANE"')
[ "$o" = "1 1" ] || fail "L2 the command saw '$o', want '1 1'"
waitfor '[ "$(grep -c "^end 1" "$W/calls" 2> /dev/null)" = 1 ]' 5 || fail "L2 the lane was not given back"
o=$(lane_run 3 k2b sh -c 'echo "$ORCH_JOBS"'); [ "$o" = 3 ] || fail "L2 a 3 core lane gave ORCH_JOBS '$o'"
grep -q '^run 3' "$W/calls" || fail "L2 a 3 core lane did not ask heavy-slot for 3 cores"

# L3
: > "$W/block"; rm -f "$W/started"
( lane_run 1 k3 sh -c ': > "$FAKE_DIR/started"' ) & p=$!
sleep 1.5; [ -e "$W/started" ] && fail "L3 the command ran before its lane was granted"
rm -f "$W/block"; wait "$p"
[ -e "$W/started" ] || fail "L3 the command did not run once the lane was granted"

# L4
: > "$W/refuse"
o=$(lane_run 1 k4 echo RAN 2> "$W/l4.err"); rc=$?
[ "$o" = RAN ] && [ "$rc" = 0 ] || fail "L4 the command did not run without a lane (out '$o' rc $rc)"
grep -q 'no 1 core lane for k4' "$W/l4.err" || fail "L4 no 'no lane' line on stderr"
awk -F'\t' '$1 == "k4" && $4 == 1' "$W/lanes/lanes.tsv" | grep -q . || fail "L4 lanes.tsv has no failed row for k4"
rm -f "$W/refuse"

# L5
: > "$W/calls"
bash -c '. "$1"; lane_get 1 k5; echo "$LANE_FILE" > "$2/l5.file"; sleep 30' x "$HERE/rt_lane.sh" "$W" & p=$!
waitfor '[ -s "$W/l5.file" ]' 10 || fail "L5 no lane granted"
kill -9 "$p" 2> /dev/null; wait "$p" 2> /dev/null
waitfor '[ "$(grep -c "^end 1" "$W/calls")" = 1 ]' 5 || fail "L5 the lane of a killed shell was not given back"

# L8 one waiting ticket per run: while one lane_get waits in heavy-slot the next one waits on the run's queue lock, not in heavy-slot;
#    a dead holder's queue lock is taken over
: > "$W/calls"; : > "$W/block"
( lane_run 1 k8a true ) & p1=$!
waitfor '[ "$(grep -c "^run" "$W/calls")" = 1 ]' 5 || fail "L8 the first lane_get did not reach heavy-slot"
( lane_run 1 k8b true ) & p2=$!
sleep 1.5; [ "$(grep -c '^run' "$W/calls")" = 1 ] || fail "L8 a second lane_get of the run queued in heavy-slot beside the first"
rm -f "$W/block"; wait "$p1" "$p2"
[ "$(grep -c '^run' "$W/calls")" = 2 ] || fail "L8 the second lane_get never reached heavy-slot"
mkdir "$W/lanes/q.lock"; echo 999999 > "$W/lanes/q.lock/pid"
o=$(lane_run 1 k8c echo RAN); [ "$o" = RAN ] || fail "L8 a dead holder's queue lock was not taken over"
[ -d "$W/lanes/q.lock" ] && fail "L8 the queue lock was left behind"

# L6
mkdir -p "$W/bin"
printf '#!/bin/sh\necho "args $* jobs ${ORCH_JOBS:-}"\n' > "$W/realmake"; chmod +x "$W/realmake"
. "$HERE/rt_make_lock.sh"
rt_write_make_shim "$W/bin/make" "$W/realmake" "$W/make.lock"
: > "$W/calls"
o=$(RT_IN_LANE=1 ORCH_JOBS=1 "$W/bin/make" -s -j1 all); [ "$o" = "args -s -j4 all jobs 4" ] || fail "L6 inside a lane: '$o'"
grep -q '^run 3' "$W/calls" || fail "L6 inside a 1 core lane the make did not ask for 3 more cores"
grep -q '^run 3 wait 0 class lane$' "$W/calls" || fail "L6 inside a lane the make waited for more cores ($(cat "$W/calls"))"
: > "$W/block"; s6=$SECONDS
o=$(RT_IN_LANE=1 ORCH_JOBS=1 "$W/bin/make" -j4 all); [ "$o" = "args -j1 all jobs 1" ] || fail "L6 inside a lane with the box full: '$o', want -j1 at once"
[ $((SECONDS - s6)) -le 5 ] || fail "L6 inside a lane with the box full the make waited $((SECONDS - s6)) s"
rm -f "$W/block"
: > "$W/calls"
o=$("$W/bin/make" -j6 x); [ "$o" = "args -j4 x jobs 4" ] || fail "L6 outside a lane: '$o'"
grep -q '^run 4' "$W/calls" || fail "L6 outside a lane the make did not ask for 4 cores"
: > "$W/calls"
o=$(RT_LANE_ON=0 "$W/bin/make" -j6 x); [ "$o" = "args -j6 x jobs " ] || fail "L6 lanes off: the make was changed: '$o'"
grep -q "^run" "$W/calls" && fail "L6 lanes off: heavy-slot was called"
[ -d "$W/make.lock" ] && fail "L6 the make lock was left behind"

# L7
: > "$W/calls"
o=$(RT_LANE_ON=0; lane_run 1 k7 echo RAN); [ "$o" = RAN ] || fail "L7 lanes off: the command did not run ('$o')"
grep -q "^run" "$W/calls" && fail "L7 lanes off: heavy-slot was called"

# L9
: > "$W/calls"
o=$(ORCH_JOBS=1; export ORCH_JOBS; lane_prefix_begin 3
    echo "$RT_LANE_ON $ORCH_JOBS $ORCH_JOBS_HELD $RT_IN_LANE $RT_IN_PREFIX $LANE_PREFIX_CORES"
    lane_run 2 k9 sh -c 'echo "step $ORCH_JOBS"'
    bash "$RT_LANE_SELF" exec 1 k9b sh -c 'echo "exec $ORCH_JOBS"'
    lane_prefix_end; echo "$RT_LANE_ON $ORCH_JOBS ${RT_IN_LANE:-none} ${RT_IN_PREFIX:-none}")
[ "$o" = "1 3 1 1 1 3
step 3
exec 3
1 1 none none" ] || fail "L9 the prefix lane: '$o'"
[ "$(grep -c '^run' "$W/calls")" = 1 ] && grep -q '^run 3' "$W/calls" || fail "L9 not one 3 core heavy-slot call for the prefix: $(tr '\n' ' ' < "$W/calls")"
waitfor '[ "$(grep -c "^end 3" "$W/calls" 2> /dev/null)" = 1 ]' 5 || fail "L9 the prefix lane was not given back"
: > "$W/calls"
o=$(lane_prefix_begin 2; o=$("$W/bin/make" -j6 x); lane_prefix_end; echo "$o")
[ "$o" = "args -j4 x jobs 4" ] && grep -q '^run 2 wait 0' "$W/calls" || fail "L9 a make in the prefix did not try once (--wait 0) for 2 more cores: '$o' $(tr '\n' ' ' < "$W/calls")"
o=$(RT_LANE_ON=0; lane_prefix_begin 3; echo "${LANE_PREFIX:-none} ${RT_IN_PREFIX:-none}"); [ "$o" = "none none" ] || fail "L9 lanes off: '$o'"

# L11
: > "$W/calls"; rm -f "$W/block"
(
  lane_base_begin 3
  echo "pre $ORCH_JOBS $RT_IN_PREFIX" > "$W/l11"
  lane_run 2 sm sh -c 'echo "step $ORCH_JOBS"' >> "$W/l11"
  lane_base_slots
  lane_get 1 j1; f1=$LANE_FILE; echo "j1 $LANE_CORES ${LANE_FILE##*/}" >> "$W/l11"; LANE_FILE=
  lane_get 1 j2; f2=$LANE_FILE; LANE_FILE=
  lane_get 1 j3; f3=$LANE_FILE; LANE_FILE=
  n=$(grep -c '^run' "$W/calls")
  RT_LANE_EXTRA=1 lane_get 1 j4; f4=$LANE_FILE; x4=$LANE_XMARK; LANE_FILE=; LANE_XMARK=
  echo "j4 $LANE_CORES ${f4##*/} $([ -d "$x4" ] && echo xmark) $((n)) $(tail -1 "$W/calls")" | sed 's/lane\.[A-Za-z0-9]*/lane.X/' >> "$W/l11"
  ( RT_LANE_EXTRA=1; lane_get 1 j5; echo "j5 ${LANE_FILE##*/}" >> "$W/l11" ) & p5=$!
  sleep 1; echo "j5 still waiting: $(kill -0 "$p5" 2> /dev/null && echo yes)" >> "$W/l11"
  LANE_FILE=$f2; lane_put; wait "$p5"
  LANE_FILE=$f4; LANE_XMARK=$x4; lane_put
  : > "$W/block"; LANE_FILE=$f1; lane_put; rm -rf "$RT_BASE_DIR/s.1"
  mkdir "$RT_BASE_DIR/s.1"; echo 999999 > "$RT_BASE_DIR/s.1/pid"   # a dead claimer's slot
  lane_get 1 j6; echo "j6 ${LANE_FILE##*/}" >> "$W/l11"; LANE_FILE=; rm -f "$W/block"
  lane_base_end
) 2> "$W/l11.err"
o=$(cat "$W/l11")
[ "$o" = "pre 3 1
step 3
j1 3 s.1
j4 1 lane.X xmark 1 run 1 wait 0 class lane
j5 still waiting: yes
j5 s.2
j6 s.1" ] || fail "L11 base slots: '$o'"
grep -q '^run 3 wait 14400 class suite-short' "$W/calls" || fail "L11 the base is not one 3 core suite-short ticket: $(tr '\n' ' ' < "$W/calls")"
[ "$(grep -c '^run' "$W/calls")" = 2 ] || fail "L11 not exactly the base and one extra try: $(tr '\n' ' ' < "$W/calls")"
waitfor '[ "$(grep -c "^end 3" "$W/calls" 2> /dev/null)" = 1 ]' 5 || fail "L11 the base was not given back"
[ -s "$W/l11.err" ] && fail "L11 stderr: $(cat "$W/l11.err")"

# L10
R=$W/repo; mkdir -p "$R/synth-open/tools"
git -C "$R" init -q 2> /dev/null; git -C "$R" config user.email t@t; git -C "$R" config user.name t
mkrel() {  # BRANCH API VERSION
  printf 'RT_LANE_API=%s\nRT_LANE_VERSION=%s\npulled_marker() { echo %s; }\n' "$2" "$3" "$1" > "$R/synth-open/tools/rt_lane.sh"
  echo 'pulled_shim() { :; }' > "$R/synth-open/tools/rt_make_lock.sh"
  git -C "$R" checkout -q -B "$1" 2> /dev/null; git -C "$R" add -A; git -C "$R" commit -q -m "$1"
}
mkrel release-8.0.0-int 1 1; mkrel release-9.0.0-int 2 99; mkrel feature-x 1 50
o=$(rt_lane_pull "$R" "$W/p1"; echo "$RT_LANE_FROM|$(type -t pulled_marker)"); [ "$o" = "this tree (version 4)|" ] || fail "L10 pulled another API or a non INT branch: '$o'"
mkrel release-9.1.0-int 1 7
o=$(rt_lane_pull "$R" "$W/p2"; echo "$RT_LANE_FROM|$(pulled_marker)|$RT_LANE_SELF|$(type -t pulled_shim)")
[ "$o" = "release-9.1.0-int (version 7, this tree has 4)|release-9.1.0-int|$W/p2/pulled/rt_lane.sh|function" ] || fail "L10 the newer INT copy was not sourced: '$o'"
o=$(RT_LANE_PULL=0 rt_lane_pull "$R" "$W/p3"; echo "$(type -t pulled_marker)"); [ -z "$o" ] || fail "L10 RT_LANE_PULL=0 still pulled"

[ "$bad" = 0 ] && { echo "rt_lane_test: PASS"; exit 0; }
exit 1
