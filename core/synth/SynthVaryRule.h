// The Patch Vary rule of Tracker+ and Mini (Synth::varyPatch, P12): the MK66 synth-open/open_cold.cpp patchVary per parameter, written over
// a plain description of one parameter so the same lines run in the IMX core (over the stock Metadata::Param) and in the host smoke test
// (over the MK66 ParamDef, host_smoke_test.cpp vary parity: same seed, same values, same generator state as patchVary).
// Header only, no stock or open types. The MK66 lines in open_cold.cpp stay as they are.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace synthvary
{
// the knob curves: the open CurveKind kLinear, kExp, kSteep, kPower = the stock Curve kLinear, kExponential, kExponentialSteep, kPower
enum class Curve : uint8_t
{
    kLinear,
    kExp,
    kSteep,
    kPower
};

struct Param
{
    float lo = 0.0f;
    float hi = 0.0f;
    float before = 0.0f; // the value now (the default when unset)
    Curve curve = Curve::kLinear;
    bool discrete = false; // drawn anew from 50 % (the MK66 kEnum and kOnOff, the stock isEnum)
    bool whole = false;    // a continuous draw rounded to whole steps (the MK66 kInt, kSemi, kRatio)
    bool skip = false;     // never varied (the volume, a wave file row: waveFileRow)
    float cap = std::numeric_limits<float>::max(); // the highest value a Vary may move this param to (a CPU-heavy option: cpuLimit below)
    uint32_t mask = 0;                             // enum values a Vary never moves this param to (bit n = value n, cpuLimit below)
};

// A wave file row (synth-open/open_load.h waveFileShape: an integer 0..1024 named "<x> File", ALCO's A File, OXIDE's Tape File) is never varied:
// Randomize and Vary never pick a file (user 2026-12-09), the same skip as patchVary on the MK66
inline bool waveFileRow(const char* name, bool isEnum, float lo, float hi)
{
    const size_t n = name ? std::strlen(name) : 0;
    return !isEnum && lo == 0.0f && hi == 1024.0f && n > 5 && std::strcmp(name + n - 5, " File") == 0;
}

// USER DECISION 2026-12-01: Randomize and Vary never switch ON a CPU-heavy option, they keep the current value there. Turning one on is a user action.
// Two shapes, both matched by the engine's type id (the plugin's type_id on both lines: the MK66 EngineDef::typeId and the instrument type key on
// Tracker+ and Mini) and the parameter name:
//   cap   a draw may not go above cap, a param already above it keeps its value (on / off switches, Antialias, Chord Mode, Amp Release)
//   mask  bit n set = the enum value n is heavy: a draw that lands on it keeps the value the param had (waves and algorithms, whose cost is not monotonic)
// Heavy = at least 1.4 x the cost of the engine's own default patch at 4 voices, measured one param at a time
// (build/poly-vary-cpu-r3/REPORT.md, E(kernel emu + devcost) of the real .plg under Unicorn). An engine without an entry varies as before.
// A plugin declares its own rules since ABI 1.5 (plug_ext_synth.cpu_rules): the host copies them at attach and cpuLimit asks for them first
// (g_moduleCpuRule below), this table answers for every engine whose module has none for the param (a module of ABI 1.4 and older, ALCO).
struct CpuCap
{
    int typeId;
    const char* name;
    float cap;
    uint32_t mask;
};

inline const CpuCap* cpuRule(int typeId, const char* name)
{
    constexpr float kNone = std::numeric_limits<float>::max();
    static const CpuCap kCaps[] = {
        // ALCO 0x8E: Antialias 2x Over 2.34 x, Chord Mode Para 1.30 x (Chord Osc A and B 3.21 x), Amp Release by voice lifetime (REPORT 3),
        // A Wave 4 5 6 7 Saw x7 (9) 1.4 to 3.1 x, B Wave 4 5 6 7 1.4 to 1.8 x, Algorithm 2 4 6 7 9 12 13 14 15 16 18 2.4 to 2.9 x
        { 0x8E, "Antialias", 2.0f, 0 },    { 0x8E, "Chord Mode", 0.0f, 0 },   { 0x8E, "Chord Osc", 0.0f, 0 },
        { 0x8E, "Amp Release", 1.0f, 0 },  { 0x8E, "A Wave", kNone, 0x2F0u }, { 0x8E, "B Wave", kNone, 0xF0u },
        { 0x8E, "Algorithm", kNone, 0x5F2D4u },
        // JU6 0x81 Chord Mode Para 2.06 x, the built-in ACD (1) Chord Mode Para (same host path, not measurable without the closed engine)
        { 0x81, "Chord Mode", 0.0f, 0 },   { 0x01, "Chord Mode", 0.0f, 0 },
        // B-Type 0x88 Hi-Pass 1.72 x, Level 1.49 x. 8-Type 0x86 Sync 1.43 to 2.07 x, Ring 1.43 to 1.55 x. Hand-Type 0x87 Pulse 2 1.44 x.
        // CHIP 8 Vibrato Depth 1.53 x
        { 0x88, "Hi-Pass", 0.0f, 0 },      { 0x88, "Level", 0.0f, 0 },        { 0x86, "Sync", 0.0f, 0 },
        { 0x86, "Ring", 0.0f, 0 },         { 0x87, "Pulse 2", 0.0f, 0 },      { 0x08, "Vibrato Depth", 0.0f, 0 },
    };
    for (const CpuCap& c : kCaps)
    {
        if (c.typeId == typeId && std::strcmp(c.name, name) == 0)
        {
            return &c;
        }
    }
    return nullptr;
}

// What the two call sites pass on: the cap and the heavy value mask of a param (no entry: no cap, no mask)
struct CpuLimit
{
    float cap = std::numeric_limits<float>::max();
    uint32_t mask = 0;
};

// ABI 1.5: the rules the attached module of engine typeId declares for the param `name`. Set once at boot by the plugin host (plug_synth.cpp,
// a plain pointer, no static constructor), null on a build without one (the host smoke test installs a fake). True with the cap and the mask when
// the module has a rule for the param, false = ask the table above
using ModuleCpuRule = bool (*)(int typeId, const char* name, float* cap, uint32_t* mask);
inline ModuleCpuRule g_moduleCpuRule = nullptr;

inline CpuLimit cpuLimit(int typeId, const char* name)
{
    CpuLimit l;
    if (g_moduleCpuRule && g_moduleCpuRule(typeId, name, &l.cap, &l.mask))
    {
        return l;
    }
    if (const CpuCap* c = cpuRule(typeId, name))
    {
        l.cap = c->cap;
        l.mask = c->mask;
    }
    return l;
}

inline float cpuCap(int typeId, const char* name)
{
    return cpuLimit(typeId, name).cap;
}

// The value a Vary may set: a param already above its cap (the user turned the heavy option on) keeps the value it has, otherwise the draw
// stops at the cap. A draw that lands on a heavy enum value of the mask keeps the value the param had, and a param that sits on a
// heavy value is left alone
inline bool heavyValue(float v, uint32_t mask)
{
    const int n = static_cast<int>(v + 0.5f);
    return mask != 0 && n >= 0 && n < 32 && ((mask >> n) & 1u) != 0;
}

inline float capHeavy(float v, float before, float cap, uint32_t mask = 0)
{
    if (heavyValue(v, mask) || heavyValue(before, mask))
    {
        return before;
    }
    return before > cap ? before : std::min(v, cap);
}

// the MK66 seed step of the patch editor (s_varyRng * 1664525 + 1013904223 + micros, never 0)
inline uint32_t seed(uint32_t state, uint32_t entropy)
{
    state = state * 1664525u + 1013904223u + entropy;
    return state == 0 ? 1u : state;
}

inline uint32_t next(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

inline float unit(uint32_t& s) // 0 .. 1
{
    return float(next(s) >> 8) * (1.0f / 16777216.0f);
}

inline float curveToValue(Curve c, float lo, float hi, float n)
{
    n = std::clamp(n, 0.0f, 1.0f);
    switch (c)
    {
        case Curve::kLinear: break;
        case Curve::kExp:
            if (lo > 0.0f)
            {
                return lo * std::pow(hi / lo, n);
            }
            n = n * n;
            break;
        case Curve::kSteep: n = n * n * n; break;
        case Curve::kPower: n = n * n; break;
    }
    return lo + (hi - lo) * n;
}

inline float valueToCurve(Curve c, float lo, float hi, float v)
{
    v = std::clamp(v, lo, hi);
    if (c == Curve::kExp && lo > 0.0f)
    {
        return std::log(v / lo) / std::log(hi / lo);
    }
    const float n = hi > lo ? (v - lo) / (hi - lo) : 0.0f;
    switch (c)
    {
        case Curve::kExp:
        case Curve::kPower: return std::sqrt(n);
        case Curve::kSteep: return std::cbrt(n);
        default: return n;
    }
}

// one parameter of the MK66 loop: true and the new value in v when it changes (the caller sets it at once, the next parameter reads the
// patch again). rng is the loop's generator (0 starts as 0x9E3779B9, the caller does that once), percent 1..100
inline bool draw(const Param& d, int percent, uint32_t& rng, float& v)
{
    if (d.skip || !(d.hi > d.lo))
    {
        return false;
    }
    const float amount = float(percent) * 0.01f;
    if (d.discrete)
    {
        if (percent < 50 || unit(rng) >= amount)
        {
            return false;
        }
        v = d.lo + std::floor(unit(rng) * (d.hi - d.lo + 1.0f));
    }
    else
    {
        float k;
        if (percent >= 100)
        {
            k = unit(rng);
        }
        else
        {
            k = std::clamp(valueToCurve(d.curve, d.lo, d.hi, d.before) + (unit(rng) * 2.0f - 1.0f) * amount, 0.0f, 1.0f);
        }
        v = curveToValue(d.curve, d.lo, d.hi, k);
        if (d.whole)
        {
            v = std::round(v);
        }
    }
    v = std::clamp(v, d.lo, d.hi);
    v = capHeavy(v, d.before, d.cap, d.mask); // a CPU-heavy option is never switched on (the draws above ran all the same: same generator state)
    return v != d.before;
}
} // namespace synthvary
