#include "MixerAndFxs.h"
#include "cr_section_macros.h"

// m8g-modfx: the ModFX delay line, 4 KB, in SDRAM on every image. A plain .noinit lands in SRAM_DTC on the IMX
// linker script (the default noinit region), which is the Mini DTC cliff, so it takes the EXTERNAL_RAM bank.
#if defined(PLATFORM_IMX) && !defined(__ELF__)
static int16_t modFxLine[ModFxCore::kLine]; // the host sims (mach-o has no .noinit section)
#else
static __NOINIT(EXTERNAL_RAM) int16_t modFxLine[ModFxCore::kLine];
#endif

template<int voicesCount>
MixerAndFxs<voicesCount>::MixerAndFxs()
{

    connections.push_back(new AudioConnection(
      &preFxMixer[FxType::kReverb], 0, &polyverb, (int)MixerAndFxChannelType::kLeft));
#ifdef FW_STEREO_SENDS
    // port 1 of the reverb is the side input, not a second copy of the mid
    connections.push_back(new AudioConnection(&sideMixer[FxType::kReverb], 0, &polyverb, 1));
    connections.push_back(new AudioConnection(&sideMixer[FxType::kDelay], 0, &shortDelay, 1));
#else
    connections.push_back(new AudioConnection(
      &preFxMixer[FxType::kReverb], 0, &polyverb, (int)MixerAndFxChannelType::kRight));
#endif

    connections.push_back(new AudioConnection(&preFxMixer[FxType::kDelay], &shortDelay));
#ifdef AUDIO_FX_MUTE
    polyverb.setMuteFeed(&preFxMixer[FxType::kReverb]);
    shortDelay.setMuteFeed(&preFxMixer[FxType::kDelay]);
#ifdef FW_STEREO_SENDS
    polyverb.setMuteFeed2(&sideMixer[FxType::kReverb]);
    shortDelay.setMuteFeed2(&sideMixer[FxType::kDelay]);
#endif
#endif

    for (int channel = 0; channel < (int)MixerAndFxChannelType::kChannelCount; channel++)
    {
        connections.push_back(new AudioConnection(&tracksAndSynthMixer[channel],
                                                  0,
                                                  &tracksAndSendsMixer[channel],
                                                  TrackAndFxsChannels::kDryMixChannel));

        connections.push_back(new AudioConnection(
          &shortDelay, channel, &tracksAndSendsMixer[channel], TrackAndFxsChannels::kDelayChannel));

        connections.push_back(new AudioConnection(
          &polyverb, channel, &tracksAndSendsMixer[channel], TrackAndFxsChannels::kReverbChannel));

        connections.push_back(new AudioConnection(&polyverb, channel, &polyverbRMS[channel], 0));
        connections.push_back(new AudioConnection(&shortDelay, channel, &delayRMS[channel], 0));
        connections.push_back(
          new AudioConnection(&tracksAndSynthMixer[channel], 0, &dryMixRMS[channel], 0));
    }
    // m8g-modfx: the send mixer into the ModFX stream, connected by enableModFx() with the rest of the ModFX path
    modSendLink = new AudioConnection(&modMixer, 0, &modFx, 2, false);
    for (int i = 0; i < kSendsInputsCount; i++)
    {
        // twice: gain() ramps from the previous value, one call would leave a unity to 0 ramp on the first block of every voice (a send)
        modMixer.gain(i, 0.0f);
        modMixer.gain(i, 0.0f);
    }
    modFx.init(modFxLine);
    // out of update_all until enableModFx(): the audio block runs the streams it ran before the ModFX work, no more
    modUpdatePrev = AudioStream::detachTail(&modMixer, &modFx);
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kSendsInputsCount>* MixerAndFxs<voicesCount>::getPreFxMixer(
  FxType type)
{
    return &preFxMixer[type];
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kTracksAndSynthVoices>*
MixerAndFxs<voicesCount>::getTracksMixer(MixerAndFxChannelType channel)
{
    return &tracksAndSynthMixer[(int)channel];
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kTrackAndSendsMixerInputs>*
MixerAndFxs<voicesCount>::getTracksAndSendsMixer(MixerAndFxChannelType channel)
{
    return &tracksAndSendsMixer[(int)channel];
}

template<int voicesCount>
AudioEffectShortDelay* MixerAndFxs<voicesCount>::getDelay()
{
    return &shortDelay;
}

template<int voicesCount>
AudioEffectPolyverb* MixerAndFxs<voicesCount>::getPolyverb()
{
    return &polyverb;
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getDelayRMS(MixerAndFxChannelType channel)
{
    return &delayRMS[(int)channel];
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getPolyverbRMS(MixerAndFxChannelType channel)
{
    return &polyverbRMS[(int)channel];
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getDryMixRMS(MixerAndFxChannelType channel)
{
    return &dryMixRMS[(int)channel];
}

#ifdef FEATURE_SYNTH
template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getSynthRMS(int synthIdx, MixerAndFxChannelType channel)
{
    return &synthRMS[synthIdx][(int)channel];
}
#endif

// m8g-modfx: the first non zero FX 61 send puts the ModFX stream into the graph. Until then the master mix runs as before the ModFX
// work (tracks and sends mixer straight into the master insert or the limiters, the stream and the send mixer out of update_all): no
// extra cost in the audio block, and the open synth note-on admission, which reads the block cycles, decides as it did. It stays in the
// graph until a restart (AudioConnection::disconnect() drops a queued block without a release)
template<int voicesCount>
void MixerAndFxs<voicesCount>::enableModFx()
{
    if (modFxOn || masterLink[0] == nullptr || masterLink[1] == nullptr || modOutLink[0] == nullptr || modOutLink[1] == nullptr)
        return;
    modFxOn = true;
    if (modUpdatePrev != nullptr)
        AudioStream::rejoinAfter(modUpdatePrev, &modMixer, &modFx); // first: connect() reads the update order
    modOutLink[0]->connect(); // the stream's outputs first: until the master links move it receives nothing and transmits nothing
    modOutLink[1]->connect();
    modSendLink->connect();
    masterLink[0]->retarget(&modFx, 0); // the stream is updated after the tracks and sends mixer and before the output: no added latency
    masterLink[1]->retarget(&modFx, 1);
}

template class MixerAndFxs<8>;
