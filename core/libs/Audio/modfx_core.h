#pragma once
// m8g-modfx: the DSP of the ModFX send (Chorus, Phaser, Flanger, Comb), no AudioStream so the host test (synth-open/tools/modfx_test.cpp)
// runs it as it is. One mono send in, a stereo wet return out, added onto the dry mix by AudioEffectModFx (effect_modfx.h).
// The delay line is 2048 int16 samples (4 KB, 46 ms at 44.1 kHz), in the SDRAM on the MK66 (MixerAndFxs.cpp), shared by every type.
// A missing send block is silence: the return rings out for kTailBlocks blocks, then the line is zeroed once and process() costs nothing.
#include <stdint.h>

struct ModFxCore
{
    enum Type : uint8_t
    {
        kChorus,
        kPhaser,
        kFlanger,
        kComb,
        kTypes
    };
    static constexpr int kLine = 2048; // a power of 2
    static constexpr uint32_t kMask = kLine - 1;
    static constexpr int kTailBlocks = 200; // 580 ms of 128 samples: the comb feedback (0.75 a 7 ms pass) is below 1 LSB well before

    int16_t* line = nullptr;
    uint32_t w = 0;
    float phase = 0.0f; // the LFO, 0..1
    float ap[4] = {};   // the phaser allpass states
    float fb = 0.0f;    // the phaser feedback
    uint16_t tail = 0;
    uint8_t type = kChorus;
    float ret = 1.0f;  // gapfill-g12 VMX: the return volume
    bool dirty = true; // the line holds old or uninitialised data: zeroed by the first block with a send (never in a static constructor,
                       // the SDRAM is not up then, kb SDRAM static init)

    void init(int16_t* buf)
    {
        line = buf;
        dirty = true;
        tail = 0;
    }
    void reset()
    {
        dirty = false;
        for (int i = 0; i < kLine; i++)
            line[i] = 0;
        w = 0;
        phase = 0.0f;
        ap[0] = ap[1] = ap[2] = ap[3] = 0.0f;
        fb = 0.0f;
        tail = 0;
    }
    // FX 62 (ModFX type): a new type starts from a clean line, the last type stays latched
    void setType(uint8_t t)
    {
        if (t >= kTypes)
            t = kTypes - 1;
        if (t != type)
        {
            type = t;
            dirty = true;
            tail = 0;
        }
    }
    bool active() const { return tail != 0; }

    static inline int16_t sat(float v) { return v > 32767.0f ? int16_t(32767) : (v < -32768.0f ? int16_t(-32768) : int16_t(v)); }
    inline float tap(float d) const
    {
        const int di = int(d);
        const float f = d - float(di);
        const float s0 = line[(w - uint32_t(di)) & kMask];
        const float s1 = line[(w - uint32_t(di) - 1u) & kMask];
        return s0 + f * (s1 - s0);
    }

    // in: the mono send block (nullptr = silence), l and r: the dry blocks, the return is added onto them. false: nothing done (idle)
    bool process(const int16_t* in, int16_t* l, int16_t* r, int n)
    {
        if (in != nullptr)
        {
            if (dirty)
                reset();
            tail = kTailBlocks;
        }
        else if (tail == 0)
            return false;
        else if (--tail == 0)
        {
            dirty = true; // rung out: the next send starts from a clean line, the blocks until then cost nothing
            return false;
        }
        static constexpr float kRate[kTypes] = { 0.6f / 44100.0f, 0.4f / 44100.0f, 0.25f / 44100.0f, 0.0f };
        const float dp = kRate[type];
        const float rg = ret; // gapfill-g12 VMX return volume, 1.0 multiplies exactly
        for (int i = 0; i < n; i++)
        {
            const float x = in != nullptr ? float(in[i]) : 0.0f;
            const float tri = phase < 0.5f ? 4.0f * phase - 1.0f : 3.0f - 4.0f * phase; // -1..1
            phase += dp;
            if (phase >= 1.0f)
                phase -= 1.0f;
            float yl, yr;
            switch (type)
            {
                case kChorus: // two taps around 15 ms, +-5 ms in opposite directions: the width
                    line[w] = sat(x);
                    yl = 0.7f * tap(661.0f + 220.0f * tri);
                    yr = 0.7f * tap(661.0f - 220.0f * tri);
                    break;
                case kPhaser:
                { // 4 first order allpasses, the coefficient swept by the LFO, 0.5 feedback
                    const float a = 0.8f + 0.15f * tri;
                    float u = x + 0.5f * fb;
                    for (int k = 0; k < 4; k++)
                    {
                        const float y = ap[k] - a * u;
                        ap[k] = u + a * y;
                        u = y;
                    }
                    fb = u;
                    yl = u;
                    yr = -u;
                    break;
                }
                case kFlanger: // 1..4 ms, 0.6 feedback
                {
                    const float y = tap(44.0f + 66.0f * (1.0f + tri));
                    line[w] = sat(x + 0.6f * y);
                    yl = y;
                    yr = y;
                    break;
                }
                default: // kComb: a fixed 7 ms comb, 0.75 feedback
                {
                    const float y = line[(w - 309u) & kMask];
                    line[w] = sat(x + 0.75f * y);
                    yl = y;
                    yr = y;
                    break;
                }
            }
            w = (w + 1u) & kMask;
            l[i] = sat(float(l[i]) + rg * yl);
            r[i] = sat(float(r[i]) + rg * yr);
        }
        return true;
    }
};
