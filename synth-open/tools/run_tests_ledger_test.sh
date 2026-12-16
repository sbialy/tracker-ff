#!/usr/bin/env bash
# The gate ledger of run_tests.sh (rt_ledger.sh, gate_ledger.sh) on a synthetic git tree. No suite runs here, no real ledger is read or written.
#   G1  a GREEN run on a clean tree writes one well formed line, a find at the same tier returns it
#   G2  a wider tier covers a narrower ask: rc covers all, all covers sim, unit and changed, sim covers unit
#   G3  a narrower tier never covers a wider ask: unit not sim, sim not all, all not rc, changed not unit, sim or all
#   G4  tier changed: only the same BASE tree (a BASE named by another commit with the same tree counts), another BASE and no BASE miss
#   G5  mutation jobs: an ask with MUT=1 needs a line with mut 1 or rc, a line with mut 1 covers a plain ask
#   G6  a changed tracked file, a staged file and an untracked file each make the find miss and the record write nothing. An ignored file does not
#   G7  another tree misses, the same tree under another commit (a revert) hits
#   G8  a line with another lock key misses
#   G9  broken lines are skipped: 14 fields, a wrong version, a non hex tree key, a non numeric count, a date in the future
#   G10 a line older than LEDGER_MAX_AGE_DAYS misses, a larger limit lets it through, a non numeric limit misses
#   G11 a line whose run skipped a boot gate image misses unless BOOT_SKIP_OK=1
#   G12 another host kind and another toolchain version miss
#   G13 no cache, no ledger file: a miss, and a record without a cache writes nothing
#   G14 a record is refused when the tree was not clean at the start, when HEAD moved during the run and when the caller names a reason
#   G15 the newest line that serves is the one returned, an unusable newer line does not hide an older good one
#   G16 run_tests.sh records only on the GREEN path (one call, after the FLAKY exit, before the verdict) and never reads the ledger
#   G17 gate_ledger.sh check: exit 0 with HIT and a cite line, exit 1 with MISS, exit 2 on a bad call
# Prints "run_tests_ledger_test: PASS" or the failed rows and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/rt_led.XXXXXX")
trap 'rm -rf "$W"' EXIT
# shellcheck disable=SC1091
. "$HERE/rt_ledger.sh"
unset BOOT_SKIP_OK LEDGER_MAX_AGE_DAYS MUT TOOLCHAIN RT_CACHE GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
bad=0
chk() { if [ "$2" = "$3" ]; then :; else echo "FAIL $1: got '$2' want '$3'"; bad=$((bad+1)); fi; }
fail() { echo "FAIL $1"; bad=$((bad+1)); }
R=$W/tree
g() { git -C "$R" -c user.name=t -c user.email=t@t -c commit.gpgsign=false -c core.hooksPath=/dev/null "$@"; }
git init -q "$R" 2> /dev/null || { echo "run_tests_ledger_test: RED (no git init)"; exit 1; }
mkdir -p "$R/engines" "$R/synth-open/tools"
printf '{"sets": {}}\n' > "$R/engines/external.lock.json"; printf 'build/\n' > "$R/.gitignore"; printf 'one\n' > "$R/src.c"
cp "$HERE/rt_ledger.sh" "$HERE/gate_ledger.sh" "$R/synth-open/tools/"
g add -A > /dev/null && g commit -q -m base || { echo "run_tests_ledger_test: RED (no commit)"; exit 1; }
BASE1=$(g rev-parse HEAD)
printf 'two\n' > "$R/src.c"; g commit -q -am two; BASE2=$(g rev-parse HEAD)
printf 'three\n' > "$R/src.c"; g commit -q -am three
TREE=$(g rev-parse 'HEAD^{tree}'); KEY=$(rt_ledger_lockkey "$R"); HOST=$(rt_ledger_host); NOW=$(date +%s)
BT1=$(g rev-parse "$BASE1^{tree}"); BT2=$(g rev-parse "$BASE2^{tree}")
nc=0; newc() { nc=$((nc+1)); C=$W/cache$nc; mkdir -p "$C"; }                        # a fresh ledger per row
rec() { rt_ledger_record "$C" "$R" "$1" "${2:-}" "${3:-0}" 40 0 0 12.3.1 "$TREE"; }  # TIER [BASE [MUT]]
put() { rt_ledger_line "${1:-$TREE}" "${2:-$KEY}" "${3:-all}" "${4:--}" "${5:-0}" "${6:-40}" 0 "${7:-0}" "${8:-12.3.1}" "${9:-$HOST}" "${10:-$NOW}" d c "$R" >> "$C/gate-ledger.tsv"; }
hit() { rt_ledger_find "$C" "$R" "$1" "${2:-}" "${3:-0}" 12.3.1 > "$W/find.out" 2>&1; echo $?; }   # TIER [BASE [MUT]] -> 0 hit, 1 miss
lines() { if [ -f "$C/gate-ledger.tsv" ]; then wc -l < "$C/gate-ledger.tsv" | tr -d ' '; else echo 0; fi; }

