#include "track_eq.h"

#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef AUDIO_SAMPLE_RATE_EXACT
#define AUDIO_SAMPLE_RATE_EXACT 44117.64706f
#endif
#if defined(__arm__) && defined(__ARM_FEATURE_SAT)
#include <arm_acle.h>
#endif
// The hot loops live where the rest of the audio core lives (config.h): AUDIO_CORE_RAM on MK66 (the hot set tag) and SRAM_ITC on IMX when
// TRACK_EQ_ITC is 1, else AUDIO_CORE_RAM_COLD (QSPI on IMX). The host sim and the cycle bench build without either
#ifndef TRACK_EQ_ITC
#define TRACK_EQ_ITC 1
#endif
#if defined(__arm__) && !defined(TRACK_EQ_BENCH)
#include "config.h"
#if TRACK_EQ_ITC
#define TRACK_EQ_HOT AUDIO_CORE_RAM
#else
#define TRACK_EQ_HOT AUDIO_CORE_RAM_COLD
#endif
#else
#define TRACK_EQ_HOT
#endif
// IMX: the EQ state is new state, it goes to the external RAM with no init (zeroed by init(), called from audioEngine::init after the SDRAM is up)
#if defined(PLATFORM_IMX) && defined(__arm__) && !defined(TRACK_EQ_BENCH)
#include <cr_section_macros.h>
#define TRACK_EQ_STATE __NOINIT(EXTERNAL_RAM)
#else
#define TRACK_EQ_STATE
#endif

