#!/usr/bin/env bash
# The gate ledger of run_tests.sh: one line per GREEN run, keyed by the git tree it ran on. Sourced by run_tests.sh, gate_ledger.sh and
# run_tests_ledger_test.sh.
#
# Why: a merge round runs the suite on a tree that was often gated minutes before (a work branch that sits on the INT tip is fast
# forwarded, the merged tree is the gated tree). The second run costs a suite slot and 15 to 60 minutes and proves nothing new.
# USER DECISION 2026-12-06: a GREEN ledger line for the identical tree may stand in for that rerun.
#
# What a line is: RT_CACHE/gate-ledger.tsv, tab separated, 15 fields
#   v1  tree  lock_key  tier  base_tree  mut  jobs  boot_pass  boot_skip  toolchain  host  epoch  date  commit  worktree
#   tree       git rev-parse HEAD^{tree} of the tree under test (not the commit: a fast forward, a squash or a rebase onto the same content
#              keeps the tree)
#   lock_key   16 hex digits of the sha256 of engines/external.lock.json (the module set, as in rt_modules.sh)
#   tier       the tier the caller asked for: unit, sim, changed, all, rc. A changed run that fell back to the full suite stays "changed"
#              (it keeps the per path boot image selection, so it is not a full "all")
#   base_tree  the tree of BASE for tier changed, else "-"
#   mut        1 when the mutation jobs ran (MUT=1, TIER=rc)
#
# A line is written only when (fail closed, every other case prints "gate ledger: no line (why)"):
#   - the run ended RESULT: GREEN (a FLAKY or RED run never gets here)
#   - the work tree was equal to HEAD at the start and at the end of the run: no changed, staged or untracked file (ignored files do not
#     count), and HEAD did not move
#   - the script that ran is the one of the tree under test, the modules are the pinned set, no leg was switched off (run_tests.sh)
#
# A line stands in for a rerun only when (rt_ledger_find, fail closed: any doubt is a miss and the suite runs):
#   - the work tree is equal to HEAD now and HEAD^{tree} and the lock key are the line's
#   - the line's tier covers the asked one: rc covers all, all covers sim, unit and changed, sim covers unit, changed covers only
#     changed with the same BASE tree. An ask with MUT=1 needs a line with mut 1 (or rc)
#   - same host kind and the same toolchain version, the line is at most LEDGER_MAX_AGE_DAYS old (7: Renode, the devtools checkout and
#     the emulator card are outside the tree) and not from the future
#   - the boot gate skipped no image in that run, unless the caller sets BOOT_SKIP_OK=1 (a SKIP checked nothing)
#   - the line is well formed (15 fields, hex and numbers where they belong). A broken line is skipped, never repaired
# What the ledger does not do: it never turns a run GREEN and run_tests.sh never reads it. Only gate_ledger.sh check does, and a brief
# that allows it cites the line it prints.

rt_ledger_file() { [ -n "${1:-}" ] && echo "$1/gate-ledger.tsv"; }

rt_ledger_hex() { case ${1:-} in ''|*[!0-9a-f]*) return 1;; esac; [ "${#1}" -ge "$2" ]; }
rt_ledger_num() { case ${1:-} in ''|*[!0-9]*) return 1;; esac; return 0; }

# DIR -> the tree sha of HEAD when the work tree equals it (nothing changed, staged or untracked), else nothing and rc 1
rt_ledger_tree() {
  local st t
  st=$(git -C "$1" status --porcelain --untracked-files=all 2> /dev/null) || return 1
  [ -z "$st" ] || return 1
  t=$(git -C "$1" rev-parse --verify -q 'HEAD^{tree}' 2> /dev/null) || return 1
  rt_ledger_hex "$t" 40 || return 1
  echo "$t"
}

rt_ledger_lockkey() {  # DIR -> the lock key (rt_modules_key of its lock), rc 1 without a lock
  local k
  [ -f "$1/engines/external.lock.json" ] || return 1
  k=$(shasum -a 256 "$1/engines/external.lock.json" 2> /dev/null | cut -c1-16)
  rt_ledger_hex "$k" 16 || return 1
  echo "$k"
}

rt_ledger_host() { echo "$(uname -s)-$(uname -m)" | tr -d ' \t'; }

rt_ledger_tcver() {  # TOOLCHAIN prefix -> its gcc version, "none" without one
  local v=
  [ -z "${1:-}" ] || v=$("${1}gcc" -dumpfullversion 2> /dev/null | tr -cd '0-9A-Za-z._-')
  echo "${v:-none}"
}

