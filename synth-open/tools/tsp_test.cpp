// tsp_test: the transpose rules of core/source/mtTranspose.h and the Parts table (core/source/parts_format.h) on the Mac.
#include "mtTranspose.h"
#include "parts_format.h"
#include <stdio.h>

static int fails;
#define CHECK(c)                                                              \
    do                                                                        \
    {                                                                         \
        if (!(c))                                                             \
        {                                                                     \
            fails++;                                                          \
            printf("FAIL line %d: %s\n", __LINE__, #c);                       \
        }                                                                     \
    } while (0)

int main()
{
    // no setting: the note as written
    CHECK(tsp::shifted(60, 0, 0) == 60);
    // project, TSP FX value and Part track add
    tsp::setProject(5);
    CHECK(tsp::live == 5 && tsp::project == 5);
    CHECK(tsp::shifted(60, 0, 3) == 65);
    CHECK(tsp::shifted(60, -7, 3) == 58);
    tsp::live = int8_t(tsp::fxShift(51));   // a TSP FX of 51 replaces the project value
    CHECK(tsp::live == 3 && tsp::project == 5);
    CHECK(tsp::shifted(60, 0, 3) == 63);
    tsp::resetLive();                       // the next play start
    CHECK(tsp::live == 5);
    // the FX value range: 0..96 is -48..+48, 48 is zero, beyond clamps
    CHECK(tsp::fxShift(0) == -48 && tsp::fxShift(48) == 0 && tsp::fxShift(96) == 48 && tsp::fxShift(200) == 48);
    CHECK(tsp::kFxMax == 96 && tsp::kFxDefault == 48);
    // clamp to the MIDI range
    tsp::setProject(48);
    CHECK(tsp::shifted(127, 48, 3) == 127 && tsp::shifted(100, 0, 3) == 127);
    tsp::setProject(-48);
    CHECK(tsp::shifted(0, -48, 3) == 0 && tsp::shifted(10, 0, 3) == 0);
    CHECK(tsp::clampShift(1000) == 48 && tsp::clampShift(-1000) == -48);
    tsp::setProject(1000);
    CHECK(tsp::project == 48);
    // the ignore set: per instrument, bit i of byte i / 8, out of range never ignored
    tsp::setProject(12);
    CHECK(!tsp::ignored(49));
    tsp::setIgnored(49, true);
    CHECK(tsp::ignored(49) && !tsp::ignored(48) && !tsp::ignored(50));
    CHECK(tsp::skip[6] == 0x02);
    CHECK(tsp::shifted(60, 5, 49) == 60 && tsp::shifted(60, 5, 48) == 77);
    tsp::setIgnored(49, false);
    CHECK(!tsp::ignored(49) && tsp::skip[6] == 0);
    CHECK(!tsp::ignored(72) && !tsp::ignored(255));
    tsp::setIgnored(300, true);             // out of range: nothing set
    for (int i = 0; i < tsp::kSkipBytes; i++) CHECK(tsp::skip[i] == 0);
    CHECK(tsp::kInstruments >= 67);         // 48 sample + 16 MIDI + 3 synth instruments
    // Parts: the table is a parallel table of the Part list, 1 B x 16 tracks x 255 Parts
    CHECK(sizeof(parts::List::tsp) == size_t(parts::kMax) * parts::kTracks);
    CHECK(parts::kMaxTsp == tsp::kMax);
    printf(fails ? "tsp_test: FAIL (%d)\n" : "tsp_test: PASS\n", fails);
    return fails ? 1 : 0;
}