# G1
newc; o=$(rec all)
case $o in "gate ledger: GREEN line written for tree $TREE, tier all, 40 jobs, lock key $KEY"*) ;; *) fail "G1 record said: $o";; esac
chk G1-lines "$(lines)" 1
chk G1-fields "$(awk -F'\t' '{ print NF, $1, $2, $3, $4, $5, $6, $7, $8, $9, $10 }' "$C/gate-ledger.tsv")" "15 v1 $TREE $KEY all - 0 40 0 0 12.3.1"
chk G1-hit "$(hit all)" 0
chk G1-line "$(cat "$W/find.out")" "$(cat "$C/gate-ledger.tsv")"
# G2 and G3: every line tier against every ask
for lt in unit sim all rc; do
  newc; rec "$lt" > /dev/null
  for at in unit sim all rc; do
    case "$at:$lt" in unit:*|sim:sim|sim:all|sim:rc|all:all|all:rc|rc:rc) want=0;; *) want=1;; esac
    chk "G2G3-ask-$at-line-$lt" "$(hit "$at")" $want
  done
  case $lt in all|rc) want=0;; *) want=1;; esac
  chk "G2-ask-changed-line-$lt" "$(hit changed "$BASE1")" $want
done
newc; rec changed "$BASE1" > /dev/null
for at in unit sim all rc; do chk "G3-ask-$at-line-changed" "$(hit "$at")" 1; done
# G4
chk G4-samebase "$(hit changed "$BASE1")" 0
chk G4-otherbase "$(hit changed "$BASE2")" 1
chk G4-nobase "$(hit changed "")" 1
chk G4-badbase "$(hit changed nosuchrev)" 1
chk G4-basetree "$(awk -F'\t' '{ print $5 }' "$C/gate-ledger.tsv")" "$BT1"
g branch -q sametree "$BASE1"; g checkout -q sametree; g commit -q --allow-empty -m "same tree as base 1"; ALT=$(g rev-parse HEAD); g checkout -q -
chk G4-sametree-othercommit "$(hit changed "$ALT")" 0
newc; o=$(rec changed nosuchrev); chk G4-record-badbase "$(lines)" 0
case $o in "gate ledger: no line (no tree for BASE)") ;; *) fail "G4 record with a bad BASE said: $o";; esac
# G5
newc; rec all "" 0 > /dev/null
chk G5-mut-ask-plain-line "$(hit all "" 1)" 1
chk G5-mut-ask-sim-plain-line "$(hit sim "" 1)" 1
newc; rec all "" 1 > /dev/null
chk G5-mut-ask-mut-line "$(hit all "" 1)" 0
chk G5-plain-ask-mut-line "$(hit all "" 0)" 0
newc; rec rc > /dev/null
chk G5-mut-ask-rc-line "$(hit all "" 1)" 0
chk G5-rc-mut-field "$(awk -F'\t' '{ print $4, $6 }' "$C/gate-ledger.tsv")" "rc 1"
newc; rec changed "$BASE1" 0 > /dev/null; chk G5-mut-changed-plain-line "$(hit changed "$BASE1" 1)" 1
# G6
newc; rec all > /dev/null
mkdir -p "$R/build"; printf 'x\n' > "$R/build/obj.o"
chk G6-ignored-file "$(hit all)" 0
printf 'dirty\n' >> "$R/src.c"
chk G6-changed-file "$(hit all)" 1
grep -q 'differs from HEAD' "$W/find.out" || fail "G6 no reason for a changed file: $(cat "$W/find.out")"
n0=$(lines); o=$(rec all); chk G6-changed-no-record "$(lines)" "$n0"
case $o in "gate ledger: no line (the work tree differs from HEAD"*) ;; *) fail "G6 record on a changed file said: $o";; esac
g add src.c; chk G6-staged-file "$(hit all)" 1
g reset -q HEAD src.c; g checkout -q -- src.c; chk G6-restored "$(hit all)" 0
printf 'new\n' > "$R/untracked.c"
chk G6-untracked-file "$(hit all)" 1
o=$(rec all); chk G6-untracked-no-record "$(lines)" "$n0"
rm "$R/untracked.c"
mkdir -p "$R/newdir"; printf 'new\n' > "$R/newdir/deep.c"; chk G6-untracked-dir "$(hit all)" 1; rm -rf "$R/newdir"
chk G6-clean-again "$(hit all)" 0
# G7
printf 'four\n' > "$R/src.c"; g commit -q -am four
chk G7-other-tree "$(hit all)" 1
grep -q '^no line for tree' "$W/find.out" || fail "G7 reason: $(cat "$W/find.out")"
g revert --no-edit HEAD > /dev/null 2>&1
chk G7-revert-tree "$(g rev-parse 'HEAD^{tree}')" "$TREE"
chk G7-same-tree-other-commit "$(hit all)" 0
# G8
newc; put "" 0123456789abcdef; chk G8-other-lock "$(hit all)" 1
grep -q 'another lock key' "$W/find.out" || fail "G8 reason: $(cat "$W/find.out")"
# G9
newc; put; cut -f1-14 "$C/gate-ledger.tsv" > "$C/x" && mv "$C/x" "$C/gate-ledger.tsv"; chk G9-14-fields "$(hit all)" 1
newc; put; sed 's/^v1/v2/' "$C/gate-ledger.tsv" > "$C/x" && mv "$C/x" "$C/gate-ledger.tsv"; chk G9-version "$(hit all)" 1
newc; put "" "ZZZZ456789abcdef"; chk G9-key-not-hex "$(hit all)" 1
newc; put "" "" all - 0 many; chk G9-jobs-not-number "$(hit all)" 1
newc; put "" "" all - 2; chk G9-mut-not-01 "$(hit all)" 1
newc; put "" "" full; chk G9-tier-unknown "$(hit all)" 1
newc; put "" "" all - 0 9; chk G9-under-10-jobs "$(hit all)" 1
newc; put "" "" all - 0 40 0 12.3.1 "$HOST" $((NOW + 86400)); chk G9-future "$(hit all)" 1
newc; printf 'garbage\n\n\t\t\t\n' > "$C/gate-ledger.tsv"; chk G9-garbage "$(hit all)" 1
put; chk G9-good-line-after-garbage "$(hit all)" 0
# G10
newc; put "" "" all - 0 40 0 12.3.1 "$HOST" $((NOW - 8 * 86400))
chk G10-old "$(hit all)" 1
grep -q 'older than 7 days' "$W/find.out" || fail "G10 reason: $(cat "$W/find.out")"
chk G10-limit-30 "$(LEDGER_MAX_AGE_DAYS=30 hit all)" 0
chk G10-limit-bad "$(LEDGER_MAX_AGE_DAYS=x hit all)" 1
newc; put "" "" all - 0 40 0 12.3.1 "$HOST" $((NOW - 6 * 86400)); chk G10-six-days "$(hit all)" 0
# G11
newc; put "" "" all - 0 40 1
chk G11-boot-skip "$(hit all)" 1
grep -q 'boot gate skipped 1' "$W/find.out" || fail "G11 reason: $(cat "$W/find.out")"
chk G11-boot-skip-ok "$(BOOT_SKIP_OK=1 hit all)" 0
# G12
newc; put "" "" all - 0 40 0 12.3.1 "Other-box"; chk G12-host "$(hit all)" 1
newc; put "" "" all - 0 40 0 10.3.1; chk G12-toolchain "$(hit all)" 1
grep -q 'toolchain 10.3.1, now 12.3.1' "$W/find.out" || fail "G12 reason: $(cat "$W/find.out")"
chk G12-tcver-none "$(rt_ledger_tcver "")" none
chk G12-tcver-missing "$(rt_ledger_tcver "$W/nosuch/arm-")" none
# G13
C=""; chk G13-no-cache "$(hit all)" 1
o=$(rt_ledger_record "" "$R" all "" 0 40 0 0 12.3.1 "$TREE"); case $o in "gate ledger: no line (no shared cache"*) ;; *) fail "G13 record without a cache said: $o";; esac
newc; chk G13-no-file "$(hit all)" 1
# G14
newc
o=$(rt_ledger_record "$C" "$R" all "" 0 40 0 0 12.3.1 ""); chk G14-dirty-at-start "$(lines)" 0
case $o in "gate ledger: no line (the work tree was not equal to HEAD at the start"*) ;; *) fail "G14 said: $o";; esac
o=$(rt_ledger_record "$C" "$R" all "" 0 40 0 0 12.3.1 "$BT1"); chk G14-head-moved "$(lines)" 0
o=$(rt_ledger_record "$C" "$R" all "" 0 40 0 0 12.3.1 "$TREE" "unpinned modules"); chk G14-reason "$(lines)" 0
chk G14-reason-text "$o" "gate ledger: no line (unpinned modules)"
o=$(rt_ledger_record "$C" "$R" all "" 0 many 0 0 12.3.1 "$TREE"); chk G14-bad-count "$(lines)" 0
o=$(rt_ledger_record "$C" "$R" full "" 0 40 0 0 12.3.1 "$TREE"); chk G14-bad-tier "$(lines)" 0
rm "$R/engines/external.lock.json"; o=$(rt_ledger_record "$C" "$R" all "" 0 40 0 0 12.3.1 "$TREE"); chk G14-no-lock "$(lines)" 0; g checkout -q -- engines/external.lock.json
# G15
newc; put "" "" all - 0 41 0 12.3.1 "$HOST" $((NOW - 3000)); put "" "" all - 0 42 0 12.3.1 "$HOST" $((NOW - 1000)); put "" "" all - 0 43 0 12.3.1 "$HOST" $((NOW - 2000))
chk G15-hit "$(hit all)" 0; chk G15-newest "$(cut -f7 "$W/find.out")" 42
put "" "" unit - 0 44 0 12.3.1 "$HOST" $((NOW - 10)); put "" "" all - 0 45 1 12.3.1 "$HOST" $((NOW - 5))
chk G15-hit-behind-unusable "$(hit all)" 0; chk G15-newest-usable "$(cut -f7 "$W/find.out")" 42
# G16: the wiring in run_tests.sh
RT=$HERE/run_tests.sh
grep -q '^\. "\$HERE/rt_ledger.sh"' "$RT" || fail "G16 run_tests.sh does not source rt_ledger.sh"
chk G16-one-record-call "$(grep -c '^ *rt_ledger_record ' "$RT")" 1
lf=$(grep -n 'RESULT: FLAKY (green after a retry' "$RT" | cut -d: -f1); lr=$(grep -n '^ *rt_ledger_record ' "$RT" | cut -d: -f1); lg=$(grep -n 'echo "RESULT: GREEN"; exit 0' "$RT" | cut -d: -f1)
case "$lf:$lr:$lg" in *[!0-9:]*|:*|*::*|*:) fail "G16 the FLAKY exit, the record call or the GREEN verdict is not one line each ($lf:$lr:$lg)";;
  *) [ "$lf" -lt "$lr" ] && [ $((lr - lf)) -le 2 ] && [ "$lg" -eq $((lr + 1)) ] || fail "G16 the record call is not between the FLAKY exit and the GREEN verdict (lines $lf, $lr, $lg)";; esac
