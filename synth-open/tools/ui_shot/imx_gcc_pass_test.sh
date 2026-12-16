#!/bin/bash
# imx_gcc_pass_test.sh: self-test of the imx_check gcc result cache (imx_gcc_pass.py), host only, no arm toolchain, about 2 s.
#   A  a header inside the hashed roots: the second run is a tree key hit, an edit of the header that breaks the compile fails (a miss), restoring it hits again
#   B  a header under a skipped folder (tools/): its entry is never stored under the tree key, so the second run is a source key hit and NOT a tree hit,
#      and an edit of the header that breaks the compile fails (the stale pass the guard exists to stop)
#   C  a header outside the hashed roots (absolute path): same as B
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
PASS="$HERE/imx_gcc_pass.py"
CXX="${CXX:-c++}"
T="$(mktemp -d "${TMPDIR:-/tmp}/imx_gcc_pass_test.XXXXXX")"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/root/core" "$T/root/tools" "$T/root/synth-open" "$T/outside" "$T/cache"
fails=0
ok()  { printf 'ok    %s\n' "$1"; }
bad() { printf 'FAIL  %s\n' "$1"; fails=$((fails+1)); }
# run NAME SRC: one line cmds file for core/SRC, sets RC and the stats words
run() {
    printf '%s -std=c++17 -nostdinc -nostdinc++ -c -fsyntax-only %s\n' "$CXX" "$2" > "$T/$1.cmds"
    STATS=$(IMX_GCC_STATS=1 python3 -I "$PASS" "$T/root/core" "$T/$1.cmds" 2 "$T/cache" 2>&1 >/dev/null)
    RC=$?
}
stat() { echo "$STATS" | tr ' ' '\n' | sed -n "s/^$1=//p"; }
expect() {   # expect LABEL RC TREE_HIT SRC_HIT COMPILED
    if [ "$RC" = "$2" ] && [ "$(stat tree_hit)" = "$3" ] && [ "$(stat src_hit)" = "$4" ] && [ "$(stat compiled)" = "$5" ]; then ok "$1"
    else bad "$1 (want rc=$2 tree_hit=$3 src_hit=$4 compiled=$5, got rc=$RC $STATS)"; fi
}
echo 'int b;' > "$T/root/core/b.h"
printf '#include "b.h"\nint a;\n' > "$T/root/core/a.cpp"
echo 'int h;' > "$T/root/tools/h.h"
printf '#include "../tools/h.h"\nint c;\n' > "$T/root/core/c.cpp"
echo 'int o;' > "$T/outside/o.h"
printf '#include "%s/outside/o.h"\nint d;\n' "$T" > "$T/root/core/d.cpp"

echo "case A: header in the hashed roots"
run a a.cpp;  expect "A1 cold: compiled once" 0 0 0 1
run a a.cpp;  expect "A2 unchanged: tree key hit, no compile" 0 1 0 0
echo '#error broken' > "$T/root/core/b.h"
run a a.cpp;  expect "A3 header edited to an error: a miss, the compile fails" 1 0 0 1
echo 'int b;' > "$T/root/core/b.h"
run a a.cpp;  expect "A4 header restored: tree key hit again" 0 1 0 0

echo "case B: header under a skipped folder"
run c c.cpp;  expect "B1 cold: compiled, no tree entry" 0 0 0 1
run c c.cpp;  expect "B2 unchanged: NO tree key hit, source key hit" 0 0 1 0
echo '#error broken' > "$T/root/tools/h.h"
run c c.cpp;  expect "B3 skipped header edited to an error: the compile fails" 1 0 0 1
echo 'int h;' > "$T/root/tools/h.h"
run c c.cpp;  expect "B4 restored: source key hit, still no tree hit" 0 0 1 0

echo "case C: header outside the roots"
run d d.cpp;  expect "C1 cold: compiled, no tree entry" 0 0 0 1
run d d.cpp;  expect "C2 unchanged: NO tree key hit, source key hit" 0 0 1 0
echo '#error broken' > "$T/outside/o.h"
run d d.cpp;  expect "C3 outside header edited to an error: the compile fails" 1 0 0 1

[ "$fails" = 0 ] && { echo "imx_gcc_pass_test: PASS"; exit 0; } || { echo "imx_gcc_pass_test: FAIL ($fails)"; exit 1; }
