
#ifndef MT_INTERFACE_DEFS_H
#define MT_INTERFACE_DEFS_H

#include "config.h"
#include "displayControls.h"
#include "mtSequencer.h"
#include "mtStructs.h"

#include "interfaceFxDesc.h"
#include "interfaceFxDescZ.h"

#if defined(PLATFORM_IMX) || defined(FEATURE_SYNTH_OPEN)
#define GUI_HANDLE_SYNTH 1
#else
#define GUI_HANDLE_SYNTH 0
#endif

//#define MT_INTERFACE_STARTUP_TIME 10000

//-------------------------------------------------------------
enum mtInterfacePadsDef
{
    // 1
    interfacePad0,
    interfacePad1,
    interfacePad2,
    interfacePad3,
    interfacePad4,
    interfacePad5,
    interfacePad6,
    interfacePad7,
    // 2
    interfacePad8,
    interfacePad9,
    interfacePad10,
    interfacePad11,
    interfacePad12,
    interfacePad13,
    interfacePad14,
    interfacePad15,
    // 3
    interfacePad16,
    interfacePad17,
    interfacePad18,
    interfacePad19,
    interfacePad20,
    interfacePad21,
    interfacePad22,
    interfacePad23,
    // 4
    interfacePad24,
    interfacePad25,
    interfacePad26,
    interfacePad27,
    interfacePad28,
    interfacePad29,
    interfacePad30,
    interfacePad31,
    // 5
    interfacePadKey0,

    interfacePadsCount = 48,
};

enum mtInterfaceButtonsDef
{
    interfaceButton0,
    interfaceButton1,
    interfaceButton2,
    interfaceButton3,
    interfaceButton4,
    interfaceButton5,
    interfaceButton6,
    interfaceButton7,

    interfaceButton8,
    interfaceButton9,
    interfaceButton10,
    interfaceButton11,
    interfaceButton12,

    interfaceButton13,
    interfaceButton14,
    interfaceButton15,
    interfaceButton16,
    interfaceButton17,

    interfaceButton18,
    interfaceButton19,
    interfaceButton20,
    interfaceButton21,
    interfaceButton22,

    interfaceButton23,
    interfaceButton24,
    interfaceButton25,
    interfaceButton26,
    interfaceButton27,

    interfaceButton28,
    interfaceButton29,
    interfaceButton30,
    interfaceButton31,
    interfaceButton32,

    // TRACKER MINI
    interfaceButton33, // srokdowy
    interfaceButton34, // menu
    interfaceButton35, // fn1
    interfaceButton36, // fn2
    interfaceButton37, // fn3
    interfaceButton38, // fn4
    interfaceButton39, // +10
    interfaceButton40, // +1
    interfaceButton41, // -1
    interfaceButton42, // -10

    interfaceButton43, // game

    interfaceButtonsCount
};

enum mtInterfacePotsDef
{
    interfacePot0,

    interfacePotsCount
};

enum mtInterfaceButtonsFunctions
{
    //  stary układ
    //	interfaceButtonPlay 		= interfaceButton23,
    //	interfaceButtonRec 			= interfaceButton24,
    //	interfaceButtonCopy 		= interfaceButton25,
    //	interfaceButtonUp			= interfaceButton26,
    //	interfaceButtonPaste 		= interfaceButton27,
    //
    //	interfaceButtonShift 		= interfaceButton28,
    //	interfaceButtonEnter 		= interfaceButton29,
    //	interfaceButtonLeft 		= interfaceButton30,
    //	interfaceButtonDown 		= interfaceButton31,
    //	interfaceButtonRight 		= interfaceButton32,

    interfaceButtonPlay = interfaceButton23,
    interfaceButtonCopy = interfaceButton24,
    interfaceButtonInsert = interfaceButton25,
    interfaceButtonUp = interfaceButton26,
    interfaceButtonDelete = interfaceButton27,

