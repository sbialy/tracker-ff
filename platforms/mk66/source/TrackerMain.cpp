#include "PlatformImpl.h"
#include "Tracker.h"
#include "config.h"
#ifdef FEATURE_USB_AUDIO
#include "usb_audio_ff.h"
#endif

void initHardware(PlatformImpl* platform,
                  const char* version,
                  void (*updateAudioBuffersFunc)(void* left, void* right),
                  void (*updateAudioInputFunc)(void* data),
                  void (*startDisplayFunc)(Platform*));
extern void updateHardware();

Tracker* trackerInstance;
PlatformImpl platform;

extern "C" void ffWdogKick(); // PlatformImpl.cpp
extern "C" void resetToOffState();    // PlatformImpl.cpp
extern "C" void resetAfterPowerOff(); // PlatformImpl.cpp: the off state, or a start in the restart mode

// The stock emergency restart (the SD driver when SysTick stopped, REBOOT_ON_FAULT). During the power-off sequence or after it, it
// must not write the start state 1 of a power-on (resetMCU), that would start a unit that was going off: reset into off instead.
extern "C" void restartMCU()
{
    if (!platform.getPowerMode())
    {
        resetToOffState();
    }
    if (platform.powerOffGuardArmed())
    {
        resetAfterPowerOff();
    }
    platform.resetMCURaw();   // emergency: no card access, an insert start marker stays (a crash)
}

void updateBuffers(void* bufLeft, void* bufRight)
{
    if (trackerInstance != nullptr)
    {
        trackerInstance->updateAudioBuffers(bufLeft, bufRight, kAudioBlockSamples);
#ifdef FEATURE_USB_AUDIO
        // USB_AUDIO=1: the block the codec gets, to the computer (returns at once while the feature is off)
        ffUsbAudioBlock(static_cast<const int16_t*>(bufLeft), static_cast<const int16_t*>(bufRight));
#endif
    }
}

void updateInputBuffers(void* data)
{
    if (trackerInstance != nullptr)
    {
#ifdef FEATURE_USB_AUDIO_IN
        // computer -> Tracker (the recorder's USB source): the block the ring holds, nullptr while the recorder does not listen
        trackerInstance->updateInputAudioBuffers(
          data, const_cast<int16_t*>(ffUsbAudioInBlock()), kAudioBlockSamples);
#else
        trackerInstance->updateInputAudioBuffers(data, nullptr, kAudioBlockSamples);
#endif
    }
}

//=======================================================================
// noinline: the stack margin gate roots its boot walk (ResetHandler to Profiler::init) through this symbol, LTO would inline it into main
__attribute__((noinline)) void setup()
{
    trackerInstance = Tracker::getInstance();

    initHardware(&platform,
                 Tracker::getVersion(),
                 updateBuffers,
                 updateInputBuffers,
                 trackerInstance->getStartDisplayFunc());

    platform.init();

    trackerInstance->init(&platform);
}

//=======================================================================
// noinline: the stack margin gate (synth-open/tools/stack/stack_margin.py) roots its main loop walk at this symbol, LTO would inline it into main
__attribute__((noinline)) void loop()
{
    // the software watchdog (PlatformImpl.cpp ffWdogTick): a pass of the loop is the sign of life, not while the unit is off or in
    // the power-off sequence (that has its own guard and sleeps without coming round)
    if (platform.getPowerMode() && !platform.powerOffGuardArmed())
    {
        ffWdogKick();
    }
    updateHardware();

    platform.update();

    trackerInstance->update();
}
