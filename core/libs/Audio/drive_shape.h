#ifndef LIBS_AUDIO_DRIVE_SHAPE_H_
#define LIBS_AUDIO_DRIVE_SHAPE_H_
// Drive modes of the overdrive stage (M8 gap fill G4, the M8 limiter modes CLIP, SIN, FOLD and WRAP). Mode 0 Clip is the stock curve in
// filter_variable.cpp and is not in this file. The three new shapes take v = 3 x the gained input, the small signal gain of the stock
// curve, so a quiet note sounds the same in all four modes and the shapes differ only once the input drives them. Integer only, every
// result is inside the 16 bit range, header only: the firmware and synth-open/tools/drive_shape_test.cpp run this same code.
// Storage of the mode: project.mtff drive.N (instrMods.h), no .pti change.
#include <stdint.h>

namespace driveshape
{
enum : uint8_t
{
    kClip = 0,
    kSin,
    kFold,
    kWrap,
    kCount
};

// Sine of v / 32767 radians, scaled to 32767. The phase is a 16 bit turn (65536 = 2 pi), the sine is the parabola
// 4t(1-|t|) with one correction step (error under 0.13 % of full scale, the slope at 0 within 1.3 % of sin). Folds back past 1.57 x full scale, a sine shaper
inline int16_t sine(int32_t v)
{
    const int32_t ph = (int32_t)(((int64_t)v * 5340517 + (1 << 23)) >> 24);   // v x (65536 / 2 pi / 32767) rounded, one SMULL on the Cortex-M4
    const int32_t t = (int16_t)(uint16_t)ph;       // -32768..32767 = -pi..pi
    const int32_t a = t < 0 ? -t : t;
    int32_t y = (4 * t * (32768 - a)) >> 15;       // Q15, 32768 at |t| = 16384
    const int32_t ya = y < 0 ? -y : y;
    y += ((((y * ya) >> 15) - y) * 7373) >> 15;    // 0.225 of the distance to y|y|
    return (int16_t)(y > 32767 ? 32767 : (y < -32768 ? -32768 : y));
}

// Triangle fold around full scale: v itself up to 32767, then back down, past -32768 up again (period 131072)
inline int16_t fold(int32_t v)
{
    const int32_t m = (int32_t)(((uint32_t)v + 32768u) & 0x1FFFFu);
    return (int16_t)((m < 65536 ? m : 131071 - m) - 32768);
}

// 16 bit overflow wrap: past full scale the signal comes back at the other end
inline int16_t wrap(int32_t v)
{
    return (int16_t)(uint16_t)(uint32_t)v;
}
}   // namespace driveshape

#endif
