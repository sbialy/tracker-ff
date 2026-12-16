#ifndef AUDIOENGINE_MIXERANDFXS_H_
#define AUDIOENGINE_MIXERANDFXS_H_
#include "Audio.h"
#include "stereo_sends.h"
#include "effect_modfx.h"

enum struct MixerAndFxChannelType
{
    kLeft,
    kRight,
    kChannelCount
};

template<int voicesCount>
class MixerAndFxs
{
  public:
    enum FxType
    {
        kDelay,
        kReverb,
        kFxCount
    };

    enum TrackAndFxsChannels
    {
        kDryMixChannel,
        kDelayChannel,
        kReverbChannel,
        kInputChannel
    };

    static constexpr int kExternalInputsCount = 1;
#ifndef PLATFORM_IMX
#ifdef FEATURE_SYNTH_OPEN
    // MK66 with the open synth: tracks, external inputs, then one send input per synth part
    static constexpr int kFirstSynthSendInput = 2 * kExternalInputsCount + voicesCount;
    static constexpr int kSendsInputsCount = kFirstSynthSendInput + kSynthParts;
#else
    static constexpr int kFirstSynthSendInput = 2 * kExternalInputsCount + voicesCount;
    static constexpr int kSendsInputsCount = 2 * kExternalInputsCount + voicesCount;
#endif
#else
    // Tracker+ layout: left and right send input per track, external inputs, then the synth parts
    static constexpr int kFirstSynthSendInput = 2 * kExternalInputsCount + 2 * voicesCount;
    static constexpr int kSendsInputsCount = kFirstSynthSendInput + kSynthParts;
#endif
    static constexpr int kTrackMixerOutputsCount = 1;
    static constexpr int kTrackAndSendsMixerInputs =
      kTrackMixerOutputsCount + kExternalInputsCount + FxType::kFxCount;
    static constexpr int kTracksAndSynthVoices = voicesCount + kSynthParts;

