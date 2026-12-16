// Link stubs for what the MK66 platform and the Teensy runtime provide on the device. NOT firmware.
#include "eve_model.h"
#include "Profiler.h"
#include "host_platform.h"
#include "plug_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>

// ---- interrupts and mute (platforms/mk66/source/hardware.cpp, interruptsControl.cpp)
// The mask nests as on the device (interruptsControl.cpp counts). An interrupt the simulator held at a preempt point while the mask was on
// fires when the last unmask comes, as the NVIC fires a pending interrupt (ui_shot_main.cpp, isr_share_sim.sh)
int g_uishotAudioMask = 0;
void (*g_uishotUnmaskHook)() = nullptr;
void enableAudioInterrupt()
{
    if (g_uishotAudioMask > 0) g_uishotAudioMask--;
    if (g_uishotAudioMask == 0 && g_uishotUnmaskHook) g_uishotUnmaskHook();
}
void disableAudioInterrupt() { g_uishotAudioMask++; }
static uint8_t s_muted = 0;
void muteAudioOutByKey() { s_muted = 1; }
void unmuteAudioOutByKey() { s_muted = 0; }
uint8_t isAudioOutMuted() { return s_muted; }

// ---- the main loop watchdog (platforms/mk66/source/PlatformImpl.cpp, platforms/imx/source/FaultRestart.cpp): the host counts the kicks, the
// "wdogkicks" command prints them (a sim row proves the long card loops kick)
extern "C" void ffWdogKick();
static unsigned s_wdogKicks = 0;
extern "C" void ffWdogKick() { s_wdogKicks++; }
extern "C" unsigned uishotWdogKicks() { return s_wdogKicks; }

// ---- Teensy core
extern "C" volatile uint32_t systick_millis_count;
volatile uint32_t systick_millis_count = 0;
// output_i2s.cpp on the device: the audio block counters plug_synth.cpp logs per install (no audio interrupt on the host)
extern "C" volatile uint32_t ff_audio_late;
extern "C" volatile uint32_t ff_audio_gap_max;
volatile uint32_t ff_audio_late = 0;
volatile uint32_t ff_audio_gap_max = 0;

// ---- platform_math.cpp (CMSIS arm_sin_q15)
int16_t sin_q15(int16_t value) { return int16_t(lrintf(sinf(float(uint16_t(value)) * 6.2831853f / 32768.0f) * 32767.0f)); }

// ---- FatFs f_stat, used by core/synth/FileSystemAdapter.cpp on a path relative to the card root
extern "C" unsigned f_stat(const char* path, void*)
{
    HostFaultSuspend keep;   // the device's FatFs f_stat does not allocate
    struct stat st;
    std::string p = path ? path : "";
    for (char& c : p) if (c == '\\') c = '/';   // FatFs takes '\\' as a separator too (IsSeparator), the firmware's paths use it (bank copy)
    while (!p.empty() && p[0] == '/') p.erase(0, 1);
    extern std::string g_sdRootForStat;
    return stat((g_sdRootForStat + "/" + p).c_str(), &st) == 0 ? 0u : 4u;
}

