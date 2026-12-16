// Host test of the Slice step FX pick (core/source/seqSlice.h, review 2.1 R2-32): built with UBSan so a modulo by 0 slices aborts.
//
//   c++ -std=c++20 -O1 -Wall -Wextra -fsanitize=integer-divide-by-zero -fno-sanitize-recover=all -I core/source synth-open/tools/seq_slice_test.cpp -o /tmp/seq_slice_test && /tmp/seq_slice_test
#include "seqSlice.h"

#include <cstdio>

int main()
{
    int fail = 0;
    // volatile: the compiler must not fold the zero slice count away
    volatile uint8_t none = 0;
    for (int v = 0; v < 256; v++)
        if (seqslice::ofFx(uint8_t(v), none) != 0) fail++;
    printf("%s  no slices: every FX value picks slice 0\n", fail ? "FAIL" : "ok  ");
    int f2 = 0;
    for (int n = 1; n < 256; n++)
        for (int v = 0; v < 256; v++)
            if (seqslice::ofFx(uint8_t(v), uint8_t(n)) != v % n) f2++;
    printf("%s  1..255 slices: the FX value modulo the slices\n", f2 ? "FAIL" : "ok  ");
    fail += f2;
    printf("%s\n", fail ? "RESULT FAIL" : "RESULT PASS");
    return fail ? 1 : 0;
}
