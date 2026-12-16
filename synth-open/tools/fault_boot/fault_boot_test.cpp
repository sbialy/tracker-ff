// Host only, NOT firmware. See fault_boot_test.sh: the boot cause latch and the restart rule of both platforms (review 2.1 finding 8).
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>

static int g_fail = 0;
static void check(bool ok, const char* plat, const char* what)
{
    printf("%s  %s: %s\n", ok ? "ok  " : "FAIL", plat, what);
    if (!ok) g_fail++;
}

enum Outcome { kHalted = 0, kRestarted = 1 };
static std::jmp_buf g_jmp;
static bool g_irqOff, g_muteIrqOff;

// ---- the original (MK66) -------------------------------------------------------------------------------------------------------------
namespace mk66
{
namespace power_off_guard { constexpr uint32_t kRestartMarker = 0x5EB007ED; }
constexpr uint32_t kFaultMagic = 0xFA17C0DE, kWdogMagic = 0xFA17D09E, kFaultLoopMs = 60000;
uint32_t faultRecord[6];
volatile uint32_t systick_millis_count;
uint32_t lastMarker;
static void __disable_irq() { g_irqOff = true; }
static void ff_audio_fault_mute() { g_muteIrqOff = g_irqOff; }
[[noreturn]] static void resetWithMarker(uint32_t marker) { lastMarker = marker; std::longjmp(g_jmp, kRestarted); }
#include "mk66.inc"

// a reset: .bss cleared (the latch), the reset handler takes the armed word. .noinit (faultBootArm, faultRecord) stays
static void boot() { faultBootLatch = false; ffFaultBootTake(); g_irqOff = false; systick_millis_count = 0; }
static Outcome fault(uint32_t ms)
{
    systick_millis_count = ms;
    if (setjmp(g_jmp) != 0) return kRestarted;
    stopAndRecord(kFaultMagic, 0x1234, 0x5678, 0x01000000, 0x400);
    return kHalted; // stopAndRecord returned: the fault handler halts
}
static void powerCycle(uint32_t garbage) { faultBootArm = garbage; for (auto& w : faultRecord) w = garbage; boot(); }
} // namespace mk66

// ---- Tracker+ and Mini (IMX) ---------------------------------------------------------------------------------------------------------
namespace imx
{
constexpr uint32_t kFaultMagic = 0xFA17C0DE, kWdogMagic = 0xFA17D09E, kRestartMarker = 0x5EB007EDu, kFaultLoopMs = 60000;
struct FaultState { uint32_t record[6]; uint32_t restartMarker; uint32_t reported; } faultState;
uint32_t g_ms;
static uint32_t millis() { return g_ms; }
static void __disable_irq() { g_irqOff = true; }
static void __DSB() {}
static void ff_audio_fault_mute() { g_muteIrqOff = g_irqOff; }
static void faultCapture(const uint32_t*, uint32_t) {}
static void wdogRefresh() {}
[[noreturn]] static void __NVIC_SystemReset() { std::longjmp(g_jmp, kRestarted); }
// the halt loop reads WDOG1->WCR first: that read is where a halted unit sits, leave the loop there
struct WdogRegs { uint32_t WCR; };
[[noreturn]] static WdogRegs* haltLoop() { std::longjmp(g_jmp, 2); }
#define WDOG1 (haltLoop())
#define WDOG_WCR_WDE_MASK 4u
#include "imx.inc"
#undef WDOG1

static void boot() { faultBoot = false; faultBootTakenUi = false; ffFaultBootTake(); g_irqOff = false; g_ms = 0; }
static Outcome fault(uint32_t ms)
{
    g_ms = ms;
    static const uint32_t frame[8] = {};
    const int r = setjmp(g_jmp);
    if (r == kRestarted) return kRestarted;
    if (r == 2) return kHalted;
    stopAndRecord(frame, kFaultMagic, 0x1234, 0x5678, 0x01000000, 0x400);
    return kHalted; // never reached on IMX (the halt loop does not return)
}
static void powerCycle(uint32_t garbage) { faultState.restartMarker = garbage; for (auto& w : faultState.record) w = garbage; boot(); }
} // namespace imx

struct mk66_api
{
    static void powerCycle(uint32_t g) { mk66::powerCycle(g); }
    static void boot() { mk66::boot(); }
    static Outcome fault(uint32_t ms) { return mk66::fault(ms); }
};
struct imx_api
{
    static void powerCycle(uint32_t g) { imx::powerCycle(g); }
    static void boot() { imx::boot(); }
    static Outcome fault(uint32_t ms) { return imx::fault(ms); }
};

template <class P> static void rows(const char* n, bool mini)
{
    // R1: a fault restarts once, a second fault within 60 s of that boot halts
    P::powerCycle(0);
    check(P::fault(5000) == kRestarted, n, "R1 first fault after a cold boot restarts");
    P::boot();
    check(P::fault(5000) == kHalted, n, "R1 second fault within 60 s of the fault restart's boot halts");
    // R2 (finding 8): a fault restart, a clean minute, a warm reset (console reboot, firmware hand-over, restart mode), then a fault within
    // 60 s of that boot: it restarts once, the old rule (a valid record and uptime < 60 s) halted it silently
    P::powerCycle(0);
    check(P::fault(3000) == kRestarted, n, "R2 fault restart");
    P::boot(); // the fault restart's boot, runs fine
    P::boot(); // a warm reset, no fault
    check(P::fault(5000) == kRestarted, n, "R2 fault within 60 s after a later warm reset restarts (finding 8)");
    // R3: a fault later than 60 s into the fault restart's boot restarts again
    P::powerCycle(0);
    check(P::fault(1000) == kRestarted, n, "R3 fault restart");
    P::boot();
    check(P::fault(61000) == kRestarted, n, "R3 a fault after 60 s of the fault restart's boot restarts");
    // R4: a fault before the reset handler took the latch (the armed word still set) counts as the fault restart's boot: halt
    P::powerCycle(0);
    check(P::fault(2000) == kRestarted, n, "R4 fault restart");
    check(P::fault(0) == kHalted, n, "R4 a fault before the latch was taken halts (no restart loop)");
    // R5: power up with RAM garbage: no latch, the first fault restarts
    P::powerCycle(0xA5A5A5A5u);
    check(P::fault(4000) == kRestarted, n, "R5 power up with garbage RAM: the first fault restarts");
    // R6: interrupts are off before the mute and the record (a stray interrupt enters at its own priority)
    P::powerCycle(0);
    g_muteIrqOff = false;
    P::fault(4000);
    check(g_muteIrqOff, n, "R6 interrupts off before the mute and the record");
    (void)mini;
}

int main()
{
    rows<mk66_api>("mk66", false);
    rows<imx_api>("imx", true);
    // the Mini's forced start: ffFaultRestartTake answers true once on the fault restart's boot, false on every other boot
    imx::powerCycle(0);
    imx::fault(3000);
    imx::boot();
    const bool first = imx::ffFaultRestartTake(), second = imx::ffFaultRestartTake();
    check(first && !second, "imx", "M1 the fault restart's boot is a forced start, once");
    imx::boot();
    check(!imx::ffFaultRestartTake(), "imx", "M2 a later warm reset is not a forced start");
    printf("%s\n", g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