// ---- Profiler.cpp (stack watermark and CPU meter of the device)
Profiler* Profiler::instance = nullptr;
void hostHeapProfilerInit();   // host_heapmodel.cpp: the heap shape Profiler::init leaves on the unit (IMX heap model only)
void Profiler::init() { hostHeapProfilerInit(); }
long hostHeapFreeBytes();   // host_heapmodel.cpp: free bytes of the device heap model, -1 when it is off
size_t Profiler::freeRamBytes() { const long f = hostHeapFreeBytes(); return f >= 0 ? size_t(f) : 40000; }
size_t Profiler::maxStackBytes() { return 3000; }
// The host has no audio interrupt. The development console's cpu command (CONSOLE=1) gets fixed numbers, UISHOT_FAKE_CPU=avg,max (us) changes them
// (that is how the runner's threshold check is exercised without a device)
// UISHOT_FAKE_CPU_BUILD="ID=avg,max ID=avg,max" picks the numbers by the build id the simulated unit reports (after a simulated firmware update
// it is the new image's), that is how ab_e2e.py gives the two flavours of an A/B run different CPU. UISHOT_FAKE_CPU_JITTER=N adds 0..N us to
// both (a fixed pseudo random sequence), so the repeats of a sweep have a spread.
void Profiler::getAudioProcessingUsageUs(AudioProcessorUsage& u, bool)
{
    int avg = 300, max = 900;
    if (const char* e = getenv("UISHOT_FAKE_CPU")) sscanf(e, "%d,%d", &avg, &max);
    if (const char* e = getenv("UISHOT_FAKE_CPU_BUILD"))
    {
        const std::string id = std::string(hostp::simBuildId()) + "=";
        const std::string list = std::string(" ") + e;
        const size_t at = list.find(" " + id);
        if (at != std::string::npos) sscanf(list.c_str() + at + 1 + id.size(), "%d,%d", &avg, &max);
    }
    if (const char* j = getenv("UISHOT_FAKE_CPU_JITTER"))
    {
        static uint32_t s_rng = 12345u;
        s_rng = s_rng * 1664525u + 1013904223u;
        const int span = atoi(j);
        if (span > 0)
        {
            avg += int((s_rng >> 16) % uint32_t(span + 1));
            max += int((s_rng >> 8) % uint32_t(span + 1));
        }
    }
    u = AudioProcessorUsage{avg / 3, max, max * 2 / 3, avg, avg - 40};
}
void Profiler::getAudioProcessingUsagePercent(AudioProcessorUsage& u, bool) { u = AudioProcessorUsage{}; }
void Profiler::startMeasuringAudio() {}
void Profiler::stopMeasuringAudio() {}
void Profiler::resetMeasuringAudio() {}

// ---- plug_nvm.cpp: the FlexNVM flash controller. The host has no flash, nothing is installed, plug_synth sees an empty bank
// (BRIDGE=1: host_nvm.cpp models the bank on the bridge's window instead)
#ifndef UISHOT_BRIDGE
namespace plug
{
uint32_t nvmCommands() { return 0; }
uint64_t nvmCommandCycles() { return 0; }
bool nvmErase(uint32_t) { return false; }
bool nvmProgram(uint32_t, const uint8_t*) { return false; }
const NvmStats& nvmStats() { static NvmStats s{}; return s; }
void nvmStatsReset() {}
void nvmLegacy(bool) {}
}   // namespace plug
#endif

// ---- plug::syncCode on the plus and mini sims without BRIDGE=1: plug_host.cpp defines it for the MK66 only (the IMX loader's cache step
// is plug_imx.cpp's imx::syncCode), the open stack's plug_synth.cpp start() still calls it. The host has no code cache, and with the empty
// bank above start() never runs. BRIDGE=1 builds take start() from host_synthcheck.cpp and keep their link as it was
#if defined(PLATFORM_IMX) && !defined(UISHOT_BRIDGE)
namespace plug
{
void syncCode() {}
}   // namespace plug
#endif

#if defined(FEATURE_EXT_HOOKS) && !defined(ENABLE_DEV_CONSOLE)
// EXTHOOKS=1: LOGE is compiled in (core/source/log.h) and goes to a loaded module, as platforms/mk66/source/util.cpp does
#include <stdarg.h>
#include "ext_abi.h"
extern "C" ext_hooks_t ext_hooks;
void _debuglog(const char* msg)
{
    if (ext_hooks.log) ext_hooks.log(msg);
}
void _debuglogf(const char* format, ...)
{
    if (!ext_hooks.logv) return;
    va_list args;
    va_start(args, format);
    ext_hooks.logv(format, args);
    va_end(args);
}
#endif
