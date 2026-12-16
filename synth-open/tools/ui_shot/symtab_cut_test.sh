#!/bin/bash
# symtab_cut_test.sh [UI_SHOT_BIN]   (default build/ui-shot/ui_shot)
#
# gapfill-modsfix: a sim that starts while a make relinks its build read a cut host_symtab.txt (plus_smoke rc=139 in a loaded TIER=all: the heap model could
# not tell host from firmware allocations and the 25 MB EveModel buffer returned null before the guard was armed). The Makefile renames the tables now and
# host_heapmodel.cpp loadSyms reads a table without its "# end N" line again for 5 s, then stops with a message. The test runs a private copy of the
# binary with: the intact table (runs), a cut table that stays cut (rc 97 and the message, never a segfault) and a cut table that is replaced after 1 s
# (runs). Ends with "RESULT: GREEN" or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SRC="${1:-$ROOT/build/ui-shot/ui_shot}"
[ -x "$SRC" ] || { echo "symtab_cut_test.sh: no $SRC" >&2; exit 2; }
D="$(dirname "$SRC")"
W="$(mktemp -d "${TMPDIR:-/tmp}/symtab_cut.XXXXXX")"; trap 'rm -rf "$W"' EXIT
mkdir -p "$W/b"; cp -p "$SRC" "$W/b/ui_shot"
for f in "$D"/*; do b=$(basename "$f"); case "$b" in ui_shot|obj) ;; *) if [ -d "$f" ]; then ln -s "$f" "$W/b/$b"; else cp -p "$f" "$W/b/$b"; fi;; esac; done
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
T="$W/b/host_symtab.txt"; GOOD="$W/good.txt"; cp "$T" "$GOOD"
tail -n 1 "$GOOD" | grep -q '^# end [0-9]*$' || { echo "FAIL  the table has no end marker (host_symtab.py)"; echo "RESULT: RED (1 failing of 1)"; exit 1; }
run() { rm -rf "$W/sd"; "$W/b/ui_shot" "$W/sd" "wait 300" >/dev/null 2>"$W/err"; echo $?; }
rc=$(run); check "the intact table runs" "$([ "$rc" = 0 ] && echo ok || echo "rc $rc: $(head -2 "$W/err")")"
head -n 200 "$GOOD" > "$T"
rc=$(run); check "a table that stays cut stops with rc 97 and says so, no segfault (rc $rc)" "$([ "$rc" = 97 ] && grep -q 'is cut or has no end marker' "$W/err" && echo ok || echo "rc $rc: $(head -2 "$W/err")")"
head -n 200 "$GOOD" > "$T"
( sleep 1; cp "$GOOD" "$W/b/new.tmp"; mv "$W/b/new.tmp" "$T" ) &
rc=$(run); wait; check "a table replaced after 1 s is waited for and the sim runs" "$([ "$rc" = 0 ] && echo ok || echo "rc $rc: $(head -2 "$W/err")")"
: > "$T"
rc=$(run); check "an empty table stops with rc 97 too (rc $rc)" "$([ "$rc" = 97 ] && echo ok || echo "rc $rc")"
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
