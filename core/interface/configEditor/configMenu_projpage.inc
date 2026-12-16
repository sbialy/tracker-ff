// configMenu.cpp, included where this block was: the Project Settings page of the File screen (FEATURE_FF_CORE), its rows
#ifdef FEATURE_FF_CORE
static const char fxSlotsDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_FX_SLOTS);   // the text is in extrasTextsData.cpp
static const char* const strumVolTexts[11] = { "0 %", "10 %", "20 %", "30 %", "40 %", "50 %", "60 %", "70 %", "80 %", "90 %", "100 %" };
static const char strumVolDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_STRUM_VOL);   // the text is in extrasTextsData.cpp
const strItemTypeListTextWithAction setupFxSlots{ &projFxSlots, 2, onOffStateTexts, setProjFxSlots };
// The page, top to bottom: the pattern (4 FX Slots, Pattern divider), the sound of the project (Anti-aliasing, Limiter mode, Sends mode, Extra headroom,
// Snap to zero), the synth and the takes (Macro depth, Strum volume, Random seed, Reroll seed), then the notes: the pad scale, its root and layout, and
// next to them MIDI learn, Tuning and MPE out. The nine stock rows write the same fields with the same actions as in the Config group they came from
// (configMenu.cpp, PROJ_ROW_*), so a saved project does not change. Nothing per track is on this page: Scale snap, Stereo pairs, Groove and the Track EQ
// are on the Track Settings page (Master cycle, Shift + Master, synth-open/track_ui.cpp), they store the same project.mtff keys as before
cMenuItem melFxSlots(menuProjectPage, "4 FX Slots", fxSlotsDesc, menuTypeItemListTextWithAction, &setupFxSlots);
PROJ_ROW_PATTERN_DIV(menuProjectPage);
static const char patLenDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_PAT_LEN);   // the text is in extrasTextsData.cpp
const strItemTypeListValues setupPatLen{ &projPatLen, 0, 127, 1, 1, setProjPatLen };
cMenuItem melPatLen(menuProjectPage, "Default pattern length", patLenDesc, menuTypeItemListValues, &setupPatLen);
PROJ_ROW_ANTIALIASING(menuProjectPage);
PROJ_ROW_LIMITER(menuProjectPage);
PROJ_ROW_SENDS(menuProjectPage);
PROJ_ROW_HEADROOM(menuProjectPage);
PROJ_ROW_SNAP_TO_ZERO(menuProjectPage);
#ifdef FEATURE_SYNTH_OPEN
static const char* const macroModeTexts[3] = { "Per patch", "Add", "Scale" };
static const char macroModeDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_MACRO_MODE);   // the text is in extrasTextsData.cpp
const strItemTypeListTextWithAction setupMacroMode{ &projMacroMode, 3, macroModeTexts, setProjMacroMode };
cMenuItem melMacroMode(menuProjectPage, "Macro depth", macroModeDesc, menuTypeItemListTextWithAction, &setupMacroMode);
#endif
const strItemTypeListTextWithAction setupStrumVolume{ &projStrumVolume, 11, strumVolTexts, setProjStrumVolume };
cMenuItem melStrumVolume(menuProjectPage, "Strum volume", strumVolDesc, menuTypeItemListTextWithAction, &setupStrumVolume);
// seeded random takes (mtSequencer.h, seqRandom.h): 0 shows Off, 1 to 255 are the seeds
const strItemTypeListValues setupRandomSeed{ &sequencer.randomSeed, 0, 255, 1, 0, setRandomSeedValue, "Off" };
const strItemTypeActionButton setupRerollSeed{ rerollRandomSeedAction, nullptr };
cMenuItem melRandomSeed(menuProjectPage, "Random seed", randomSeedDesc, menuTypeItemListValues, &setupRandomSeed);
cMenuItem melRerollSeed(menuProjectPage, "Reroll seed", rerollSeedDesc, menuTypeItemActionButton, &setupRerollSeed);
#ifdef FF_USE_OURS
static const char* const useOursDesc =
  "Switches the synth parts of this project that use the stock ACD, FAT, VAP, WTFM or PERC to the FF engines of the same name, with the same patches. "
  "A part counts when its engine is not the default or its patch is not named Init. The project still opens and sounds the same on the original "
  "Tracker and on older firmware. Needs the FF engines in Plugins/Synth on the card.";
