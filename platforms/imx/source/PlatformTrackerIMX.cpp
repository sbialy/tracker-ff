#include "Cpu.h"
#include "DevConsole.h"
#include "ExternalSdram.h"
#include "MIMXRT1051.h"
#include "TimeControl.h"
#include "board.h"
#include "clock_config.h"
#include "fsl_debug_console.h"
#include "log.h"
#include "peripherals.h"
#include "pin_mux.h"

#include "CrashReport.h"
#include "PlatformImpl.h"
#include "Tracker.h"

#include "config.h"
#include <new>
#include <stdio.h>

#define BLINK_LED_ENABLED

void initHardware(PlatformImpl* platform,
                  void (*outputFunct)(void*, void*),
                  void (*inputFunct)(void*),
                  void (*startDisplayFunc)(Platform*));
void updateHardware(void* unusedParam);

Tracker* trackerInstance;
PlatformImpl platform;

void _debuglog(const char* msg)
{
    DevConsole_Printf("%s\n", msg);
}

void _debuglogf(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    DevConsole_Vprintf(format, args);
    va_end(args);
}

void assert_func_play(const char*, int)
{
    asm("bkpt #0");
    while (1)
    {
    }
}

void __assert_func(const char* file, int line, const char*, const char*)
{
    assert_func_play(file, line);
    while (1)
    {
    }
}

int16_t leftBuffer[128];
int16_t rightBuffer[128];

extern "C" void updateUsbOutputBuffers(void* left, void* right, int count);
extern "C" void updateUsbInputBuffers(void* data, int count);

extern void* _malloc_r(struct _reent* r, size_t sz);

extern "C" void ffWdogStart(); // FaultRestart.cpp
extern "C" void ffWdogKick();  // FaultRestart.cpp

bool enableMallocCheck = false;

// A failed allocation after start-up stops the unit here (no caller of malloc or of the plain new on IMX copes with a null, nothrow new
// below returns the null instead). Before it stops, the failure is written down so a frozen unit or a Renode run can tell what failed:
// the size, the return address, a copy of the stack above it (the caller of operator new is in there) and the free list of newlib-nano
// (bytes, pieces, the largest).
// SRAM_ITC .noinit: not cleared at boot, nothing else writes it. magic kMallocFailMagic marks a record (count: failures seen).
struct MallocFailRecord
{
    uint32_t magic;
    uint32_t size;
    uint32_t lr;
    uint32_t sp;
    uint32_t freeBytes;
    uint32_t freePieces;
    uint32_t freeLargest;
    uint32_t count;
    uint32_t stack[32];
};
constexpr uint32_t kMallocFailMagic = 0x4d414c46; // "MALF"
struct NanoChunk
{
    long size;
    NanoChunk* next;
};
extern "C" NanoChunk* __malloc_free_list;
__attribute__((section(".noinit.$SRAM_ITC"), used)) MallocFailRecord g_mallocFail;

__attribute__((noinline)) static void mallocFailed(size_t size, uint32_t lr)
{
    uint32_t sp;
    asm volatile("mov %0, sp" : "=r"(sp));
    MallocFailRecord& r = g_mallocFail;
    r.count = r.magic == kMallocFailMagic ? r.count + 1 : 1;
    r.size = uint32_t(size);
    r.lr = lr;
    r.sp = sp;
    r.freeBytes = r.freePieces = r.freeLargest = 0;
    for (const NanoChunk* c = __malloc_free_list; c && r.freePieces < 1024; c = c->next)
    {
        r.freeBytes += uint32_t(c->size);
        r.freeLargest = uint32_t(c->size) > r.freeLargest ? uint32_t(c->size) : r.freeLargest;
        r.freePieces++;
    }
    const uint32_t* const top = reinterpret_cast<const uint32_t*>(sp);
    for (int i = 0; i < 32; i++)
    {
        r.stack[i] = top[i];
    }
    r.magic = kMallocFailMagic;
}

