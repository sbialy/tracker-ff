// Per track EQ (core/libs/Audio/track_eq.cpp) cost per 128 frame block on an emulated Cortex-M4F, see run_bench.sh.
// SC = bands * 100 + channels: the kernel runs on <channels> mono blocks with <bands> active bands, as AudioBitDepth would per voice.
#include "track_eq.h"
#include <math.h>
namespace { int16_t gBuf[16][128]; int gCh = 8; }
extern "C" void bench_setup(int sc)
{
    const int bands = sc / 100;
    gCh = sc % 100;
    trackeq::Params p = trackeq::kDefault;
    for (int i = 0; i < bands && i < 3; i++) p.gain[i] = (i & 1) ? -6 : 6;
    for (int t = 0; t < 8; t++) trackeq::setParams(t, p);
    for (int c = 0; c < 16; c++)
        for (int i = 0; i < 128; i++) gBuf[c][i] = (int16_t)(9000.0f * sinf(0.05f * (float)(i + c)) + 3000.0f * sinf(0.9f * (float)i));
}
extern "C" void bench_run(int blocks)
{
    for (int b = 0; b < blocks; b++)
        for (int c = 0; c < gCh; c++)
        {
            static trackeq::State st[16];
            const trackeq::Coefs* k = trackeq::coefsFor(c & 7);
            if (k) trackeq::process(*k, st[c], gBuf[c], 128);
        }
}
extern "C" void* memcpy(void* d, const void* s, unsigned n) { auto* dw = (unsigned*)d; auto* sw = (const unsigned*)s; for (; n >= 4; n -= 4) *dw++ = *sw++; return d; }
extern "C" void* memset(void* d, int c, unsigned n) { auto* dw = (unsigned*)d; for (; n >= 4; n -= 4) *dw++ = (unsigned)c; return d; }
extern "C" void _exit(int) { for (;;) {} }
extern "C" int _kill(int, int) { return -1; }
extern "C" int _getpid() { return 1; }
