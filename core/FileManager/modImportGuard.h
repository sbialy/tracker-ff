// The playlist of a MOD import (fileManagerImportMod.cpp), kept in a header of its own so a host test (synth-open/tools/mod_import_guard_test.cpp)
// runs the code the firmware runs. Review finding 25.
//
// A MOD playlist holds pattern numbers 0..127 (the format has no more). The import stores number + 1 in the project (pattern 1..): a byte of
// 255 made 256 in a uint8_t, pattern 0, which the song cannot hold, and 128..254 asked for patterns the file cannot have. A byte above 127 is
// junk in an unused slot of nearly every file that has one: it plays pattern 0 (the first one) and does not raise the pattern count.
#pragma once
#include <cstdint>

constexpr uint8_t kModPlaylistSlots = 128;
constexpr uint8_t kModPatternMax = 127;

inline uint8_t modPlaylistPattern(uint8_t raw)
{
    return raw > kModPatternMax ? 0 : raw;
}

// the highest pattern number of the playlist (at least `floor`, the importer starts at 1)
inline uint8_t modPatternsMax(const uint8_t playlist[kModPlaylistSlots], uint8_t floor)
{
    uint8_t m = floor;
    for (uint8_t a = 0; a < kModPlaylistSlots; a++)
    {
        const uint8_t p = modPlaylistPattern(playlist[a]);
        if (p > m)
            m = p;
    }
    return m;
}

// the project pattern of a playlist byte: 1..128, never 0
inline uint8_t modProjectPattern(uint8_t raw)
{
    return uint8_t(modPlaylistPattern(raw) + 1);
}
