#!/usr/bin/env bash
# Flash delta of this checkout against a base revision, for the job summary of the fork CI (.github/workflows/build.yml, 12.3 only).
#   synth-open/tools/flash_delta_ci.sh <base-rev> [NEW_AXF]
# Builds <base-rev> in a temporary worktree the way the stack gate builds this tree (make original-release, GCC 12.3), runs flash_delta.py on the
# two axf files and prints the markdown tables. REPORT ONLY: whatever goes wrong (no base, base build fails) is said in the output and the exit code is 0,
# the release gate (release_gate.sh, flash_ledger.py) is what enforces the flash budget.
#   NEW_AXF   default platforms/mk66/build-trim/PolyendTracker.axf (what make stack-margin-release leaves behind)
#   TOOLCHAIN default $PWD/agt/12.3.rel1/bin/arm-none-eabi-
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$ROOT" || exit 0
BASE="${1:-}"
NEW="${2:-$ROOT/platforms/mk66/build-trim/PolyendTracker.axf}"
TC="${TOOLCHAIN:-$ROOT/agt/12.3.rel1/bin/arm-none-eabi-}"
echo "### OG flash delta against the merge base"
echo
if [ -z "$BASE" ] || ! git rev-parse --verify -q "$BASE^{commit}" > /dev/null; then echo "No usable base revision (\`${BASE:-none}\`), no delta."; exit 0; fi
[ -f "$NEW" ] || { echo "No new axf at \`$NEW\`, no delta."; exit 0; }
BASE="$(git rev-parse "$BASE^{commit}")"
echo "base \`$(git rev-parse --short=7 "$BASE")\` (the merge base), new \`$(git rev-parse --short=7 HEAD)\`"
echo
WT="$(mktemp -d)/base"
trap 'git -C "$ROOT" worktree remove --force "$WT" > /dev/null 2>&1; true' EXIT
if ! git worktree add --detach "$WT" "$BASE" > /dev/null 2>&1; then echo "Could not check out the base, no delta."; exit 0; fi
ln -s "$ROOT/agt" "$WT/agt" 2> /dev/null
if ! ( cd "$WT" && make original-release TOOLCHAIN="$TC" OUT_DIR="$WT/build/gate" BUILD_TAG="$(git rev-parse --short=7 "$BASE")" > "$WT/base-build.log" 2>&1 ); then
    echo "The base did not build (\`make original-release\`), no delta. Last lines:"; echo '```text'; tail -n 8 "$WT/base-build.log"; echo '```'; exit 0
fi
BAXF="$WT/platforms/mk66/build-trim/PolyendTracker.axf"
[ -f "$BAXF" ] || { echo "The base build left no axf, no delta."; exit 0; }
python3 -I "$HERE/flash_delta.py" --base "$BAXF" --new "$NEW" --toolchain "$TC" --markdown || echo "flash_delta.py failed, no delta."
if [ -f "$ROOT/synth-open/flash_ledger.tsv" ]; then
    echo
    echo "#### Last flash ledger rows"
    echo '```text'
    awk -F'\t' '/^#/ { next } { n++; r = $1 "\t" $3 "\t" $5 "\t" $6 "\t" $7 "\t" $8 "\t" $9; if (n == 1) { print r; next } last[(n - 2) % 3] = r } END { for (i = (n > 4 ? n - 2 : 2); i <= n; i++) print last[(i - 2) % 3] }' "$ROOT/synth-open/flash_ledger.tsv"
    echo '```'
fi
exit 0
