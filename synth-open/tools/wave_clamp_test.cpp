// Host test of the wave file parameter clamp (open_load.h waveCountBy, SynthPatchEditor.cpp changeSynthPatchParam): the OXIDE Tape File and ALCO File
// encoders stop at the last file of the list instead of running to 1024 and showing "Missing". Checks the count bisection for every list length
// 0..1024 and the encoder walk (steps of 2 / precision 2048 on the 0..1024 range, exactly the editor's arithmetic) past the end, up and down.
//   c++ -std=c++20 -O1 -Wall -I synth-open synth-open/tools/wave_clamp_test.cpp -o /tmp/wave_clamp_test && /tmp/wave_clamp_test
#include "open_load.h"

#include <algorithm>
#include <stdio.h>

static int g_fail;
#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        if (!(c))                                                      \
        {                                                              \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);         \
            g_fail++;                                                  \
        }                                                              \
    } while (0)

int main()
{
    using namespace polysynth::open;
    for (int n = 0; n <= 1024; n++) CHECK(waveCountBy([n](int i) { return i < n; }) == n);
    // the editor's walk: normalised value * precision, + 2 per step, cut at count / range * precision, shown value = round(norm * range)
    const float range = 1024.0f, precision = range * 2.0f;
    for (int n : {0, 1, 5, 145, 1023, 1024})
    {
        const int count = waveCountBy([n](int i) { return i < n; });
        float v = 0;   // None
        for (int step = 0; step < 1100; step++)
        {
            v = std::min(std::max(v + 2.0f, 0.0f), precision);
            v = std::min(v, float(count) / range * precision);
        }
        const int shown = int(v / precision * range + 0.5f);
        CHECK(shown == count);   // stops at the last file (value count = entry count - 1), never past
        for (int step = 0; step < 1100; step++) v = std::max(v - 2.0f, 0.0f);
        CHECK(int(v / precision * range + 0.5f) == 0);   // and back down to None
    }
    printf(g_fail ? "wave_clamp_test FAIL (%d)\n" : "wave_clamp_test OK\n", g_fail);
    return g_fail ? 1 : 0;
}
