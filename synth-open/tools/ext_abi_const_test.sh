#!/bin/bash
# ext_abi_const_test.sh (review 2.1 round 8, finding 18): the extras ABI lock covers the inlined constants (synth-open/modit/ext_consts.def). A scratch copy of the
# files ext_abi_check.py reads: the lock equals the sources, a constant changed in its header without an ABI bump fails ("const ... changed"), a bumped ABI with
# the lock not updated fails, an unresolvable name in ext_consts.def fails, and ext_abi_check.py --update makes it pass again. ABI_CHECK=<script> runs another
# version of the checker (the mutant: the checker before this round, which reads no constants, must FAIL the constant row).
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
CHK=${ABI_CHECK:-$HERE/ext_abi_check.py}
T=$(mktemp -d "${TMPDIR:-/tmp}/ext-abi-const.XXXXXX"); trap 'rm -rf "$T"' EXIT
for f in core/include/ext_abi.h core/source/mtCapture.h core/source/mtStructs.h synth-open/modit/ext_svc.def synth-open/modit/ext_layout.def synth-open/modit/ext_consts.def synth-open/ext_abi.lock; do
  [ -f "$ROOT/$f" ] || continue; mkdir -p "$T/$(dirname "$f")"; cp "$ROOT/$f" "$T/$f"; done
mkdir -p "$T/synth-open/tools"; cp "$CHK" "$T/synth-open/tools/ext_abi_check.py"
fails=0; n=0
row() { n=$((n+1)); local name=$1 want=$2 pat=$3; shift 3; out=$(python3 -I "$T/synth-open/tools/ext_abi_check.py" --root "$T" "$@" 2>&1); rc=$?
  if [ "$rc" = "$want" ] && { [ -z "$pat" ] || grep -Eq -- "$pat" <<< "$out"; }; then echo "ok    $name"; else echo "FAIL  $name (rc $rc want $want, /$pat/): $(echo "$out" | head -2)"; fails=$((fails+1)); fi; }
row "lock equals the sources" 0 "lock equals the sources"
sed -i.bak 's/\(EDIT_BUFF_SIZE = \)(15 /\1(14 /' "$T/core/source/mtStructs.h"
grep -q 'EDIT_BUFF_SIZE = (14 ' "$T/core/source/mtStructs.h" || { echo "FAIL  scratch edit did not apply"; exit 1; }
row "a changed constant without a bump fails" 1 "still [0-9]+\.[0-9]+ but .*const.* changed"
# one minor up from whatever the tree has (3.0 -> 3.1 moved the region to 80 KB)
cp "$T/core/include/ext_abi.h" "$T/abi.before"
perl -pi -e 's/^(#define EXTRAS_ABI_MINOR )(\d+)u/$1.($2+1)."u"/e' "$T/core/include/ext_abi.h"
cmp -s "$T/abi.before" "$T/core/include/ext_abi.h" && { echo "FAIL  scratch minor bump did not apply"; exit 1; }
row "a bumped ABI with a stale lock fails" 1 "was not updated"
python3 -I "$T/synth-open/tools/ext_abi_check.py" --root "$T" --update > /dev/null 2>&1
row "update then passes" 0 "lock equals the sources"
printf 'EXT_CONST("NO_SUCH_CONSTANT", "core/source/mtStructs.h")\n' >> "$T/synth-open/modit/ext_consts.def"
row "an unresolvable name fails, never skipped" 1 "NO_SUCH_CONSTANT"
# the real tree: the committed lock equals its sources (a constant edited in the image without ext_abi_check.py --update and a bump fails here, not only in the release gate)
n=$((n+1)); out=$(python3 -I "$CHK" --root "$ROOT" 2>&1) && echo "ok    the committed lock equals the tree" || { echo "FAIL  the committed lock differs from the tree: $out"; fails=$((fails+1)); }
echo "ext_abi_const_test: $((n-fails)) of $n rows ok"
[ "$fails" = 0 ]
