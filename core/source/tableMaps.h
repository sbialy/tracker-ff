#ifndef TABLE_MAPS_H_
#define TABLE_MAPS_H_

// Four small lookup maps that were std::map objects (red-black tree code, start up fill and heap nodes in the flash image). They are plain
// functions here so a host test (synth-open/tools/table_maps_test.cpp) can compare each one with the old map for every key. An unknown key
// gives 0, what operator[] on a missing key of the old maps gave.
// The numbers of the enums they stand for are checked at the use site with static_assert (mtAudioEngine.cpp, interfacePopups.cpp,
// fIinstrEdit.cpp), so a changed enum fails the build and not the sound.

#include <stdint.h>
#include "mtSequencer.h"

namespace tablemaps
{
// audioEngine::SynthParam
enum : uint8_t
{
    kParamPanning = 0,
    kParamDelaySend,
    kParamReverbSend,
    kParamVolume,
    kParamMacro1,
    kParamMacro2,
    kParamMacro3,
    kParamMacro4,
    kParamMacro5,
    kParamMacro6,
};

// audioEngine::SynthValuesSource
enum : uint8_t
{
    kSourceInstrument = 0,
    kSourceFx1 = 1,
    kSourceFx2 = 2,
    kSourcePerformance = 3,
    kSourceFx3 = 4,
    kSourceFx4 = 5,
};

struct FxParam
{
    uint8_t fxId;
    uint8_t param;
};

// In the order of the FX ids (the order the std::map walked them in)
constexpr FxParam kFxIdSynthParams[] = {
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_A, kParamMacro1 },
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_B, kParamMacro2 },
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_C, kParamMacro3 },
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_D, kParamMacro4 },
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_E, kParamMacro5 },
    { Sequencer::strFxConsts::FX_TYPE_VOLUME, kParamVolume },
    { Sequencer::strFxConsts::FX_TYPE_DELAY_SEND, kParamDelaySend },
    { Sequencer::strFxConsts::FX_TYPE_PANNING, kParamPanning },
    { Sequencer::strFxConsts::FX_TYPE_REVERB_SEND, kParamReverbSend },
    { Sequencer::strFxConsts::FX_TYPE_SEND_CC_F, kParamMacro6 },
};

inline uint8_t fxIdToSynthParam(uint8_t fxId)
{
    for (const auto& e : kFxIdSynthParams)
        if (e.fxId == fxId) return e.param;
    return 0;
}

inline uint8_t fxNumberToSynthValuesSource(uint8_t fxN)
{
    switch (fxN)
    {
        case 0: return kSourceFx1;
        case 1: return kSourceFx2;
        case 2: return kSourceFx3;
        case 3: return kSourceFx4;
        default: return kSourceInstrument;
    }
}

// Pad index -> note index: the 48 pads are four rows of 12 notes, the rows swap (pads 0..11 play notes 36..47, 12..23 play 24..35, 24..35 play
// 12..23, 36..47 play 0..11). The order is its own inverse
inline int padToNoteOrder(int pad)
{
    if (pad < 0 || pad > 47) return 0;
    return (3 - pad / 12) * 12 + pad % 12;
}

// SynthInstrumentParamsCC kMacro1..kMacro6 (110..115) -> macro index 0..5
constexpr int kMacroCcFirst = 110;
constexpr int kMacroCcLast = 115;
inline int macroCcIdToIdx(int paramCcId)
{
    return (paramCcId >= kMacroCcFirst && paramCcId <= kMacroCcLast) ? paramCcId - kMacroCcFirst : 0;
}
} // namespace tablemaps

#endif /* TABLE_MAPS_H_ */