    interfaceButtonRec = interfaceButton28,
    interfaceButtonShift = interfaceButton29,
    interfaceButtonLeft = interfaceButton30,
    interfaceButtonDown = interfaceButton31,
    interfaceButtonRight = interfaceButton32,

    interfaceButtonParams = interfaceButton8,
    interfaceButtonPerformance = interfaceButton9,
    interfaceButtonFile = interfaceButton10,
    interfaceButtonConfig = interfaceButton11,
    interfaceButtonMaster = interfaceButton12,
    interfaceButtonSampleLoad = interfaceButton13,
    interfaceButtonSamplePlay = interfaceButton14,
    interfaceButtonSampleEdit = interfaceButton15,
    interfaceButtonSampleRec = interfaceButton16,
    interfaceButtonSong = interfaceButton17,
    interfaceButtonNote = interfaceButton18,
    interfaceButtonInstr = interfaceButton19,
    interfaceButtonVol = interfaceButton20, // <<
    interfaceButtonFx = interfaceButton21,  // <<
    interfaceButtonPattern = interfaceButton22,

    interfaceButtonGame = interfaceButton43,

    interfaceButtonFx1 = interfaceButton21,
    interfaceButtonFx2 = interfaceButton20,

    interfaceButtonMiniMiddle = interfaceButton33,  // srokdowy
    interfaceButtonMiniMenu = interfaceButton34,    // menu
    interfaceButtonMiniFn1 = interfaceButton35,     // fn1
    interfaceButtonMiniFn2 = interfaceButton36,     // fn2
    interfaceButtonMiniFn3 = interfaceButton37,     // fn3
    interfaceButtonMiniFn4 = interfaceButton38,     // fn4
    interfaceButtonMiniPlus10 = interfaceButton39,  // +10
    interfaceButtonMiniPlus1 = interfaceButton40,   // +1
    interfaceButtonMiniMinus1 = interfaceButton41,  // -1
    interfaceButtonMiniMinus10 = interfaceButton42, // -10

};

//-------------------------------------------------------------
enum buttonStates
{
    buttonRelease = 0,
    buttonPress,
    buttonHold,
    buttonDouble,
};

enum padStates
{
    padRelease,
    padPress,
    padChange,
};

//-------------------------------------------------------------
enum interfacePopups
{
    mtNotePopup,
    mtIntrPopup,
    mtVolPopup,
    mtFxPopup,
    mtGlobalPopup,

};

enum DisplayThemes
{
    kOriginal = 0,
    kMonochrome,
    kAnniversary,

    kCount
};

const char fileManagerPopupText[][30] = {
    "",
    "Loading files list",
    "Loading projects list",
    "Loading firmwares list",
    "Importing sample to Project",
    "Copying sample",
    "Deleting Instruments",
    "Sample playback",
    "Loading project",
    "Loading project",
    "Saving project",
    "Saving project",
    "Loading pattern",
    "Exporting Song",
    "Exporting Song Stems",
    "Exporting Pattern",
    "Exporting Pattern Stems",
    "Exporting Selection",
    "Saving Recording",
    "Importing Recording",
    "Saving Sample",

    "Importing mod file",
    "Exporting to .it file",

    "Loading Samples",

    "Exporting Samples",
};
//-------------------------------------------------------------

enum interfaceEvents
{
    eventNone,
    eventLoadLastProjFailed,
    eventEventPadPress,
    eventLoadSampleBank,

    eventSwitchModule,
    eventSwitchToPreviousModule,
    eventSwitchModuleWithOptions,
    eventToggleActiveModule,

    eventActivateImageViewer,
    eventActivateGameModule,

    eventSetFileTransferMode,

    eventActivateTestingProcedure,

    interfaceEventsCount
};

enum enumMtOperatingMode
{
    mtOperatingModeNone,
    mtOperatingModeStartup,
    mtOperatingModeOpenProject,
    mtOperatingModeShowStartScreen,
    mtOperatingModeRun,

    mtOperatingModePowerOffSequence,
    mtOperatingModeSleep,

};

