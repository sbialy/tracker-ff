#pragma once
// Transpose (tracker-ff, M8 gap item 1): a pattern reused in a Part plays at another pitch. The transposition of a note is the sum of
//   - the project transpose (project.mtff tsp.project, -48..48 semitones), or the value of the last TSP step FX since the play start,
//   - the transpose of its track in the playing Part (project.mtff pat.tsp.N, parts_format.h List::tsp, -48..48)
// and it is added when the step starts, next to the Follow chord transpose (Sequencer::play_microStep): the pattern keeps the written
// note, sample, MIDI and synth tracks all play the shifted one. An instrument that is in the ignore set (project.mtff tsp.skip: drums)
// plays the note as written. A note that would leave 0..127 is clamped to it.
//
// No firmware dependency: synth-open/tools/ui_shot/tsp_sim.sh and the host test build this very header.
#include <stdint.h>

namespace tsp
{

constexpr int kMax = 48;                  // semitones either way: the project, a Part track
constexpr int kFxMax = 2 * kMax;          // the TSP step FX value 0..96: kFxDefault is 0 semitones
constexpr int kFxDefault = kMax;
constexpr int kInstruments = 72;          // bits of the ignore set (the 67 instruments of the project fit)
constexpr int kSkipBytes = kInstruments / 8;

inline int8_t project;                    // tsp.project, 0 = no transpose (absent)
inline int8_t live;                       // what plays now: the project value, replaced by a TSP step FX until the next play start
inline uint8_t skip[kSkipBytes];          // tsp.skip: bit i = instrument i plays the note as written

inline int clampShift(int v)
{
    return v > kMax ? kMax : v < -kMax ? -kMax : v;
}
inline int fxShift(int fxValue)           // the value of the TSP FX as semitones
{
    return clampShift(fxValue - kFxDefault);
}
inline bool ignored(unsigned instrument)
{
    return instrument < unsigned(kInstruments) && (skip[instrument >> 3] >> (instrument & 7) & 1);
}
inline void setIgnored(unsigned instrument, bool on)
{
    if (instrument >= unsigned(kInstruments)) return;
    if (on) skip[instrument >> 3] = uint8_t(skip[instrument >> 3] | (1u << (instrument & 7)));
    else skip[instrument >> 3] = uint8_t(skip[instrument >> 3] & ~(1u << (instrument & 7)));
}
inline void setProject(int v)             // the project value, and what plays now with it
{
    project = int8_t(clampShift(v));
    live = project;
}
inline void resetLive()                   // play start
{
    live = project;
}
// The note `note` (0..127) played by `instrument` on a track whose playing Part adds `partShift`
inline int8_t shifted(int note, int partShift, unsigned instrument)
{
    if (ignored(instrument)) return int8_t(note);
    const int n = note + live + partShift;
    return int8_t(n > 127 ? 127 : n < 0 ? 0 : n);
}

// The note a Part transpose alone writes into a baked pattern (Parts bake): the same rule as shifted() without the project value, which
// still applies when the baked song plays. The ignore set keeps the written note
inline int8_t partShifted(int note, int partShift, unsigned instrument)
{
    if (ignored(instrument)) return int8_t(note);
    const int n = note + partShift;
    return int8_t(n > 127 ? 127 : n < 0 ? 0 : n);
}

}   // namespace tsp