namespace trackeq
{
TRACK_EQ_STATE Track g_track[kTracks];
TRACK_EQ_STATE Params g_params[kTracks];
TRACK_EQ_STATE State g_state[kStates];
TRACK_EQ_STATE volatile uint8_t g_src[kTracks];
// the banks (about 1.7 KB) are read only by a track with a pick: the SDRAM on every image (a plain .noinit is SRAM_DTC on IMX)
#if defined(__arm__) && !defined(TRACK_EQ_BENCH)
#include <cr_section_macros.h>
#define TRACK_EQ_BANKS __NOINIT(EXTERNAL_RAM)   // zeroed by nothing: init() gives every bank its value
#else
#define TRACK_EQ_BANKS
#endif
TRACK_EQ_BANKS Track g_bank[kBanks];
TRACK_EQ_BANKS Params g_bankParams[kBanks];
TRACK_EQ_STATE uint8_t g_pick[kTracks];
TRACK_EQ_STATE volatile uint8_t g_live[kTracks];
namespace
{
TRACK_EQ_STATE volatile uint32_t s_dirty;   // learn(): bit t (0..7) the own EQ of track t, bit 8 + b bank b, designed by tick()
}

namespace
{
constexpr float kQOffsetMax = 3.0f, kFreqTop = 20000.0f;
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int16_t sat16(float y)
{
#if defined(__arm__) && defined(__ARM_FEATURE_SAT)
    return (int16_t)__ssat((int32_t)y, 16);   // vcvt saturates to int32, ssat to int16
#else
    return (int16_t)(y > 32767.0f ? 32767 : (y < -32768.0f ? -32768 : (int32_t)y));
#endif
}

// inlined into process(): GCC drops the section attribute of a template instance, so a run<N> of its own would land in QSPI on IMX (behind a veneer)
template<int N>
__attribute__((always_inline)) inline void run(const Band* b, State& s, int16_t* d, int n)
{
    float s1[N], s2[N];
#pragma GCC unroll 3
    for (int i = 0; i < N; i++) { s1[i] = s.s1[i]; s2[i] = s.s2[i]; }
    for (int j = 0; j < n; j++)
    {
        float x = (float)d[j];
#pragma GCC unroll 3
        for (int i = 0; i < N; i++)
        {
            const float y = b[i].b0 * x + s1[i];
            s1[i] = b[i].b1 * x + b[i].na1 * y + s2[i];
            s2[i] = b[i].b2 * x + b[i].na2 * y;
            x = y;
        }
        d[j] = sat16(x);
    }
#pragma GCC unroll 3
    for (int i = 0; i < N; i++) { s.s1[i] = s1[i]; s.s2[i] = s2[i]; }
}

inline bool typeUsesGain(uint8_t t) { return t == kBell || t == kLowShelf || t == kHighShelf; }
} // namespace

bool bandOn(const Params& p, int i)
{
    return typeUsesGain(p.type[i]) ? p.gain[i] != 0 : true;
}

int activeBands(const Params& p)
{
    int n = 0;
    for (int i = 0; i < kBands; i++) n += bandOn(p, i);
    return n;
}

bool isFlat(const Params& p)
{
    return activeBands(p) == 0;
}

void clampParams(Params& p)
{
    for (int i = 0; i < kBands; i++)
    {
        if (p.gain[i] > kGainMax) p.gain[i] = kGainMax;
        if (p.gain[i] < -kGainMax) p.gain[i] = -kGainMax;
        if (p.freq[i] < kFreqMin) p.freq[i] = kFreqMin;
        if (p.freq[i] > kFreqMax) p.freq[i] = kFreqMax;
        if (p.q[i] < kQMin) p.q[i] = kQMin;
        if (p.q[i] > kQMax) p.q[i] = kQMax;
        if (p.type[i] >= kTypes) p.type[i] = kBell;
    }
    // the cap: a track keeps at most kMaxActive bands on, the last ones in band order go off (a Bell at 0 dB, the type the default has)
    for (int i = kBands - 1; i >= 0 && activeBands(p) > kMaxActive; i--)
        if (bandOn(p, i))
        {
            p.gain[i] = 0;
            p.type[i] = kBell;
        }
}

// mtEffectEQ::calculateBandwidth
float bandwidth(float freq, float q)
{
    freq = clampf(freq, 0.0f, kFreqTop);
    const float qOffset = kQOffsetMax * (freq / kFreqTop);
    return clampf(freq / (q + qOffset), 0.0f, kFreqTop);
}

// mtEffectEQ::initContext (the FW_TRIM float branch): level +-12 dB to a gain of 1..4 (boost) or 0.2..1 (cut)
void bandRm(float freq, float bw, float level, float& gain, float& c, float& d)
{
    gain = level >= 0 ? (1 + level * 3 / 12) : (1 + level * 0.8f / 12);
    d = cosf(2 * (float)M_PI * freq / AUDIO_SAMPLE_RATE_EXACT);
    c = tanf((float)M_PI * bw / AUDIO_SAMPLE_RATE_EXACT);
}

void designBand(uint8_t type, float freq, float q, float gainDb, Band& b)
{
    if (type == kBell)
    {   // the Sample Editor band, folded: b1 == a1 = -k
        float g, c, d;
        bandRm(freq, bandwidth(freq, q), gainDb, g, c, d);
        const float a = (1.0f - c) / (1.0f + c);
        const float k = d * (1.0f + a);
        b.b0 = 0.5f * ((1.0f + g) + (1.0f - g) * a);
        b.b1 = -k;
        b.b2 = 0.5f * ((1.0f + g) * a + (1.0f - g));
        b.na1 = k;
        b.na2 = -a;
        return;
    }
    // RBJ Audio EQ Cookbook
    const float w0 = 2.0f * (float)M_PI * freq / AUDIO_SAMPLE_RATE_EXACT;
    const float cw = cosf(w0), sw = sinf(w0);
    const float alpha = sw / (2.0f * q);
    float b0, b1, b2, a0, a1, a2;
    switch (type)
    {
        case kLowCut:
            b0 = (1.0f + cw) * 0.5f, b1 = -(1.0f + cw), b2 = b0;
            a0 = 1.0f + alpha, a1 = -2.0f * cw, a2 = 1.0f - alpha;
            break;
        case kHighCut:
            b0 = (1.0f - cw) * 0.5f, b1 = 1.0f - cw, b2 = b0;
            a0 = 1.0f + alpha, a1 = -2.0f * cw, a2 = 1.0f - alpha;
            break;
        case kBandPass:   // 0 dB at the centre
            b0 = alpha, b1 = 0.0f, b2 = -alpha;
            a0 = 1.0f + alpha, a1 = -2.0f * cw, a2 = 1.0f - alpha;
            break;
        case kAllPass:
            b0 = 1.0f - alpha, b1 = -2.0f * cw, b2 = 1.0f + alpha;
            a0 = 1.0f + alpha, a1 = -2.0f * cw, a2 = 1.0f - alpha;
            break;
        default:
        {   // the shelves: gain in dB, Q is the shelf Q
            const float A = expf(gainDb * (2.302585093f / 40.0f));
            const float sa = 2.0f * sqrtf(A) * alpha;
            const float s = type == kLowShelf ? 1.0f : -1.0f;   // the high shelf flips the sign of the cos terms
            b0 = A * ((A + 1.0f) - s * (A - 1.0f) * cw + sa);
            b1 = s * 2.0f * A * ((A - 1.0f) - s * (A + 1.0f) * cw);
            b2 = A * ((A + 1.0f) - s * (A - 1.0f) * cw - sa);
            a0 = (A + 1.0f) + s * (A - 1.0f) * cw + sa;
            a1 = -s * 2.0f * ((A - 1.0f) + s * (A + 1.0f) * cw);
            a2 = (A + 1.0f) + s * (A - 1.0f) * cw - sa;
            break;
        }
    }
    const float r = 1.0f / a0;
    b.b0 = b0 * r;
    b.b1 = b1 * r;
    b.b2 = b2 * r;
    b.na1 = -a1 * r;
    b.na2 = -a2 * r;
}

void design(const Params& p, Coefs& out)
{
    out.n = 0;
    for (int i = 0; i < kBands && out.n < kMaxActive; i++)
    {
        if (!bandOn(p, i)) continue;
        designBand(p.type[i], p.freq[i], p.q[i] * 0.1f, p.gain[i], out.band[out.n++]);
    }
}

TRACK_EQ_HOT void process(const Coefs& c, State& s, int16_t* d, int n)
{
    switch (c.n)
    {
        case 1: run<1>(c.band, s, d, n); break;
#if TRACKEQ_MAX_ACTIVE >= 2
        case 2: run<2>(c.band, s, d, n); break;
#endif
#if TRACKEQ_MAX_ACTIVE >= 3
        case 3: run<3>(c.band, s, d, n); break;
#endif
        default: break;
    }
}

void setParams(int track, const Params& in)
{
    if (track < 0 || track >= kTracks) return;
    Params p = in;
    clampParams(p);
    g_params[track] = p;
    Track& t = g_track[track];
    const uint8_t idle = uint8_t((t.live & 1) ^ 1);
    design(p, t.half[idle]);
    t.live = idle;   // one byte store: the voice reads either the old or the new half
}

void refreshSources(uint8_t pairMask)
{
    for (int v = 0; v < kTracks; v++)
        g_src[v] = uint8_t(((v & 1) && ((pairMask >> (v >> 1)) & 1u)) ? v - 1 : v);
}

static void publish(Track& t, const Params& p)
{
    const uint8_t idle = uint8_t((t.live & 1) ^ 1);
    design(p, t.half[idle]);
    t.live = idle;
}

void setBank(int bank, const Params& in)
{
    if (bank < 0 || bank >= kBanks) return;
    Params p = in;
    clampParams(p);
    g_bankParams[bank] = p;
    publish(g_bank[bank], p);
}

void resetLive()
{
    for (int t = 0; t < kTracks; t++) g_live[t] = g_pick[t];
}

void setPick(int track, uint8_t pick)
{
    if (track < 0 || track >= kTracks) return;
    g_pick[track] = pick > kBanks ? uint8_t(kBanks) : pick;
    g_live[track] = g_pick[track];
}

const Params& editParams(int track)
{
    const uint8_t b = (track >= 0 && track < kTracks) ? g_pick[track] : 0;
    return (b != 0 && b <= kBanks) ? g_bankParams[b - 1] : g_params[track < 0 || track >= kTracks ? 0 : track];
}

void setEditParams(int track, const Params& p)
{
    if (track < 0 || track >= kTracks) return;
    const uint8_t b = g_pick[track];
    if (b != 0 && b <= kBanks) setBank(b - 1, p);
    else setParams(track, p);
}

void learn(int track, int band, bool freq, uint8_t v)
{
    if (track < 0 || track >= kTracks || band < 0 || band >= kBands) return;
    const uint8_t b = g_pick[track];
    Params& p = (b != 0 && b <= kBanks) ? g_bankParams[b - 1] : g_params[track];
    Params n = p;
    if (freq) n.freq[band] = uint16_t(lrintf(float(kFreqMin) * powf(float(kFreqMax) / float(kFreqMin), float(v > 127 ? 127 : v) / 127.0f)));
    else n.gain[band] = int8_t((int(v > 127 ? 127 : v) * 2 * kGainMax + 63) / 127 - kGainMax);
    if (activeBands(n) > kMaxActive) return;   // the cap holds: a learned knob does not turn on a band past it
    p = n;
    s_dirty = s_dirty | ((b != 0 && b <= kBanks) ? (1u << (8 + b - 1)) : (1u << track));
}

void tick()
{
    if (!s_dirty) return;
    const uint32_t d = __atomic_exchange_n(&s_dirty, 0u, __ATOMIC_SEQ_CST);
    for (int t = 0; t < kTracks; t++)
        if (d & (1u << t)) setParams(t, Params(g_params[t]));
    for (int k = 0; k < kBanks; k++)
        if (d & (1u << (8 + k))) setBank(k, Params(g_bankParams[k]));
}

void resetAll()
{
    for (int t = 0; t < kTracks; t++)
    {
        setParams(t, kDefault);
        setPick(t, 0);
    }
    for (int k = 0; k < kBanks; k++) setBank(k, kDefault);
}

// every track flat, no pair, the states zero: the first call (audioEngine::init) gives the IMX external RAM copies their values
void init()
{
    for (int t = 0; t < kTracks; t++)
    {
        g_track[t].half[0].n = 0;
        g_track[t].half[1].n = 0;
        g_track[t].live = 0;
        g_pick[t] = 0;
        g_live[t] = 0;
    }
    for (int k = 0; k < kBanks; k++)
    {
        g_bank[k].half[0].n = 0;
        g_bank[k].half[1].n = 0;
        g_bank[k].live = 0;
    }
    s_dirty = 0;
    for (int i = 0; i < kStates; i++) g_state[i] = State{};
    refreshSources(0);
    resetAll();
}
} // namespace trackeq
