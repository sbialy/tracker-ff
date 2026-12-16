#include "PlatformImpl.h"
#ifdef FEATURE_USB_MSC
#include "msc_drive.h"
#endif
#include "PowerOffGuard.h"
#include "CrashReport.h"
#include "EEPROM.h"
#include "PowerControl.h"
#include "config.h"
#include "core_pins.h"
#include "pinout.h"
#include "polyassert.h"
#include "sdram.h"
#include "devhooks.h" // FEATURE_EXT_HOOKS: ext_power_down (ext_hooks.h)
extern "C" void ffCleanShutdown(void); // Tracker.cpp: a clean reboot drops the insert start marker (ff_hooks.h is not on this build's include path)
#ifdef FEATURE_USB_AUDIO
#include "usb_audio_ff.h"
#endif

#ifdef DEBUG
#define DEBUG_TEXT " debug"
#else
#define DEBUG_TEXT
#endif

PlatformImpl::SystemInfo PlatformImpl::systemInfo = { BUILD_ID DEBUG_TEXT };

extern void disableHardware();

// restart mode (RestartMode.h, set by the core through setRestartOnPowerOff): read by setPowerMode(false) and the guard
static volatile bool restartOnPowerOff;

void PlatformImpl::init()
{
#ifdef FEATURE_USB_MSC
    ff::mscdrive::init(); // the USB drive answers the computer from the start ("medium not present"), when it was enumerated
#endif
}

void PlatformImpl::update()
{
    if (!getPowerMode())
    {
        return;
    }
    // if (!sequencer.isRenderMode()) // todo: warunek zaimplementowac ; czy potrzebne to?
    //    {
    fileSystem.update();
    //    }
#ifdef FEATURE_USB_MSC
    ff::mscdrive::update(); // Drive mode: the block I/O of the USB drive
#endif
}

void PlatformImpl::setPowerMode(bool mode)
{
#ifndef TRACKER_MINI
    if (mode == true)
    {
        Snooze.wakeUp();
        resetMCURaw();
    }
    else
    {
        // restart mode (RestartMode.h): the same teardown, then the reset of a power-on (start state 1, as resetMCU) instead of
        // the sleep. The next start reads 1 and comes up without a button press, exactly as after a wake from the sleep.
        const bool restart = restartOnPowerOff;

        saveStartState(restart ? 1 : 0);

        noInterrupts();

#ifdef FEATURE_EXT_HOOKS
        // disableHardware unpowers the SDRAM, where a loaded extension module keeps its SysTick and fault handlers, and turns the
        // interrupts on again (detachInterrupt): the image's own handlers first, or the next SysTick locks the core up
        ext_power_down();
#endif

        disableHardware();

        // disableHardware turned the interrupts on again (detachInterrupt) with the SDRAM unpowered. Off from here for good, the same
        // state as the off start (checkPowerState): the sleep below polls the power button and its wake (Snooze.wakeUp, resetMCU) polls
        // registers only. Every handler left (SysTick, MIDI, card, display) would run on the slow BLPI clock with the SDRAM gone.
        noInterrupts();

        setPowerOffGuard(false); // the sleep below polls the power button

        if (restart)
        {
            __asm volatile("dsb");
            (*(volatile uint32_t*)0xE000ED0C) = (uint32_t)((0x5FAUL << 16) | 0x04U);
            __asm volatile("dsb");
            for (;;)
            {
                __asm volatile("nop");
            }
        }

        Snooze.sleep();
    }
#else
    if (mode == false)
    {
        disableHardware();
        noInterrupts();

        while (digitalRead(TrackerPinout::kPowerButton) == HIGH)
            ;

        delay(1000);

        pinMode(TrackerPinout::kPowerReset, OUTPUT);
        digitalWrite(TrackerPinout::kPowerReset, HIGH);

        while (1)
        {
            __asm("nop");
        }
    }
#endif
}

// Power-off stall guard (PowerOffGuard.h): a deadline checked from SysTick and from the fault handler, no hardware watchdog (the K66
// WDOG cannot be refreshed or stopped once armed on this unit, it reset the unit after it had gone off). When it runs out the MCU
// resets into the off state through powerOffMarker, without writing the start state 1 that resetMCU (a power-on) writes.
static power_off_guard::Guard powerOffGuard;
extern "C" volatile uint32_t systick_millis_count;
// survives a reset, not a power cycle (.noinit is not cleared by the startup code)
uint32_t powerOffMarker __attribute__((section(".noinit.power_off")));