chk G16-never-reads "$(grep -c 'rt_ledger_find\|gate_ledger.sh check\b.*&&' "$RT")" 0
grep -q '^LEDGER_START=\$(rt_ledger_tree "\$wt")' "$RT" || fail "G16 no tree state taken at the start"
grep -q 'ledger_no "unpinned modules' "$RT" || fail "G16 an unpinned PLUGDIR does not keep the line out"
grep -q 'NO_BUILD_PLUGS:-}" \] || ledger_no' "$RT" || fail "G16 NO_BUILD_PLUGS does not keep the line out"
grep -q 'CHANGED_NOFALLBACK:-}" \] || ledger_no' "$RT" || fail "G16 CHANGED_NOFALLBACK does not keep the line out"
grep -q '"\$TIER_ASKED" "\${BASE:-}"' "$RT" || fail "G16 the record does not get the asked tier and BASE"
# G17: the command line, on the copy of the two scripts inside the synthetic tree
GL=$R/synth-open/tools/gate_ledger.sh
TC=$W/tc/arm-; mkdir -p "$W/tc"; printf '#!/bin/sh\necho 12.3.1\n' > "${TC}gcc"; chmod +x "${TC}gcc"
newc; rec all > /dev/null
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check all 2>&1); chk G17-hit-rc $? 0
case $o in "LEDGER HIT: tree $TREE is GREEN at tier all"*) ;; *) fail "G17 hit said: $o";; esac
echo "$o" | grep -q "^cite: run_tests.sh TIER=all RESULT: GREEN on .*, 40 jobs, .*tree $TREE .*lock key $KEY" || fail "G17 no cite line: $o"
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check changed "$BASE1" 2>&1); chk G17-changed-by-all-rc $? 0
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check rc 2>&1); chk G17-miss-rc $? 1
case $o in "LEDGER MISS: "*) ;; *) fail "G17 miss said: $o";; esac
o=$(RT_CACHE=$C TOOLCHAIN=$TC MUT=1 bash "$GL" check all 2>&1); chk G17-mut-miss-rc $? 1
o=$(RT_CACHE=$C bash "$GL" check all 2>&1); chk G17-other-toolchain-rc $? 1     # no TOOLCHAIN here: "none" or the PATH compiler, not the stub's 12.3.1
o=$(RT_CACHE=off TOOLCHAIN=$TC bash "$GL" check all 2>&1); chk G17-cache-off-rc $? 1
printf 'x\n' > "$R/untracked.c"; o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check all 2>&1); chk G17-dirty-rc $? 1; rm "$R/untracked.c"
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check changed 2>&1); chk G17-changed-no-base-rc $? 2
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" check full 2>&1); chk G17-bad-tier-rc $? 2
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" 2>&1); chk G17-no-verb-rc $? 2
o=$(RT_CACHE=$C TOOLCHAIN=$TC bash "$GL" list 2>&1); chk G17-list-rc $? 0; chk G17-list-lines "$(echo "$o" | grep -c "^v1")" 1
[ "$bad" -eq 0 ] && { echo "run_tests_ledger_test: PASS"; exit 0; }
echo "run_tests_ledger_test: RED ($bad failing)"; exit 1
