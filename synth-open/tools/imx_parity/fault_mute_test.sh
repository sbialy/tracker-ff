#!/bin/sh
# Review 2.1 R2-22: the fault mute of Tracker+ and Mini (ff_audio_fault_mute, platforms/imx/3rdparty/Audio/output_i2s.cpp) waits for the
# zeroed ring on the cycle counter, which only runs from timeControl.init on. A fault before that must not spin there for good (no
# watchdog is armed yet). The real function is cut out and run against a stopped counter and a running one, under a 20 s alarm.
#   synth-open/tools/imx_parity/fault_mute_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/fmute.XXXXXX"); trap 'rm -rf "$T"' EXIT
F="$ROOT/platforms/imx/3rdparty/Audio/output_i2s.cpp"
awk '/^extern "C" void ff_audio_fault_mute\(void\)/{on=1} on{print} on&&/^}/{exit}' "$F" | sed -e 's/^extern "C" //' > "$T/mute.inc"
grep -q 'CYCCNT' "$T/mute.inc" || { echo "fault_mute_test: ff_audio_fault_mute not found"; echo FAIL; exit 1; }
cat > "$T/run.cpp" <<'CPP'
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <unistd.h>
constexpr uint32_t kAudioBlockSamples = 128;
static uint32_t i2s_tx_buffer[kAudioBlockSamples * 2];
static volatile uint32_t g_step = 0, g_cyc = 0, g_reads = 0; // volatile: a spin on them is a real endless loop, not one the compiler may drop
struct Cyc { operator uint32_t() const { g_reads = g_reads + 1; g_cyc = g_cyc + g_step; return g_cyc; } };
struct DwtRegs { Cyc CYCCNT; } g_dwt;
#define DWT (&g_dwt)
static void __DSB() {}
static int g_stops = 0;
static int SAI1_TX_Handle, SAI1_;
#define SAI1 (&SAI1_)
static void EDMA_StopTransfer(int*) { g_stops++; }
static void SAI_TxEnable(int*, bool on) { if (!on) g_stops++; }
#include "mute.inc"
static void onAlarm(int) { static const char m[] = "FAIL  M1 the fault mute spins for good with the cycle counter stopped\nFAIL\n"; write(1, m, sizeof m - 1); _exit(1); }
int main()
{
    int fail = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s (counter reads %u)\n", ok ? "ok  " : "FAIL", what, g_reads); fail += !ok; };
    for (auto& w : i2s_tx_buffer) w = 0x7FFF7FFF;
    signal(SIGALRM, onAlarm);
    alarm(20);
    g_step = 0; // before timeControl.init: the counter does not move
    ff_audio_fault_mute();
    check(g_stops == 2, "M1 the fault mute ends with the cycle counter stopped, DMA and SAI stopped");
    bool zero = true;
    for (auto w : i2s_tx_buffer) zero = zero && w == 0;
    check(zero, "M2 the ring is zeroed");
    g_stops = 0; g_reads = 0; g_cyc = 0;
    g_step = 4; // a running counter, 4 cycles per read: 6,000,000 cycles end the wait (1.5 M reads), before the spin cap
    ff_audio_fault_mute();
    check(g_stops == 2 && g_cyc >= 6000000u && g_reads < 3000000u, "M3 with the counter running the 10 ms wait ends on the counter");
    alarm(0);
    printf("%s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}
CPP
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$T/run.cpp" -o "$T/run"
"$T/run"