static void resetWithMarker(uint32_t marker)
{
#ifndef TRACKER_MINI
    __disable_irq();
    powerOffMarker = marker;
    __asm volatile("dsb");
    (*(volatile uint32_t*)0xE000ED0C) = (uint32_t)((0x5FAUL << 16) | 0x04U);
    __asm volatile("dsb");
    for (;;)
    {
        __asm volatile("nop");
    }
#endif
}

extern "C" void resetToOffState()
{
    resetWithMarker(power_off_guard::kOffMarker);
}

// the end of a stalled power-off sequence: the off state, or a start in the restart mode. The restart marker is written only here,
// while the guard of a power-off sequence runs, and taken at the next boot, so a start never re-enters it by itself.
extern "C" void resetAfterPowerOff()
{
    resetWithMarker(restartOnPowerOff ? power_off_guard::kRestartMarker : power_off_guard::kOffMarker);
}

// the off starts a reset caused (checkPowerState), for the report at the next start that runs (takeOffStartRecord). Same RAM as the
// marker: survives a reset, not a power cycle, so the magic tells a record from what the RAM held at power up.
struct OffStartRecord
{
    uint32_t magic, srs, marker, count;
};
constexpr uint32_t kOffStartMagic = 0x0FF57A27u;
OffStartRecord offStartRecord __attribute__((section(".noinit.power_off")));

void noteOffStart(uint32_t srs, uint32_t marker)
{
    if (offStartRecord.magic != kOffStartMagic)
    {
        offStartRecord.count = 0;
    }
    offStartRecord.magic = kOffStartMagic;
    offStartRecord.srs = srs;
    offStartRecord.marker = marker;
    offStartRecord.count++;
}

bool PlatformImpl::takeOffStartRecord(uint32_t& srs, uint32_t& marker, uint32_t& count)
{
    if (offStartRecord.magic != kOffStartMagic)
    {
        return false;
    }
    srs = offStartRecord.srs;
    marker = offStartRecord.marker;
    count = offStartRecord.count;
    offStartRecord.magic = 0;
    return true;
}

uint32_t takePowerOffMarker()
{
    const uint32_t marker = powerOffMarker;
    powerOffMarker = 0;
    return marker;
}

// SysTick (EventResponder.cpp), every millisecond: the main loop of the power-off sequence stopped coming round
extern "C" void powerOffGuardTick()
{
    if (powerOffGuard.expired(systick_millis_count))
    {
        resetAfterPowerOff();
    }
}

// fault_isr (mk20dx128.c) of a release image: a fault during the power-off sequence powers off (or restarts in the restart mode)
// instead of a lit, dead unit
extern "C" void powerOffGuardFault()
{
    if (powerOffGuard.armed())
    {
        resetAfterPowerOff();
    }
}

// fault_isr (mk20dx128.c) of every image except a console image with REBOOT_ON_FAULT (that one records and resets itself): a fault of the
// release firmware (a failed new, a trap, a bus fault) used to leave a dead CPU with the I2S DMA replaying its last 8 blocks for ever, a
// buzz of about 43 Hz until the power cycle. Now: mute the output, keep the fault, restart once through the restart marker (the next
// boot starts the UI, power-off marker rules of PowerOffGuard.h). A fault within kFaultLoopMs of a boot that a fault restart began
// stays halted and silent (the USB console still answers, the fault handler polls it), so a bad project cannot loop. The record sits
// in .noinit RAM (survives the reset, not a power cycle): pc, lr, xpsr, CFSR with a magic and a check word like the console image's.
extern "C" void ff_audio_fault_mute(void); // output_i2s.cpp
static uint32_t faultRecord[6] __attribute__((section(".noinit.fault_record")));
constexpr uint32_t kFaultMagic = 0xFA17C0DE;
constexpr uint32_t kFaultLoopMs = 60000;

// What the crash report (CrashReport.h) adds to the record above, kept in RAM the same way, written by the fault handler, read back at the next
// boot after the card is mounted. Nothing here touches the card. extraPc ties it to the record above (a record of an older image or a torn
// write has another pc), reportedCheck marks the record as written to the card: set by ackFaultRecord, cleared by every new fault.
struct FaultExtra
{
    uint32_t magic, extraPc;
    uint32_t hfsr, mmfar, bfar, r0, r1, r2, r3, r12, frame, uptimeMs;
    uint32_t stack[crashreport::kStackWords];
    char project[crashreport::kProjectLen];
    int32_t engine[crashreport::kParts];
};
constexpr uint32_t kExtraMagic = 0xFA17E0C5;
static FaultExtra faultExtra __attribute__((section(".noinit.fault_extra")));
static uint32_t faultReported __attribute__((section(".noinit.fault_extra")));
extern "C" unsigned long _estack;
extern "C" void crashContextCapture(char* project, int32_t* engine); // CrashContext.cpp: the open project name and the engine of each part