    MixerAndFxs();
    AudioMixer<kSendsInputsCount>* getPreFxMixer(FxType type);
#ifdef FW_STEREO_SENDS
    // the side (L - R) / 2 send mixer of an FX (stereo_sends.h)
    AudioMixer<kSendsInputsCount>* getSideMixer(FxType type) { return &sideMixer[type]; }
#endif
    AudioMixer<kTracksAndSynthVoices>* getTracksMixer(MixerAndFxChannelType channel);
    AudioMixer<kTrackAndSendsMixerInputs>* getTracksAndSendsMixer(MixerAndFxChannelType channel);
    AudioEffectShortDelay* getDelay();
    AudioEffectPolyverb* getPolyverb();
    // m8g-modfx: the mono ModFX send mixer (one input per track, the FX 61 send) and the ModFX stream after the tracks and sends mixer
    AudioMixer<kSendsInputsCount>* getModMixer() { return &modMixer; }
    AudioEffectModFx* getModFx() { return &modFx; }
    // the voice to send mixer connection of a track, made unconnected (audioEngine::connectVoiceToMixer). modSendGain() connects it at
    // the first non zero gain and keeps it (AudioConnection::disconnect() drops a queued block without a release), so a project without
    // FX 61 runs the base graph: no extra reference on the voice blocks, the same pool use, bit identical output
    void setModSend(int track, AudioConnection* c)
    {
        if (track >= 0 && track < kSendsInputsCount)
            modSend[track] = c;
    }
    // The render send bypass (mtAudioExport, G13 Render Options): while on, no track sends to the ModFX (FX 61 and the project base included) and the
    // tail of the live playing is cleared. Off: the caller puts the base send back (modfxbase::apply)
    void setModBypass(bool on)
    {
        modBypass = on;
        if (!on)
            return;
        for (int i = 0; i < kSendsInputsCount; i++)
        {
            modMixer.gain(i, 0.0f);   // twice: gain() ramps from the previous value
            modMixer.gain(i, 0.0f);
        }
        modFx.clear();
    }
    void modSendGain(int track, float g)
    {
        if (track < 0 || track >= kSendsInputsCount)
            return;
        if (modBypass)
            g = 0.0f;
        if (g != 0.0f)
        {
            enableModFx();
            if (modSend[track] != nullptr && !modSend[track]->connected())
                modSend[track]->connect();
        }
        modMixer.gain(track, g);
    }
    // the master mix links (tracks and sends mixer L / R into the master insert or the limiters, connected) and the ModFX stream
    // outputs to the same inputs (not connected), audioEngine::connectMixerToOutput
    void setModFxLinks(AudioConnection* master0, AudioConnection* master1, AudioConnection* out0, AudioConnection* out1)
    {
        masterLink[0] = master0;
        masterLink[1] = master1;
        modOutLink[0] = out0;
        modOutLink[1] = out1;
    }
    void enableModFx();
    bool modFxEnabled() const { return modFxOn; }
    AudioAnalyzeRMS* getDelayRMS(MixerAndFxChannelType channel);
    AudioAnalyzeRMS* getPolyverbRMS(MixerAndFxChannelType channel);
    AudioAnalyzeRMS* getDryMixRMS(MixerAndFxChannelType channel);
#ifdef AUDIO_FX_MUTE
    // The Mixer's Mute of the FX (fx_mute_gate.h), audio interrupt before update_all: the FX follow the effective mute (the project's
    // flag, or the USB 8+3 auto mute override). A muted FX rings out its tail (every send into it is 0 already), then it and its send mixer
    // leave update_all. autoMuted: no ring, the fade starts at once.
    void syncFxMute(bool delayMuted, bool reverbMuted, bool autoMuted = false)
    {
        if (shortDelay.isMuted() != delayMuted)
            shortDelay.setMuted(delayMuted);
        if (polyverb.isMuted() != reverbMuted)
            polyverb.setMuted(reverbMuted);
        if (autoMuted)
        {
            shortDelay.cutMuteRing();
            polyverb.cutMuteRing();
        }
    }
#endif
#ifdef FEATURE_SYNTH
    AudioAnalyzeRMS* getSynthRMS(int synthIdx, MixerAndFxChannelType channel);
#endif

  private:
    AudioMixer<kSendsInputsCount> preFxMixer[FxType::kFxCount];
#ifdef FW_STEREO_SENDS
    AudioMixer<kSendsInputsCount> sideMixer[FxType::kFxCount];
#endif
    AudioMixer<kTracksAndSynthVoices>
      tracksAndSynthMixer[(int)MixerAndFxChannelType::kChannelCount];
    AudioMixer<kTrackAndSendsMixerInputs>
      tracksAndSendsMixer[(int)MixerAndFxChannelType::kChannelCount];

    AudioAnalyzeRMS delayRMS[(int)MixerAndFxChannelType::kChannelCount];
    AudioAnalyzeRMS polyverbRMS[(int)MixerAndFxChannelType::kChannelCount];
    AudioAnalyzeRMS dryMixRMS[(int)MixerAndFxChannelType::kChannelCount];
#ifdef FEATURE_SYNTH
    AudioAnalyzeRMS synthRMS[kSynthParts][(int)MixerAndFxChannelType::kChannelCount];
#endif

    AudioEffectShortDelay shortDelay;
    AudioEffectPolyverb polyverb;
    AudioMixer<kSendsInputsCount> modMixer; // m8g-modfx: every gain 0 until an FX 61 step
    AudioEffectModFx modFx;
    AudioConnection* modSend[kSendsInputsCount] = {};
    AudioConnection* modSendLink = nullptr;
    AudioConnection* masterLink[2] = {};
    AudioConnection* modOutLink[2] = {};
    bool modFxOn = false;
    bool modBypass = false;
    AudioStream* modUpdatePrev = nullptr; // the stream before modMixer in update_all while the ModFX path is out of it

    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_MIXERANDFXS_H_ */