const strItemTypeActionButton setupUseOurs{ useOurSynthsAction, nullptr };
cMenuItem melUseOurs(menuProjectPage, "Use our synths", useOursDesc, menuTypeItemActionButton, &setupUseOurs);
#endif
// Transpose (core/source/mtTranspose.h, project.mtff tsp.project): the 0..96 list shows -48..48 semitones, 0 shows Off
static const char transposeDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TRANSPOSE);   // the text is in extrasTextsData.cpp
const strItemTypeListValues setupTranspose{ &projTranspose, 0, 96, 1, -48, setProjTranspose, "Off" };
cMenuItem melTranspose(menuProjectPage, "Transpose", transposeDesc, menuTypeItemListValues, &setupTranspose);
PROJ_ROW_PADS_SCALE(menuProjectPage);
PROJ_ROW_PADS_ROOT(menuProjectPage);
PROJ_ROW_PADS_LAYOUT(menuProjectPage);

// Groove: the store and the presets of the Track Settings page (Groove column), no rows here any more
#include "configMenu_groove.inc"

// MIDI learn (core/source/midiLearn.h, project.mtff learn.map): up to 128 CC mappings of the project. The rows edit one mapping at a time
static const char* const learnArmTexts[2] = { "Off", "Move a knob" };
// The long help texts of the learn rows, Scale file, Note names and MPE out are in the text tenant of extras.plg (core/source/extrasTexts.h):
// the row holds a reference that the Config menu resolves when it shows the help, blank when the file is missing
static const char learnSlotDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_SLOT);
static const char learnInDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_IN);
static const char learnArmDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_ARM);
static const char learnTargetDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_TARGET);
static const char learnRangeDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_RANGE);
static const char learnDeleteDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_LEARN_DELETE);
const strItemTypeListValues setupLearnSlot{ &learnSlot, 0, 127, 1, 1, setLearnSlot };
const strItemTypeListValues setupLearnIn{ &learnIn, 0, 127, 1, 0, setLearnIn };
const strItemTypeListTextWithAction setupLearnArm{ &learnArm, 2, learnArmTexts, setLearnArm };
const strItemTypeListTextWithAction setupLearnTarget{ &learnTarget, uint8_t(midilearn::kTargets + 1), midilearn::kTargetName, setLearnRow };
const strItemTypeListValues setupLearnLo{ &learnLo, 0, 127, 1, 0, setLearnRow };
const strItemTypeListValues setupLearnHi{ &learnHi, 0, 127, 1, 0, setLearnRow };
const strItemTypeActionButton setupLearnDelete{ learnDeleteAction, nullptr };
cMenuGroup menuLearn(menuProjectPage, "MIDI learn", 7);
cMenuItem melLearnSlot(menuLearn, "Mapping", learnSlotDesc, menuTypeItemListValues, &setupLearnSlot);
cMenuItem melLearnIn(menuLearn, "CC in", learnInDesc, menuTypeItemListValues, &setupLearnIn);
cMenuItem melLearnArm(menuLearn, "Learn", learnArmDesc, menuTypeItemListTextWithAction, &setupLearnArm);
cMenuItem melLearnTarget(menuLearn, "Target", learnTargetDesc, menuTypeItemListTextWithAction, &setupLearnTarget);
cMenuItem melLearnLo(menuLearn, "Min", learnRangeDesc, menuTypeItemListValues, &setupLearnLo);
cMenuItem melLearnHi(menuLearn, "Max", learnRangeDesc, menuTypeItemListValues, &setupLearnHi);
cMenuItem melLearnDelete(menuLearn, "Delete", learnDeleteDesc, menuTypeItemActionButton, &setupLearnDelete);

