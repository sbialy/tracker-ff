// Cost of the G10 free slots per audio block on an emulated Cortex-M4F, see run_bench.sh. SC = slots * 100 + voices: every voice runs instrmods::step
// (core/source/instrMods.h, the per block work of playerEngine::freeModsBlock before it applies the sums) with SC/100 slots, the worst mix of
// moving types (Sine LFO, ADSR, Random LFO on a later slot's amount, Drum), every slot on a destination.
#include "../../../core/source/instrMods.h"
using namespace instrmods;
namespace { Voice gV[16]; Slot gS[kFree]; int gCh = 8; volatile float gSink; }
instrmods::Store& instrmods::store() { static Store s; return s; }
extern "C" void bench_setup(int sc)
{
    const int slots = sc / 100;
    gCh = sc % 100;
    const Slot all[kFree] = {Slot{kTLfo, kDCut, 80, {1, kLFree, 120, 0, 0}}, Slot{kTAdsr, kDVol, -50, {40, 40, 128, 40, 0}},
                             Slot{kTLfo, kDMod4, 60, {5, kLRetrig, 150, 0, 0}}, Slot{kTDrum, kDLoopSt, 30, {20, 100, 80, 0, 0}}};
    for (int k = 0; k < kFree; k++) gS[k] = k < slots ? all[k] : Slot{0, 0, 0, {0, 0, 0, 0, 0}};
    for (int c = 0; c < 16; c++) noteOn(gS, gV[c], 40 + c, 100);
}
extern "C" void bench_run(int blocks)
{
    for (int b = 0; b < blocks; b++)
        for (int c = 0; c < gCh; c++)
        {
            step(gS, gV[c]);
            gSink = gV[c].sum[0];
        }
}
extern "C" void* memcpy(void* d, const void* s, unsigned n) { auto* dw = (unsigned char*)d; auto* sw = (const unsigned char*)s; for (; n; n--) *dw++ = *sw++; return d; }
extern "C" void* memset(void* d, int c, unsigned n) { auto* dw = (unsigned char*)d; for (; n; n--) *dw++ = (unsigned char)c; return d; }
extern "C" void _exit(int) { for (;;) {} }
extern "C" int _kill(int, int) { return -1; }
extern "C" int _getpid() { return 1; }