// pc: the stacked pc of the record. Runs inside the fault handler: plain loads and stores, no allocation, no card
static void ffFaultCapture(const uint32_t* frame, uint32_t pc)
{
    faultReported = 0;
    faultExtra.magic = 0;
    faultExtra.hfsr = *(volatile uint32_t*)0xE000ED2C;
    faultExtra.mmfar = *(volatile uint32_t*)0xE000ED34;
    faultExtra.bfar = *(volatile uint32_t*)0xE000ED38;
    faultExtra.r0 = frame ? frame[0] : 0;
    faultExtra.r1 = frame ? frame[1] : 0;
    faultExtra.r2 = frame ? frame[2] : 0;
    faultExtra.r3 = frame ? frame[3] : 0;
    faultExtra.r12 = frame ? frame[4] : 0;
    faultExtra.frame = uint32_t(frame);
    faultExtra.uptimeMs = systick_millis_count;
    const uint32_t* top = (const uint32_t*)&_estack;
    for (int i = 0; i < crashreport::kStackWords; i++)
    {
        const uint32_t* w = frame + 8 + i;
        faultExtra.stack[i] = (frame && uint32_t(frame) >= 0x1FFF0000u && w < top) ? *w : 0;
    }
    crashContextCapture(faultExtra.project, faultExtra.engine);
    faultExtra.extraPc = pc;
    faultExtra.magic = kExtraMagic;
}

bool PlatformImpl::takeFaultRecord(crashreport::Record& r)
{
    // any cause of the 0xFA17.... family with its check word (kFaultMagic, the watchdog's magic, a later one): the number prints as it is
    if ((faultRecord[0] >> 16) != 0xFA17 || faultRecord[5] != ~(faultRecord[1] ^ faultRecord[0]) ||
        faultReported == (faultRecord[5] ^ 0xA5A5A5A5u))
    {
        return false;
    }
    r.cause = faultRecord[0];
    r.pc = faultRecord[1];
    r.lr = faultRecord[2];
    r.xpsr = faultRecord[3];
    r.cfsr = faultRecord[4];
    r.haveExtra = faultExtra.magic == kExtraMagic && faultExtra.extraPc == faultRecord[1];
    if (r.haveExtra)
    {
        r.hfsr = faultExtra.hfsr;
        r.mmfar = faultExtra.mmfar;
        r.bfar = faultExtra.bfar;
        r.r0 = faultExtra.r0;
        r.r1 = faultExtra.r1;
        r.r2 = faultExtra.r2;
        r.r3 = faultExtra.r3;
        r.r12 = faultExtra.r12;
        r.frame = faultExtra.frame;
        r.uptimeMs = faultExtra.uptimeMs;
        for (int i = 0; i < crashreport::kStackWords; i++)
        {
            r.stack[i] = faultExtra.stack[i];
        }
        for (int i = 0; i < crashreport::kProjectLen; i++)
        {
            r.project[i] = faultExtra.project[i];
        }
        r.project[crashreport::kProjectLen - 1] = 0;
        for (int i = 0; i < crashreport::kParts; i++)
        {
            r.engine[i] = faultExtra.engine[i];
        }
    }
    return true;
}

void PlatformImpl::ackFaultRecord()
{
    // the record stays (the restart guard above reads it), only the report is done
    faultReported = faultRecord[5] ^ 0xA5A5A5A5u;
}


// the cause of a record is its magic (the record stays 24 B): kFaultMagic = a fault, kWdogMagic = the software watchdog below
constexpr uint32_t kWdogMagic = 0xFA17D09E;

// The boot cause (review 2.1 finding 8). The record stays after its report, so "a valid record and uptime under 60 s" also halted the first
// fault after any later warm reset (console reboot, firmware hand-over, restart mode). Now stopAndRecord arms faultBootArm right before
// its restart, and the reset handler (mk20dx128.c ResetHandler, right after the .bss clear) moves it into faultBootLatch and clears it:
// only the boot a fault restart began carries the latch. A stop before the reset handler took it still sees the armed word.
constexpr uint32_t kFaultBootArm = 0xFB007A11u;
static uint32_t faultBootArm __attribute__((section(".noinit.fault_boot")));
static bool faultBootLatch; // .bss: false on every boot until ffFaultBootTake

