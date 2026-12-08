#ifndef EFFECTOR_OSC_PREP_H_
#define EFFECTOR_OSC_PREP_H_

// Prepare for Oscillator: turns a pitched sample into a scannable row of whole cycles (the on-device version of the offline
// prep_source.py of the osc-scan demo). Pure functions over int16 buffers, no allocation, shared by the sample editor effect
// (mtEffectOscPrep) and the host test (synth-open/tools/osc_prep_test).
//   1. detect: period in frames from a YIN difference function over up to 4096 frames after the first 20 ms (40 to 900 Hz)
//   2. resample: every cycle, followed one by one through a drifting pitch, linearly resampled to exactly P = round(period)
//      frames (the pitch becomes 44100 / P)
//   3. level: every cycle scaled to the smoothed (3 cycle) RMS of the loop cycle, cycles under 5 % of the loudest are
//      silenced (End moves to the last kept cycle), then the peak is set to -1 dBFS
//   4. loop: Loop Start on an upward zero crossing in cycle 4 (or the last one), Loop End one cycle later, both reachable
//      as u16 points of the final length (frame = point * length / 65535)
#include <stdint.h>

namespace oscprep
{
constexpr uint32_t kMinLag = 49;     // 900 Hz
constexpr uint32_t kMaxLag = 1102;   // 40 Hz
constexpr uint32_t kSkip = 882;      // 20 ms attack skipped by the detector
constexpr uint32_t kWindow = 4096;
constexpr uint32_t kLoopCycle = 4;

// period in frames (0 when no pitch was found or the sample is too short)
float detect(const int16_t* x, uint32_t n);
// output frames of the resample: every followed cycle becomes P = round(period) frames (the cycle follower in osc_prep.cpp)
uint32_t resampledLength(const int16_t* src, uint32_t n, float period);
// dst gets resampledLength() frames
// guide: the channel the cycles are followed on (channel 0 of a stereo sample), nullptr = src
void resample(const int16_t* src, uint32_t n, float period, int16_t* dst, const int16_t* guide = nullptr);
// in place over whole cycles of P frames, amount 0..1 blends the per cycle gain (1 = every cycle at the loop cycle's level),
// returns the kept length (whole cycles), the quiet tail after it is set to silence so the length does not change
uint32_t level(int16_t* x, uint32_t n, uint32_t P, float amount);
// the same over nch channels with one gain per cycle and one peak scale for all of them (a stereo sample keeps its balance)
uint32_t level(int16_t* const* xs, uint32_t nch, uint32_t n, uint32_t P, float amount);
// the u16 point whose frame is exactly f for a sample of len frames, or -1
int32_t pointFor(uint32_t f, uint32_t len);
// the last u16 point whose frame is at or before f (End of the kept row), 65535 when f is the end
uint16_t pointAtOrBelow(uint32_t f, uint32_t len);
// loop frames (start, start + P) and their points, in a sample of len frames whose cycle row starts at offset off, false if none
struct Loop
{
    uint32_t start;
    uint16_t p1, p2;
};
bool loop(const int16_t* x, uint32_t off, uint32_t n, uint32_t P, uint32_t len, Loop& out);
}

#endif
