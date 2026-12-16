#ifndef AUDIOENGINE_STEREOMIRRORGATE_H_
#define AUDIOENGINE_STEREOMIRRORGATE_H_
// The gate of the Tracker+ and Mini voice mirror (AudioMonoSplit / AudioStereoMirror in AudioVoice.h, CE 1.1 piece 4).
//
// An IMX voice has one chain per channel (player, bit depth with the track EQ, filter). For a mono sample the right chain repeats the
// left one sample for sample, so the mirror runs only the left chain and copies its filter output to the right. It may do that only
// while the right chain would give the same samples: both players play the same sample, neither draws its own Random amp LFO (each
// player draws its own value, that keeps a mono sample with Random amp wide on Tracker+ and Mini) and the two player blocks of this
// period are equal, which also covers any other per channel difference. Entering the mirror also needs the two chains in the same
// state (else the right channel would lose its own filter or EQ tail), a mirror that holds already copies the left state when it ends.
// Header only and free of the audio library, so synth-open/tools/stereo_mirror_gate_test.cpp runs it on the host.
#include <cstdint>

namespace stereomirror
{
struct GateIn
{
    const int16_t* leftStart;   // start address of the sample each player plays, nullptr = stopped
    const int16_t* rightStart;
    bool leftRandomAmp;         // the player draws its own Random amp LFO value
    bool rightRandomAmp;
    const int16_t* leftBlock;   // the samples of this period from each player, nullptr = no block
    const int16_t* rightBlock;
    int samples;
    bool chainsEqual;           // right bit depth / EQ and filter state equal to the left ones (read only when not latched)
    bool latched;               // the mirror holds: the right chain is idle and the right output is the left one
};

inline bool blocksEqual(const int16_t* a, const int16_t* b, int samples)
{
    // word compare, two samples at a time (the blocks are word aligned, AUDIO_BLOCK_SAMPLES is even)
    const uint32_t* x = reinterpret_cast<const uint32_t*>(a);
    const uint32_t* y = reinterpret_cast<const uint32_t*>(b);
    for (int i = 0; i < samples / 2; i++)
        if (x[i] != y[i])
            return false;
    return true;
}

// true: run only the left chain this period and copy it to the right
inline bool allow(const GateIn& g)
{
    if (g.leftRandomAmp || g.rightRandomAmp)
        return false;
    if (g.leftStart == nullptr || g.leftStart != g.rightStart)
        return false;
    if (g.leftBlock == nullptr || g.rightBlock == nullptr)
        return false;
    if (!blocksEqual(g.leftBlock, g.rightBlock, g.samples))
        return false;
    return g.latched || g.chainsEqual;
}
} // namespace stereomirror

#endif /* AUDIOENGINE_STEREOMIRRORGATE_H_ */
