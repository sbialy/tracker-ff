#!/bin/bash
# Cost of the DJ filter node of the master bus (core/AudioEngine/DjFilter.h, djf_dsp.h) per 128 frame audio block on an emulated Cortex-M4F (NOT the
# device, no flash wait states), with the firmware's compiler and flags. Real AudioEffectDjf and AudioStream between a stand-in source and a sink,
# see bench_djf.cpp. Scenarios: 0 centre (the node passes the blocks on), 1 low-pass, 2 high-pass, 3 low-pass with resonance, 6 no filter object
# (the baseline), 7 low-pass with a silent bus.
#   synth-open/tools/djf_cycles/run_bench.sh [scenario ...]      default: all
# Needs the release toolchain (TOOLCHAIN=prefix, default agt/12.3.rel1) and a python with unicorn + capstone:
#   sh synth-open/tools/pyenv.sh (once, the pinned ~/prj/poly/build/pyenv is the default, PYTHON= or PY= wins)
# The cycle counter is tools/idle_cycles/run_bench.py (one block is 522,240 cycles at 180 MHz and 44117.6 Hz).
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
HERE=$ROOT/synth-open/tools/djf_cycles
PY=${PYTHON:-${PY:-$(sh "$ROOT/synth-open/tools/pyenv.sh" python)}} || exit 2
TC=${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}
TC=${TC%-}
OUT=${TMPDIR:-/tmp}/djf_cycles_$$
mkdir -p "$OUT/o"
R=$ROOT
INC="-I$R/core/include -I$R/core/config -I$R/core/source -I$R/core/synth -I$R/core/libs -I$R/core/libs/Audio -I$R/core/libs/Audio/utility -I$R/core/AudioEngine"
FL="-std=gnu++20 -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -ffunction-sections -fdata-sections -ffreestanding -fno-builtin -fno-rtti -fno-exceptions -fno-threadsafe-statics -DNDEBUG"
sed -e '/#include "mtAudioEngine.h"/d' -e '/#include <mtAudioExport.h>/d' "$R/core/libs/Audio/AudioStream.cpp" > "$OUT/AudioStream_bench.cpp"
"$TC-g++" $FL -O2 $INC -c "$OUT/AudioStream_bench.cpp" -o "$OUT/o/AudioStream.o"
"$TC-g++" $FL -O2 $INC -c "$HERE/bench_djf.cpp" -o "$OUT/o/bench_djf.o"
"$TC-g++" $FL -O2 -ffp-contract=off $INC -c "$R/core/AudioEngine/DjFilter.cpp" -o "$OUT/o/DjFilter.o"      # -O2 and no fused multiply add, as core/makefile builds it (SYNTH_OPT_DJF)
"$TC-g++" -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -specs=nano.specs -nostartfiles -Wl,--gc-sections -Wl,-u,bench_setup -Wl,-u,bench_run \
  -Wl,-T,"$HERE/link.ld" "$OUT"/o/*.o -Wl,--start-group -lm -lc -lgcc -Wl,--end-group -o "$OUT/bench.elf"
for sc in ${@:-6 0 1 2 3 7}; do SC=$sc "$PY" -I "$R/synth-open/tools/idle_cycles/run_bench.py" "$OUT/bench.elf" "$TC" | head -6; done
[ -n "$KEEP_DIR" ] || rm -rf "$OUT"
