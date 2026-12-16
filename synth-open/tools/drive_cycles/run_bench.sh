#!/bin/bash
# Cost of the overdrive stage per 128 sample block on an emulated Cortex-M4F (NOT the device, no flash wait states, cost table of
# tools/idle_cycles/run_bench.py), firmware compiler 12.3, -O2 (what AUDIO_CORE_RAM code gets on the MK66).
#   synth-open/tools/drive_cycles/run_bench.sh [sc ...]   sc = mode * 100 + voices (0 Clip, 1 Sin, 2 Fold, 3 Wrap), default 101 201 301 001 108 208 308 008
# Needs a python with unicorn + capstone (synth-open/tools/pyenv.sh) and TOOLCHAIN=<12.3 prefix or agt/12.3.rel1 in the tree.
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
HERE=$ROOT/synth-open/tools/drive_cycles
PY=${PYTHON:-${PY:-$(sh "$ROOT/synth-open/tools/pyenv.sh" python)}} || exit 2
TC=${TOOLCHAIN:-$ROOT/agt/12.3.rel1/bin/arm-none-eabi-}
TC=${TC%-}
OUT=${TMPDIR:-/tmp}/drive_cycles_$$
mkdir -p "$OUT"
FL="-std=gnu++20 -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -ffunction-sections -fdata-sections -ffreestanding -fno-rtti -fno-exceptions -DNDEBUG -I$ROOT/core/libs/Audio"
"$TC-g++" $FL -O2 -c "$HERE/bench_drive.cpp" -o "$OUT/bench_drive.o"
"$TC-g++" -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -specs=nano.specs -nostartfiles -Wl,--gc-sections -Wl,-u,bench_setup -Wl,-u,bench_run \
  -Wl,-T,"$HERE/link.ld" "$OUT"/*.o -Wl,--start-group -lm -lc -lgcc -Wl,--end-group -o "$OUT/bench.elf"
for sc in ${@:-1 101 201 301 8 108 208 308}; do echo "sc $sc"; SC=$sc "$PY" -I "$ROOT/synth-open/tools/idle_cycles/run_bench.py" "$OUT/bench.elf" "$TC" | head -3; done
[ -n "$KEEP_DIR" ] || rm -rf "$OUT"
