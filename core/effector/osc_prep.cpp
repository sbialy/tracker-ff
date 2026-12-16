#include "osc_prep.h"

#include <math.h>

namespace oscprep
{

float detect(const int16_t* x, uint32_t n)
{
    uint32_t skip = n > 4 * kSkip ? kSkip : 0;
    if (n < skip + kMaxLag + 1024)
        return 0.0f;
    uint32_t w = n - skip - kMaxLag;
    if (w > kWindow)
        w = kWindow;
    const int16_t* s = x + skip;
    // cumulative mean normalised difference (YIN), the first dip under 0.15 that is a local minimum wins, else the deepest
    float cum = 0.0f, prev2 = 1.0f, prev1 = 1.0f, best = 1e30f;
    uint32_t pick = 0, bestTau = 0;
    float dm1 = 0, d0 = 0, dp1 = 0;
    for (uint32_t tau = 1; tau <= kMaxLag; tau++)
    {
        int64_t acc = 0;
        for (uint32_t i = 0; i < w; i++)
        {
            int32_t d = (int32_t)s[i] - s[i + tau];
            acc += (int64_t)d * d >> 2;   // 64 bit square: a 16 bit difference squared does not fit an int32
        }
        float d = (float)acc;
        cum += d;
        float nd = cum > 0.0f ? d * (float)tau / cum : 1.0f;
        uint32_t t1 = tau - 1;   // prev1 belongs to tau - 1
        if (t1 >= kMinLag && prev1 < prev2 && prev1 <= nd)
        {
            if (prev1 < best)
            {
                best = prev1;
                bestTau = t1;
            }
            if (prev1 < 0.15f && !pick)
                pick = t1;
        }
        prev2 = prev1;
        prev1 = nd;
    }
    uint32_t t = pick ? pick : bestTau;
    if (!t || best > 0.5f)
        return 0.0f;
    // parabolic interpolation on the raw difference around t
    for (int k = -1; k <= 1; k++)
    {
        int64_t acc = 0;
        for (uint32_t i = 0; i < w; i++)
        {
            int32_t d = (int32_t)s[i] - s[i + t + k];
            acc += (int64_t)d * d >> 2;   // 64 bit square: a 16 bit difference squared does not fit an int32
        }
        (k < 0 ? dm1 : k ? dp1 : d0) = (float)acc;
    }
    float den = dm1 - 2.0f * d0 + dp1;
    float sh = den > 0.0f ? 0.5f * (dm1 - dp1) / den : 0.0f;
    if (sh > 0.5f)
        sh = 0.5f;
    if (sh < -0.5f)
        sh = -0.5f;
    return (float)t + sh;
}

// Cycle follower: the next cycle starts where the one before it matches best, +-3 frames around the last period, with a
// parabolic fraction. The note's pitch may drift (Carrie White falls from 335 to 339 frames a cycle over 1.5 s), so every source
// cycle is resampled to exactly P frames on its own and a Scan step of one loop length always lands on the next cycle.
// The follow stops where the note is 26 dB under its first cycle, the rest is resampled at the last period. About 7 x P
// multiply adds a cycle. Deterministic: resampledLength() and resample() follow the same cycles.
namespace
{
// the upward zero crossing nearest to `near` within +-r frames, at a linear fraction between the two frames around it
bool upCross(const int16_t* s, uint32_t n, double near, double r, double& out)
{
    int32_t a = (int32_t)(near - r), b = (int32_t)(near + r) + 1;
    if (a < 0)
        a = 0;
    if (b > (int32_t)n - 2)
        b = (int32_t)n - 2;
    double bestD = r + 1.0;
    for (int32_t i = a; i <= b; i++)
        if (s[i] < 0 && s[i + 1] >= 0)
        {
            double z = i + (double)(-s[i]) / (double)(s[i + 1] - s[i]);
            double d = z > near ? z - near : near - z;
            if (d < bestD)
            {
                bestD = d;
                out = z;
            }
        }
    return bestD <= r;
}

// every cycle starts on an upward zero crossing, so the first one is the first crossing of the note (the frames before it go)
double firstCross(const int16_t* s, uint32_t n, float period)
{
    double z;
    return upCross(s, n, period * 0.5, period * 0.5, z) ? z : 0.0;
}

struct Follow
{
    const int16_t* s;
    uint32_t n, P;
    double at = 0.0;   // start of the current cycle in source frames
    float per;
    float e0 = -1.0f;
    bool on = true;
    // the length of the cycle at `at` (source frames), false once the follow has stopped
    bool next(float& len)
    {
        if (!on)
            return false;
        uint32_t b = (uint32_t)(at + 0.5);
        uint32_t c = (uint32_t)(per + 0.5f);
        if (c < 4 || b + P + c + 4 >= n)
            return on = false;
        int64_t e = 0;
        for (uint32_t i = 0; i < P; i++)
            e += (int32_t)s[b + i] * s[b + i];
        float ef = (float)e;
        if (e0 < 0.0f)
            e0 = ef;
        if (ef < 0.0025f * e0 || ef <= 0.0f)
            return on = false;
        float d[7], best = 1e30f;
        int bi = 3;
        for (int j = 0; j < 7; j++)
        {
            int64_t acc = 0;
            const int16_t* q = s + b + c - 3 + j;
            for (uint32_t i = 0; i < P; i++)
            {
                int32_t v = (int32_t)s[b + i] - q[i];
                acc += (int64_t)v * v >> 2;
            }
            d[j] = (float)acc;
            if (d[j] < best)
            {
                best = d[j];
                bi = j;
            }
        }
        float sh = 0.0f;
        if (bi > 0 && bi < 6)
        {
            float den = d[bi - 1] - 2.0f * d[bi] + d[bi + 1];
            sh = den > 0.0f ? 0.5f * (d[bi - 1] - d[bi + 1]) / den : 0.0f;
        }
        float l = (float)(c - 3 + bi) + sh;
        // cut the cycle on the upward zero crossing next to the best match, so each cycle starts and ends at zero and a Scan
        // step joins two cycles without a step in the wave (the wrap burst)
        double z;
        if (upCross(s, n, at + l, per * 0.03, z))   // the attack moves the crossing up to a few frames against the match
            l = (float)(z - at);
        // a jump of more than 3 % in one cycle is the follow losing the note, not a pitch change
        if (l < per * 0.97f || l > per * 1.03f)
            return on = false;
        len = per = l;
        return true;
    }
};

inline int16_t lerpAt(const int16_t* s, uint32_t n, double pos)
{
    uint32_t i = (uint32_t)pos;
    if (i >= n - 1)
        return s[n - 1];
    int32_t a = s[i], b = s[i + 1];
    int32_t fr = (int32_t)((pos - (double)i) * 32768.0);
    return (int16_t)(a + (((b - a) * fr) >> 15));
}

// the tail after the last followed cycle at the last period: frames from `at` to the end
inline uint32_t tailFrames(uint32_t n, double at, float per, uint32_t P)
{
    double step = (double)per / P;
    return at >= (double)(n - 1) ? 0 : (uint32_t)(((double)(n - 1) - at) / step) + 1;
}
}

uint32_t resampledLength(const int16_t* src, uint32_t n, float period)
{
    if (n < 2 || period < 1.0f)
        return n;
    uint32_t P = (uint32_t)(period + 0.5f), m = 0;
    Follow f{ src, n, P, firstCross(src, n, period), period };
    float len;
    while (f.next(len))
    {
        f.at += len;
        m += P;
    }
    return m + tailFrames(n, f.at, f.per, P);
}

void resample(const int16_t* src, uint32_t n, float period, int16_t* dst, const int16_t* guide)
{
    uint32_t P = (uint32_t)(period + 0.5f), j = 0;
    if (!guide)
        guide = src;
    // the cycles are followed on `guide` (channel 0), so both channels of a stereo sample are cut at the same frames
    Follow f{ guide, n, P, firstCross(guide, n, period), period };
    float len;
    while (f.next(len))
    {
        double step = (double)len / P;
        for (uint32_t i = 0; i < P; i++)
            dst[j++] = lerpAt(src, n, f.at + step * i);
        f.at += len;
    }
    uint32_t t = tailFrames(n, f.at, f.per, P);
    double step = (double)f.per / P;
    for (uint32_t i = 0; i < t; i++)
        dst[j++] = lerpAt(src, n, f.at + step * i);
}

static float rmsOf(const int16_t* c, uint32_t P)
{
    int64_t e = 0;
    for (uint32_t i = 0; i < P; i++)
        e += (int32_t)c[i] * c[i];
    return sqrtf((float)e / P);
}

uint32_t level(int16_t* const* xs, uint32_t nch, uint32_t n, uint32_t P, float amount)
{
    uint32_t cycles = P ? n / P : 0;
    if (cycles < 2)
        return n;
    // kHalf cycles each side are averaged: 1 (3 cycles) is enough once every cycle is a whole followed cycle, 4 (9 cycles, the
    // offline prep) left 0.4 to 1.4 dB of the decay in the Carrie White row
    constexpr int kHalf = 1, kN = 2 * kHalf + 1;
    // pass 1: the loudest smoothed cycle and the last cycle over 5 % of it (a ring of kN raw RMS values, no array of cycles)
    float ring[kN], maxS = 0.0f;
    // a stereo cycle's RMS is the power mean of its channels: one gain per cycle for both channels keeps the balance
    auto raw = [&](int32_t c) {
        uint32_t o = (c < 0 ? 0 : (uint32_t)c >= cycles ? cycles - 1 : (uint32_t)c) * P;
        float e = 0.0f;
        for (uint32_t ch = 0; ch < nch; ch++)
        {
            float r = rmsOf(xs[ch] + o, P);
            e += r * r;
        }
        return sqrtf(e / (float)nch);
    };
    auto smooth = [&](uint32_t c) {
        float s = 0.0f;
        for (int k = -kHalf; k <= kHalf; k++)
            s += raw((int32_t)c + k);
        return s / (float)kN;
    };
    uint32_t keep = 0;
    for (uint32_t c = 0; c < cycles; c++)
    {
        float s = smooth(c);
        if (s > maxS)
            maxS = s;
    }
    for (uint32_t c = 0; c < cycles; c++)
        if (smooth(c) > 0.05f * maxS)
            keep = c + 1;
    if (keep < 2)
        return n;
    uint32_t ref = kLoopCycle < keep ? kLoopCycle : keep - 1;
    float target = smooth(ref);
    // pass 2: per cycle gain = target / smoothed RMS, ramped linearly between cycle centres; the smoothed values of the
    // cycles ahead are taken before any of them is scaled (ring of the raw RMS of cycles c - kHalf .. c + kHalf)
    for (int k = 0; k < kN; k++)
        ring[k] = raw((int32_t)k - kHalf);
    float gPrev = 1.0f;
    for (uint32_t c = 0; c < keep; c++)
    {
        float s = 0.0f;
        for (int k = 0; k < kN; k++)
            s += ring[k];
        float g = s > 0.0f ? target * (float)kN / s : 1.0f;
        if (g > 16.0f)
            g = 16.0f;
        g = 1.0f + (g - 1.0f) * amount;
        if (c == 0)
            gPrev = g;
        for (uint32_t ch = 0; ch < nch; ch++)
        {
            int16_t* cy = xs[ch] + c * P;
            for (uint32_t i = 0; i < P; i++)
            {
                float gi = gPrev + (g - gPrev) * (float)i / P;
                float v = cy[i] * gi;
                cy[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
            }
        }
        gPrev = g;
        for (int k = 0; k < kN - 1; k++)
            ring[k] = ring[k + 1];
        ring[kN - 1] = raw((int32_t)c + kHalf + 1);   // still unscaled
    }
    // the quiet tail (cycles under 5 % of the loudest) is silenced, not cut, so the sample keeps its length: End goes to len
    for (uint32_t ch = 0; ch < nch; ch++)
        for (uint32_t i = keep * P; i < n; i++)
            xs[ch][i] = 0;
    // pass 3: peak to -1 dBFS (pass 2 clamps at full scale, a cycle can only clip there when its gain is far over 1)
    uint32_t len = keep * P;
    float pk = 0.0f;   // over both channels, one scale for both
    for (uint32_t ch = 0; ch < nch; ch++)
        for (uint32_t i = 0; i < len; i++)
        {
            float a = xs[ch][i] < 0 ? -(float)xs[ch][i] : (float)xs[ch][i];
            if (a > pk)
                pk = a;
        }
    if (pk > 0.0f)
    {
        float k = 29204.0f / pk;   // -1 dBFS
        for (uint32_t ch = 0; ch < nch; ch++)
            for (uint32_t i = 0; i < len; i++)
            {
                float v = xs[ch][i] * k;   // round to nearest, a cast would land the peak on 29203
                xs[ch][i] = (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
            }
    }
    return len;
}

uint32_t level(int16_t* x, uint32_t n, uint32_t P, float amount)
{
    return level(&x, 1, n, P, amount);
}

int32_t pointFor(uint32_t f, uint32_t len)
{
    if (!len)
        return -1;
    int32_t p = (int32_t)(((uint64_t)f * 65535 + len / 2) / len);
    for (int32_t q = p - 3; q <= p + 3; q++)
        if (q >= 0 && q <= 65535 && (uint32_t)((uint64_t)q * len / 65535) == f)
            return q;
    return -1;
}

uint16_t pointAtOrBelow(uint32_t f, uint32_t len)
{
    if (!len || f >= len)
        return 65535;
    uint32_t q = (uint32_t)((uint64_t)f * 65535 / len);
    while (q < 65535 && (uint64_t)(q + 1) * len / 65535 <= f)
        q++;
    while (q > 0 && (uint64_t)q * len / 65535 > f)
        q--;
    return (uint16_t)q;
}

bool loop(const int16_t* x, uint32_t off, uint32_t n, uint32_t P, uint32_t len, Loop& out)
{
    uint32_t cycles = P ? n / P : 0;
    if (cycles < 2)
        return false;
    uint32_t ref = kLoopCycle + 1 < cycles ? kLoopCycle : cycles - 2;
    // every cycle starts on a zero crossing (the follower cuts there), so the Loop goes on a cycle boundary: the Scan windows
    // then start where the wave is 0. Over 65535 frames not every frame is a point, so take the first boundary from the
    // reference cycle on where both ends are reachable.
    for (uint32_t k = ref; k + 1 < cycles && k < ref + 8; k++)
    {
        uint32_t f = k * P;
        int32_t a = x[f] < 0 ? -x[f] : x[f];
        if (a < 328 && pointFor(off + f, len) >= 0 && pointFor(off + f + P, len) >= 0)
        {
            out.start = off + f;
            out.p1 = (uint16_t)pointFor(out.start, len);
            out.p2 = (uint16_t)pointFor(out.start + P, len);
            return true;
        }
    }
    // otherwise upward zero crossings in the reference cycle first, then any frame of it, the nearest to zero wins
    for (int pass = 0; pass < 2; pass++)
    {
        int32_t bestF = -1, bestA = 1 << 30;
        uint32_t b = ref * P + (ref ? 0 : 1);
        for (uint32_t f = b; f < ref * P + P && f + P < n; f++)
        {
            bool up = x[f - 1] < 0 && x[f] >= 0;
            if (!pass && !up)
                continue;
            int32_t a = x[f] < 0 ? -x[f] : x[f];
            if (a < bestA && pointFor(off + f, len) >= 0 && pointFor(off + f + P, len) >= 0)
            {
                bestA = a;
                bestF = (int32_t)f;
            }
        }
        if (bestF >= 0)
        {
            out.start = off + bestF;
            out.p1 = (uint16_t)pointFor(out.start, len);
            out.p2 = (uint16_t)pointFor(out.start + P, len);
            return true;
        }
    }
    return false;
}
}
