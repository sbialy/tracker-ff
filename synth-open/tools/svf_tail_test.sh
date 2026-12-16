#!/bin/sh
# The state variable filter stuck tail guard on the host: the real AudioStream.cpp and filter_variable.cpp with AUDIO_NULL_IS_SILENCE, as the
# original (FEATURE_SYNTH_OPEN) and as Tracker+/Mini (-DPLATFORM_IMX). Every filter setting must stop rendering within 2 s of silence after a
# burst. Description: svf_tail_test.cpp.
#   synth-open/tools/svf_tail_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../..}" && pwd -P)
T=$(mktemp -d "${TMPDIR:-/tmp}/svf_tail_test.XXXXXX"); trap 'rm -rf "$T"' EXIT
cd "$ROOT"
# the host copy of libs/Audio that ui_shot generates (Cortex-M DSP instructions with C bodies), as mixer_inputs_test.sh does
make -C synth-open/tools/ui_shot -s "$ROOT/build/ui-shot/gen/.stamp" > /dev/null
G=build/ui-shot/gen/libs/Audio
mkdir -p "$T/ss"
grep -v 'static_assert(sizeof(strInstrument) == 372' core/source/mtStructs.h > "$T/ss/mtStructs.h"
grep -v -e '#include "mtAudioEngine.h"' -e '#include <mtAudioExport.h>' $G/AudioStream.cpp > "$T/x_AudioStream.cpp"
INC="-I $T/ss -I synth-open/tools/kern_host -I $G -I core/source -I core/include -I core/synth -I core/libs -I core/libs/ElapsedMillis -I core/libs/SerialFlash \
  -I core/libs/SPI -I core/libs/FT812 -I core/libs/fonts -I core/libs/NewDisplay -I core/interface -I core/effector -I core/FileManager -I core/Exporter \
  -I core/AudioEngine -I core/AudioEngine/ConstantValues -I core/AudioEngine/MasterEnhancer -I util/include -I util/3rdparty -I synth/include -I synth-open"
DEF="-std=c++20 -O2 -w -include cstdint -include assert.h"
bad=0
for P in og imx; do
  [ $P = imx ] && PD="-DPLATFORM_IMX" || PD="-DFEATURE_SYNTH -DFEATURE_SYNTH_OPEN"
  c++ $DEF $PD $INC "$T/x_AudioStream.cpp" $G/filter_variable.cpp synth-open/tools/svf_tail_test.cpp -o "$T/t_$P"
  echo "== $P"
  "$T/t_$P" || bad=$((bad+1))
done
[ $bad = 0 ] && echo "svf_tail_test: ALL PASS" || { echo "svf_tail_test: $bad FAILED"; exit 1; }
