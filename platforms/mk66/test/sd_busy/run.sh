#!/usr/bin/env bash
# sd_busy_test: the real busy-wait text of fsl_sd.c, before (git ref $BASE) and after (working tree), against a card that stays busy.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"; repo="$(cd "$here/../../../.." && pwd)"; out="${OUT:-$repo/build/sd_busy}"; mkdir -p "$out"
BASE="${BASE:-18100403}"; src=platforms/mk66/3rdparty/SD/sdmmc/src/fsl_sd.c
git -C "$repo" show "$BASE:$src" | python3 -I "$here/extract.py" > "$out/waits_before.inc"
python3 -I "$here/extract.py" < "$repo/$src" > "$out/waits_after.inc"
grep -q SD_WaitData0Idle "$out/waits_after.inc" || { echo "extract: after text lacks SD_WaitData0Idle"; exit 1; }
${CXX:-c++} -std=c++17 -O1 -Wall -DWAITS="\"$out/waits_before.inc\"" -DEXPECT_HANG "$here/sd_busy_test.cpp" -o "$out/before"
${CXX:-c++} -std=c++17 -O1 -Wall -DWAITS="\"$out/waits_after.inc\"" -DHAVE_DATA0 "$here/sd_busy_test.cpp" -o "$out/after"
"$out/before"; "$out/after"