// Tuning (core/source/mtTuning.h, project.mtff tune.*): a tuning of N notes per period for samples and synth parts. The default (12, 2/1, key 60,
// 261.6256 Hz) is today's pitch and is not stored. With N not 12 the note names are degrees, Scale snap works in N degrees and the pads play every key
cMenuGroup menuTuning(menuProjectPage, "Tuning", 15);
static const char* const tunePeriodTexts[8] = { "2/1 1200", "3/1 1902", "3/2 702", "4/1 2400", "5/2 1586", "1205", "1210", "Custom" };
static const char* const tuneHzTexts[9] = { "261.6256", "264.0000", "256.0000", "256.8687", "220.0000", "432.0000", "440.0000", "442.0000", "Custom" };
static const char tuneNDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_N);   // the text is in extrasTextsData.cpp
static const char tunePeriodDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_PERIOD);   // the text is in extrasTextsData.cpp
static const char tunePerDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_PER);   // the text is in extrasTextsData.cpp
static const char tuneHzFineDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_HZ_FINE);   // the text is in extrasTextsData.cpp
static const char tuneRootDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_ROOT);   // the text is in extrasTextsData.cpp
static const char tuneHzDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_H_TUNE_HZ);   // the text is in extrasTextsData.cpp
const strItemTypeListValues setupTuneN{ &projTuneN, 0, 127, 1, 1, setProjTune };
const strItemTypeListTextWithAction setupTunePeriod{ &projTunePeriod, 8, tunePeriodTexts, setProjTune };
const strItemTypeListValues setupTuneRoot{ &projTuneRoot, 0, 127, 1, 0, setProjTune };
const strItemTypeListTextWithAction setupTuneHz{ &projTuneHz, 9, tuneHzTexts, setProjTune };
cMenuItem melTuneN(menuTuning, "Notes/period", tuneNDesc, menuTypeItemListValues, &setupTuneN);
cMenuItem melTunePeriod(menuTuning, "Period", tunePeriodDesc, menuTypeItemListTextWithAction, &setupTunePeriod);
cMenuItem melTuneRoot(menuTuning, "1/1 key", tuneRootDesc, menuTypeItemListValues, &setupTuneRoot);
cMenuItem melTuneHz(menuTuning, "1/1 Hz", tuneHzDesc, menuTypeItemListTextWithAction, &setupTuneHz);
const strItemTypeListValues setupPerH{ &projPerH, 0, 48, 1, 0, setProjTune };
const strItemTypeListValues setupPerC{ &projPerC, 0, 99, 1, 0, setProjTune };
const strItemTypeListValues setupPerD{ &projPerD, 0, 99, 1, 0, setProjTune };
const strItemTypeListValues setupPerM{ &projPerM, 0, 9, 1, 0, setProjTune };
const strItemTypeListValues setupHzH{ &projHzH, 0, 40, 1, 0, setProjTune };
const strItemTypeListValues setupHzU{ &projHzU, 0, 99, 1, 0, setProjTune };
const strItemTypeListValues setupHzD{ &projHzD, 0, 99, 1, 0, setProjTune };
const strItemTypeListValues setupHzE{ &projHzE, 0, 99, 1, 0, setProjTune };
cMenuItem melPerH(menuTuning, "Period 100c", tunePerDesc, menuTypeItemListValues, &setupPerH);
cMenuItem melPerC(menuTuning, "Period 1c", tunePerDesc, menuTypeItemListValues, &setupPerC);
cMenuItem melPerD(menuTuning, "Period .01c", tunePerDesc, menuTypeItemListValues, &setupPerD);
cMenuItem melPerM(menuTuning, "Period .001c", tunePerDesc, menuTypeItemListValues, &setupPerM);
cMenuItem melHzH(menuTuning, "Hz 100", tuneHzFineDesc, menuTypeItemListValues, &setupHzH);
cMenuItem melHzU(menuTuning, "Hz 1", tuneHzFineDesc, menuTypeItemListValues, &setupHzU);
cMenuItem melHzD(menuTuning, "Hz .01", tuneHzFineDesc, menuTypeItemListValues, &setupHzD);
cMenuItem melHzE(menuTuning, "Hz .0001", tuneHzFineDesc, menuTypeItemListValues, &setupHzE);
// Scale file: a Scala .scl of the card (/Tunings) as the tuning. The list is filled when the page opens (mtTuneScale.cpp), the count follows it
static const char tuneFileDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_TUNE_FILE);
static strItemTypeListTextWithAction setupTuneFile{ &projTuneFile, 1, tunescale::list(), setProjTuneFile };
cMenuItem melTuneFile(menuTuning, "Scale file", tuneFileDesc, menuTypeItemListTextWithAction, &setupTuneFile);
void tuneFileListSync() { setupTuneFile.count = uint8_t(tunescale::entries()); }
// Note names (phase 3, mtTuning.h noteNameUd): degrees (17.2) or ups and downs (^C#4) for an octave EDO whose fifth names every degree
static const char* const tuneNamesTexts[2] = { "Degrees", "Ups+downs" };
static const char tuneNamesDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_TUNE_NAMES);
static const strItemTypeListTextWithAction setupTuneNames{ &projTuneNames, 2, tuneNamesTexts, setProjTuneNames };
cMenuItem melTuneNames(menuTuning, "Note names", tuneNamesDesc, menuTypeItemListTextWithAction, &setupTuneNames);
// Reset tuning: back to the tuning of a new project (12 notes of 1200 cents, key 60, 261.6256 Hz, no Scala file, Degrees), so project.mtff drops its tune.* lines
static const char tuneResetDesc[] = "Puts the tuning back to 12 notes per period of 1200 cents, 1/1 key 60 at 261.6256 Hz, drops the Scale file and shows Degrees as note names. "
  "The project then saves without tuning lines. Not while the sequencer plays.";
