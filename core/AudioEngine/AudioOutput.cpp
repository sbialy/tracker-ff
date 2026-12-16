#include "AudioOutput.h"

#ifdef FEATURE_PLUG_HOST
AudioEffectPlug* g_plugInsert;
AudioEffectPlug* plugInsert() { return g_plugInsert; }
#endif

// m8g-djf: the one AudioOutput (audioEngine::output), for the wake hook of djf_dsp.h
static AudioOutput* s_djfOwner = nullptr;

void AudioOutput::wakeDjf()
{
    if (s_djfOwner != nullptr)
        s_djfOwner->enableDjf();
}

// m8g-djf: the first knob value off the centre (djf::setKnob / setSeq) puts the DJ filter into the graph. It stays there until a
// restart, back at the centre it hands the blocks on untouched as before (AudioConnection::disconnect() drops a queued block without
// a release, so the links are not taken down again)
void AudioOutput::enableDjf()
{
    if (djf::g_wake == nullptr)
        return;
    djf::g_wake = nullptr; // one shot: later knob values cost a pointer test
    if (djfUpdatePrev != nullptr)
        AudioStream::rejoinOneAfter(djfUpdatePrev, &djf); // first: connect() reads the update order
    for (int ch = 0; ch < OutputChannels::kChannelsCount; ch++)
        djfOutLink[ch]->connect(); // the node's outputs first: until the limiter links move it receives nothing and transmits nothing
    for (int ch = 0; ch < OutputChannels::kChannelsCount; ch++)
        djfLimLink[ch]->retarget(&djf, ch); // the node is updated after the limiters and before the final mixers: no added latency
}

AudioOutput::AudioOutput()
{
    constexpr int kLimiterSidechainChannelIdx = 1;

#ifndef PLATFORM_IMX
    connections.push_back(new AudioConnection(
      &limiterSidechainMux, 0, &limiter[OutputChannels::kLeft], kLimiterSidechainChannelIdx));
    connections.push_back(new AudioConnection(
      &limiterSidechainMux, 0, &limiter[OutputChannels::kRight], kLimiterSidechainChannelIdx));
#else
    connections.push_back(new AudioConnection(&limiterSidechainMux[OutputChannels::kLeft],
                                              0,
                                              &limiter[OutputChannels::kLeft],
                                              kLimiterSidechainChannelIdx));
    connections.push_back(new AudioConnection(&limiterSidechainMux[OutputChannels::kRight],
                                              0,
                                              &limiter[OutputChannels::kRight],
                                              kLimiterSidechainChannelIdx));
#endif

#if defined(FEATURE_PLUG_HOST)
    // the tracks and sends mixers feed the plugin node (mtAudioEngine.cpp, connectMixerToOutput), which feeds the limiters
    connections.push_back(new AudioConnection(&plug, 0, &limiter[OutputChannels::kLeft], 0));
    connections.push_back(new AudioConnection(&plug, 1, &limiter[OutputChannels::kRight], 0));
    g_plugInsert = &plug;
#endif

    constexpr int kStreamInputIdx = 0;
    // limiters -> final mixers, as before the DJ filter. The DJ filter outputs to the same inputs are made unconnected and the node is
    // out of update_all: enableDjf() (the first knob value off the centre) puts it between them (DjFilter.h, centre = untouched blocks)
    for (int ch = 0; ch < OutputChannels::kChannelsCount; ch++)
    {
        djfLimLink[ch] = new AudioConnection(&limiter[ch], 0, &finalMixer[ch], kStreamInputIdx);
        connections.push_back(djfLimLink[ch]);
        djfOutLink[ch] = new AudioConnection(&djf, ch, &finalMixer[ch], kStreamInputIdx, false);
        connections.push_back(djfOutLink[ch]);
    }
    djfUpdatePrev = AudioStream::detachOne(&djf);
    s_djfOwner = this;
    djf::g_wake = &AudioOutput::wakeDjf;

    connections.push_back(new AudioConnection(
      &finalMixer[OutputChannels::kLeft], 0, &outputStream, OutputChannels::kLeft));
    connections.push_back(new AudioConnection(
      &finalMixer[OutputChannels::kRight], 0, &outputStream, OutputChannels::kRight));

#ifdef PLATFORM_IMX
    constexpr int kMasterLeftUsbStreamIdx =
      static_cast<int>(UsbOutputStream::AudioSource::kMaster) * static_cast<int>(UsbOutputStream::SourceChannel::kChannelsCount);
    constexpr int kMasterRightUsbStreamIdx = kMasterLeftUsbStreamIdx + 1;

    connections.push_back(new AudioConnection(
      &finalMixer[OutputChannels::kLeft], 0, &usbOutput, kMasterLeftUsbStreamIdx));
    connections.push_back(new AudioConnection(
      &finalMixer[OutputChannels::kRight], 0, &usbOutput, kMasterRightUsbStreamIdx));

    usbOutput.connectInputToUsbChannel(
      UsbOutputStream::kMaster, UsbOutputStream::SourceChannel::kLeft, 0);
    usbOutput.connectInputToUsbChannel(
      UsbOutputStream::kMaster, UsbOutputStream::SourceChannel::kRight, 1);

    for (int idx = UsbOutputStream::AudioSource::kFirstTrack;
         idx < UsbOutputStream::AudioSource::kMaster;
         idx++)
    {
        constexpr int channelsOffset = 1;
        int usbChannelLeft = (idx + channelsOffset) * 2;
        int usbChannelRight = usbChannelLeft + 1;

        usbOutput.connectInputToUsbChannel(
          idx, UsbOutputStream::SourceChannel::kLeft, usbChannelLeft);
        usbOutput.connectInputToUsbChannel(
          idx, UsbOutputStream::SourceChannel::kRight, usbChannelRight);
    }
#endif
}

#ifndef PLATFORM_IMX
AudioMux* AudioOutput::getLimiterSidechainMux()
{
    return &limiterSidechainMux;
}
#else
AudioMux* AudioOutput::getLimiterSidechainMux(OutputChannels channel)
{
    return &limiterSidechainMux[channel];
}
#endif

AudioEffectLimiter* AudioOutput::getLimiter(OutputChannels channel)
{
    return &limiter[channel];
}


#if defined(FEATURE_PLUG_HOST)
AudioStream* AudioOutput::getMasterInsert()
{
    return &plug;
}
#endif

AudioMixer<AudioOutput::FinalMixInputs::kFinalMixerSize>* AudioOutput::getFinalMixer(
  OutputChannels channel)
{
    return &finalMixer[channel];
}

AudioOutputStream* AudioOutput::getStream()
{
    return &outputStream;
}

#ifdef PLATFORM_IMX
UsbOutputStream* AudioOutput::getUsbStream()
{
    return &usbOutput;
}
#endif