struct strSpectrumParams
{
    int16_t* address = nullptr;
    uint32_t length = 0;
    uint8_t recordInProgressFlag = 0;
};

struct strZoomParams
{
    uint16_t zoomPosition = 0;
    uint16_t zoomWidth = MAX_16BIT;
    int32_t zoomStart = 0;
    int32_t zoomEnd = MAX_16BIT;
    float zoomValue = 1;
    int32_t zoomResolution;
    uint8_t lastChangedPoint = 0;
};

class InterfaceGlobals
{
  public:
    char* padNamesPointer[48];

    char intrumentsNames[kTotalInstrumentsCount][SAMPLE_NAME_SIZE + 6];
    char* ptrIntrumentsNames[kTotalInstrumentsCount];

    //-----------------------------------------------------
    char currentFirmwareVersion[32];
    const char* currentFirmwareBuild = nullptr;

    //-----------------------------------------------------
#ifndef TRACKER_MINI
    static constexpr bool invertValForList = false;
#else
    static constexpr bool invertValForList = true;
#endif

    uint8_t fxIdToName(uint8_t id)
    {
        //		uint8_t count;
        for (uint8_t count = 0; count < FX_COUNT; count++)
        {
            if (fxIDs[count] == id)
                return count;
        }

        return 0;
    }
    int16_t fxNameToId(int16_t name)
    {
        if (name >= FX_COUNT)
        {
            return 0;
        }
        else if (name >= 0)
            return fxIDs[name];
        else
            return name;
    }
    uint8_t fxNameCount()
    {
        for (uint8_t count = 1; count < FX_COUNT; count++)
        {
            if (fxIDs[count] == 0)
                return count;
        }

        return 0;
    }

    static constexpr uint8_t fxIDs[FX_COUNT] = {
        Sequencer::strFxConsts::enFxType::FX_TYPE_NONE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_OFF,
        Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME,
        Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING,
        Sequencer::strFxConsts::enFxType::FX_TYPE_MICROTUNING,
        Sequencer::strFxConsts::enFxType::FX_TYPE_GLIDE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_TEMPO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SWING,
        Sequencer::strFxConsts::enFxType::FX_TYPE_MICROMOVE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_GATE_LENGTH,
        Sequencer::strFxConsts::enFxType::FX_TYPE_CHANCE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_ROLL,
        Sequencer::strFxConsts::enFxType::FX_TYPE_ARP,
        Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_NOTE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_INSTRUMENT,
        Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VALUE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VOLUME,
        Sequencer::strFxConsts::enFxType::FX_TYPE_REVERSE_PLAYBACK,
        Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SAMPLE_SLICE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME_LFO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING_LFO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LFO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION_LFO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FINETUNE_LFO,
        Sequencer::strFxConsts::enFxType::FX_TYPE_OVERDRIVE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LOWPASS,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_BANDPASS,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_HIGHPASS,
        Sequencer::strFxConsts::enFxType::FX_TYPE_DELAY_SEND,
        Sequencer::strFxConsts::enFxType::FX_TYPE_REVERB_SEND,
        Sequencer::strFxConsts::enFxType::FX_TYPE_BIT_DEPTH,
        Sequencer::strFxConsts::enFxType::FX_TYPE_TUNE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_UP,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_DOWN,
        Sequencer::strFxConsts::enFxType::FX_TYPE_AMP_ENV,
        Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_ENV,
        Sequencer::strFxConsts::enFxType::FX_TYPE_GRANULAR_LENGTH,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_A,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_B,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_C,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_D,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_E,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_F,
        Sequencer::strFxConsts::enFxType::FX_TYPE_MIDI_CHORD,
        Sequencer::strFxConsts::enFxType::FX_TYPE_STRUM,
#ifdef FEATURE_SYNTH_OPEN
        Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_CHANGE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_MORPH,
#elif defined(FEATURE_SYNTH_PATCHFX)
        Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_CHANGE, // Tracker+ and Mini (P12): the Patch and Morph FX, as on the MK66
        Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_MORPH,
#endif
        Sequencer::strFxConsts::enFxType::FX_TYPE_COND,
        Sequencer::strFxConsts::enFxType::FX_TYPE_TAPE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_SNAP,
        Sequencer::strFxConsts::enFxType::FX_TYPE_TABLE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_NNA,
        Sequencer::strFxConsts::enFxType::FX_TYPE_TSP,
        Sequencer::strFxConsts::enFxType::FX_TYPE_GRV,
        Sequencer::strFxConsts::enFxType::FX_TYPE_HOP,
        Sequencer::strFxConsts::enFxType::FX_TYPE_RMX,
        Sequencer::strFxConsts::enFxType::FX_TYPE_INS,
        Sequencer::strFxConsts::enFxType::FX_TYPE_DJF,
        Sequencer::strFxConsts::enFxType::FX_TYPE_MODFX_SEND,
        Sequencer::strFxConsts::enFxType::FX_TYPE_MODFX_TYPE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_EQ,
        Sequencer::strFxConsts::enFxType::FX_TYPE_XDT,
        Sequencer::strFxConsts::enFxType::FX_TYPE_XDF,
        Sequencer::strFxConsts::enFxType::FX_TYPE_XRS,
        Sequencer::strFxConsts::enFxType::FX_TYPE_XRD,
        Sequencer::strFxConsts::enFxType::FX_TYPE_XRZ,
        Sequencer::strFxConsts::enFxType::FX_TYPE_VMX,
        Sequencer::strFxConsts::enFxType::FX_TYPE_VDE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_VRE,
        Sequencer::strFxConsts::enFxType::FX_TYPE_BREAK_PATTERN,

    };

