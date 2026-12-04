// Host test of the Random FX roll next to a Patch FX (core/source/seqPatchRoll.h): the draw among the FILLED slots of a part.
//
//   c++ -std=c++20 -O2 -Wall -Wextra -I core/source synth-open/tools/seq_patch_roll_test.cpp -o /tmp/seq_patch_roll_test && /tmp/seq_patch_roll_test
#include "seqPatchRoll.h"

#include <cstdio>
#include <initializer_list>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}
uint16_t maskOf(std::initializer_list<int> slots)
{
    uint16_t m = 0;
    for (int s : slots) m = uint16_t(m | (1u << s));
    return m;
}
// percent of `draws` rolls that gave `slot` (x100: two decimals)
int pct100(uint16_t filled, int value, int amount, int slot, int draws = 1000000)
{
    seqrand::Rng rng;
    rng.reseed(7, 1);
    int hit = 0;
    for (int i = 0; i < draws; i++) hit += seqrand::patchRoll(filled, value, amount, rng) == slot ? 1 : 0;
    return int(int64_t(hit) * 10000 / draws);
}
}   // namespace

int main()
{
    // nothing filled beyond slot 0: slot 0 (no bank at all too)
    {
        seqrand::Rng rng;
        bool ok = true;
        for (int i = 0; i < 1000; i++)
            ok = ok && seqrand::patchRoll(maskOf({ 0 }), 9, 255, rng) == 0 && seqrand::patchRoll(0, 3, 4, rng) == 0;
        check(ok, "nothing filled beyond slot 0 is slot 0");
        check(seqrand::patchRoll(maskOf({ 5 }), 2, 255, rng) == 5, "a bank of one slot that is not 0 (slot 0 has no file): that slot");
    }
    // 3 filled (0, 1, 2), the whole range: a third each
    {
        const uint16_t m = maskOf({ 0, 1, 2 });
        for (int s = 0; s < 3; s++)
        {
            const int p = pct100(m, 1, 255, s);
            printf("      3 filled, full range, slot %d: %d.%02d %%\n", s, p / 100, p % 100);
            check(p > 3280 && p < 3390, "3 filled slots, full range: each 33 % (32.8 to 33.9)");
        }
        check(pct100(m, 12, 255, 1) > 3280 && pct100(m, 12, 255, 1) < 3390, "the Patch value does not matter to a full range roll (an empty slot 12)");
    }
    // 16 filled, 12 of them the same patch (slots 1..12): the draw is by slot, the identical patch is 12 of 16
    {
        const uint16_t m = 0xFFFF;
        int ident = 0;
        for (int s = 1; s <= 12; s++) ident += pct100(m, 7, 255, s, 200000);
        printf("      16 filled, slots 1..12 identical: %d.%02d %%\n", ident / 100, ident % 100);
        check(ident > 7400 && ident < 7600, "12 of 16 filled slots the same patch: that patch is 74 to 76 %");
        const int p = pct100(m, 7, 255, 14);
        check(p > 600 && p < 650, "every other slot is 1 of 16 (6.25 %)");
    }
    // a small amount stays inside its window counted in filled slots: filled 0 2 5 9 14
    {
        const uint16_t m = maskOf({ 0, 2, 5, 9, 14 });
        check(pct100(m, 5, 1, 0, 100000) == 0 && pct100(m, 5, 1, 14, 100000) == 0 && pct100(m, 5, 1, 1, 100000) == 0 &&
                pct100(m, 5, 1, 4, 100000) == 0 && pct100(m, 5, 1, 6, 100000) == 0,
              "Patch 5 + Random 1: never slot 0, 14 or an empty slot");
        check(pct100(m, 5, 1, 2) > 3290 && pct100(m, 5, 1, 5) > 3290 && pct100(m, 5, 1, 9) > 3290, "Patch 5 + Random 1: 2, 5, 9 a third each");
        check(pct100(m, 5, 0, 5) == 10000, "Random 0 plays the Patch value");
        check(pct100(m, 6, 0, 5) == 10000, "Random 0 on an empty slot 6: the nearest filled slot (5)");
        check(pct100(m, 7, 0, 5) == 10000 && pct100(m, 7, 1, 14, 100000) == 0, "empty slot 7, 2 away from 5 and 9: the lower one (5)");
        check(pct100(m, 8, 0, 9) == 10000, "empty slot 8: 9 is nearer than 5");
        check(pct100(m, 15, 1, 9) > 4900 && pct100(m, 15, 1, 14) > 4900 && pct100(m, 15, 1, 0, 100000) == 0, "Patch 15 + Random 1: ranks 3 and 4 (9, 14) half each");
        check(pct100(m, 0, 2, 0) > 3290 && pct100(m, 0, 2, 5) > 3290 && pct100(m, 0, 2, 9, 100000) == 0, "Patch 0 + Random 2: ranks 0..2 (0, 2, 5)");
        check(pct100(m, 5, 2, 2) > 1900 && pct100(m, 5, 2, 14) > 1900 && pct100(m, 5, 2, 0) > 1900, "Patch 5 + Random 2 reaches both ends (n = 5): a fifth each");
    }
    // a deleted slot is not in the mask: never drawn
    {
        const uint16_t m = maskOf({ 0, 1, 3 });   // slot 2 deleted
        check(pct100(m, 2, 255, 2, 100000) == 0 && pct100(m, 1, 255, 2, 100000) == 0, "a slot that left the mask is never drawn");
    }
    printf("%s\n", g_fail ? "RESULT: RED" : "RESULT: GREEN");
    return g_fail ? 1 : 0;
}
