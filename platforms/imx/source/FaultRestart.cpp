// Fault handler record and restart of Tracker+ and Mini, the same rule as the original (platforms/mk66/source/PlatformImpl.cpp ffFaultRestart):
// a fault of the release firmware (a trap, a bus fault, a stray interrupt, a failed new) used to loop in the exception handler with the SAI DMA
// replaying the last two blocks, a buzz until the power cycle. Now: mute the output, keep the fault, restart once. A fault within kFaultLoopMs
// of a boot that a fault restart began stays halted and silent, so a bad project cannot loop.
// The record sits in .noinit SRAM_ITC (not cleared by the start-up code, 28 B, no .data): pc, lr, xpsr, CFSR with a magic and a check word, the
// layout of the original's record. The restart marker is a word of its own: the Mini starts on the battery screen and powers off unless the
// start was forced (core/source/Tracker.cpp startDisplay), a fault restart has to count as a forced start (readForceStartUp takes the marker).
#include <stdint.h>

#include "CrashReport.h"
#include "MIMXRT1051.h"
#include "PlatformImpl.h"
#include "core_cm7.h"

extern "C" void ff_audio_fault_mute(void); // 3rdparty/Audio/output_i2s.cpp
extern "C" void crashContextCapture(char* project, int32_t* engine); // CrashContext.cpp: the open project name and the engine of each part
extern "C" void _vStackTop(void);
uint32_t millis();                          // TimeControl.cpp

namespace
{
constexpr uint32_t kFaultMagic = 0xFA17C0DE;
constexpr uint32_t kRestartMarker = 0x5EB007EDu;
constexpr uint32_t kFaultLoopMs = 60000;

// What the crash report (CrashReport.h) adds to the record above, kept in RAM the same way as the original's, written by the fault handler,
// read back at the next boot after the card is mounted. Nothing here touches the card. extraPc ties it to the record (a record of an older
// image or a torn write has another pc), reportedCheck marks the record as written to the card: set by ackFaultRecord, cleared by every new fault.
struct FaultExtra
{
    uint32_t magic, extraPc;
    uint32_t hfsr, mmfar, bfar, r0, r1, r2, r3, r12, frame, uptimeMs;
    uint32_t stack[crashreport::kStackWords];
    char project[crashreport::kProjectLen];
    int32_t engine[crashreport::kParts];
};
constexpr uint32_t kExtraMagic = 0xFA17E0C5;

struct FaultState
{
    uint32_t record[6]; // magic, pc, lr, xpsr, cfsr, check
    uint32_t restartMarker;
    uint32_t reported;
    FaultExtra extra;
};
} // namespace

__attribute__((section(".noinit.$SRAM_ITC"), used)) static FaultState faultState;

// the cause of a record is its magic (the record stays 24 B): kFaultMagic = a fault, kWdogMagic = the watchdog below (the original's numbers)
constexpr uint32_t kWdogMagic = 0xFA17D09E;

// pc: the stacked pc of the record. Runs inside the fault handler: plain loads and stores, no allocation, no card
static void faultCapture(const uint32_t* frame, uint32_t pc)
{
    FaultExtra& e = faultState.extra;
    faultState.reported = 0;
    e.magic = 0;
    e.hfsr = *(volatile uint32_t*)0xE000ED2C;
    e.mmfar = *(volatile uint32_t*)0xE000ED34;
    e.bfar = *(volatile uint32_t*)0xE000ED38;
    e.r0 = frame[0];
    e.r1 = frame[1];
    e.r2 = frame[2];
    e.r3 = frame[3];
    e.r12 = frame[4];
    e.frame = uint32_t(frame);
    e.uptimeMs = millis();
    const uint32_t* top = (const uint32_t*)&_vStackTop;
    for (int i = 0; i < crashreport::kStackWords; i++)
    {
        const uint32_t* w = frame + 8 + i;
        e.stack[i] = (uint32_t(frame) >= 0x20000000u && w < top) ? *w : 0;
    }
    crashContextCapture(e.project, e.engine);
    e.extraPc = pc;
    e.magic = kExtraMagic;
}

static void wdogRefresh()
{
    WDOG1->WSR = 0x5555;
    WDOG1->WSR = 0xAAAA;
}