    static constexpr const char* rndFxName = "Random Fx";

    // The names are string literals in a pointer table (4 B an entry, the text 1 B a character): a char[FX_COUNT][FX_NAME_SIZE + 4] table
    // held 1,728 B for each of the two lists. ptrFxNames[type] is the name of fx type `type` (ptrAllFxNames[0] is "Random Fx").
    static constexpr const char* ptrAllFxNames[FX_COUNT + 1] = {
        rndFxName,
        "- - None",
        "! - Off",
        "V - Volume/Velocity",
        "P - Panning",
        "M - Micro-tune/Pitchbend",
        "G - Glide",
        "T - Tempo",
        "I - Swing",
        "m - Micro-move",
        "q - Gate Length",
        "C - Chance",
        "R - Roll",
        "A - Arp",
        "n - Random Note",
        "i - Random Instrument",
        "x - Random FX value",
        "v - Random Volume",
        "r - Reverse Sample Playback",
        "p - Position",
        "S - Slice",
        "g - Volume LFO",
        "h - Panning LFO",
        "j - Filter LFO",
        "k - Position LFO",
        "l - Finetune LFO",
        "D - Overdrive",
        "L - Low-pass",
        "B - Band-pass",
        "H - High-pass",
        "s - Delay Send",
        "t - Reverb Send",
        "E - Bit Depth",
        "U - Tune",
        "F - Slide up",
        "J - Slide down",
        "w - WT Volume Env",
        "y - WT Filter Env",
        "z - Granular Length",
#ifdef FEATURE_SYNTH
        "a - CC A / MACRO 1",
        "b - CC B / MACRO 2",
        "c - CC C / MACRO 3",
        "d - CC D / MACRO 4",
        "e - CC E / MACRO 5",
        "f - CC F / MACRO 6",
#else
        "a - CC A",
        "b - CC B",
        "c - CC C",
        "d - CC D",
        "e - CC E",
        "f - CC F",
#endif
        "0 - MIDI Chord",
        "u - Strum",
#ifdef FEATURE_SYNTH_OPEN
        "O - Patch",
        "o - Morph",
#elif defined(FEATURE_SYNTH_PATCHFX)
        "O - Patch",
        "o - Morph",
#endif
        "K - Chance FX",
        "W - Tape",
        "N - Snap",
        "Y - Table",
        "Q - NNA",
        "2 - Transpose",
        "X - Groove",
        "3 - Hop",
        "4 - Remix",
        "1 - Trigger next track",
        "5 - DJ Filter",
        "6 - ModFX send",
        "9 - ModFX type",
        "7 - EQ bank",
        "8 - Delay time",
        "& - Delay feedback",
        "# - Reverb size",
        "~ - Reverb damping",
        "* - Reverb freeze",
        "+ - ModFX volume",
        "= - Delay volume",
        "$ - Reverb volume",
        "x - Break pattern"
    };

