// Host test of the MOD import playlist guard (core/FileManager/modImportGuard.h, review finding 25): the project pattern of a playlist byte
// is never 0 and never above 128, and a junk byte (> 127) neither raises the pattern count nor wraps. NOT firmware.
//
//   c++ -std=c++20 -O1 -Wall -Wextra -I core/FileManager synth-open/tools/mod_import_guard_test.cpp -o /tmp/mod_import_guard_test
#include "modImportGuard.h"

#include <cstdio>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail++;
}
} // namespace

int main()
{
    // every possible byte: a project pattern 1..128, so the uint8_t never wraps to the invalid pattern 0
    bool none0 = true, within = true, valid_same = true;
    for (int b = 0; b < 256; b++)
    {
        const uint8_t pp = modProjectPattern(uint8_t(b));
        none0 = none0 && pp != 0;
        within = within && pp <= 128;
        if (b <= 127)
            valid_same = valid_same && pp == b + 1; // a valid file imports exactly as before
    }
    check(none0, "no playlist byte (0..255) maps to project pattern 0");
    check(within, "no playlist byte maps above pattern 128");
    check(valid_same, "bytes 0..127 map to number + 1 as before");
    check(modProjectPattern(255) == 1, "255 plays the first pattern (not a wrap to 0)");

    // the pattern count: a junk byte in an unused slot does not ask for 255 patterns
    uint8_t list[kModPlaylistSlots] = {};
    list[0] = 3;
    list[1] = 5;
    check(modPatternsMax(list, 1) == 5, "highest valid pattern number counts");
    list[100] = 255;
    check(modPatternsMax(list, 1) == 5, "a 255 in an unused slot does not raise the count");
    list[101] = 128;
    check(modPatternsMax(list, 1) == 5, "128 does not either");
    list[102] = 127;
    check(modPatternsMax(list, 1) == 127, "127 is the largest pattern the format has");
    uint8_t zero[kModPlaylistSlots] = {};
    check(modPatternsMax(zero, 1) == 1, "the importer's floor of 1 holds");
    printf(g_fail ? "FAILED %d\n" : "ALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
