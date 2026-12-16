#ifndef AUDIOENGINE_AUDIOVOICE_H_
#define AUDIOENGINE_AUDIOVOICE_H_
#include "Audio.h"

#ifdef PLATFORM_IMX
// CE 1.1 piece 4, gated (stereoMirrorGate.h): a mono sample runs the left chain only. AudioMonoSplit sits between the two players and
// the bit depth stages and holds the right player block back while the gate allows, AudioStereoMirror sits after the two filters and
// gives the left filter block to both channels while the split holds. The right player keeps running (its envelope, glide and
// position stay live, so the mirror can end at any period), the right bit depth, EQ and filter are skipped.
class AudioMonoSplit : public AudioStream
{
  public:
    AudioMonoSplit()
      : AudioStream(2, inputQueueArray)
    {
    }
    void bind(AudioPlayMemory* players, AudioBitDepth* bitDepths, AudioFilterStateVariable* filters)
    {
        player = players;
        bitDepth = bitDepths;
        filter = filters;
    }
    bool isMirrored() const { return latched; }
    virtual void update() override;

  private:
    audio_block_t* inputQueueArray[2];
    AudioPlayMemory* player = nullptr;
    AudioBitDepth* bitDepth = nullptr;
    AudioFilterStateVariable* filter = nullptr;
    bool latched = false;
};

class AudioStereoMirror : public AudioStream
{
  public:
    AudioStereoMirror()
      : AudioStream(2, inputQueueArray)
    {
    }
    void bind(const AudioMonoSplit* s) { split = s; }
    virtual void update() override;

  private:
    audio_block_t* inputQueueArray[2];
    const AudioMonoSplit* split = nullptr;
};
#endif

class AudioVoice
{
  public:
    enum EnvelopeGeneratorType
    {
        kFilter,
        kWavetablePosition,
        kGranularLength = kWavetablePosition,
        kGranularPosition,
        kPanning,
        kFinetune,
        kEnvelopeGeneratorCount
    };

#ifdef PLATFORM_IMX
    enum VoiceChannels
    {
        kLeft,
        kRight,
        kChannelsCount
    };
#endif

    AudioVoice();
#ifndef PLATFORM_IMX
    AudioPlayMemory* getMemoryPlayer();
    AudioBitDepth* getBitDepth();
    AudioFilterStateVariable* getFilter();
    AudioAmplifier* getAmplifier();
    MonoToStereo* getMonoToStereo();
    AudioAnalyzeRMS* getRMS();
#else
    AudioPlayMemory* getMemoryPlayer(VoiceChannels channel);
    AudioBitDepth* getBitDepth(VoiceChannels channel);
    AudioFilterStateVariable* getFilter(VoiceChannels channel);
    AudioAmplifier* getAmplifier(VoiceChannels channel);
    AudioAmplifier* getPanningAmplifier(VoiceChannels channel);
    AudioAnalyzeRMS* getRMS(VoiceChannels channel);
    // the filter output of each channel (output index = VoiceChannels): the right one is the left filter while the mirror holds
    AudioStream* getFilterOutput() { return &stereoMirror; }
    bool isMirrored() const { return monoSplit.isMirrored(); }
#endif
    envelopeGenerator* getEnvelopeGenerator(EnvelopeGeneratorType type);

  private:
#ifndef PLATFORM_IMX
    AudioPlayMemory memoryPlayer;
    AudioBitDepth bitDepth;
    AudioFilterStateVariable filter;
    AudioAmplifier amplifier;
    MonoToStereo monoToStereo;
    AudioAnalyzeRMS rms;
#else
    // declaration order = update order: the split after the players, the mirror after the filters
    AudioPlayMemory memoryPlayer[VoiceChannels::kChannelsCount];
    AudioMonoSplit monoSplit;
    AudioBitDepth bitDepth[VoiceChannels::kChannelsCount];
    AudioFilterStateVariable filter[VoiceChannels::kChannelsCount];
    AudioStereoMirror stereoMirror;
    AudioAmplifier amplifier[VoiceChannels::kChannelsCount];
    AudioAmplifier panningAmplifier[VoiceChannels::kChannelsCount];
    AudioAnalyzeRMS rms[VoiceChannels::kChannelsCount];
#endif

    envelopeGenerator envelope[kEnvelopeGeneratorCount];
    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_AUDIOVOICE_H_ */
