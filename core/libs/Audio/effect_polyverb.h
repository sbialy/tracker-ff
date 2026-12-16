// Copyright 2020 Wojciech Jakóbczyk (jakobczyk.woj@gmail.com)

#include "AudioStream.h"

#include "reverb.h"
#include "stereo_sends.h"
#ifdef AUDIO_FX_MUTE
#include "fx_mute_gate.h"
#endif

class AudioEffectPolyverb : public AudioStream
{
  public:
    AudioEffectPolyverb();
    ~AudioEffectPolyverb();
    virtual void update(void);

    // Reset/clear buffers
    void reset();

    // Does reverb still produce sound

    // Set threshold of activity check (sample value)
    void setActiveThreshold(float threshold);

    // Wet/dry ratio, 1.0 full wet
    void setAmount(float amount) { reverb.SetAmount(amount); }

    // Decay time, 1.0 infinite
    void setTime(float time) { reverb.SetTime(time); }

    // gapfill-g12 XRZ freeze: 0 lets nothing new into the reverb, 0.1 is the constructor's
    void setInputGain(float gain) { reverb.SetInputGain(gain); }
    float getTime() const { return reverb.GetTime(); }
    float getLP() const { return reverb.GetLP(); }
    float getInputGain() const { return reverb.GetInputGain(); }
    // High frequency damping, 0-1
    void setDamp(float damp) { reverb.SetLP(damp); }

    // Delay lines diffusion ratio, 0-1
    void SetDiffusion(float diffusion) { reverb.SetDiffusion(diffusion); }

    // Predelay length, 0-1
    void SetPredelayLength(float length) { reverb.SetPredelayLength(length); }

    // main loop against the audio interrupt (upstream CE 1.1 02387867): no line access moves across the flag
    void blockUpdate()
    {
        isBlockedUpdate = true;
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
    }

    void unblockUpdate()
    {
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        isBlockedUpdate = false;
    }

#ifdef AUDIO_FX_MUTE
    // Mixer Mute (fx_mute_gate.h): feed is the send mixer, muted the project's reverbMute
    void setMuteFeed(AudioStream* feed) { muteGate.setFeed(feed); }
#ifdef FW_STEREO_SENDS
    void setMuteFeed2(AudioStream* feed) { muteGate.setFeed2(feed); }
#endif
    void setMuted(bool muted) { muteGate.setMuted(muted, this); }
    bool isMuted() const { return muteGate.muted(); }
    void cutMuteRing() { muteGate.cutRing(); }
    bool isMuteAsleep() const { return muteGate.asleep(); }
#endif

  private:
#if defined(AUDIO_FX_MUTE) && !defined(AUDIO_NULL_IS_SILENCE)
    // a block of zeros for a missing input while muted (update), nullptr when the pool is empty
    audio_block_t* allocateZeroed();
#endif
#if defined(AUDIO_FX_MUTE) && defined(PLATFORM_IMX)
    // the rare mute paths of update, out of line in flash (SRAM_ITC room)
    void muteSleepSlow(uint8_t muteStep);
    void muteFadeSlow(audio_block_t* left, audio_block_t* right);
#endif
    audio_block_t* inputQueueArray[2];
    Reverb reverb;
    uint16_t* buffer;
    volatile bool isBlockedUpdate;
#ifdef AUDIO_FX_MUTE
    FxMuteGate muteGate;
#endif
};
