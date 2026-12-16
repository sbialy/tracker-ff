#!/usr/bin/env bash
# Is there a GREEN run_tests.sh line in the gate ledger for exactly this tree? (rt_ledger.sh has the rules, USER DECISION 2026-12-06: such
# a line may stand in for a rerun of the suite in a merge round.)
#
#   synth-open/tools/gate_ledger.sh check TIER [BASE]   TIER = unit, sim, changed, all or rc, BASE = the BASE of a TIER=changed run
#       exit 0: "LEDGER HIT", the line and a "cite:" sentence for the report. The suite need not run again for this tree
#       exit 1: "LEDGER MISS" and the reason. Run the suite. Every doubt is a miss: a changed, staged or untracked file, another lock,
#               a narrower tier, another BASE, another toolchain version or host, a line older than LEDGER_MAX_AGE_DAYS (7), a boot gate
#               SKIP in that run (BOOT_SKIP_OK=1 accepts it), a broken line, no ledger
#       exit 2: usage
#   synth-open/tools/gate_ledger.sh list                the lines of this tree, newest last (information only)
#   Environment: MUT=1 (the asked run includes the mutation jobs), TOOLCHAIN and RT_CACHE as for run_tests.sh, BOOT_SKIP_OK,
#   LEDGER_MAX_AGE_DAYS
# The tree is the one this script is in, like run_tests.sh without arguments: the script that answers is part of the tree it answers for.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
wt=$(cd "$HERE/../.." && pwd)
# shellcheck disable=SC1091
. "$HERE/rt_ledger.sh"
cache=${RT_CACHE:-$(cd "$wt" && cd "$(git rev-parse --git-common-dir 2> /dev/null)/.." 2> /dev/null && pwd)/build/test-cache}
[ "$cache" = off ] && cache=
case ${1:-} in
  check)
    tier=${2:-}; base=${3:-}
    case $tier in unit|sim|all|rc) ;; changed) [ -n "$base" ] || { echo "usage: gate_ledger.sh check changed BASE"; exit 2; };;
      *) echo "usage: gate_ledger.sh check unit|sim|changed|all|rc [BASE]"; exit 2;; esac
    tc=$(rt_ledger_tcver "$(rt_ledger_toolchain "$wt")")
    if line=$(rt_ledger_find "$cache" "$wt" "$tier" "$base" "${MUT:-0}" "$tc"); then
      IFS=$'\t' read -r _ l_tree l_key l_tier l_bt l_mut l_jobs l_bp l_bs l_tc _ _ l_date l_commit l_wt <<< "$line"
      echo "LEDGER HIT: tree $l_tree is GREEN at tier $l_tier (asked: $tier$([ "${MUT:-0}" = 1 ] && echo ' MUT=1'))"
      echo "$line"
      echo "cite: run_tests.sh TIER=$l_tier$([ "$l_bt" = - ] || echo " BASE tree $l_bt")$([ "$l_mut" = 1 ] && echo ' with the mutation jobs') RESULT: GREEN on $l_date, $l_jobs jobs, boot gate PASS $l_bp SKIP $l_bs, toolchain $l_tc, tree $l_tree (commit $l_commit in $l_wt), lock key $l_key, gate ledger $(rt_ledger_file "$cache")"
      exit 0
    else
      echo "LEDGER MISS: $line"
      echo "run the suite: TIER=$tier${base:+ BASE=$base} bash synth-open/tools/run_tests.sh"
      exit 1
    fi;;
  list)
    f=$(rt_ledger_file "$cache") || { echo "no shared cache (RT_CACHE=off)"; exit 1; }
    t=$(git -C "$wt" rev-parse --verify -q 'HEAD^{tree}') || { echo "no HEAD tree in $wt"; exit 1; }
    echo "tree $t, ledger $f$(rt_ledger_tree "$wt" > /dev/null || echo ' (the work tree differs from HEAD, no line stands for it)')"
    [ -f "$f" ] && awk -F'\t' -v t="$t" '$2 == t' "$f"
    exit 0;;
  *) sed -n '2,15p' "$0"; exit 2;;
esac
