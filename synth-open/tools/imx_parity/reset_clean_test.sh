#!/bin/sh
# Review 2.1 R2-16: the clean reset of Tracker+ and Mini (PlatformImpl::resetMCU: the reset key combo, the console reboot, a firmware
# hand-over) drops the insert and module start markers (ffCleanShutdown) before it resets, as the original's resetMCU does. Without it a
# reset within 3 s of an insert or module start leaves the marker and the next boot is a safe one. The real resetMCU of
# platforms/imx/source/PlatformImpl.cpp is cut out and run against stand-ins that log the order of the calls.
#   synth-open/tools/imx_parity/reset_clean_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/rstclean.XXXXXX"); trap 'rm -rf "$T"' EXIT
F="$ROOT/platforms/imx/source/PlatformImpl.cpp"
awk '/^void PlatformImpl::resetMCU\(\)/{on=1} on{print} on&&/^}/{exit}' "$F" > "$T/reset.inc"
grep -q '__NVIC_SystemReset' "$T/reset.inc" || { echo "reset_clean_test: PlatformImpl::resetMCU not found"; echo FAIL; exit 1; }
# runBootloader (the firmware hand-over) must end in resetMCU, not in a reset of its own
awk '/^void PlatformImpl::runBootloader\(/{on=1} on{print} on&&/^}/{exit}' "$F" > "$T/boot.inc"
grep -q 'resetMCU();' "$T/boot.inc" && echo "ok    C3 the firmware hand-over resets through resetMCU" || { echo "FAIL  C3 runBootloader does not end in resetMCU"; echo FAIL; exit 1; }
cat > "$T/run.cpp" <<'CPP'
#include <csetjmp>
#include <cstdio>
#include <string>
static std::string g_log;
static std::jmp_buf g_jmp;
static void ffCleanShutdown() { g_log += "clean "; }
struct Display { void setPowerState(bool on) { g_log += on ? "panel-on " : "panel-off "; } } g_display;
[[noreturn]] static void __NVIC_SystemReset() { g_log += "reset "; std::longjmp(g_jmp, 1); }
struct PlatformImpl
{
    Display* getDisplayDriver() { return &g_display; }
    void resetMCU();
};
#include "reset.inc"
int main()
{
    int fail = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s: %s\n", ok ? "ok  " : "FAIL", what, g_log.c_str()); fail += !ok; };
    PlatformImpl p;
    if (setjmp(g_jmp) == 0) p.resetMCU();
    check(g_log.find("clean ") != std::string::npos && g_log.find("clean ") < g_log.find("reset "), "C1 the clean reset drops the start markers before it resets");
    check(g_log.find("clean ") == g_log.rfind("clean "), "C2 once");
    printf("%s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}
CPP
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$T/run.cpp" -o "$T/run"
"$T/run"