extern "C" void ffFaultBootTake(void)
{
    faultBootLatch = faultBootArm == kFaultBootArm;
    faultBootArm = 0;
}

// Keep the record and restart once. A second stop within kFaultLoopMs of a boot that a fault restart began stays halted and silent.
// Interrupts off first: a stray interrupt (unused_isr) gets here at its own priority, and SysTick or the MIDI UART must not run on top.
static void stopAndRecord(uint32_t magic, uint32_t pc, uint32_t lr, uint32_t xpsr, uint32_t cfsr)
{
    __disable_irq();
    ff_audio_fault_mute();
    const bool again = (faultBootLatch || faultBootArm == kFaultBootArm) && systick_millis_count < kFaultLoopMs;
    faultRecord[1] = pc;
    faultRecord[2] = lr;
    faultRecord[3] = xpsr;
    faultRecord[4] = cfsr;
    faultRecord[0] = magic;
    faultRecord[5] = ~(faultRecord[1] ^ magic);
    if (!again)
    {
        faultBootArm = kFaultBootArm;
        resetWithMarker(power_off_guard::kRestartMarker);
    }
}

// a watchdog trip hands its stop to the fault handler (ffWdogTick): where SysTick was interrupted, and the flag
static uint32_t wdogFrame[3];
static volatile bool wdogTrip;

extern "C" void ffFaultRestart(const uint32_t* frame)
{
    if (wdogTrip)
    {
        // the handler of a watchdog trip: record where the hang sits (not the udf of ffWdogTick), restart once. Returns on a second
        // trip within the boot window, the fault handler then halts, the record stays.
        ffFaultCapture(frame, wdogFrame[0]);
        stopAndRecord(kWdogMagic, wdogFrame[0], wdogFrame[1], wdogFrame[2], 0);
        return;
    }
    ffFaultCapture(frame, frame[6]);
    stopAndRecord(kFaultMagic, frame[6], frame[5], frame[7], *(volatile uint32_t*)0xE000ED28);
}

// Software watchdog (no hardware WDOG, see PowerOffGuard.h). SysTick (priority 32) runs above the audio interrupt (80) and every
// other interrupt but the MIDI UART, so it still comes when the audio interrupt never returns. Two checks, each its own timeout:
//  - the audio interrupt entered and not left for kWdogAudioMs (ff_audio_isr_ms, output_i2s.cpp): a block takes 3 ms at most
//  - the main loop did not come round for kWdogLoopMs (ffWdogKick from loop(), TrackerMain.cpp)
// A trip records the interrupted pc (the SysTick frame) with kWdogMagic and restarts like a fault does (same record, same 60 s rule).
constexpr uint32_t kWdogAudioMs = 500;
constexpr uint32_t kWdogLoopMs = 10000;
extern "C" volatile uint32_t ff_audio_isr_ms;
static volatile uint32_t wdogLoopMs; // ms of the last main loop pass | 1, 0 = not armed (before the first pass, or a power-off sequence)

// worst gap between two kicks since the boot, ms (a console `peek` of the symbol reads it): the measure kWdogLoopMs is set from. Updated
// here in the main loop, never in SysTick (the stack margin gate counts SysTick). A gap across a disarmed stretch is not counted.
extern "C" volatile uint32_t ffWdogMaxGapMs;
volatile uint32_t ffWdogMaxGapMs = 0;

extern "C" void ffWdogKick()
{
    const uint32_t now = systick_millis_count;
    const uint32_t prev = wdogLoopMs;
    // the stamp is ms | 1: a pass in the same millisecond as the previous one, on an even ms, sees now - prev = -1. The signed test drops it
    // (it was 0xFFFFFFFF in the meter after a few seconds, measured on the unit), the gap is exact to 1 ms
    const int32_t gap = int32_t(now - prev);
    if (prev != 0 && gap > 0 && uint32_t(gap) > ffWdogMaxGapMs)
    {
        ffWdogMaxGapMs = uint32_t(gap);
    }
    wdogLoopMs = now | 1u;
}

extern "C" void ffWdogDisarm()
{
    wdogLoopMs = 0;
}

