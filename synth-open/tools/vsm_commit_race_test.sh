#!/bin/bash
# The stream commit race on the host (review 2.1 R2-9): the real core/AudioEngine/VoiceStreamManager.cpp in vsm_commit_race_test.cpp, a note on
# in the (modelled) audio interrupt during a ring copy. Built twice: the MK66 voice set and PLATFORM_IMX (Tracker+ and Mini, two ring channels).
#   synth-open/tools/vsm_commit_race_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/vsm_race.XXXXXX"); trap 'rm -rf "$T"' EXIT
cd "$ROOT"
# the host config.h and cr_section_macros.h (no Cortex-M sections) of the ui_shot overlay
make -C synth-open/tools/ui_shot -s "$ROOT/build/ui-shot/gen/.stamp" > /dev/null
G=build/ui-shot/gen
INC=(-I core/AudioEngine -I $G/inc -I $G/libs/Audio -I $G/libs -I synth-open/tools/ui_shot -I core/include -I core/config -I core/source -I core/synth -I core/libs
  -I core/libs/ElapsedMillis -I core/libs/SPI -I core/libs/FT812 -I core/libs/fonts -I core/libs/NewDisplay -I core/interface -I core/effector -I core/FileManager
  -I core/Exporter -I core/AudioEngine/ConstantValues -I core/AudioEngine/MasterEnhancer -I util/include -I util/3rdparty -I synth/include -I synth-open)
bad=0
for p in MK66 IMX; do
  d=(); [ $p = IMX ] && d=(-DPLATFORM_IMX)
  c++ -std=gnu++20 -O1 -g -w -fno-exceptions -include cstdint -include assert.h "-Dstatic_assert(...)=" -DUI_SHOT_HOST -DAUDIO_CORE_RAM= -DAUDIO_CORE_FLASH= \
    "${d[@]}" "${INC[@]}" synth-open/tools/vsm_commit_race_test.cpp -o "$T/vsm_$p" > "$T/build_$p.log" 2>&1 || { echo "BUILD FAIL $p"; head -20 "$T/build_$p.log"; bad=$((bad+1)); continue; }
  echo "== $p"
  "$T/vsm_$p" || bad=$((bad+1))
done
echo "vsm_commit_race_test: $bad failed"
if [ "$bad" -eq 0 ]; then echo PASS; else echo FAIL; exit 1; fi
