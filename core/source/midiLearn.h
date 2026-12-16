// MIDI learn (project.mtff learn.map): up to 128 CC mappings per project. A mapping takes an incoming CC number, scales its 0..127 value into a range
// and hands the result to the CC handlers the firmware already has, as if the CC number of the target had arrived (the fixed CC map of the mixer,
// the instrument editor, the sample page and the Synth page). So a target is one of those fixed CC numbers and a range is a min and a max, the min
// above the max turns the knob around. A CC that has a mapping no longer does what its fixed number does.
// Pure logic and the live list, no firmware includes: mtMidi.cpp dispatches, the codec (FileManager/mtff_codec.h) reads and writes the list, the
// Project Settings page edits it, synth-open/tools/midi_learn_test.cpp runs this very header on the host.
#ifndef MT_MIDI_LEARN_H
#define MT_MIDI_LEARN_H

#include <stdint.h>

namespace midilearn
{
constexpr int kMax = 128;   // mappings of a project

struct Map
{
    uint8_t in;    // the CC number that arrives, 0..127
    uint8_t out;   // the fixed CC number it acts as (a kTargetId, or any 0..127 a file names)
    uint8_t lo;    // the value the target gets for an incoming 0
    uint8_t hi;    // ... and for an incoming 127, 0..127 each, lo > hi is a reversed knob
};

struct List
{
    uint8_t n;     // mappings in use
    Map m[kMax];
};

inline List list;                // the live list of the open project (the codec fills it in place on a load, writes it on a save)
inline bool armed;               // the learn gesture is waiting for a CC (Project Settings > MIDI learn > Learn)
inline int16_t captured = -1;    // the CC the gesture took, -1 none (the page takes it)

inline bool valid(const Map& k) { return k.in < 128 && k.out < 128 && k.lo < 128 && k.hi < 128; }

// The value the target gets for an incoming v 0..127: lo at 0, hi at 127, rounded in between
inline uint8_t scale(const Map& k, uint8_t v)
{
    const int d = int(k.hi) - int(k.lo);
    const int r = int(k.lo) + (d * int(v) * 2 + (d >= 0 ? 127 : -127)) / 254;
    return uint8_t(r < 0 ? 0 : (r > 127 ? 127 : r));
}

inline bool has(uint8_t cc)
{
    for (int i = 0; i < list.n; i++)
        if (list.m[i].in == cc) return true;
    return false;
}

// The learn gesture: while armed the next CC is taken and goes no further. True = taken
inline bool capture(uint8_t cc)
{
    if (!armed) return false;
    armed = false;
    captured = cc;
    return true;
}

inline int16_t takeCaptured()
{
    const int16_t c = captured;
    captured = -1;
    return c;
}

// The audio interrupt reads the list (route, from midiUpdate) and the gesture (capture). The page edits them from the main loop with the
// audio interrupt masked (connfigMenuActions.cpp, finding 10), the codec fills them while a project loads.
// A mapping for slot i (0..n, n adds one). False: the list is full or i is past the end
inline bool set(List& l, int i, const Map& k)
{
    if (i < 0 || i > l.n || i >= kMax || !valid(k)) return false;
    l.m[i] = k;   // the entry before the count: route() never reads an entry that is not written yet
    if (i == l.n) l.n++;
    return true;
}
inline bool set(int i, const Map& k) { return set(list, i, k); }

inline void remove(int i)
{
    if (i < 0 || i >= list.n) return;
    for (int k = i; k + 1 < list.n; k++) list.m[k] = list.m[k + 1];
    list.n--;
}

// Every mapping of cc calls put(out, value). Returns how many did, 0 = the CC has no mapping and keeps its fixed meaning
template <class Put>
inline int route(uint8_t cc, uint8_t v, Put put)
{
    int hits = 0;
    for (int i = 0; i < list.n; i++)
    {
        const Map& k = list.m[i];
        if (k.in != cc) continue;
        put(k.out, scale(k, v));
        hits++;
    }
    return hits;
}

// The targets the page offers: fixed CC numbers of the mixer (71..82) and the instrument pages (the instrument editor on a sample or a synth
// instrument by the instrument that is selected, the sample page 16..19), in this order. The Synth numbers 110..119 are the finetune and
// granular automation of a sample instrument. 91..96 are learn only (no fixed meaning, a plain CC 91 still does nothing): gain and frequency of
// the 3 Track EQ bands of the track under the pattern cursor (gapfill-g6, track_eq.h learn: the EQ bank the track picks, or its own EQ).
// A file may name any 0..127
constexpr uint8_t kTargetId[] = {
    71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82,
    1, 3, 5, 7, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19,
    20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    83, 84, 85, 86, 87, 88, 102, 103, 104, 105, 106, 107,
    110, 111, 112, 113, 114, 115, 116, 117, 118, 119,
    91, 92, 93, 94, 95, 96,
};
constexpr uint8_t kEqFirst = 91, kEqLast = 96;   // band (out - 91) / 2, odd = frequency
constexpr const char* kTargetName[] = {
    "Track 1 vol", "Track 2 vol", "Track 3 vol", "Track 4 vol", "Track 5 vol", "Track 6 vol", "Track 7 vol", "Track 8 vol",
    "Delay vol", "Reverb vol", "Dry vol", "Line in vol",
    "Cutoff", "Finetune", "Tune", "Volume", "Filter type", "Panning", "Resonance", "Overdrive", "Bit depth", "Reverb send", "Delay send",
    "Wt/gran pos", "Wt win/gr len", "Gran shape", "Gran loop",
    "Vol env type", "Vol env atk", "Vol env dec", "Vol env sus", "Vol env rel", "Vol env amt",
    "Pan env type", "Pan env atk", "Pan env dec", "Pan env sus", "Pan env rel", "Pan env amt",
    "Cut env type", "Cut env atk", "Cut env dec", "Cut env sus", "Cut env rel", "Cut env amt",
    "Wt env type", "Wt env atk", "Wt env dec", "Wt env sus", "Wt env rel", "Wt env amt",
    "Synth macro 1", "Synth macro 2", "Synth macro 3", "Synth macro 4", "Synth macro 5", "Synth macro 6",
    "Synth delay", "Synth reverb", "Synth pan", "Synth gain",
    "EQ 1 gain", "EQ 1 freq", "EQ 2 gain", "EQ 2 freq", "EQ 3 gain", "EQ 3 freq",
    "Custom",   // the last entry: a target the list does not know, kept as the file has it
};
constexpr int kTargets = int(sizeof(kTargetId));   // the named targets, kTargetName has one more entry

inline int targetIndex(uint8_t out)
{
    for (int i = 0; i < kTargets; i++)
        if (kTargetId[i] == out) return i;
    return kTargets;
}
}   // namespace midilearn

#endif