// The boot cause (review 2.1 finding 8). The record stays after its report, so "a valid record and uptime under 60 s" also halted the first
// fault after any later warm reset (console reboot, firmware hand-over, the reset key combo). restartMarker is the armed word: stopAndRecord
// writes it right before its restart, and ResetISR (startup_mimxrt1051.cpp, right after the .bss clear) moves it into faultBoot and clears
// it, so only the boot a fault restart began carries the latch. A stop before ResetISR took it still sees the armed marker.
static bool faultBoot;        // .bss: false on every boot until ffFaultBootTake
static bool faultBootTakenUi; // ffFaultRestartTake answered this boot

extern "C" void ffFaultBootTake(void)
{
    faultBoot = faultState.restartMarker == kRestartMarker;
    faultState.restartMarker = 0;
}

// Keep the record and restart once. A second stop within kFaultLoopMs of a boot that a fault restart began stays halted and silent: the halt
// loop keeps kicking the watchdog (armed or not), so the halted unit is not reset by it every 10 s.
static void stopAndRecord(const uint32_t* frame, uint32_t magic, uint32_t pc, uint32_t lr, uint32_t xpsr, uint32_t cfsr)
{
    __disable_irq();
    faultCapture(frame, pc);
    ff_audio_fault_mute();
    uint32_t* r = faultState.record;
    const bool again = (faultBoot || faultState.restartMarker == kRestartMarker) && millis() < kFaultLoopMs;
    r[1] = pc;
    r[2] = lr;
    r[3] = xpsr;
    r[4] = cfsr;
    r[0] = magic;
    r[5] = ~(r[1] ^ magic);
    if (!again)
    {
        faultState.restartMarker = kRestartMarker;
        __DSB();
        __NVIC_SystemReset();
    }
    for (;;)
    {
        if (WDOG1->WCR & WDOG_WCR_WDE_MASK)
        {
            wdogRefresh();
        }
        __asm volatile("nop");
    }
}

// The frame is what the exception stacked: r0-r3, r12, lr, pc, xpsr. Called from the trampolines of the start-up file with r0 = the frame
// (the stack pointer the faulting code used), never returns.
extern "C" __attribute__((used)) void ffImxFault(const uint32_t* frame)
{
    stopAndRecord(frame, kFaultMagic, frame[6], frame[5], frame[7], *(volatile uint32_t*)0xE000ED28);
}

// Watchdog (WDOG1, the 16 bit one the start-up code switches off at every reset). The main loop kicks it once per pass (ffWdogKick from
// main()), kWdogLoopMs without a kick is a stop: the interrupt comes kWdogWarnHalfSec x 0.5 s before the counter runs out, at the highest
// priority, so it still comes when the audio interrupt or a driver never returns. It records the interrupted pc (the hang, not the
// handler) with kWdogMagic and restarts like a fault does (same record, same 60 s rule). Should that interrupt never run, the counter
// resets the unit 0.5 s later. The counter cannot be stopped once armed, so every wait that can last longer kicks it (PowerControl).
constexpr uint32_t kWdogLoopMs = 10000;
constexpr uint32_t kWdogHalfSecs = kWdogLoopMs / 500; // WT counts 0.5 s from 0: (WT + 1) x 0.5 s
constexpr uint32_t kWdogWarnHalfSec = 1;
static_assert(kWdogHalfSecs >= 2 && kWdogHalfSecs <= 256, "WT is 8 bit");

// worst gap between two kicks since the start, ms (a console peek of the symbol reads it), the measure kWdogLoopMs is set from. Updated here
// in the main loop only. The stamp is ms | 1, a pass in the same millisecond on an even ms sees -1 and is dropped.
extern "C" volatile uint32_t ffWdogMaxGapMs;
volatile uint32_t ffWdogMaxGapMs = 0;
static volatile uint32_t wdogLastMs; // ms of the last kick | 1, 0 = not armed

extern "C" void ffWdogKick()
{
    if (wdogLastMs == 0)
    {
        return;
    }
    const uint32_t now = millis();
    const int32_t gap = int32_t(now - wdogLastMs);
    if (gap > 0 && uint32_t(gap) > ffWdogMaxGapMs)
    {
        ffWdogMaxGapMs = uint32_t(gap);
    }
    wdogLastMs = now | 1u;
    wdogRefresh();
}

