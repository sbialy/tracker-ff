#pragma once
// Groove tables (m8g-groove): 16 grooves of 16 entries, an entry is the length of one step in uSteps (48 uSteps are one step, the Table lite
// clock, tables_format.h). Every track can pick a groove (project.mtff track.N.grv, 0 = none) and the GRV step FX (id 56) switches it from its
// step on. 0 as an entry skips that step (no time, nothing plays). Entry i serves the steps i, i + 16, i + 32 ... of the track. A groove with
// no entry set (all 0) is "no groove": the track plays the plain 48 uSteps a step, as without the feature. Format only, no sequencer
// state: the codec (mtff_codec.h) and the host tests include it alone.
#include <stdint.h>

namespace grooves
{
constexpr int kGrooves = 16;       // grooves 1..16 (0 = none)
constexpr int kEntries = 16;       // entries of a groove
constexpr int kTracks = 16;        // the tracks of project.mtff (track.N.grv, N 1..16)
constexpr int kUStepsInStep = 48;  // the plain step, Sequencer::kuStepsInStep
constexpr int kEntryMax = 96;      // two steps
constexpr int kFxValueMax = kGrooves;   // GRV FX value: 0 none, 1..16 the groove

struct Store
{
    uint8_t sel[kTracks];                    // per track groove 0..16, 0 = none (the project setting, the GRV FX latch is the sequencer's)
    uint8_t tab[kGrooves][kEntries];         // uSteps of the step, 0 skips it
};

// The live store (project.mtff loads it in place). All zero = every groove empty, every track on none
inline Store store;

inline bool rowEmpty(const uint8_t* row)
{
    for (int i = 0; i < kEntries; i++)
        if (row[i])
            return false;
    return true;
}

// uSteps of the step at position pos under groove g (0 none, 1..16): the plain 48 for none and for an empty groove
inline uint8_t stepLen(uint8_t g, int pos)
{
    if (g == 0 || g > kGrooves)
        return kUStepsInStep;
    const uint8_t* row = store.tab[g - 1];
    if (rowEmpty(row))
        return kUStepsInStep;
    return row[pos & (kEntries - 1)];
}

inline bool any(const Store& st)
{
    for (int t = 0; t < kTracks; t++)
        if (st.sel[t])
            return true;
    for (int g = 0; g < kGrooves; g++)
        if (!rowEmpty(st.tab[g]))
            return true;
    return false;
}
}   // namespace grooves
