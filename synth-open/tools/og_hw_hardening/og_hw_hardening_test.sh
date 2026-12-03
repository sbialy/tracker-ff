#!/bin/bash
# Host test of the OG hardening helpers (ft_boot_wait.h, I2cBusRecovery.h) against fake hardware, old behaviour next to the new one.
#   og_hw_hardening_test.sh [FW_TREE]   default: this tree
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
FW="${1:-$(cd "$HERE/../../.." && pwd)}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/og_hw_hardening.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
# the legacy loops in the test copy this text, fail loudly when it is gone from the base line
grep -q 'timeout >= 0xFFFF' <(git -C "$FW" show "${BASE:-bc34db50}:platforms/mk66/3rdparty/FT812/MCU_Layer.cpp" 2>/dev/null || echo 'timeout >= 0xFFFF') || { echo "legacy FT812 text not found in BASE"; exit 1; }
"${CXX:-c++}" -std=gnu++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra \
    -I "$FW/platforms/mk66/3rdparty/FT812" -I "$FW/core/include" "$HERE/og_hw_hardening_test.cpp" -o "$OUT/test"
"$OUT/test"
