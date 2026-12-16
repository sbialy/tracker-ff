#!/bin/sh
# Review 2.1 finding 8: the "second fault within 60 s halts" rule must only hold on the boot a fault restart began, not on the first minute
# after any later warm reset (console reboot, firmware hand-over, restart mode). The real ffFaultBootTake and stopAndRecord of the original
# (platforms/mk66/source/PlatformImpl.cpp) and of Tracker+ / Mini (platforms/imx/source/FaultRestart.cpp, with ffFaultRestartTake) are cut
# out of the sources and run against stand-ins: the reset (a longjmp out of the restart), the halt loop (a longjmp out of the watchdog
# register read), the uptime, PRIMASK. fault_boot_test.cpp plays the boot sequences on both.
#   synth-open/tools/fault_boot/fault_boot_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/faultboot.XXXXXX"); trap 'rm -rf "$T"' EXIT
M="$ROOT/platforms/mk66/source/PlatformImpl.cpp"
I="$ROOT/platforms/imx/source/FaultRestart.cpp"
# the section attribute and the C linkage go (both platforms' copies sit in one host program, each in its own namespace)
noattr() { sed -e 's/__attribute__((section("[^"]*")))//' -e 's/^extern "C" //'; }
# MK66: from the boot cause block to the end of stopAndRecord
awk '/^constexpr uint32_t kFaultBootArm/{on=1} on{print} on&&/^static void stopAndRecord/{fn=1} fn&&/^}/{exit}' "$M" | noattr > "$T/mk66.inc"
grep -q 'ffFaultBootTake' "$T/mk66.inc" && grep -q 'stopAndRecord' "$T/mk66.inc" || { echo "fault_boot_test: MK66 functions not found"; echo FAIL; exit 1; }
# IMX: the boot cause block to the end of stopAndRecord, and ffFaultRestartTake
awk '/^\/\/ The boot cause \(review 2.1 finding 8\)/{on=1} on{print} on&&/^static void stopAndRecord/{fn=1} fn&&/^}/{exit}' "$I" | noattr > "$T/imx.inc"
awk '/^extern "C" bool ffFaultRestartTake\(\)/{on=1} on{print} on&&/^}/{exit}' "$I" | noattr >> "$T/imx.inc"
grep -q 'ffFaultBootTake' "$T/imx.inc" && grep -q 'ffFaultRestartTake' "$T/imx.inc" || { echo "fault_boot_test: IMX functions not found"; echo FAIL; exit 1; }
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$(dirname "$0")/fault_boot_test.cpp" -o "$T/run"
"$T/run"
