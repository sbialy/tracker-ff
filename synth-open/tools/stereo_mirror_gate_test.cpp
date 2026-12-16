// stereo_mirror_gate_test: the gate of the Tracker+ and Mini voice mirror (core/AudioEngine/stereoMirrorGate.h). The mirror may run only
// the left chain of a voice when the right chain would give the same samples: a mono sample, no Random amp on either player, equal
// player blocks, and on the way in equal chain states. Random amp (or any other per channel difference) keeps today's left / right.
#include "../../core/AudioEngine/stereoMirrorGate.h"
#include <cstdio>
#include <cstring>

static int fails = 0;
static void check(bool cond, const char* what)
{
    std::printf("%s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond)
        fails++;
}

alignas(4) static int16_t sample[256];
alignas(4) static int16_t sampleR[256];
alignas(4) static int16_t blockL[128];
alignas(4) static int16_t blockR[128];

static stereomirror::GateIn mono()
{
    stereomirror::GateIn g;
    g.leftStart = sample;
    g.rightStart = sample;
    g.leftRandomAmp = false;
    g.rightRandomAmp = false;
    g.leftBlock = blockL;
    g.rightBlock = blockR;
    g.samples = 128;
    g.chainsEqual = true;
    g.latched = false;
    return g;
}

int main()
{
    for (int i = 0; i < 128; i++)
        blockL[i] = blockR[i] = int16_t(i * 97 - 5000);

    stereomirror::GateIn g = mono();
    check(stereomirror::allow(g), "mono sample, no randomness, equal blocks and states: mirror");

    g = mono();
    g.leftRandomAmp = true;
    check(!stereomirror::allow(g), "Random amp on the left player: no mirror");
    g = mono();
    g.rightRandomAmp = true;
    check(!stereomirror::allow(g), "Random amp on the right player: no mirror");
    g = mono();
    g.leftRandomAmp = g.rightRandomAmp = true;
    g.latched = true;
    check(!stereomirror::allow(g), "Random amp turned on while the mirror holds: the mirror ends");

    g = mono();
    g.rightStart = sampleR;
    check(!stereomirror::allow(g), "stereo sample (two start addresses): no mirror");
    g = mono();
    g.leftStart = g.rightStart = nullptr;
    check(!stereomirror::allow(g), "players stopped: no mirror");
    g = mono();
    g.rightStart = nullptr;
    check(!stereomirror::allow(g), "right player stopped: no mirror");

    g = mono();
    g.rightBlock = nullptr;
    check(!stereomirror::allow(g), "no right block: no mirror");
    g = mono();
    g.leftBlock = nullptr;
    check(!stereomirror::allow(g), "no left block: no mirror");

    // any other per channel difference shows in the blocks: one sample off at either end of the block
    blockR[0] ^= 1;
    g = mono();
    check(!stereomirror::allow(g), "blocks differ in the first sample: no mirror");
    blockR[0] ^= 1;
    blockR[127] ^= 1;
    g = mono();
    check(!stereomirror::allow(g), "blocks differ in the last sample: no mirror");
    g.latched = true;
    check(!stereomirror::allow(g), "blocks differ while the mirror holds: the mirror ends");
    blockR[127] ^= 1;

    g = mono();
    g.chainsEqual = false;
    check(!stereomirror::allow(g), "entering with a right filter or EQ tail of its own: no mirror");
    g.latched = true;
    check(stereomirror::allow(g), "a holding mirror ignores the idle right chain state");

    check(stereomirror::blocksEqual(blockL, blockR, 128), "blocksEqual on equal blocks");
    int16_t a[2] = {1, 2}, b[2] = {1, 3};
    check(!stereomirror::blocksEqual(a, b, 2), "blocksEqual on a two sample difference");

    std::printf("%s: %d failed\n", fails ? "RED" : "GREEN", fails);
    return fails ? 1 : 0;
}
