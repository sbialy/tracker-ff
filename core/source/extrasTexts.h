#pragma once
// The text tenant of /Plugins/Ext/extras-abi<major>.plg (ext_abi.h EXT_SUB_TEXTS): data that is only read, the random name word tables, the FX
// description texts, the credits and the long help texts of the Config menu. Where the data lives:
//   release image of the original Tracker (FEATURE_TEXT_MODULE): extrasTextsData.cpp and mtRandomNameTabs.cpp are in the card module, the image
//     asks for a blob (extrasTextBlob) and the module is loaded on the first ask. Without a matching extras.plg a blob is null: the random
//     name is a plain name, the help texts are blank, Font 2 is Roboto Mono and the Whiteout and Anniversary themes are the default theme.
//   every other build (Tracker+, Mini, the stock image, the plain sims): the same two sources are linked into the image, a blob is a direct call.
#include <stdint.h>

enum : uint32_t
{
    EXTRAS_TEXT_NAME1 = 0,         // the deflated random name word table 1 (mtRandomNameTabs.h)
    EXTRAS_TEXT_NAME2 = 1,         // the deflated random name word table 2
    EXTRAS_TEXT_FXDESC = 2,        // the deflated fx description texts (interfaceFxDescZData.h), FW_TRIM + FEATURE_SYNTH_OPEN images only
    EXTRAS_TEXT_CREDITS = 3,       // the credits page, plain text with its end 0
    EXTRAS_TEXT_PADLAY = 4,        // Config help: Notes layout, plain text with its end 0
    EXTRAS_TEXT_HEXMODE = 5,       // Config help: Hex mode, plain text with its end 0
    EXTRAS_TEXT_LEARN_SLOT = 6,    // Config help: MIDI learn: Mapping, plain text with its end 0
    EXTRAS_TEXT_LEARN_IN = 7,      // Config help: MIDI learn: CC in, plain text with its end 0
    EXTRAS_TEXT_LEARN_ARM = 8,     // Config help: MIDI learn: Learn, plain text with its end 0
    EXTRAS_TEXT_LEARN_TARGET = 9,  // Config help: MIDI learn: Target, plain text with its end 0
    EXTRAS_TEXT_LEARN_RANGE = 10,  // Config help: MIDI learn: Min and Max, plain text with its end 0
    EXTRAS_TEXT_LEARN_DELETE = 11, // Config help: MIDI learn: Delete, plain text with its end 0
    EXTRAS_TEXT_TUNE_FILE = 12,    // Config help: Tuning: Scale file, plain text with its end 0
    EXTRAS_TEXT_TUNE_NAMES = 13,   // Config help: Tuning: Note names, plain text with its end 0
    EXTRAS_TEXT_MPE_OUT = 14,      // Config help: Project Settings: MPE out, plain text with its end 0
    EXTRAS_TEXT_FONT2_0 = 15,      // the Liberation Sans font set (Config > Font 2), five deflated streams in the order of fontsData2: Regular 14, Regular 17, Bold 14, Bold 17, Regular 12
    EXTRAS_TEXT_FONT2_1 = 16,
    EXTRAS_TEXT_FONT2_2 = 17,
    EXTRAS_TEXT_FONT2_3 = 18,
    EXTRAS_TEXT_FONT2_4 = 19,
    EXTRAS_TEXT_THEME_WHITEOUT = 20,   // the built in Whiteout theme, one Theme struct (sizeof(Theme) B)
    EXTRAS_TEXT_THEME_ANNIVERSARY = 21, // the built in Anniversary theme, one Theme struct
    // Config help texts, plain text with its end 0 (the rows of configMenu.cpp, configMenuDefs.h and its .inc files hold the reference)
    EXTRAS_TEXT_H_FX_SLOTS = 22,
    EXTRAS_TEXT_H_STRUM_VOL = 23,
    EXTRAS_TEXT_H_PAT_LEN = 24,
    EXTRAS_TEXT_H_MACRO_MODE = 25,
    EXTRAS_TEXT_H_TRANSPOSE = 26,
    EXTRAS_TEXT_H_SCALE_SNAP = 27,
    EXTRAS_TEXT_H_PAIR = 28,
    EXTRAS_TEXT_H_TUNE_N = 29,
    EXTRAS_TEXT_H_TUNE_PERIOD = 30,
    EXTRAS_TEXT_H_TUNE_PER = 31,
    EXTRAS_TEXT_H_TUNE_HZ_FINE = 32,
    EXTRAS_TEXT_H_TUNE_ROOT = 33,
    EXTRAS_TEXT_H_TUNE_HZ = 34,
    EXTRAS_TEXT_H_EQ_BANK = 35,
    EXTRAS_TEXT_H_EQ_TRACK = 36,
    EXTRAS_TEXT_H_MOVE_PROJ = 37,
    EXTRAS_TEXT_H_GROOVE = 38,
    EXTRAS_TEXT_H_PROGRAM_IN = 39,
    EXTRAS_TEXT_H_MIDI_GLIDE = 40,
    EXTRAS_TEXT_H_RANDOM_SEED = 41,
    EXTRAS_TEXT_H_REC_JOIN = 42,
    EXTRAS_TEXT_H_PATTERN_VM = 43
};

// The blob of an id and its size in bytes (text: with the end 0), null and 0 when this build has none (no card module, no such id)
const void* extrasTextBlob(uint32_t id, uint32_t* bytes);

// A long text that lives in the tenant, as a reference a menu row can hold in place of the text: "\001" and the id (an id of 1 or more). Resolved
// where the text is shown (cConfigEditor::itemEditorOpen), a text that is not a reference passes unchanged. A missing file gives "".
#define EXTRAS_TEXT_REF(id) { '\001', char(id), '\0' }
const char* extrasTextResolve(const char* text);