rt_ledger_toolchain() {  # WORKTREE -> the TOOLCHAIN prefix run_tests.sh would use there (TOOLCHAIN, the tree's agt/12.3.rel1, PATH)
  if [ -n "${TOOLCHAIN:-}" ]; then echo "$TOOLCHAIN"
  elif [ -x "$1/agt/12.3.rel1/bin/arm-none-eabi-gcc" ]; then echo "$1/agt/12.3.rel1/bin/arm-none-eabi-"
  elif command -v arm-none-eabi-gcc > /dev/null; then echo "$(dirname "$(command -v arm-none-eabi-gcc)")/arm-none-eabi-"
  fi
}

# ASK_TIER ASK_BASETREE ASK_MUT LINE_TIER LINE_BASETREE LINE_MUT -> rc 0 when a run of the line's tier covers the asked run
rt_ledger_serves() {
  local at=$1 ab=$2 am=$3 lt=$4 lb=$5 lm=$6
  case $at in unit|sim|changed|all|rc) ;; *) return 1;; esac
  [ "$lt" = rc ] && return 0
  [ "$am" = 1 ] && [ "$lm" != 1 ] && return 1
  case "$at:$lt" in
    unit:unit|unit:sim|unit:all|sim:sim|sim:all|all:all|changed:all) return 0;;
    changed:changed) [ -n "$ab" ] && [ "$ab" != - ] && [ "$ab" = "$lb" ] && return 0;;
  esac
  return 1
}

# TREE KEY TIER BASETREE MUT JOBS BOOTPASS BOOTSKIP TCVER HOST EPOCH DATE COMMIT WORKTREE -> one ledger line
rt_ledger_line() {
  printf 'v1\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$4" "$5" "$6" "$7" "$8" "$9" "${10}" "${11}" "${12}" "${13}" "$(printf '%s' "${14}" | tr '\t\n' '  ')"
}

# CACHE DIR TIER BASE MUT JOBS BOOTPASS BOOTSKIP TCVER STARTTREE [WHYNOT] -> appends the line of a GREEN run, prints what it did, rc 0 always
# (the ledger never changes a verdict). STARTTREE is rt_ledger_tree of DIR taken before the run built anything, WHYNOT a reason the caller
# already has for not recording (an unpinned module set, a leg switched off)
rt_ledger_record() {
  local cache=$1 dir=$2 tier=$3 base=$4 mut=$5 jobs=$6 bp=$7 bs=$8 tc=$9 st=${10} why=${11:-} tree key bt=- f
  [ -z "$why" ] || { echo "gate ledger: no line ($why)"; return 0; }
  [ -n "$cache" ] || { echo "gate ledger: no line (no shared cache, RT_CACHE=off)"; return 0; }
  tree=$(rt_ledger_tree "$dir") || { echo "gate ledger: no line (the work tree differs from HEAD: changed, staged or untracked files)"; return 0; }
  [ -n "$st" ] && [ "$st" = "$tree" ] || { echo "gate ledger: no line (the work tree was not equal to HEAD at the start of the run, or HEAD moved during it)"; return 0; }
  key=$(rt_ledger_lockkey "$dir") || { echo "gate ledger: no line (no engines/external.lock.json)"; return 0; }
  case $tier in
    unit|sim|all|rc) ;;
    changed) bt=$(git -C "$dir" rev-parse --verify -q "${base}^{tree}" 2> /dev/null) && rt_ledger_hex "$bt" 40 || { echo "gate ledger: no line (no tree for BASE)"; return 0; };;
    *) echo "gate ledger: no line (tier $tier)"; return 0;;
  esac
  [ "$mut" = 1 ] || mut=0
  [ "$tier" = rc ] && mut=1
  rt_ledger_num "$jobs" && rt_ledger_num "$bp" && rt_ledger_num "$bs" || { echo "gate ledger: no line (job or boot counts are not numbers)"; return 0; }
  f=$(rt_ledger_file "$cache")
  mkdir -p "$cache" 2> /dev/null
  rt_ledger_line "$tree" "$key" "$tier" "$bt" "$mut" "$jobs" "$bp" "$bs" "${tc:-none}" "$(rt_ledger_host)" "$(date +%s)" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" \
    "$(git -C "$dir" rev-parse --short HEAD 2> /dev/null || echo '?')" "$dir" >> "$f" 2> /dev/null || { echo "gate ledger: no line (cannot write $f)"; return 0; }
  echo "gate ledger: GREEN line written for tree $tree, tier $tier$([ "$bt" = - ] || echo " base tree $bt"), $jobs jobs, lock key $key ($f)"
}