void* malloc(size_t size)
{
    auto ptr = _malloc_r(0, size);
    if (ptr == nullptr && enableMallocCheck) [[unlikely]]
    {
        mallocFailed(size, uint32_t(reinterpret_cast<uintptr_t>(__builtin_return_address(0))));
        assert(false);
        while (1)
        {
        }
    }
    return ptr;
}

// new (std::nothrow) (review 2.1 R2-1): null when the heap has no room, never the guard of malloc above. Without these the toolchain's
// libstdc++ versions call the plain operator new (cpp_config.cpp, malloc with the guard), so every `new (std::nothrow)` null check of
// the core (the card engine work buffer, the engine scan buffer, the patch copy) was dead code and a short heap froze the unit until
// the watchdog restarted it. The original does the same (teensy_core/new.cpp). malloc and the plain forms keep the guard: no caller of
// those copes with a null.
void* operator new(size_t size, const std::nothrow_t&) noexcept
{
    return _malloc_r(0, size);
}

void* operator new[](size_t size, const std::nothrow_t&) noexcept
{
    return _malloc_r(0, size);
}

void updateBuffers(void* bufLeft, void* bufRight)
{
    UsbAudio* usbAudio = platform.getUsbAudio();

    if (trackerInstance != nullptr)
    {
        usbAudio->beginFillData();
        trackerInstance->updateAudioBuffers(bufLeft, bufRight, kAudioBlockSamples);
        usbAudio->finishFillData();
        // updateUsbOutputBuffers(bufLeft, bufRight, kAudioBlockSamples);
    }
}

void updateInputBuffers(void* data)
{
    if (trackerInstance != nullptr)
    {
        static uint32_t usb_rx_buffer[kAudioBlockSamples]{};
        updateUsbInputBuffers(usb_rx_buffer, kAudioBlockSamples);
        trackerInstance->updateInputAudioBuffers(data, usb_rx_buffer, kAudioBlockSamples);
    }
}

TimeControl timeControl;
Cpu mainCpu;

// dummy bytes at end of the file (see linker script)
// workaround for a bug in the bootloader that is not
// erasing last sector if it contains less than 256 bytes
const uint32_t end_dummy[4096] __attribute__((section(".end")))
__attribute__((used)) = { 0xdeadbeef };

int main(void)
{
    /* Init board hardware. */
    BOARD_ConfigMPU();
    BOARD_InitBootPins();
    BOARD_InitBootClocks();
    BOARD_InitBootPeripherals();

    mainCpu.setFrequency(CPU_FREQ);

    Usb* usb = platform.getUsb();

    usb->init();

    DbgConsole_Init(kSerialManager_UsbVirtualControllerEhci0, 0, kSerialPort_Virtual, 0);

    LOG("Started successfully.\n");

    timeControl.init();
#ifdef BLINK_LED_ENABLED
    int output = 0;
    constexpr uint32_t kLedTestBlinkTimeMs = 1000;
    uint32_t timeCounterMs = timeControl.millis();
#endif

    trackerInstance = Tracker::getInstance();

    initHardware(
      &platform, updateBuffers, updateInputBuffers, trackerInstance->getStartDisplayFunc());

    platform.init();
    trackerInstance->init(&platform);
    // a fault restart left a record: Crash/crash-<n>.txt on the card, once, and a notice on screen (the original does this in
    // TrackerImpl::init, the shared core file stays untouched here so a Tracker+ and Mini only change keeps its test selection)
    crashreport::bootReport(&platform);
    enableMallocCheck = true;
    DevConsole_Init(&platform);
    ffWdogStart(); // FaultRestart.cpp: from here a main loop that stops coming round for 10 s restarts the unit

    while (1)
    {
        ffWdogKick();
        usb->update();
        DevConsole_Update();
#ifdef BLINK_LED_ENABLED
        if (timeControl.millis() > timeCounterMs + kLedTestBlinkTimeMs)
        {
            timeCounterMs = timeControl.millis();
            GPIO_PinWrite(
              BOARD_INITPINS_BLINK_LED_PERIPHERAL, BOARD_INITPINS_BLINK_LED_CHANNEL, output);
            output = !output;
        }

        updateHardware(&trackerInstance);

        platform.update();
        trackerInstance->update();
#endif
    }
    return 0;
}