// Arm it: once, from main() right before the main loop (a fault before it stays a plain fault stop)
extern "C" void ffWdogStart()
{
    NVIC_SetPriority(WDOG1_IRQn, 0);
    NVIC_EnableIRQ(WDOG1_IRQn);
    WDOG1->WMCR = 0; // no power-down counter (it would reset the unit 16 s after the start, kicked or not)
    WDOG1->WICR = WDOG_WICR_WIE_MASK | WDOG_WICR_WTIS_MASK | WDOG_WICR_WICT(kWdogWarnHalfSec);
    WDOG1->WCR = WDOG_WCR_WT(kWdogHalfSecs - 1) | WDOG_WCR_WDBG_MASK | WDOG_WCR_WDZST_MASK | WDOG_WCR_SRS_MASK | WDOG_WCR_WDA_MASK |
                 WDOG_WCR_WDE_MASK;
    wdogRefresh();
    wdogLastMs = millis() | 1u;
}

// Vector 108, naked: the stacked frame to the C part (the same pick of msp or psp as the fault trampolines)
extern "C" __attribute__((used)) void ffImxWdogTrip(const uint32_t* frame)
{
    WDOG1->WICR = uint16_t(WDOG1->WICR | WDOG_WICR_WTIS_MASK); // the interrupt flag (write 1 to clear)
    stopAndRecord(frame, kWdogMagic, frame[6], frame[5], frame[7], 0);
}

// The audio interrupt stuck check (the original's 500 ms, 3c2bbaa8): the audio interrupt stamps ff_audio_isr_ms on entry and clears it on exit, a block
// takes 3 ms at most. SysTick (priority 0, above the audio interrupt at 3) calls this when the stamp is older than kWdogAudioMs, with the frame
// it interrupted, so the record holds the pc the audio interrupt hangs in. Restarts like a fault does (same record, same 60 s rule).
extern "C" __attribute__((used)) void ffImxAudioStuck(const uint32_t* frame)
{
    stopAndRecord(frame, kWdogMagic, frame[6], frame[5], frame[7], 0);
}

extern "C" __attribute__((naked)) void WDOG1_IRQHandler(void)
{
    __asm volatile("tst lr, #4\n\t"
                   "ite eq\n\t"
                   "mrseq r0, msp\n\t"
                   "mrsne r0, psp\n\t"
                   "b ffImxWdogTrip\n\t");
}

// The first boot after a fault restart (once): the Mini counts it as a forced start. Answers once per boot, and a later start never
// re-enters it (ffFaultBootTake cleared the marker at this boot's reset).
extern "C" bool ffFaultRestartTake()
{
    const bool pending = faultBoot && !faultBootTakenUi;
    faultBootTakenUi = true;
    return pending;
}

bool PlatformImpl::takeFaultRecord(crashreport::Record& r)
{
    const uint32_t* rec = faultState.record;
    // any cause of the 0xFA17.... family with its check word (kFaultMagic, the watchdog's magic, a later one): the number prints as it is
    if ((rec[0] >> 16) != 0xFA17 || rec[5] != ~(rec[1] ^ rec[0]) || faultState.reported == (rec[5] ^ 0xA5A5A5A5u))
    {
        return false;
    }
    const FaultExtra& e = faultState.extra;
    r.cause = rec[0];
    r.pc = rec[1];
    r.lr = rec[2];
    r.xpsr = rec[3];
    r.cfsr = rec[4];
    r.haveExtra = e.magic == kExtraMagic && e.extraPc == rec[1];
    if (r.haveExtra)
    {
        r.hfsr = e.hfsr;
        r.mmfar = e.mmfar;
        r.bfar = e.bfar;
        r.r0 = e.r0;
        r.r1 = e.r1;
        r.r2 = e.r2;
        r.r3 = e.r3;
        r.r12 = e.r12;
        r.frame = e.frame;
        r.uptimeMs = e.uptimeMs;
        for (int i = 0; i < crashreport::kStackWords; i++)
        {
            r.stack[i] = e.stack[i];
        }
        for (int i = 0; i < crashreport::kProjectLen; i++)
        {
            r.project[i] = e.project[i];
        }
        r.project[crashreport::kProjectLen - 1] = 0;
        for (int i = 0; i < crashreport::kParts; i++)
        {
            r.engine[i] = e.engine[i];
        }
    }
    return true;
}

void PlatformImpl::ackFaultRecord()
{
    // the record stays (the restart rule reads it), only the report is done
    faultState.reported = faultState.record[5] ^ 0xA5A5A5A5u;
}
