// Host test of core/source/tableMaps.h: the four std::map tables that became functions (2.1.1) give the same answer as the old maps for
// every key, unknown keys included (operator[] on a missing key inserted and returned 0). The old maps below are the definitions of 2.1.0
// (mtAudioEngine.cpp, interfacePopups.cpp, instrumentEditor.h) with the enums copied as they were.
#include <stdint.h>
#include <stdio.h>
#include <map>
#include "tableMaps.h"

namespace
{
using FX = Sequencer::strFxConsts;
enum SynthParam { kPanning, kDelaySend, kReverbSend, kVolume, kMacro1, kMacro2, kMacro3, kMacro4, kMacro5, kMacro6 };
enum SynthValuesSource { kInstrument, kFx1, kFx2, kPerformance, kFx3, kFx4 };
enum SynthInstrumentParamsCC { kM1 = 110, kM2, kM3, kM4, kM5, kM6 };

int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; if (fails < 20) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while (0)
}

int main()
{
    // FX slot -> value source
    std::map<uint8_t, SynthValuesSource> srcMap = { { 0, kFx1 }, { 1, kFx2 }, { 2, kFx3 }, { 3, kFx4 } };
    for (int k = 0; k < 256; k++)
        CHECK(int(srcMap[uint8_t(k)]) == int(tablemaps::fxNumberToSynthValuesSource(uint8_t(k))), "source of slot %d", k);

    // FX id -> synth parameter, and the order the old map walked its keys in
    std::map<uint8_t, SynthParam> parMap = {
        { FX::FX_TYPE_PANNING, kPanning },       { FX::FX_TYPE_DELAY_SEND, kDelaySend }, { FX::FX_TYPE_REVERB_SEND, kReverbSend },
        { FX::FX_TYPE_VOLUME, kVolume },         { FX::FX_TYPE_SEND_CC_A, kMacro1 },     { FX::FX_TYPE_SEND_CC_B, kMacro2 },
        { FX::FX_TYPE_SEND_CC_C, kMacro3 },      { FX::FX_TYPE_SEND_CC_D, kMacro4 },     { FX::FX_TYPE_SEND_CC_E, kMacro5 },
        { FX::FX_TYPE_SEND_CC_F, kMacro6 },
    };
    {
        // the walk first (the old map holds the 10 keys now, a lookup of an unknown key would add one)
        size_t i = 0;
        for (const auto& kv : parMap)
        {
            CHECK(i < sizeof(tablemaps::kFxIdSynthParams) / sizeof(tablemaps::kFxIdSynthParams[0]), "walk too long at %d", int(i));
            if (i < sizeof(tablemaps::kFxIdSynthParams) / sizeof(tablemaps::kFxIdSynthParams[0]))
                CHECK(kv.first == tablemaps::kFxIdSynthParams[i].fxId && int(kv.second) == tablemaps::kFxIdSynthParams[i].param, "walk entry %d", int(i));
            i++;
        }
        CHECK(i == sizeof(tablemaps::kFxIdSynthParams) / sizeof(tablemaps::kFxIdSynthParams[0]), "walk length %d", int(i));
    }
    for (int k = 0; k < 256; k++)
        CHECK(int(parMap[uint8_t(k)]) == int(tablemaps::fxIdToSynthParam(uint8_t(k))), "param of fx id %d", k);

    // pad -> note order (48 entries of the old table, everything else gave 0)
    std::map<int, int> padMap;
    const int rows[4] = { 36, 24, 12, 0 };
    for (int pad = 0; pad < 48; pad++) padMap[pad] = rows[pad / 12] + pad % 12;
    static const int kTable[48] = { 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35,
                                    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11 };
    for (int pad = 0; pad < 48; pad++) CHECK(padMap[pad] == kTable[pad], "table row of pad %d", pad);
    for (int pad = -100; pad < 300; pad++)
    {
        const int old = padMap[pad];   // the old function inserted a 0 for an unknown pad
        CHECK(old == tablemaps::padToNoteOrder(pad), "note of pad %d: old %d new %d", pad, old, tablemaps::padToNoteOrder(pad));
    }
    // noteToPadIdx searched the values: the first key whose value is the note
    for (int note = 0; note < 48; note++)
    {
        int found = -1;
        for (int pad = 0; pad < 48; pad++) if (kTable[pad] == note) { found = pad; break; }
        CHECK(found == tablemaps::padToNoteOrder(note), "pad of note %d: old %d new %d", note, found, tablemaps::padToNoteOrder(note));
    }

    // macro CC -> macro index
    std::map<SynthInstrumentParamsCC, int> macroMap = { { kM1, 0 }, { kM2, 1 }, { kM3, 2 }, { kM4, 3 }, { kM5, 4 }, { kM6, 5 } };
    for (int id = -50; id < 400; id++)
        CHECK(macroMap[SynthInstrumentParamsCC(id)] == tablemaps::macroCcIdToIdx(id), "macro of cc %d", id);

    printf("table_maps_test: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