    static constexpr const char* ptrAllFxNamesShort[FX_COUNT + 1] = {
        rndFxName,
        "None",
        "Off",
        "Volume",
        "Panning",
        "Micro-tune",
        "Glide",
        "Tempo",
        "Swing",
        "Micro-move",
        "Gate Length",
        "Chance",
        "Roll",
        "Arp",
        "Rnd Note",
        "Rnd Instrument",
        "Rnd FX value",
        "Rnd Volume",
        "Rev Playback",
        "Position",
        "Slice",
        "Vol LFO",
        "Pan LFO",
        "Filt LFO",
        "Pos LFO",
        "F.tune LFO",
        "Overdrive",
        "Low-pass",
        "Band-pass",
        "High-pass",
        "Delay Send",
        "Reverb Send",
        "Bit Depth",
        "Tune",
        "Slide up",
        "Slide down",
        "WT Vol Env",
        "WT Filt Env",
        "Gran Length",
#ifdef FEATURE_SYNTH
        "CC A / MACRO 1",
        "CC B / MACRO 2",
        "CC C / MACRO 3",
        "CC D / MACRO 4",
        "CC E / MACRO 5",
        "CC F / MACRO 6",
#else
        "CC A",
        "CC B",
        "CC C",
        "CC D",
        "CC E",
        "CC F",
#endif
        "MIDI Chord",
        "Strum",
#ifdef FEATURE_SYNTH_OPEN
        "Patch",
        "Morph",
#elif defined(FEATURE_SYNTH_PATCHFX)
        "Patch",
        "Morph",
#endif
        "Chance FX",
        "Tape",
        "Snap",
        "Table",
        "NNA",
        "Transpose",
        "Groove",
        "Hop",
        "Remix",
        "Trig next",
        "DJ Filter",
        "ModFX send",
        "ModFX type",
        "EQ bank",
        "Delay time",
        "Delay fdbk",
        "Rev size",
        "Rev damp",
        "Rev freeze",
        "ModFX vol",
        "Delay vol",
        "Reverb vol",
        "Break pattern"
    };

    static constexpr const char* const* ptrFxNames = &ptrAllFxNames[1];

#if defined(FW_TRIM) && defined(FEATURE_SYNTH_OPEN)
    char* fxDescPtr(int16_t id) { return const_cast<char*>(fxDescZText(id)); }   // inflated on first use (interfaceFxDescZ.cpp)
#else
    char* fxDescPtr(int16_t id)
    {
        if (id >= 0)
            return (char*)fxDescriptions[id];
        else
            return nullptr;
    }
#endif

    // oswiezanie listy plikow w sampleloaderze
    bool refreshFileExplorer = false;
    bool devMode = false;
    bool playStopLock = false; // Config > Features > Play stop lock: Play alone does not stop a running song
};

typedef void (*editFunct_t)(int16_t);
typedef uint8_t (*editFunct1_t)(int16_t);

typedef struct node
{
    uint8_t isActive;
    editFunct_t editFunct;
    uint8_t reverseInput;

} select_node_t;

typedef struct node1
{
    uint8_t isActive;
    editFunct1_t editFunct;
    uint8_t reverseInput;

} select_node1_t;

extern InterfaceGlobals interfaceGlobals;

#endif
