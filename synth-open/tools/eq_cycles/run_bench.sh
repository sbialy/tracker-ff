#!/bin/bash
# Cost of the per track EQ kernel (core/libs/Audio/track_eq.cpp) per 128 frame block on an emulated Cortex-M4F (NOT the device, no flash wait
# states, cost table of tools/idle_cycles/run_bench.py), firmware compiler 12.3 and the kernel's firmware flags (-O2 -ffp-contract=off).
#   [CAP=n] synth-open/tools/eq_cycles/run_bench.sh [sc ...]   sc = bands * 100 + mono channels, default 108 208 216 (CAP=3: 308 316)
# CAP builds the kernel with TRACKEQ_MAX_ACTIVE=n (default 2, the firmware value) to price a cap the firmware does not ship
# Needs a python with unicorn + capstone (synth-open/tools/pyenv.sh) and TOOLCHAIN=<12.3 prefix> or agt/12.3.rel1 in the tree.
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
HERE=$ROOT/synth-open/tools/eq_cycles
PY=${PYTHON:-${PY:-$(sh "$ROOT/synth-open/tools/pyenv.sh" python)}} || exit 2
TC=${TOOLCHAIN:-$ROOT/agt/12.3.rel1/bin/arm-none-eabi-}
TC=${TC%-}
OUT=${TMPDIR:-/tmp}/eq_cycles_$$
mkdir -p "$OUT"
FL="-std=gnu++20 -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -ffunction-sections -fdata-sections -ffreestanding -fno-rtti -fno-exceptions -DNDEBUG -DTRACK_EQ_BENCH ${CAP:+-DTRACKEQ_MAX_ACTIVE=$CAP} -I$ROOT/core/libs/Audio"
"$TC-g++" $FL -O2 -ffp-contract=off -c "$ROOT/core/libs/Audio/track_eq.cpp" -o "$OUT/track_eq.o"
"$TC-g++" $FL -O2 -c "$HERE/bench_eq.cpp" -o "$OUT/bench_eq.o"
"$TC-g++" -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -specs=nano.specs -nostartfiles -Wl,--gc-sections -Wl,-u,bench_setup -Wl,-u,bench_run \
  -Wl,-T,"$HERE/link.ld" "$OUT"/*.o -Wl,--start-group -lm -lc -lgcc -Wl,--end-group -o "$OUT/bench.elf"
DEF="108 208 216"; [ "${CAP:-2}" -ge 3 ] && DEF="108 208 216 308 316"
for sc in ${@:-$DEF}; do SC=$sc "$PY" -I "$ROOT/synth-open/tools/idle_cycles/run_bench.py" "$OUT/bench.elf" "$TC" | head -3; done
[ -n "$KEEP_DIR" ] || rm -rf "$OUT"
