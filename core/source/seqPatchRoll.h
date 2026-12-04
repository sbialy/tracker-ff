// The Random value FX next to a Patch FX: the roll draws from the FILLED patch slots of the part only (never an empty or deleted slot).
//
// `filled` is the part's bank mask (bit n: slot n can be applied: it has a file of the engine, or it is the open slot). Pure integer code,
// no allocation, no card access, no shared state: it runs in the audio callback (Sequencer::tick). Host only dependency: seqRandom.h.
//
// The Patch value is the centre of the roll, counted in FILLED slots: its rank in the filled list, or the rank of the nearest filled slot
// when its slot is empty (a tie takes the lower slot). The Random amount is the reach in ranks, so an amount of 1 is the next filled slot
// up or down, whatever the slot numbers between them. An amount that reaches both ends of the list is a uniform draw over all filled slots,
// every filled slot as likely as the others: a project that fills 12 of 16 slots with the same patch plays that patch about 75 % of the time.
// Nothing filled beyond slot 0 is slot 0.
#pragma once

#include <stdint.h>

#include "seqRandom.h"

namespace seqrand
{

// The slot of the rank-th set bit (0 = lowest) of `mask`, `rank` below the bit count
inline uint8_t slotOfRank(uint16_t mask, int rank)
{
    for (; rank > 0; rank--)
    {
        mask = uint16_t(mask & (mask - 1u)); // drops the lowest set bit
    }
    return uint8_t(__builtin_ctz(mask));
}

// The rank (0 = lowest) of the filled slot nearest to `value` in a mask with at least one bit
inline int centreRank(uint16_t mask, int value)
{
    if (value > 15)
    {
        value = 15;
    }
    if (value < 0)
    {
        value = 0;
    }
    int slot = value;
    if (!(mask & (1u << value)))
    {
        for (int d = 1; d < 16; d++)
        {
            if (value - d >= 0 && (mask & (1u << (value - d))))
            {
                slot = value - d;
                break;
            }
            if (value + d < 16 && (mask & (1u << (value + d))))
            {
                slot = value + d;
                break;
            }
        }
    }
    return __builtin_popcount(unsigned(mask & ((1u << slot) - 1u)));
}

// One roll of the Random FX (`amount`, 0..255) around the Patch FX `value`: the slot to play (a filled one)
inline uint8_t patchRoll(uint16_t filled, int value, int amount, Rng& rng)
{
    if ((filled & ~1u) == 0)
    {
        return 0; // nothing filled beyond slot 0 (or no bank at all)
    }
    const int n = __builtin_popcount(unsigned(filled));
    const int centre = centreRank(filled, value);
    const int lo = amount >= centre ? 0 : centre - amount;
    const int hi = amount >= n - 1 - centre ? n - 1 : centre + amount;
    return slotOfRank(filled, lo + int(rng.below(uint32_t(hi - lo + 1))));
}

} // namespace seqrand
