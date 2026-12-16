#ifndef AUDIOENGINE_AUDIOOUTPUT_H_
#define AUDIOENGINE_AUDIOOUTPUT_H_

#include "Audio.h"
#include "DjFilter.h"
#ifdef FEATURE_PLUG_HOST
#include "plug_host.h"
#endif

class AudioOutput
{
  public:
    enum OutputChannels
    {
        kLeft,
        kRight,
        kChannelsCount
    };

    enum FinalMixInputs
    {
        kStream = 0,
        kSdCardPreview = 1,
        kTestWaveform = 4,
        kMetronomeTick = 5,
        kNesEmulatorSound = 6,
        kFinalMixerSize
    };

    AudioOutput();
#ifndef PLATFORM_IMX
    AudioMux* getLimiterSidechainMux();
#else
    UsbOutputStream* getUsbStream();
    AudioMux* getLimiterSidechainMux(OutputChannels channel);
#endif
    AudioEffectLimiter* getLimiter(OutputChannels channel);
#if defined(FEATURE_PLUG_HOST)
    AudioStream* getMasterInsert();   // the first node after the tracks and sends mixers: Dirt, else the plugin node
#endif
    AudioMixer<FinalMixInputs::kFinalMixerSize>* getFinalMixer(OutputChannels channel);
    AudioOutputStream* getStream();

  private:
#ifdef FEATURE_PLUG_HOST
    // the two master insert plugin slots (synth-open/plug_host.h), after Dirt when the build has it
    AudioEffectPlug plug;
#endif
#ifndef PLATFORM_IMX
    AudioMux limiterSidechainMux;
#else
    AudioMux limiterSidechainMux[OutputChannels::kChannelsCount];
#endif
    AudioEffectLimiter limiter[OutputChannels::kChannelsCount];
    // the DJ filter (m8g-djf): after the limiters, before the final mixer, created after them so it updates in the same block
    AudioEffectDjf djf;
    AudioMixer<FinalMixInputs::kFinalMixerSize> finalMixer[OutputChannels::kChannelsCount];
    // after the final mixer: the audio objects update in creation order, so the line out (and the
    // USB out on IMX) reads this block of the mixer instead of the previous one, 128 samples (2.9 ms) earlier
    AudioOutputStream outputStream;
#ifdef PLATFORM_IMX
    UsbOutputStream usbOutput;
#endif
    std::vector<AudioConnection*> connections;
    // m8g-djf: until the first knob value off the centre the limiters feed the final mixers as before the DJ filter work and the node is
    // out of update_all (the open synth note-on admission reads the block cycles, so a project that never moves the filter must cost
    // what the base costs). enableDjf() splices it in at its construction place and moves the limiter links into it
    AudioConnection* djfLimLink[OutputChannels::kChannelsCount] = {};
    AudioConnection* djfOutLink[OutputChannels::kChannelsCount] = {};
    AudioStream* djfUpdatePrev = nullptr;
    void enableDjf();
    static void wakeDjf();

  public:
    bool djfEnabled() const { return djf::g_wake == nullptr; }
};

#endif /* AUDIOENGINE_AUDIOOUTPUT_H_ */
