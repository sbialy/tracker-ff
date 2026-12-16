#pragma once
// The DJ filter node of the master bus: after the limiters, before the final mixer (AudioOutput). The DSP and the control state are in
// djf_dsp.h. At the centre knob position the node hands the blocks on untouched (no copy, no CPU, bit exact).

#include "AudioStream.h"
#include "djf_dsp.h"

class AudioEffectDjf : public AudioStream
{
  public:
    AudioEffectDjf()
      : AudioStream(2, inputQueueArray)
    {
        st_.reset();
    }
    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
    float pos_ = float(djf::kOff); // the smoothed knob
    djf::Coef coef_ = {};
    djf::State st_;
    bool wasActive_ = false;
};