extern "C" void ffWdogTick(const uint32_t* frame)
{
    const uint32_t now = systick_millis_count;
    const uint32_t a = ff_audio_isr_ms;
    const uint32_t l = wdogLoopMs;
    if ((a != 0 && now - a >= kWdogAudioMs) || (l != 0 && now - l >= kWdogLoopMs))
    {
        // Hand the stop to the fault handler through a udf (UsageFault is off, it escalates to the HardFault): the record, the mute and
        // the reset then run on the fault handler's stack depth, not on top of SysTick. The stack margin gate counts SysTick nested
        // over the deepest audio plugin, and a trip path called from here took 32 B of it (ALCO +482 B under the 512 B floor).
        wdogFrame[0] = frame ? frame[6] : 0;
        wdogFrame[1] = frame ? frame[5] : 0;
        wdogFrame[2] = frame ? frame[7] : 0;
        wdogTrip = true;
        __asm volatile("udf #0");
    }
}

void PlatformImpl::setRestartOnPowerOff(bool on)
{
#ifndef TRACKER_MINI
    restartOnPowerOff = on && START_STATE_SAVE; // a debug build always starts anyway
#else
    (void)on;
#endif
}

void PlatformImpl::setStartOnPowerReturn(bool on)
{
#ifndef TRACKER_MINI
    // checkPowerState wrote the mirror below at this start. 1 makes the next power-up (power returning after a cut) start the UI,
    // the press of a power off writes 0 again (setPowerOffGuard), so a deliberate power off still ends off. The mirror lets the
    // next start keep the 1 itself (no 3 s window with 0, one write fewer per session). One EEPROM write per change of each.
    if (START_STATE_SAVE)
    {
        uint8_t mirror = 0;
        EEPROM.readData(POWER_RETURN_EEPROM_ADRESS, &mirror, 1);
        uint8_t want = on ? POWER_RETURN_ON : 0;
        if (mirror != want)
        {
            EEPROM.writeData(POWER_RETURN_EEPROM_ADRESS, &want, 1);
        }
    }
    saveStartState(on ? 1 : 0);
#else
    (void)on;
#endif
}

bool PlatformImpl::readPowerReturnMirror()
{
#ifndef TRACKER_MINI
    uint8_t mirror = 0;
    if (configValid())
    {
        EEPROM.readData(POWER_RETURN_EEPROM_ADRESS, &mirror, 1);
    }
    return mirror == POWER_RETURN_ON;
#else
    return false;
#endif
}

#ifdef FEATURE_USB_AUDIO
bool PlatformImpl::usbAudioRunning()
{
    return ffUsbAudioActive() != 0;
}

void PlatformImpl::setUsbAudioBoot(bool on)
{
    ffUsbAudioSetBootFlag(on ? 1 : 0);
}

uint8_t PlatformImpl::usbAudioStreaming()
{
    return uint8_t(ffUsbAudioStreaming());
}

uint8_t PlatformImpl::usbAudioRunningMode()
{
    return ffUsbAudioActive() && ffUsbAudioMode() ? 1 : 0;
}

void PlatformImpl::setUsbAudioBootMode(uint8_t mode)
{
    ffUsbAudioSetBootMode(mode == 1 ? 1 : 0);
}

Platform::UsbMultiSink PlatformImpl::usbAudioMultiSink()
{
    static_assert(FF_USB_AUDIO_MULTI_INPUTS == 14, "UsbMultiTap inputs");
    return usbAudioRunningMode() ? ffUsbAudioMultiBlock : nullptr;
}
#endif

bool PlatformImpl::powerOffGuardArmed() const
{
    return powerOffGuard.armed();
}

void PlatformImpl::setPowerOffGuard(bool armed)
{
#ifndef TRACKER_MINI
    if (!START_STATE_SAVE)
    {
        return; // debug build: always starts, a reset would not power it off
    }
    if (armed)
    {
        saveStartState(0); // a running release image holds 0 already (checkPowerState), no write then
        ffWdogDisarm(); // the guard below watches the sequence, the main loop watchdog does not
        powerOffGuard.arm(systick_millis_count);
    }
    else
    {
        powerOffGuard.disarm();
    }
#else
    (void)armed;
#endif
}

void PlatformImpl::kickPowerOffGuard()
{
    powerOffGuard.kick(systick_millis_count);
}

PlatformImpl::PowerButtonCallback PlatformImpl::getPowerButtonCallback()
{
    return powerButtonCallback;
}

// The clean reset (the console's reboot, ext_module recovery, a wake): the insert start marker of this session is not a crash. Only while
// the unit is running and not powering off, the card is not touched otherwise. Emergency restarts (restartMCU) and faults use resetMCURaw
// and keep the marker, a real crash during an insert start still enters safe mode at the next boot.
void PlatformImpl::resetMCU()
{
    if (getPowerMode() && !powerOffGuardArmed()) ffCleanShutdown();
    resetMCURaw();
}

