#ifndef LIBS_AUDIO_EFFECT_BITDEPTH_H_
#define LIBS_AUDIO_EFFECT_BITDEPTH_H_
#include "AudioStream.h"
#include "track_eq.h"

class AudioBitDepth : public AudioStream
{
  public:
    AudioBitDepth(void)
      : AudioStream(1, &inputQueueArray)
    {
    }
    virtual void update(void);
    void setBitDepth(uint8_t val);
    // The per track EQ (track_eq.h): the voice whose track EQ this chain runs and the slot of its filter state (IMX: voice x 2 + channel), -1 = none
    void setEqVoice(int8_t v, int8_t slot)
    {
        eqVoice = v;
        eqSlot = slot;
    }

    // the Tracker+ and Mini voice mirror (AudioVoice.h): the per track EQ tail of the two channels of a voice
    bool sameStateAs(const AudioBitDepth& o) const
    {
        if (eqLive != o.eqLive)
            return false;
        if (!eqLive)
            return true;
        const trackeq::State& a = trackeq::g_state[eqSlot];
        const trackeq::State& b = trackeq::g_state[o.eqSlot];
        for (int i = 0; i < trackeq::kMaxActive; i++)
            if (a.s1[i] != b.s1[i] || a.s2[i] != b.s2[i])
                return false;
        return true;
    }
    void copyStateFrom(const AudioBitDepth& o)
    {
        if (eqSlot >= 0)
            trackeq::g_state[eqSlot] = o.eqSlot >= 0 ? trackeq::g_state[o.eqSlot] : trackeq::State{};
        eqLive = o.eqLive && eqSlot >= 0;
    }

  private:
    uint8_t bitDepth = 16;
    uint32_t bitCrusherMask = 0;
    int8_t eqVoice = -1;
    int8_t eqSlot = -1;
    bool eqLive = false;   // trackeq::g_state[eqSlot] holds a tail, zeroed when the voice goes idle or the track goes flat
    audio_block_t* inputQueueArray;
};

#endif /* LIBS_AUDIO_EFFECT_BITDEPTH_H_ */
