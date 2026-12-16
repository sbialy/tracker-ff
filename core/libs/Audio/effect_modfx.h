#pragma once
// m8g-modfx: the ModFX send stream. Inputs 0 and 1 are the dry master mix (tracks and sends mixer L and R), input 2 the mono ModFX send
// (MixerAndFxs modMixer, the FX 61 send of each track). Outputs 0 and 1: the mix with the ModFX return added. No send and a rung out
// return: the dry blocks pass on untouched (no copy, no DSP), so a project that never uses FX 61 sounds bit identical.
#include "AudioStream.h"
#include "modfx_core.h"

class AudioEffectModFx : public AudioStream
{
  public:
    AudioEffectModFx() : AudioStream(3, inputQueueArray) {}
    void init(int16_t* lineBuffer) { core.init(lineBuffer); }
    void setType(uint8_t t) { core.setType(t); }
    void clear() { core.dirty = true; core.tail = 0; } // a render with the ModFX bypassed: no tail of the live playing runs into it
    uint8_t getType() const { return core.type; }
    // gapfill-g12 VMX: the return volume (1 = full, the default, bit identical to no VMX)
    void setReturn(float g) { core.ret = g; }
    float getReturn() const { return core.ret; }

    virtual void update(void)
    {
        audio_block_t* send = receiveReadOnly(2);
        if (send != nullptr && silent(send))
        {
            release(send); // a block of zeros is no send (builds without AUDIO_NULL_IS_SILENCE transmit those from a 0 gain mixer)
            send = nullptr;
        }
        if (send == nullptr && !core.active())
        {
            pass(0);
            pass(1);
            return;
        }
        audio_block_t* l = receiveWritable(0);
        audio_block_t* r = receiveWritable(1);
        if (l == nullptr)
            l = zeroed();
        if (r == nullptr)
            r = zeroed();
        if (l != nullptr && r != nullptr)
            core.process(send ? send->data : nullptr, l->data, r->data, AUDIO_BLOCK_SAMPLES);
        if (send)
            release(send);
        if (l)
        {
            transmit(l, 0);
            release(l);
        }
        if (r)
        {
            transmit(r, 1);
            release(r);
        }
    }

  private:
    static bool silent(const audio_block_t* b)
    {
        const uint32_t* p = (const uint32_t*)b->data;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES / 2; i++)
            if (p[i] != 0)
                return false;
        return true;
    }
    void pass(int ch)
    {
        audio_block_t* b = receiveReadOnly(ch);
        if (b)
        {
            transmit(b, ch);
            release(b);
        }
    }
    audio_block_t* zeroed()
    {
        audio_block_t* b = allocate();
        if (b)
            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
                b->data[i] = 0;
        return b;
    }
    ModFxCore core;
    audio_block_t* inputQueueArray[3];
};
