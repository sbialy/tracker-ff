// DJF: the one knob DJ filter of the master bus (M8 style). One stereo state variable filter (TPT, zero delay feedback) with a
// resonance: the knob (0..255) is a low-pass below the centre 128, a high-pass above it, and 128 is off. The filter type (DJT, G13) swaps one
// side for a band stop: LP:HP (the default), LP:BANDSTOP (low-pass below, band stop above) and BANDSTOP:HP. This header is the whole DSP
// and the control state, with no dependency on the audio library, so the host test (synth-open/tools/djf_sim.sh) runs the same code
// as the firmware. The AudioStream node is in DjFilter.h.
//
// Copyright (c) 2026 Marcin Spoczynski
#pragma once

#include <math.h>
#include <stdint.h>

namespace djf
{

constexpr float kFs = 44117.64706f; // AUDIO_SAMPLE_RATE_EXACT
constexpr int kBlock = 128;
constexpr uint8_t kOff = 128; // knob value: the filter is out of the signal path
constexpr uint8_t kResDefault = 0;
constexpr uint8_t kTypes = 3; // DJT: 0 LP:HP, 1 LP:BANDSTOP, 2 BANDSTOP:HP

// The control state. Writers: the main loop (MIDI CC, UI) and the sequencer tick (DJF step FX), the reader is the audio node, one byte
// each, so nothing needs a lock. The step FX value wins over the knob while a pattern plays (seqOn), Stop gives the knob back.
struct Control
{
    volatile uint8_t knob;
    volatile uint8_t seq;
    volatile uint8_t seqOn;
    volatile uint8_t res;
    volatile uint8_t type;
};
inline Control g_ctl = {kOff, kOff, 0, kResDefault, 0}; // constant initialised: no static constructor (SDRAM boot hang rule)

// The firmware node is out of the audio graph until the first knob value off the centre (AudioOutput::enableDjf), so a project that
// never moves the filter runs the base audio block. g_wake is that hook, nullptr in the host test and once the node is in
inline void (*g_wake)() = nullptr; // constant initialised (SDRAM boot hang rule)
inline void wakeFor(uint8_t v)
{
    if (v != kOff && g_wake != nullptr)
        g_wake();
}
inline uint8_t target(const Control& c) { return c.seqOn ? c.seq : c.knob; }
inline void setKnob(uint8_t v)
{
    wakeFor(v);
    g_ctl.knob = v;
}
inline void setRes(uint8_t v) { g_ctl.res = v; }
inline void setType(uint8_t v) { g_ctl.type = v < kTypes ? v : 0; }
inline void setSeq(uint8_t v)
{
    wakeFor(v);
    g_ctl.seq = v;
    g_ctl.seqOn = 1;
}
inline void clearSeq() { g_ctl.seqOn = 0; }
inline void resetAll()
{
    g_ctl.knob = kOff;
    g_ctl.seqOn = 0;
    g_ctl.res = kResDefault;
    g_ctl.type = 0;
}
// MIDI CC 0..127 to the knob: 64 is the centre (off), 0 the lowest low-pass, 127 the highest high-pass
inline uint8_t knobFromCc(uint8_t cc)
{
    return cc == 64 ? uint8_t(kOff) : uint8_t((cc * 255u + 63u) / 127u);
}
inline uint8_t resFromCc(uint8_t cc) { return uint8_t((cc * 255u + 63u) / 127u); }

// Block coefficients of one knob position. pos is the (smoothed) knob, 0..255. active is false inside the dead zone around 128.
enum Mode : uint8_t { kLp, kHp, kBs };
struct Coef
{
    float a1, a2, a3, k;
    Mode mode;
    bool active;
};

constexpr float kLpOpenHz = 18000.0f; // the low-pass at knob 127
constexpr float kLpClosedHz = 40.0f;  // at knob 0
constexpr float kHpOpenHz = 20.0f;    // the high-pass at knob 129
constexpr float kHpClosedHz = 8000.0f; // at knob 255
constexpr float kKMax = 1.4142f;      // 1 / Q of the flat setting, Q 0.707
constexpr float kKMin = 0.25f;        // Q 4 (+12 dB peak) at resonance 255, the filter is after the limiter and clips above full scale

// The band stop: the notch of the same state variable filter (input minus k times the band pass), centred on the frequency the knob sets for that
// side (the low side sweeps it from 18 kHz at the centre down to 40 Hz, the high side from 20 Hz up to 8 kHz), so it starts out of the audio band
// at the centre like the other two shapes. The resonance narrows the notch (k from 1.41 to 0.25). Not measured on an M8 (no reference): own design
inline void makeCoef(Coef& c, float pos, uint8_t res, uint8_t type = 0)
{
    const bool hp = pos > 128.0f;
    c.mode = (type == 1 && hp) || (type == 2 && !hp) ? kBs : (hp ? kHp : kLp);
    c.active = pos <= 127.5f || pos >= 128.5f;
    float fc;
    if (!hp)
    {
        float x = (127.0f - pos) * (1.0f / 127.0f);
        x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
        fc = kLpOpenHz * expf(-x * logf(kLpOpenHz / kLpClosedHz));
    }
    else
    {
        float x = (pos - 128.0f) * (1.0f / 127.0f);
        x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
        fc = kHpOpenHz * expf(x * logf(kHpClosedHz / kHpOpenHz));
    }
    const float g = tanf(3.14159265f * fc / kFs);
    const float k = kKMax - (kKMax - kKMin) * (float(res) * (1.0f / 255.0f));
    c.k = k;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
}

struct State
{
    float ic1[2], ic2[2];
    void reset() { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f; }
    bool quiet() const
    {
        const float e = 0.3f; // below a third of an int16 step
        return fabsf(ic1[0]) < e && fabsf(ic1[1]) < e && fabsf(ic2[0]) < e && fabsf(ic2[1]) < e;
    }
};

#if defined(__arm__) && defined(__ARM_FP)
// Float (int16 units) to int16: truncate (VCVT saturates to int32), then SSAT to 16 bits.
inline int16_t toS16(float y)
{
    int32_t v = (int32_t)y;
    __asm__("ssat %0, #16, %0" : "+r"(v));
    return (int16_t)v;
}
#else
inline int16_t toS16(float y)
{
    float v = y;
    v = v < -32768.0f ? -32768.0f : (v > 32767.0f ? 32767.0f : v);
    return (int16_t)(int32_t)v;
}
#endif

// The knob smoothing, once a block: the position follows the target in about 8 ms (3 blocks), then snaps. Returns the new position.
inline float smooth(float pos, uint8_t tgt)
{
    const float d = float(tgt) - pos;
    if (d > -0.25f && d < 0.25f) return float(tgt);
    return pos + d * 0.4f;
}

// Processes l[] and r[] (kBlock int16 each) in place with the coefficients of the block. The filter is linear, so it runs in int16 units
// (no scaling to 1.0 and back).
template <Mode M>
inline void run(const Coef& c, State& st, int16_t* l, int16_t* r)
{
    const float a1 = c.a1, a2 = c.a2, a3 = c.a3, k = c.k;
    float s1l = st.ic1[0], s2l = st.ic2[0], s1r = st.ic1[1], s2r = st.ic2[1];
    for (int i = 0; i < kBlock; ++i)
    {
        const float xl = float(l[i]), xr = float(r[i]);
        const float v3l = xl - s2l, v3r = xr - s2r;
        const float v1l = a1 * s1l + a2 * v3l, v1r = a1 * s1r + a2 * v3r;
        const float v2l = s2l + a2 * s1l + a3 * v3l, v2r = s2r + a2 * s1r + a3 * v3r;
        s1l = 2.0f * v1l - s1l;
        s1r = 2.0f * v1r - s1r;
        s2l = 2.0f * v2l - s2l;
        s2r = 2.0f * v2r - s2r;
        l[i] = toS16(M == kHp ? xl - k * v1l - v2l : (M == kBs ? xl - k * v1l : v2l));
        r[i] = toS16(M == kHp ? xr - k * v1r - v2r : (M == kBs ? xr - k * v1r : v2r));
    }
    // no denormals in the state
    st.ic1[0] = fabsf(s1l) < 1e-20f ? 0.0f : s1l;
    st.ic1[1] = fabsf(s1r) < 1e-20f ? 0.0f : s1r;
    st.ic2[0] = fabsf(s2l) < 1e-20f ? 0.0f : s2l;
    st.ic2[1] = fabsf(s2r) < 1e-20f ? 0.0f : s2r;
}
inline void process(const Coef& c, State& st, int16_t* l, int16_t* r)
{
    if (c.mode == kHp)
        run<kHp>(c, st, l, r);
    else if (c.mode == kBs)
        run<kBs>(c, st, l, r);
    else
        run<kLp>(c, st, l, r);
}

} // namespace djf