# CACHE DIR TIER BASE MUT TCVER -> the newest line that stands in for that run on stdout and rc 0, else the reason on stdout and rc 1.
# Env: LEDGER_MAX_AGE_DAYS (7), BOOT_SKIP_OK=1
rt_ledger_find() {
  local cache=$1 dir=$2 tier=$3 base=$4 mut=$5 tc=$6 f tree key bt=- now host maxage cands line n=0 why=""
  local l_tier l_bt l_mut l_jobs l_bs l_tc l_host l_ep l_key
  [ "$mut" = 1 ] || mut=0
  [ -n "$cache" ] || { echo "no shared cache (RT_CACHE=off)"; return 1; }
  f=$(rt_ledger_file "$cache")
  [ -s "$f" ] || { echo "no ledger file $f"; return 1; }
  case $tier in unit|sim|changed|all|rc) ;; *) echo "tier '$tier' is not unit, sim, changed, all or rc"; return 1;; esac
  tree=$(rt_ledger_tree "$dir") || { echo "the work tree of $dir differs from HEAD (changed, staged or untracked files): a ledger line only stands for a clean tree"; return 1; }
  key=$(rt_ledger_lockkey "$dir") || { echo "no engines/external.lock.json in $dir"; return 1; }
  if [ "$tier" = changed ]; then
    bt=$(git -C "$dir" rev-parse --verify -q "${base}^{tree}" 2> /dev/null) && rt_ledger_hex "$bt" 40 || { echo "tier changed needs a BASE that names a commit"; return 1; }
  fi
  now=$(date +%s); host=$(rt_ledger_host); maxage=${LEDGER_MAX_AGE_DAYS:-7}
  rt_ledger_num "$now" || { echo "no clock"; return 1; }
  rt_ledger_num "$maxage" || maxage=0
  # well formed lines of this tree, newest first. Everything else in the file is skipped
  cands=$(awk -F'\t' -v t="$tree" 'NF == 15 && $1 == "v1" && $2 == t && $3 !~ /[^0-9a-f]/ && length($3) == 16 &&
      ($4 == "unit" || $4 == "sim" || $4 == "changed" || $4 == "all" || $4 == "rc") && ($5 == "-" || ($5 !~ /[^0-9a-f]/ && length($5) >= 40)) &&
      ($6 == "0" || $6 == "1") && $7 ~ /^[0-9]+$/ && $8 ~ /^[0-9]+$/ && $9 ~ /^[0-9]+$/ && $10 != "" && $11 != "" && $12 ~ /^[0-9]+$/ && $13 != "" && $14 != ""' "$f" 2> /dev/null |
    sort -t "$(printf '\t')" -k12,12nr)
  [ -n "$cands" ] || { echo "no line for tree $tree in $f"; return 1; }
  while IFS= read -r line; do
    n=$((n+1))
    IFS=$'\t' read -r _ _ l_key l_tier l_bt l_mut l_jobs _ l_bs l_tc l_host l_ep _ _ _ <<< "$line"
    if [ "$l_key" != "$key" ]; then why="$why / another lock key ($l_key)"; continue; fi
    if ! rt_ledger_serves "$tier" "$bt" "$mut" "$l_tier" "$l_bt" "$l_mut"; then
      why="$why / tier $l_tier$([ "$l_bt" = - ] || echo " on another BASE")$([ "$l_mut" = 1 ] && echo " with mutation jobs") does not cover $tier$([ "$mut" = 1 ] && echo " MUT=1")"; continue; fi
    if [ "$l_host" != "$host" ]; then why="$why / run on $l_host, this is $host"; continue; fi
    if [ "$l_tc" != "$tc" ]; then why="$why / toolchain $l_tc, now $tc"; continue; fi
    if [ "$l_ep" -gt $((now + 300)) ]; then why="$why / dated in the future"; continue; fi
    if [ $((now - l_ep)) -gt $((maxage * 86400)) ]; then why="$why / older than $maxage days"; continue; fi
    if [ "$l_jobs" -lt 10 ]; then why="$why / under 10 jobs"; continue; fi
    if [ "$l_bs" -gt 0 ] && [ "${BOOT_SKIP_OK:-}" != 1 ]; then why="$why / the boot gate skipped $l_bs images in that run (BOOT_SKIP_OK=1 accepts it)"; continue; fi
    echo "$line"; return 0
  done <<< "$cands"
  echo "$n lines for tree $tree, none stands in for tier $tier: ${why# / }"
  return 1
}
