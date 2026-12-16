// Cost of the overdrive stage of the SVF per 128 sample block on an emulated Cortex-M4F, see run_bench.sh.
// SC = mode * 100 + voices: mode 0 is the Clip loop of AudioFilterStateVariable::update_overdrive (copied verbatim, the tree before the Drive
// modes ran exactly this), 1 Sin, 2 Fold, 3 Wrap are the loop of update_drive_shaped (core/libs/Audio/filter_variable.cpp) on drive_shape.h.
#include "drive_shape.h"
#include <math.h>
namespace { int16_t gIn[16][128], gOut[16][128]; int gCh = 8, gMode = 0; const int32_t kGain = 448, kMult = 256; }
extern "C" void bench_setup(int sc)
{
    gMode = sc / 100; gCh = sc % 100;
    for (int c = 0; c < 16; c++)
        for (int i = 0; i < 128; i++) gIn[c][i] = (int16_t)(9000.0f * sinf(0.05f * (float)(i + c)) + 3000.0f * sinf(0.9f * (float)i));
}
__attribute__((noinline)) static void clipBlock(const int16_t* in, int16_t* out)
{
    const int16_t* end = in + 128;
    do
    {
        const int32_t in_val = *in++ * kGain / kMult;
        const int32_t in_abs = in_val >= 0 ? in_val : -in_val;
        const int32_t in_sign = in_val >= 0 ? INT16_MAX : INT16_MIN;
        int16_t out_val;
        if (in_abs > (int32_t)INT16_MAX / 2) out_val = in_sign;
        else if (in_abs > INT16_MAX / 4)
        {
            int32_t temp = 2 * (int32_t)INT16_MAX - 4 * (int32_t)in_abs;
            out_val = (4 * (int32_t)INT16_MAX - temp * temp / 0x8000) / 4;
            if (in_sign < 0) out_val = -out_val;
        }
        else out_val = 3 * in_val;
        *out++ = out_val;
    } while (in < end);
}
template <int M> __attribute__((noinline)) static void shapedBlock(const int16_t* in, int16_t* out)
{
    for (int i = 0; i < 128; i++)
    {
        const int32_t v = 3 * (*in++ * kGain / kMult);
        *out++ = M == driveshape::kSin ? driveshape::sine(v) : (M == driveshape::kFold ? driveshape::fold(v) : driveshape::wrap(v));
    }
}
extern "C" void bench_run(int blocks)
{
    for (int b = 0; b < blocks; b++)
        for (int c = 0; c < gCh; c++)
        {
            if (gMode == 0) clipBlock(gIn[c], gOut[c]);
            else if (gMode == 1) shapedBlock<1>(gIn[c], gOut[c]);
            else if (gMode == 2) shapedBlock<2>(gIn[c], gOut[c]);
            else shapedBlock<3>(gIn[c], gOut[c]);
        }
}
extern "C" void* memcpy(void* d, const void* s, unsigned n) { auto* dw = (unsigned*)d; auto* sw = (const unsigned*)s; for (; n >= 4; n -= 4) *dw++ = *sw++; return d; }
extern "C" void* memset(void* d, int c, unsigned n) { auto* dw = (unsigned*)d; for (; n >= 4; n -= 4) *dw++ = (unsigned)c; return d; }
extern "C" void _exit(int) { for (;;) {} }
extern "C" int _kill(int, int) { return -1; }
extern "C" int _getpid() { return 1; }