void PlatformImpl::resetMCURaw()
{
#ifndef TRACKER_MINI
    saveStartState(1);
#endif

    __asm volatile("dsb");
    (*(uint32_t*)0xE000ED0C) = (uint32_t)((0x5FAUL << 16) | 0x04U);
    __asm volatile("dsb");

    for (;;)
    {
        __asm volatile("nop");
    }
}

void PlatformImpl::runBootloader(char* fileName)
{
    constexpr char kFirmwareInfoFilePath[] = "/Firmware/_fwinfo";

    if (fileSystem.exists(kFirmwareInfoFilePath))
    {
        fileSystem.remove(kFirmwareInfoFilePath);
    }

    auto openFileInfo =
      fileSystem.openFile(kFirmwareInfoFilePath, FileSystem::FileOpenMode::kWriteCreateNew);
    auto isOpen = std::get<0>(openFileInfo);
    auto file = std::get<1>(openFileInfo);

    if (isOpen)
    {
        fileSystem.writeFile(fileName, strlen(fileName), file);
        fileSystem.closeFile(file);
    }
    else
    {
        return;
    }

    saveStartState(1); // provide correct restart after flashing

    delay(10);

    pinMode(TrackerPinout::kBootloaderTrig, OUTPUT);
    digitalWrite(TrackerPinout::kBootloaderTrig, LOW);

    while (1)
    {
        delay(1);
    }
}

bool PlatformImpl::configValid()
{
    constexpr int idSize = 7;
    char id[idSize];

    configManager.readData(0, &id, idSize);

    return memcmp(id, "EEPROM", idSize) == 0; // the id and its terminator

}

uint8_t PlatformImpl::readStartState()
{
    uint8_t startState = 1;

    if (configValid()) // read start state only when valid config in eeprom
    {
        EEPROM.readData(START_STATE_EEPROM_ADRESS, &startState, 1);
    }

    return startState;
}

void PlatformImpl::saveStartState(uint8_t state)
{
    if (START_STATE_SAVE)
    {
        if (readStartState() != state)
        {
            EEPROM.writeData(START_STATE_EEPROM_ADRESS, &state, 1);
        }
    }
}

void PlatformImpl::setPowerButtonCallback(void (*powerButtonChangeFunc)(int))
{
    this->powerButtonCallback = powerButtonChangeFunc;
}

bool PlatformImpl::getPowerButtonState()
{
    return getTactSwitchState();
}

bool PlatformImpl::readForceStartUp()
{
    return false;
}

Sgtl5000* PlatformImpl::getCodecAudio()
{
    return (Sgtl5000*)&codecAudio;
}

Radio* PlatformImpl::getRadio()
{
    return (Radio*)&radio;
}

SwitchGroup* PlatformImpl::getButtons()
{
    return (SwitchGroup*)&buttons;
}

SwitchGroup* PlatformImpl::getPads()
{
    return (SwitchGroup*)&pads;
}

Leds* PlatformImpl::getLeds()
{
    return (Leds*)&leds;
}

Battery* PlatformImpl::getBattery()
{
    return (Battery*)&battery;
}

Encoder* PlatformImpl::getEncoder()
{
    return (Encoder*)&encoder;
}

Timer* PlatformImpl::getTimer()
{
    return (Timer*)&timer;
}

DisplayDriver* PlatformImpl::getDisplayDriver()
{
    return (DisplayDriver*)&displayDriver;
}

UartMidi* PlatformImpl::getUartMidi()
{
    return (UartMidi*)&uartMidi;
}

UsbMidi* PlatformImpl::getUsbMidi()
{
    return (UsbMidi*)&usbMidi;
}

UsbAudio* PlatformImpl::getUsbAudio()
{
    return (UsbAudio*)&usbAudio;
}

Usb* PlatformImpl::getUsb()
{
    return (Usb*)&usb;
}

ConfigManager* PlatformImpl::getConfigManager()
{
    return (ConfigManager*)&configManager;
}

FileSystem* PlatformImpl::getFileSystem()
{
    return (FileSystem*)&fileSystem;
}

CrcCalculator* PlatformImpl::getCrcCalculator()
{
    return (CrcCalculator*)&crcCalculator;
}

PlatformImpl::SystemInfo* PlatformImpl::getSystemInfo()
{
    return &systemInfo;
}