const strItemTypeActionButton setupTuneReset{ tuningResetAction, nullptr };
cMenuItem melTuneReset(menuTuning, "Reset tuning", tuneResetDesc, menuTypeItemActionButton, &setupTuneReset);

// MPE out (core/source/mtMpeOut.h, project.mtff mpe.out): the MIDI instruments play through one MPE lower zone, master channel 1 and this many member
// channels 2 and up, one per sounding note, with its own pitch bend. The last row of the page
static const char mpeOutDesc[] = EXTRAS_TEXT_REF(EXTRAS_TEXT_MPE_OUT);
const strItemTypeListValues setupMpeOut{ &projMpeOut, 0, 15, 1, 0, setProjMpeOut, "Off" };
cMenuItem melMpeOut(menuProjectPage, "MPE out", mpeOutDesc, menuTypeItemListValues, &setupMpeOut);

// the value column of the Tuning row. A buffer of its own: cMenuGroup::reloadValues keeps the pointer of every row and the list draws them after the last
// one was asked. The per track settings (Scale snap, Stereo pairs, Groove, Track EQ) are not here: the Track Settings page of the Master cycle has them
static const char* projectPageRowValue(uint8_t row)
{
    static char tuningText[16];
    // rows from the end: MPE out, Tuning, MIDI learn
    if (row != projectPageRows - 2) return nullptr;
    if (tuning::cfg.file)
    {   // the Scala file: its name without the extension, 15 characters at most
        snprintf(tuningText, sizeof(tuningText), "%s", tuning::fileName[0] ? tuning::fileName : "Scala");
        char* dot = strrchr(tuningText, '.');
        if (dot) *dot = 0;
        return tuningText;
    }
    if (tuning::isDefault()) return "12 EDO";
    snprintf(tuningText, sizeof(tuningText), tuning::cfg.periodMc == tuning::kDefPeriodMc ? "%d EDO" : "%d/period", int(tuning::cfg.n));
    return tuningText;
}

// Config start, before the lists are made: Config hides the page (the last group of the base list), the page shows only itself. The base
// list and the page group keep their selection while the page is open, so Config opens where it was left
void cConfigEditor::projectPageSetup()
{
    static uint8_t configGroup = 0;   // the base list selection of Config, while the page has it
    constexpr uint8_t page = baseMenuGroupCount - 1;
    const uint8_t shown = page - usbMenuSync();   // the groups Config lists: the USB entry is not one of them while it is hidden
    if (menuBase.getCount() == baseMenuGroupCount) menuBase.selectedItem = configGroup < shown ? configGroup : 0;   // the page was open
    menuBase.setCount(shown);
    menuProjectPage.childValue = projectPageRowValue;
    if (!projectPage) return;
    learnPageOpen = true;   // MIDI learn rows redraw the page
    configGroup = menuBase.selectedItem;
    tunescale::scan();
    tuneFileListSync();
    projectPageSync();
    menuBase.setCount(baseMenuGroupCount);
    menuBase.selectedItem = page;
    menuProjectPage.selectedItem = 0;
}

#endif
