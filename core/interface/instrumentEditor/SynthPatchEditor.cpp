#include "instrumentEditor/instrumentEditor.h"

#if GUI_HANDLE_SYNTH

#include "PolySynth/Patch.h"

#include "core/interfacePopups.h"
#include "fileManager.h"

#include "interruptsControl.h"
#include "util_math.h"
#include "util_string.h"

#include "mtAudioEngine.h"
#ifdef FEATURE_PLUG_HOST
#include "core/interface.h"
#include "cr_section_macros.h"
#include "open_load.h"
#include "plug_host.h"
#include "spectrumControl.h"
#endif

#include <cmath>

const char* const OffOnNames[] = { "Off", "On" };
#ifdef FEATURE_SYNTH_OPEN
#include "open_section_icon.h"

// SYNTH_OPEN (MK66): the built-in engines' editor icons in engine_list.h order (EngineRef::builtin). A plugin engine shows its
// card logo (synth-open/plug_logo.h, FEATURE_PLUG_HOST) or, without one, its name.
static const int synthModelListImages[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, FACTORY, DEF, PATCH_ENGINE, MINI_ICON, ICON) \
    enDisplayBitmaps::ICON,
#include "engine_list.h"
#undef SYNTH_ENGINE
};
// SectionIcon (synth-open/open_section_icon.h) to the editor's section icon
static constexpr int8_t kSectionBitmap[] = {
    kBitmapEnv,  kBitmapFilter, kBitmapGear,   kBitmapLfo,        kBitmapMod,   kBitmapOsc, kBitmapKick,
    kBitmapTom,  kBitmapSnare,  kBitmapHihat,  kBitmapCymbal,     kBitmapPercussion, kBitmapMixer, kBitmapFX,
};
static_assert(sizeof(kSectionBitmap) == size_t(polysynth::open::SectionIcon::kFX) + 1, "one icon per SectionIcon");
#else
#if defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
#include "open_section_icon.h"

// A plugin engine's sections take the icon and grid label of the MK66 table (synth-open/open_section_icon.h) as on the OG: the stock chain
// below leaves the open sections blank (ALCO "Osc Mix" / "Sub Mix", FM4 "Operator", ...) and has no "Contour" rule ahead of "Filter"
// (D-Type "Filter Contour" is an envelope). No rule: the section's short name without an icon. Stock lib engines keep the chain.
static constexpr int8_t kSectionBitmap[] = {
    kBitmapEnv,  kBitmapFilter, kBitmapGear,   kBitmapLfo,        kBitmapMod,   kBitmapOsc, kBitmapKick,
    kBitmapTom,  kBitmapSnare,  kBitmapHihat,  kBitmapCymbal,     kBitmapPercussion, kBitmapMixer, kBitmapFX,
};
static_assert(sizeof(kSectionBitmap) == size_t(polysynth::open::SectionIcon::kFX) + 1, "one icon per SectionIcon");
#endif

static const int synthModelListImages[Synth::kSynthTypes.size()] = {
    enDisplayBitmaps::kBitmapACD,  enDisplayBitmaps::kBitmapFAT,  enDisplayBitmaps::kBitmapVAP,
    enDisplayBitmaps::kBitmapWTFM, enDisplayBitmaps::kBitmapPERC, enDisplayBitmaps::kBitmapDIRT,
    enDisplayBitmaps::kBitmapCHIP
};
#endif

static cInstrumentEditor* IE = &instrumentEditor;

#ifdef FEATURE_SYNTH_OPEN
// Patch Vary (idea 2.4): button 3 nudges every parameter of the open patch, Shift + button 3 takes the last Vary back, Shift + encoder
// sets the amount. Editor state only, nothing of it is saved: a varied patch is an ordinary edited patch (saved by Save).
static uint8_t s_varyPercent = 10;   // share of each parameter's range, 5..100 (100 = Randomize)
static uint32_t s_varyRng = 0;
static float s_varyUndo[polysynth::open::kMaxParams];
static int s_varyUndoCount = 0;
static const polysynth::Patch* s_varyUndoPatch = nullptr;   // the live patch the undo belongs to (Init or an engine change makes another)
static bool s_varyUndoValid = false;
#elif defined(FEATURE_SYNTH_PATCHFX)
// Patch Vary on Tracker+ and Mini (IMX port P12, Synth::varyPatch): F4 varies, Shift + F4 undoes, Shift + encoder sets the amount (Tracker+).
// The Mini has no encoder and its Shift + Plus / Minus is the master volume: F4 held + Plus / Minus sets the amount and F4 then varies
// on release only when no amount key was pressed. The amount, generator and undo live in Synth (SDRAM), this byte too.
#include "cr_section_macros.h"
__NOINIT(EXTERNAL_RAM) static uint8_t s_varyAmountKeyed; // written at every F4 press before anything reads it
#endif

#include "SynthPatchEditor_view_data.inc"

// FEATURE_PLUG_HOST or not (Tracker+ and Mini build without it)
namespace
{
// The macro target list: entry 0 is Unassigned, entry k the k-th parameter that is listed (a wave file parameter is not while /Waves holds no wave).
// Without the open synth the entry is the parameter id + 1.
int macroPickCount(const polysynth::Patch& patch)
{
    const auto& params = patch.getMetadata().params;
    int n = 0;
    for ([[maybe_unused]] const auto& p : params)
    {
#if defined(FEATURE_SYNTH_OPEN) || (defined(FEATURE_PLUG_HOST) && defined(PLATFORM_IMX))   // the wave file rows, MK66 and IMX (PLUG_EXT_FILES)
        if (polysynth::open::waveFileRowHidden(p.displayName.c_str(), p.isEnum, float(p.minValue), float(p.maxValue))) continue;
#endif
        n++;
    }
    return n;
}

// The parameter id of entry `entry` (>= 1), -1 for none
int macroPickId(const polysynth::Patch& patch, int entry)
{
    const auto& params = patch.getMetadata().params;
    int n = 0;
    for (int i = 0; i < int(params.size()); i++)
    {
#if defined(FEATURE_SYNTH_OPEN) || (defined(FEATURE_PLUG_HOST) && defined(PLATFORM_IMX))   // the wave file rows, MK66 and IMX (PLUG_EXT_FILES)
        if (polysynth::open::waveFileRowHidden(params[i].displayName.c_str(), params[i].isEnum, float(params[i].minValue), float(params[i].maxValue))) continue;
#endif
        if (++n == entry) return i;
    }
    return -1;
}

// The entry of parameter id `id`, 0 (Unassigned) when it is not listed
int macroPickEntry(const polysynth::Patch& patch, int id)
{
    const auto& params = patch.getMetadata().params;
    int n = 0;
    for (int i = 0; i < int(params.size()); i++)
    {
#if defined(FEATURE_SYNTH_OPEN) || (defined(FEATURE_PLUG_HOST) && defined(PLATFORM_IMX))   // the wave file rows, MK66 and IMX (PLUG_EXT_FILES)
        if (polysynth::open::waveFileRowHidden(params[i].displayName.c_str(), params[i].isEnum, float(params[i].minValue), float(params[i].maxValue)))
        {
            if (i == id) return 0;
            continue;
        }
#endif
        n++;
        if (i == id) return n;
    }
    return 0;
}
} // namespace

#include "SynthPatchEditor_view_tick.inc"

static void functSynthActionButtons(uint8_t button);
static void functSynthPatchSaveAsKeyboardActionButtons(uint8_t button);
static void functSynthMacroNameKeyboardActionButtons(uint8_t button);

static void functSynthPatchEditEncoder(int16_t value);
static void functSynthPatchEditUp();
static void functSynthPatchEditDown();
static void functSynthPatchEditLeft();
static void functSynthPatchEditRight();

static void functSynthPatchEditMiniMiddle(uint8_t state);
static void functSynthPatchEditPads(uint8_t pad, uint8_t state, int16_t);

static void functSynthPatchEditInsert();
static void functSynthPatchEditDelete();

static void functSynthPatchKeyboardCancel();
static void functSynthPatchSaveAsKeyboardConfirm();
static void functSynthMacroNameKeyboardConfirm();

static void functSynthSave();
static void functSynthSaveAs();
static void functSynthBack();
static void functSynthInit();
#ifdef FEATURE_SYNTH_OPEN
static void functSynthVary();
static void synthVaryShowAmount();
static void synthVaryForget();
#elif defined(FEATURE_SYNTH_PATCHFX)
static void functSynthVaryKey(uint8_t state);
static void synthVaryShowAmount();
#endif
static void functSynthInitConfirm();
static void functSynthInitCancel();

#if defined(PLATFORM_IMX)
#include "cr_section_macros.h"
// Tracker+ and Mini: the value list of the line on screen in fixed SDRAM, not the heap. On IMX a failed new never returns null (the malloc
// guard spins), and a list of up to 3.5 KB on every selection cut holes in the DTCM heap the plugin picks need. A list longer than
// kValueListMax stays on the bar, as a full heap did. false: nothing to show (both pointers null)
static constexpr int kValueListMax = 128;
__NOINIT(EXTERNAL_RAM) static char s_valueListText[kValueListMax * cInstrumentEditor::kMaxSynthListStringLen];
__NOINIT(EXTERNAL_RAM) static char* s_valueListNames[kValueListMax];
static bool newValueList(char*& text, char**& names, int length, int stringLen)
{
    const bool fits = length > 0 && length <= kValueListMax && stringLen <= cInstrumentEditor::kMaxSynthListStringLen;
    text = fits ? s_valueListText : nullptr;
    names = fits ? s_valueListNames : nullptr;
    return fits;
}
#else
// The value list of the parameter or macro line on screen, replaced on every selection. On the MK66 operator new is malloc and returns
// null on a full heap, so the nothrow form is the one whose result the compiler keeps checking. false: nothing is allocated (both
// pointers null) and the caller shows the line without the list.
static bool newValueList(char*& text, char**& names, int length, int stringLen)
{
    delete[] text;
    delete[] names;
    text = new (std::nothrow) char[length * stringLen];
    names = new (std::nothrow) char*[length];

    if (text != nullptr && names != nullptr)
    {
        return true;
    }

    delete[] text;
    delete[] names;
    text = nullptr;
    names = nullptr;
    return false;
}
#endif

// The section and parameter lists of the editor: allocated once when the editor opens, kept until cleanPatchEditorResources. Every
// size is fixed (the parameter list is the longer one, the macro list uses its head), so a list refresh allocates nothing and
// cannot fail. On the MK66 operator new is malloc and returns null on a full heap, so the nothrow results are tested as in
// newValueList. false: nothing is allocated and the editor does not open (showSynthPatchEditorScreen).
static bool newPatchEditorLists(cInstrumentEditor& e)
{
    if (e.sectionParamsIds != nullptr)
    {
        return true; // the editor is shown again (keyboard, Init popup): the lists are there
    }

    constexpr int kSections = cInstrumentEditor::kMaxSynthSectionStringsCount;
    constexpr int kParams = cInstrumentEditor::kMaxSynthParamStringsCount;
    constexpr int kLen = cInstrumentEditor::kMaxSynthListStringLen;

    e.sectionNamesBufor = new (std::nothrow) char[kSections * kLen];
    e.sectionNamesGridBuff = new (std::nothrow) char[kSections * kLen];
    e.sectionNamesList = new (std::nothrow) char*[kSections];
    e.sectionIds = new (std::nothrow) int[kSections];
    e.paramListTextBuff = new (std::nothrow) char[kParams * kLen * 2];
    e.paramListNames = new (std::nothrow) char*[kParams];
    e.paramListValues = new (std::nothrow) char*[kParams];
    e.sectionParamsIds = new (std::nothrow) int[kParams];

    if (e.sectionNamesBufor != nullptr && e.sectionNamesGridBuff != nullptr && e.sectionNamesList != nullptr &&
        e.sectionIds != nullptr && e.paramListTextBuff != nullptr && e.paramListNames != nullptr && e.paramListValues != nullptr &&
        e.sectionParamsIds != nullptr)
    {
        // no parameter yet (the first section can be a macro, which never fills this one)
        std::fill_n(e.sectionParamsIds, kParams, -1);
        return true;
    }

    e.cleanPatchEditorResources();
    return false;
}

void cInstrumentEditor::cleanPatchEditorResources()
{
    // The section grid and the parameter list are only hidden when the editor is left,
    // and a hidden control is still redrawn while it waits in the refresh queue. Both
    // skip their texts when these pointers are null.
    imgGridData.textList = nullptr;
    paramsListData.params = nullptr;
    paramsListData.values = nullptr;

    if (sectionNamesBufor != nullptr)
    {
        delete[] sectionNamesBufor;
        sectionNamesBufor = nullptr;
    }

    if (sectionNamesGridBuff != nullptr)
    {
        delete[] sectionNamesGridBuff;
        sectionNamesGridBuff = nullptr;
    }

    if (sectionNamesList != nullptr)
    {
        delete[] sectionNamesList;
        sectionNamesList = nullptr;
    }

    if (sectionIds != nullptr)
    {
        delete[] sectionIds;
        sectionIds = nullptr;
    }

    if (paramListTextBuff != nullptr)
    {
        delete[] paramListTextBuff;
        paramListTextBuff = nullptr;
    }

    if (paramListNames != nullptr)
    {
        delete[] paramListNames;
        paramListNames = nullptr;
    }

    if (paramListValues != nullptr)
    {
        delete[] paramListValues;
        paramListValues = nullptr;
    }

    if (sectionParamsIds != nullptr)
    {
        delete[] sectionParamsIds;
        sectionParamsIds = nullptr;
    }

#if defined(PLATFORM_IMX)
    paramValueListTextBuff = nullptr; // fixed storage (newValueList), nothing to free
    paramValueListNames = nullptr;
#else
    if (paramValueListTextBuff != nullptr)
    {
        delete[] paramValueListTextBuff;
        paramValueListTextBuff = nullptr;
    }

    if (paramValueListNames != nullptr)
    {
        delete[] paramValueListNames;
        paramValueListNames = nullptr;
    }
#endif
}

void cInstrumentEditor::setSynthPatchEditorScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();

    for (uint8_t i = interfaceButton4; i <= interfaceButton6; i++)
    {
        ip->setButtonObj(i, buttonPress, functSynthActionButtons);
    }

    ip->setButtonObj(interfaceButton0, buttonPress, functSynthSave);
    ip->setButtonObj(interfaceButton1, buttonPress, functSynthSaveAs);
    ip->setButtonObj(interfaceButton2, buttonPress, functSynthInit);
#ifdef FEATURE_SYNTH_OPEN
    ip->setButtonObj(interfaceButton3, buttonPress, functSynthVary);
#elif defined(FEATURE_SYNTH_PATCHFX)
    ip->setButtonObj(interfaceButton3, functSynthVaryKey);
#endif
    ip->setButtonObj(interfaceButton7, buttonPress, functSynthBack);

    ip->setPotObj(interfacePot0, functSynthPatchEditEncoder);

    ip->setButtonObj(interfaceButtonLeft, buttonPress, functSynthPatchEditLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functSynthPatchEditRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functSynthPatchEditUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functSynthPatchEditDown);

    ip->setButtonObj(interfaceButtonDelete, buttonPress, functSynthPatchEditDelete);
    ip->setButtonObj(interfaceButtonInsert, buttonPress, functSynthPatchEditInsert);

    ip->setButtonObj(interfaceButtonMiniMiddle, functSynthPatchEditMiniMiddle);

    ip->setPadsGlobal(functSynthPatchEditPads);
}

void cInstrumentEditor::setSynthPatchSaveAsKeyboardFunctions()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);

    for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++)
    {
        ip->setButtonObj(i, buttonPress, functSynthPatchSaveAsKeyboardActionButtons);
    }
}

void cInstrumentEditor::setSynthMacroNameKeyboardFunctions()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);

    for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++)
    {
        ip->setButtonObj(i, buttonPress, functSynthMacroNameKeyboardActionButtons);
    }
}

void cInstrumentEditor::setSynthPatchInitPopupFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->blockAllInputsExcept(interfaceButton6, interfaceButton7);

    ip->setButtonObj(interfaceButton6, buttonPress, functSynthInitCancel);
    ip->setButtonObj(interfaceButton7, buttonPress, functSynthInitConfirm);
}

static void functSynthPatchEditEncoder(int16_t value)
{
    if (IE->keyboardManager.getState())
    {
#ifdef TRACKER_MINI
        IE->keyboardManager.confirmKey();
#endif
        return;
    }

#ifdef FEATURE_SYNTH_OPEN
    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {   // Shift + encoder: the amount of the Vary button
        s_varyPercent = clamp(s_varyPercent + (value > 0 ? 5 : -5) * (std::abs(value) > 4 ? 4 : 1), 5, 100);
        synthVaryShowAmount();
        return;
    }
#elif defined(FEATURE_SYNTH_PATCHFX)
#ifdef TRACKER_MINI
    if (IE->buttons->isButtonPressed(interfaceButton3))
    {   // F4 held + Plus / Minus: the amount of the Vary (Plus1 5 %, Plus10 20 %, the MK66 encoder steps)
        s_varyAmountKeyed = 1;
#else
    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {   // Shift + encoder: the amount of the Vary button
#endif
        Synth* synth = IE->getSynth();
        synth->setVaryPercent(synth->getVaryPercent() + (value > 0 ? 5 : -5) * (std::abs(value) > 4 ? 4 : 1));
        synthVaryShowAmount();
        return;
    }
#endif

    IE->changeSynthPatchEditorValue(value, IE->kEncoder);
}

static void functSynthPatchEditUp()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.makeMove('w');
        return;
    }

    if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 0)
    {
        IE->gridChangeSelection(0);
        return;
    }

    IE->changeSynthPatchEditorValue(1);
}

static void functSynthPatchEditDown()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.makeMove('s');
        return;
    }

    if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 0)
    {
        IE->gridChangeSelection(2);
        return;
    }

    IE->changeSynthPatchEditorValue(-1);
}

static void functSynthPatchEditLeft()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.makeMove('a');
        return;
    }

    if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 0)
    {
        IE->gridChangeSelection(3);
    }
    else if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 1)
    {
        IE->gridChangeSelection(-1);
        IE->selectedPlace[mtInstEditModeSynthPatchEdit] = 0;
        display.setControlHide(IE->frameControl);
        display.refreshControl(IE->frameControl);
        display.synchronizeRefresh();
    }
}

static void functSynthPatchEditRight()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.makeMove('d');
        return;
    }

    if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 0 &&
        IE->imgGridData.selection % IE->kGridColumnsCount != IE->kGridColumnsCount - 1)
    {
        IE->gridChangeSelection(1);
    }
    else
    {
        IE->selectedPlace[mtInstEditModeSynthPatchEdit] = 1;
        IE->activateLabelsBorder();
        IE->gridChangeSelection(4);
        display.synchronizeRefresh();
    }
}

static void functSynthPatchEditMiniMiddle(uint8_t state)
{
    if (mtPopups.getStepPopupState() != enumStepPopups::stepPopupNone)
    {
        return;
    }

    if (IE->keyboardManager.getState())
    {
        if (state == buttonPress)
        {
            IE->keyboardManager.confirmKey();
        }
        return;
    }

    if (state == buttonPress && IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 0)
    {
        IE->setSection(IE->imgGridData.selection);
    }
    else if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] == 1)
    {
        IE->synthCommonPreviewButtonFunct(state);
    }
}

static void functSynthPatchEditPads(uint8_t pad, uint8_t state, int16_t)
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.onPadChange(pad, state);
        return;
    }

    if (state != buttonPress && state != buttonRelease)
    {
        return;
    }

    uint8_t padForSeq = pad;

#ifndef TRACKER_MINI
    if (IE->mode == mtInstEditModeSynthPatchEdit)
    {
        if (pad % 12 < 4)
        {
            int padToSection = (pad % 12) + 4 * (pad / 12);
            IE->setSection(padToSection);
            IE->lightUpPadBoard();
            return;
        }
        padForSeq = clamp<int>(IE->convertPadForEditPatchScreen(pad), 0, 47);
    }
#endif
    IE->playSynthNoteByPad(padForSeq, state, pad);
}

static void functSynthPatchEditInsert()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.confirmKey();
        return;
    }

    IE->cycleSynthPatchParamRange();
}

static void functSynthPatchEditDelete()
{
    if (IE->keyboardManager.getState())
    {
        IE->keyboardManager.makeBackspace();
        return;
    }

    IE->setSynthPatchParamDefault();
}

static void functSynthPatchSaveAsKeyboardActionButtons(uint8_t button)
{
    if (!IE->keyboardManager.getState())
    {
        return;
    }

    switch (button)
    {
        case interfaceButton0: IE->keyboardManager.confirmKey(); break;
        case interfaceButton1: IE->keyboardManager.setRandomName(); break;
        case interfaceButton6: functSynthPatchKeyboardCancel(); break;
        case interfaceButton7: functSynthPatchSaveAsKeyboardConfirm(); break;
        default: break;
    }
}

static void functSynthMacroNameKeyboardActionButtons(uint8_t button)
{
    if (!IE->keyboardManager.getState())
    {
        return;
    }

    switch (button)
    {
        case interfaceButton0: IE->keyboardManager.confirmKey(); break;
        case interfaceButton1: IE->keyboardManager.setRandomName(); break;
        case interfaceButton6: functSynthPatchKeyboardCancel(); break;
        case interfaceButton7: functSynthMacroNameKeyboardConfirm(); break;
        default: break;
    }
}

static void functSynthPatchKeyboardCancel()
{
    IE->keyboardManager.deactivateKeyboard();
    if (IE->showSynthPatchEditorScreen())
    {
        IE->setSynthPatchEditorScreenFunct();
    }
    IE->lightUpPadBoard();
}

static void functSynthPatchSaveAsKeyboardConfirm()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    auto result = IE->getSynth()->savePatch(syntPartIdx, IE->keyboardManager.getName());
    mtPopups.show(0, result ? "Patch saved" : "Error saving patch");

#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    if (IE->getSynth()->getPatchSlot(syntPartIdx) == 0) // the project stores the name of slot 0 only
#endif
    {
        polystrncpy(mtProject.values.synthPart[syntPartIdx].patchName,
                    IE->getSynth()->getPatchName(syntPartIdx).c_str(),
                    sizeof(SynthPartSettings::patchName));
    }
#ifdef FEATURE_SYNTH_OPEN
    IE->getSynth()->patchNameChanged(syntPartIdx);
#endif

    newFileManager.setProjectStructChanged();

    functSynthPatchKeyboardCancel();
}

static void functSynthMacroNameKeyboardConfirm()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    auto& patch = IE->getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    int macroIdx = IE->sectionIds[IE->sectionListPos];
    if (macroIdx >= 0 && macroIdx < std::ssize(metadata.macros))
    {
        DISABLE_AUDIO_INTERRUPTS();

        patch.setMacroDisplayName(macroIdx, IE->keyboardManager.getName());
        IE->getSynth()->setPatchDirty(syntPartIdx);

        ENABLE_AUDIO_INTERRUPTS();
    }

    functSynthPatchKeyboardCancel();
}

static void functSynthActionButtons(uint8_t button)
{
    if (IE->mode != mtInstEditModeSynthPatchEdit)
    {
        return;
    }

    if (button == 5 && IE->paramValueMode == cInstrumentEditor::kNone)
    {
        IE->changeSynthMacroName();
        return;
    }

    switch (button)
    {
        case 4:
        case 6:
        {
            if (IE->selectedPlace[mtInstEditModeSynthPatchEdit] != 1)
            {
                IE->selectedPlace[mtInstEditModeSynthPatchEdit] = 1;
                return;
            }

            IE->changeSynthPatchEditorValue(button == 4 ? 1 : -1);
            break;
        }
        case 5:
        {
            IE->selectedPlace[mtInstEditModeSynthPatchEdit] = 1;
            IE->activateLabelsBorder();
            IE->gridChangeSelection(4);
            display.synchronizeRefresh();
            return;
        }
        default: break;
    }
}

static void functSynthSave()
{
    uint8_t syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    auto result = IE->getSynth()->savePatch(syntPartIdx);

    mtPopups.show(0, result ? "Patch saved" : "Error saving patch");
}

static void functSynthSaveAs()
{
    uint8_t syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    char textBuffer[sizeof(SynthPartSettings::patchName) + 1];
    polystrncpy(textBuffer, IE->getSynth()->getPatchName(syntPartIdx).c_str(), sizeof(textBuffer));

    IE->keyboardManager.fillName(textBuffer);
    IE->keyboardManager.activateKeyboard(PROJECT_NAME_SIZE - 1);

    sequencer.stopManualNotes();
    IE->titleBar->setTitle("Edit Patch Name");
    IE->setSynthPatchSaveAsKeyboardFunctions();
    IE->showSaveAsKeyboard();
}

static void functSynthInit()
{
    IE->showSynthPatchInitPopup();
    IE->setSynthPatchInitPopupFunct();
}

#ifdef FEATURE_SYNTH_OPEN
static void synthVaryForget()
{
    s_varyUndoValid = false;
    s_varyUndoPatch = nullptr;
}

// The button label of the editor: "Vary" over the amount
static void synthVaryShowAmount()
{
    static char text[8];
    snprintf(text, sizeof(text), "%d%%", int(s_varyPercent));
    display.setControlText2(IE->label[3], text);
    display.refreshControl(IE->label[3]);
}

uint32_t cInstrumentEditor::timerMicros()
{
    return platform->getTimer()->micros();
}

static void functSynthVary()
{
    using namespace polysynth::open;
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    auto& patch = IE->getSynth()->getPatch(part);

    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {   // Undo: the values before the last Vary
        if (!s_varyUndoValid || s_varyUndoPatch != &patch || s_varyUndoCount != patchParamCount(patch))
        {
            mtPopups.show(0, "Nothing to undo");
            return;
        }
        DISABLE_AUDIO_INTERRUPTS();
        patchSetValues(patch, s_varyUndo, s_varyUndoCount);
        ENABLE_AUDIO_INTERRUPTS();
        s_varyUndoValid = false;
        IE->getSynth()->setPatchDirty(part);
        mtPopups.show(0, "Vary undone");
    }
    else
    {
        const int count = patchParamCount(patch);
        if (count <= 0)
        {
            return;
        }
        s_varyRng = s_varyRng * 1664525u + 1013904223u + IE->timerMicros();
        if (s_varyRng == 0)
        {
            s_varyRng = 1;
        }
        uint32_t rng = s_varyRng;
        DISABLE_AUDIO_INTERRUPTS();
        const int changed = patchVary(patch, s_varyPercent, rng, s_varyUndo);
        ENABLE_AUDIO_INTERRUPTS();
        s_varyRng ^= rng;
        s_varyUndoCount = count;
        s_varyUndoPatch = &patch;
        s_varyUndoValid = changed > 0;
        if (changed > 0)
        {
            IE->getSynth()->setPatchDirty(part);
        }
        static char text[24];
        snprintf(text, sizeof(text), s_varyPercent >= 100 ? "Randomized" : "Vary %d%%", int(s_varyPercent));
        mtPopups.show(0, text);
    }

    // every row of the list changed, not only the selected one
    IE->showSynthPatchSectionParam(true);
    IE->showSynthPatchSectionParamValue(true);
    IE->showSynthPatchMacroParam(true);
    IE->showSynthPatchMacroParamValue(true);
}
#elif defined(FEATURE_SYNTH_PATCHFX)
// The button label of the editor: "Vary" over the amount (the MK66 text)
static void synthVaryShowAmount()
{
    __NOINIT(EXTERNAL_RAM) static char text[8];
    snprintf(text, sizeof(text), "%d%%", IE->getSynth()->getVaryPercent());
    display.setControlText2(IE->label[3], text);
    display.refreshControl(IE->label[3]);
}

uint32_t cInstrumentEditor::timerMicros()
{
    return platform->getTimer()->micros();
}

// F4: Vary (Tracker+ on press, Mini on release when no amount key was pressed while F4 was held), Shift + F4: undo (the MK66 popups)
static void functSynthVaryKey(uint8_t state)
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    Synth* synth = IE->getSynth();
    if (state == buttonPress)
    {
        s_varyAmountKeyed = 0;
    }
    if (state == buttonPress && IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        s_varyAmountKeyed = 1; // the release does not vary
        mtPopups.show(0, synth->undoVary(part) ? "Vary undone" : "Nothing to undo");
    }
#ifdef TRACKER_MINI
    else if (state == buttonRelease && !s_varyAmountKeyed)
#else
    else if (state == buttonPress)
#endif
    {
        synth->varyPatch(part, IE->timerMicros());
        __NOINIT(EXTERNAL_RAM) static char text[24];
        snprintf(text, sizeof(text), synth->getVaryPercent() >= 100 ? "Randomized" : "Vary %d%%", synth->getVaryPercent());
        mtPopups.show(0, text);
    }
    else
    {
        return;
    }
    // every row of the list changed, not only the selected one
    IE->showSynthPatchSectionParam(true);
    IE->showSynthPatchSectionParamValue(true);
    IE->showSynthPatchMacroParam(true);
    IE->showSynthPatchMacroParamValue(true);
}
#endif

static void functSynthInitConfirm()
{
#ifdef FEATURE_SYNTH_OPEN
    synthVaryForget();
#elif defined(FEATURE_SYNTH_PATCHFX)
    IE->getSynth()->forgetVary();
#endif
    IE->initCurrentPatch();
    functSynthInitCancel();
}

static void functSynthInitCancel()
{
    IE->ip->unblockAllInputs();
    mtPopups.hideInfoPopup();
    if (IE->showSynthPatchEditorScreen())
    {
        IE->setSynthPatchEditorScreenFunct();
    }
}

static void functSynthBack()
{
#ifdef FEATURE_SYNTH_OPEN
    synthVaryForget();
#elif defined(FEATURE_SYNTH_PATCHFX)
    IE->getSynth()->forgetVary();
#endif
    sequencer.stopManualNotes();
    IE->mode = mtInstEditModeSynth;
    IE->start(0);
    IE->cleanPatchEditorResources();
}

void cInstrumentEditor::changeSynthPatchEditorValue(int value, ValueChangeSource source)
{
    bool invert = source != kEncoder || interfaceGlobals.invertValForList;

    switch (selectedPlace[mtInstEditModeSynthPatchEdit])
    {
        case 0: changeSynthPatchSection(invert ? -value : value); break;
        case 1:
        {
            if (source == kArrowButton)
            {
                changeSynthPatchParam(invert ? -value : value);
            }
            else
            {
                changeSynthPatchParamValue(paramValueMode == kList ? (invert ? -value : value)
                                                                   : value);
            }
            break;
        }
        case 2:
        {
            changeSynthPatchParamValue(paramValueMode == kList ? (invert ? -value : value) : value);
            break;
        }
        default: break;
    }
}

void cInstrumentEditor::changeSynthPatchSection(int16_t value)
{
    int previousValue = sectionListPos;

    if (IE->rollListOver && sectionListPos + value >= sectionListLen)
    {
        sectionListPos = 0;
    }
    else
    {
        sectionListPos = clamp(sectionListPos + value, 0, sectionListLen ? sectionListLen - 1 : 0);
    }

    if (previousValue != sectionListPos)
    {
        showSynthPatchSection();
        showSynthPatchSectionParam(true);
        showSynthPatchSectionParamValue(true);
        showSynthPatchMacroParam(true);
        showSynthPatchMacroParamValue(true);
    }
}

void cInstrumentEditor::changeSynthPatchParam(int16_t value)
{
    int previousValue = paramListPos;

    paramListPos =
      clamp(paramListPos + value, 0, paramsListData.length ? paramsListData.length - 1 : 0);

    if (previousValue != paramListPos)
    {
        showSynthPatchSectionParam();
        showSynthPatchSectionParamValue(true);
        showSynthPatchMacroParam();
        showSynthPatchMacroParamValue(true);
    }
}

void cInstrumentEditor::setSynthPatchParamDefault()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    auto& patch = getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    if (isMacroSelected())
    {
        int macroIdx = sectionIds[sectionListPos];
        if (macroIdx >= 0 && macroIdx < std::ssize(metadata.macros))
        {
            if (paramValueMode == kList)
            {
                paramValueListPos = 0;

                if (paramListPos == 1)
                {
                    DISABLE_AUDIO_INTERRUPTS();
                    patch.setMacroBipolar(macroIdx, false);

                    getSynth()->initSynthPartMacroValue(
                      syntPartIdx, macroIdx, mtProject.values.synthPart[syntPartIdx]);
                    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx],
                                                        syntPartIdx);

                    ENABLE_AUDIO_INTERRUPTS();
                }
                else if (paramListPos % 2 == 0)
                {
                    int modifierId = paramListPos / 2 - 1;
                    if (modifierId >= 0 && modifierId < kMaxMacroParamMods)
                    {
                        DISABLE_AUDIO_INTERRUPTS();
                        patch.setMacroModifier(macroIdx, modifierId, std::nullopt);
                        ENABLE_AUDIO_INTERRUPTS();
                    }
                }
            }
            else if (paramValueMode == kValue && paramListPos % 2 == 1)
            {
                int modifierId = paramListPos / 2 - 1;
                if (modifierId >= 0 && modifierId < kMaxMacroParamMods)
                {
                    DISABLE_AUDIO_INTERRUPTS();
                    float amount = 0.0f;
                    if (modifierId >= std::ssize(metadata.macros[macroIdx].modifiers))
                    {
                        patch.setMacroModifier(macroIdx, modifierId, std::nullopt);
                    }
                    patch.setMacroModifierAmount(macroIdx, modifierId, amount);
                    ENABLE_AUDIO_INTERRUPTS();
                }
            }
            else
            {
                return;
            }
        }
    }
    else
    {
        int paramIdx = sectionParamsIds[paramListPos];
        if (paramIdx >= 0 && paramIdx < std::ssize(metadata.params))
        {
            if (paramValueMode == kList)
            {
                if (!metadata.params[paramIdx].defaultValue.has_value())
                {
                    return;
                }

                paramValueListPos =
                  clamp<float>(metadata.params[paramIdx].defaultValue.value(),
                               0,
                               modelListData.length ? modelListData.length - 1 : 0);

                DISABLE_AUDIO_INTERRUPTS();
                patch.setParamValue(
                  paramIdx, paramValueListPos, polysynth::Patch::ParamChangeSource::kKnob);
                ENABLE_AUDIO_INTERRUPTS();
            }
            else
            {
                if (!metadata.params[paramIdx].defaultValue.has_value())
                {
                    return;
                }

                DISABLE_AUDIO_INTERRUPTS();
                patch.setParamValue(paramIdx,
                                    metadata.params[paramIdx].defaultValue,
                                    polysynth::Patch::ParamChangeSource::kKnob);
                ENABLE_AUDIO_INTERRUPTS();
            }
        }
    }

    getSynth()->setPatchDirty(syntPartIdx);

    showSynthPatchSectionParam();
    showSynthPatchSectionParamValue();
    showSynthPatchMacroParam();
    showSynthPatchMacroParamValue();
}

// Insert on a parameter value: minimum, then middle, then maximum, then minimum again, as the value knob press of a groovebox does.
// The scale is the one of the knob (the edit mapping), a list steps over its entries. A macro row keeps its value.
void cInstrumentEditor::cycleSynthPatchParamRange()
{
    if (selectedPlace[mtInstEditModeSynthPatchEdit] == 0 || isMacroSelected())
    {
        return;
    }

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    auto& patch = getSynth()->getPatch(syntPartIdx);
    int paramIdx = sectionParamsIds[paramListPos];
    if (paramIdx < 0 || paramIdx >= std::ssize(patch.getMetadata().params))
    {
        return;
    }

    if (paramValueMode == kList)
    {
        int last = modelListData.length ? modelListData.length - 1 : 0;
        int to = paramValueListPos < last / 2 ? last / 2 : paramValueListPos < last ? last : 0;
        changeSynthPatchParamValue(to - paramValueListPos);
        return;
    }

    float cur = patch.getParamValueEditMapped(paramIdx).value_or(0);
    DISABLE_AUDIO_INTERRUPTS();
    patch.setParamValueEditMapped(paramIdx,
                                  cur < 0.25f ? 0.5f : cur < 0.75f ? 1.0f : 0.0f,
                                  polysynth::Patch::ParamChangeSource::kKnob);
    ENABLE_AUDIO_INTERRUPTS();

    getSynth()->setPatchDirty(syntPartIdx);
    showSynthPatchSectionParam();
    showSynthPatchSectionParamValue();
    showSynthPatchMacroParam();
    showSynthPatchMacroParamValue();
}

void cInstrumentEditor::changeSynthPatchParamValue(int16_t value)
{
    bool refreshParamList = false;
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    auto& patch = getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    if (isMacroSelected())
    {
        int macroIdx = sectionIds[sectionListPos];
        if (macroIdx >= 0 && macroIdx < std::ssize(metadata.macros))
        {
            if (paramValueMode == kList)
            {
                int previousValue = paramValueListPos;

                paramValueListPos = clamp(paramValueListPos + value,
                                          0,
                                          modelListData.length ? modelListData.length - 1 : 0);

                if (paramListPos == 1)
                {
                    DISABLE_AUDIO_INTERRUPTS();

                    patch.setMacroBipolar(macroIdx, paramValueListPos == 1);

                    getSynth()->initSynthPartMacroValue(
                      syntPartIdx, macroIdx, mtProject.values.synthPart[syntPartIdx]);
                    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx],
                                                        syntPartIdx);

                    ENABLE_AUDIO_INTERRUPTS();
                }
                else if (paramListPos % 2 == 0)
                {
                    int modifierId = paramListPos / 2 - 1;
                    if (modifierId >= 0 && modifierId < kMaxMacroParamMods)
                    {

                        DISABLE_AUDIO_INTERRUPTS();
                        if (const int target = paramValueListPos > 0 ? macroPickId(patch, paramValueListPos) : -1; target >= 0)
                        {
                            patch.setMacroModifier(macroIdx, modifierId, target);
                        }
                        else
                        {
                            patch.setMacroModifier(macroIdx, modifierId, std::nullopt);
                        }
                        ENABLE_AUDIO_INTERRUPTS();

                        if (previousValue == 0 && paramValueListPos > 0)
                        {
                            refreshParamList = true;
                        }
                    }
                }
            }
            else if (paramValueMode == kValue && paramListPos % 2 == 1)
            {
                int modifierId = paramListPos / 2 - 1;
                if (modifierId >= 0 && modifierId < kMaxMacroParamMods)
                {
                    DISABLE_AUDIO_INTERRUPTS();
                    float amount = 0.0f;

                    if (modifierId >= std::ssize(metadata.macros[macroIdx].modifiers))
                    {
                        patch.setMacroModifier(macroIdx, modifierId, std::nullopt);
                    }
                    else
                    {
                        amount = clamp(
                          (metadata.macros[macroIdx].modifiers[modifierId].amount * 100 + value) /
                            100.0f,
                          -polysynth::Patch::Metadata::Macro::ParamModifier::kMaxAmount,
                          polysynth::Patch::Metadata::Macro::ParamModifier::kMaxAmount);
                    }
                    patch.setMacroModifierAmount(macroIdx, modifierId, amount);
                    ENABLE_AUDIO_INTERRUPTS();
                }
            }
        }
    }
    else
    {
        int paramIdx = sectionParamsIds[paramListPos];
        if (paramIdx >= 0 && paramIdx < std::ssize(metadata.params))
        {
            if (paramValueMode == kList)
            {
                paramValueListPos = clamp(paramValueListPos + value,
                                          0,
                                          modelListData.length ? modelListData.length - 1 : 0);

                DISABLE_AUDIO_INTERRUPTS();
                patch.setParamValue(
                  paramIdx, paramValueListPos, polysynth::Patch::ParamChangeSource::kKnob);
                ENABLE_AUDIO_INTERRUPTS();
            }
            else
            {
                const auto& param = metadata.params[paramIdx];

                auto range = std::abs(param.maxValue - param.minValue);
#ifdef TRACKER_MINI
                auto precision = (param.isEnum && param.minValue == 0) ? 1000000.0f
                                 : range >= 10000                      ? range * 0.03f
                                 : range >= 5000                       ? range * 0.1f
                                 : range >= 1000                       ? range * 0.2f
                                 : range >= 500                        ? range * 0.5f
                                 : range >= 100                        ? range * 10.0f
                                 : range >= 10                         ? range * 20.0f
                                                                       : range * 200.0f;
#else
                auto precision = (param.isEnum && param.minValue == 0) ? 1000000.0f
                                 : range >= 10000                      ? range * 0.1f
                                 : range >= 5000                       ? range * 0.5f
                                 : range >= 1000                       ? range * 2.0f
                                 : range >= 500                        ? range * 3.2f
                                 : range >= 100                        ? range * 10.0f
                                 : range >= 10                         ? range * 20.0f
                                                                       : range * 200.0f;
#endif

                float paramValue = patch.getParamValueEditMapped(paramIdx).value_or(0) * precision;

                paramValue = clamp<float>(paramValue + (value * 2), 0, precision);
                if (!param.isEnum && polysynth::open::waveFileShape(param.displayName.c_str(), true, float(param.minValue), float(param.maxValue)))
                {
                    // a wave file parameter stops at the last file of the list (value k is entry k - 1, past the count the label reads Missing): clamp, not wrap
                    const float top = float(polysynth::open::waveListCount()) / range * precision;
                    paramValue = std::min(paramValue, top);
                }

                DISABLE_AUDIO_INTERRUPTS();
                patch.setParamValueEditMapped(
                  paramIdx, paramValue / precision, polysynth::Patch::ParamChangeSource::kKnob);
                ENABLE_AUDIO_INTERRUPTS();
            }
        }
    }

    getSynth()->setPatchDirty(syntPartIdx);

    showSynthPatchSectionParam();
    showSynthPatchSectionParamValue();
    showSynthPatchMacroParam(refreshParamList);
    showSynthPatchMacroParamValue();
}

void cInstrumentEditor::changeSynthMacroName()
{
    if (!isMacroSelected())
    {
        return;
    }

    uint8_t syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    auto& patch = getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    int macroIdx = sectionIds[sectionListPos];

    if (macroIdx < 0 || macroIdx >= std::ssize(metadata.macros))
    {
        return;
    }

    keyboardManager.fillName(metadata.macros[macroIdx].displayName.c_str());
    keyboardManager.activateKeyboard(polysynth::Patch::Metadata::Macro::kMaxDisplayNameLen);

    sequencer.stopManualNotes();
    titleBar->setTitle("Edit Macro Name");
    setSynthMacroNameKeyboardFunctions();
    showSaveAsKeyboard();
}

void cInstrumentEditor::gridChangeSelection(int direction)
{
    switch (direction)
    {
        case 0:
        {
            imgGridData.selection += imgGridData.selection >= kGridColumnsCount
                                       ? -kGridColumnsCount
                                       : (kGridRowsCount - 1) * kGridColumnsCount;
            break;
        }
        case 1:
        {
            imgGridData.selection += imgGridData.selection % kGridRowsCount < kGridColumnsCount - 1
                                       ? 1
                                       : -(kGridRowsCount - 1);
            break;
        }
        case 2:
        {
            imgGridData.selection +=
              imgGridData.selection < (kGridRowsCount - 1) * kGridColumnsCount
                ? kGridColumnsCount
                : -((kGridRowsCount - 1) * kGridColumnsCount);
            break;
        }
        case 3:
        {
            imgGridData.selection +=
              imgGridData.selection % kGridRowsCount > 0 ? -1 : kGridRowsCount - 1;
            break;
        }
        case 4:
        {
            imgGridData.showSelection = false;
            break;
        }
        default:
        {
            imgGridData.showSelection = true;
            break;
        }
    }

    display.refreshControl(imgGridControl);
}

void cInstrumentEditor::setSection(int sectionIdx)
{
    if (sectionIdx < 0 || sectionIdx >= sectionListLen)
    {
        return;
    }

    int previousValue = sectionListPos;

    sectionListPos = sectionIdx;
    sectionListPos = clamp<int8_t>(sectionListPos, 0, sectionListLen ? sectionListLen - 1 : 0);

    if (previousValue != sectionListPos)
    {
        showSynthPatchSection();
        showSynthPatchSectionParam(true);
        showSynthPatchSectionParamValue(true);
        showSynthPatchMacroParam(true);
        showSynthPatchMacroParamValue(true);
    }

    imgGridData.showSelection = false;
    selectedPlace[mtInstEditModeSynthPatchEdit] = 1;

    display.refreshControl(imgGridControl);

    activateLabelsBorder();

    display.synchronizeRefresh();
}

// ------------------------------------------------------------------------------------------
// ------------------------------       GUI     ---------------------------------------------
// ------------------------------------------------------------------------------------------

bool cInstrumentEditor::showSynthPatchEditorScreen()
{
    assert(mtProject.values.lastUsedInstrument >= SYNTH_INSTRUMENTS_START_IDX);

    if (!newPatchEditorLists(*this))
    {
        // A full heap (MK66): the editor does not open, the Synth page it is entered from stays, with the reason. The caller
        // must not set the editor's keys.
        mode = mtInstEditModeSynth;
        lightUpPadBoard();
        showSynthParamsScreen();
        setSynthParamsScreenFunct();
        mtPopups.show(0, "Not enough memory");
        return false;
    }

    showTitleBar();

#ifdef TRACKER_MINI
    refreshFramePosition();
    if (selectedPlace[mtInstEditModeSynthPatchEdit] == 0)
    {
        imgGridData.showSelection = true;
        display.setControlHide(IE->frameControl);
        display.refreshControl(IE->frameControl);
    }
    else
    {
        imgGridData.showSelection = false;
    }
#else
    selectedPlace[mtInstEditModeSynthPatchEdit] = 1;
    imgGridData.showSelection = false;
    refreshFramePosition();
#endif

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], 0);
        display.setControlColors(label[i], display.getTheme().activeButtonLabelsColors);
        display.setControlHide(barControl[i]);
        display.setRemoveControlStyle(label[i], controlStyleLimitTextWidth);
    }
    display.setControlColors(barControl[5], localActiveBarColors);
    display.setControlColors(modelListControl, display.getTheme().activeListColors);

    display.setControlData(label[6], &instArrows);

    display.setAddControlStyle(label[6], controlStyleShowBitmap);
    display.setRemoveControlStyle(label[6], controlStyleSpecialFx2);
    display.setRemoveControlStyle(label[7], controlStyleSpecialFx2);
    display.setRemoveControlStyle(label[6], controlStyleBackground);
    display.setRemoveControlStyle(label[7], controlStyleBackground);
    display.setControlValue(label[2], 1);

    display.setControlColors(modelListControl, display.getTheme().activeListColors);

    display.setControlText(label[0], "Save");
    display.setControlText(label[1], "Save As");
    display.setControlText(label[2], "Init");
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    display.setControlText(label[3], "Vary");
#else
    display.setControlText(label[3], "");
#endif
    display.setControlText(label[4], "");
    display.setControlText(label[5], "Parameter");
    display.setControlText(label[6], "");
    display.setControlText(label[7], "Back");

    display.setControlText2(label[0], "");
    display.setControlText2(label[1], "");
    display.setControlText2(label[2], "Patch");
    display.setControlText2(label[3], "");
    display.setControlText2(label[4], "");
    display.setControlText2(label[5], "");
    display.setControlText2(label[6], "");
    display.setControlText2(label[7], "");
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    display.setControlValue(label[3], 1);
    synthVaryShowAmount();
#endif
    display.setControlPosition(label[4], (800 / 8) * 4 + (800 / 16), -1);

    showSynthPatchSection(true);
    showSynthPatchSectionParam(true);
    showSynthPatchSectionParamValue(true);
    showSynthPatchMacroParam(true);
    showSynthPatchMacroParamValue(true);

    imgGridData.columnsCount = kGridColumnsCount;
    imgGridData.rowsCount = kGridRowsCount;
    imgGridData.imgW = 40;
    imgGridData.imgH = 40;
    imgGridData.textList = sectionNamesList;
    imgGridData.imgList = sectionImgList;
    display.setControlShow(imgGridControl);

    display.setControlData(paramsListControl, &paramsListData);
    display.setControlPosition(paramsListControl, (800 / 8) * 4 + 1, -1);
    display.setControlSize(paramsListControl, (800 / 8) * 3 - 3, -1);
    display.setControlShow(paramsListControl);

    display.setControlData(modelListControl, &modelListData);
    display.setControlPosition(modelListControl, (800 / 8) * 7 + 1, -1);
    display.setControlSize(modelListControl, 800 / 8 - 3, -1);

    uint8_t syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    const int modelUi = std::max(Synth::storedToUi(mtProject.values.synthPart[syntPartIdx].synthType), 0);
#ifdef FEATURE_SYNTH_OPEN
    const polysynth::open::EngineRef& model = polysynth::open::engineAt(modelUi);
#ifdef FEATURE_PLUG_HOST
    const int modelIcon = model.builtin >= 0 ? synthModelListImages[model.builtin] : plug::synthLogoBitmap(model.def, true);
#else
    const int modelIcon = model.builtin >= 0 ? synthModelListImages[model.builtin] : -1;
#endif
    labelImage.bitmaps[0].bitmapIndex = modelIcon > 0 ? modelIcon : 0;
#else
    const int modelBuiltin = Synth::typeList().at(modelUi).builtin; // a plugin engine has no stock icon (IMX port P7 H6)
#if defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
    // its card logo (P7, loaded now when it is not in RAM_G), else its name below
    const int modelIcon = modelBuiltin >= 0 ? synthModelListImages[modelBuiltin] : getSynth()->cardLogoId(modelUi, true);
    labelImage.bitmaps[0].bitmapIndex = modelIcon > 0 ? modelIcon : 0;
#else
    labelImage.bitmaps[0].bitmapIndex = modelBuiltin >= 0 ? synthModelListImages[modelBuiltin] : 0;
#endif
#endif
    labelImage.bitmaps[0].xValue = 116;
    labelImage.bitmaps[0].yValue = 49;
    labelImage.bitmaps[1].bitmapIndex = 0;
    display.setControlData(noteLabel, &labelImage);
    display.setControlStyle(noteLabel, controlStyleShowBitmap);
    display.setControlColors(noteLabel, display.getTheme().patchEditSynthModelIconColors);
    display.setControlText(noteLabel, "");
#ifdef FEATURE_SYNTH_OPEN
    if (modelIcon < 0)
    {   // a plugin engine without a logo: its name in place of the icon
        display.setControlStyle(noteLabel, controlStyleShow | controlStyleCenterY | controlStyleFont4);
        display.setControlText(noteLabel, model.def->name);
    }
#elif defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
    if (modelIcon < 0)
    {   // a plugin engine without a logo: its name in place of the icon
        display.setControlStyle(noteLabel, controlStyleShow | controlStyleCenterY | controlStyleFont4);
        display.setControlText(noteLabel, Synth::typeList().at(modelUi).name);
    }
#endif
    display.setControlValue(noteLabel, 0);
    display.setControlPosition(noteLabel, 50, 45);
    display.setControlSize(noteLabel, 108, 40);
    display.setControlShow(noteLabel);
    display.refreshControl(noteLabel);
    display.setControlHide(nnaLabel); // the Synth page's New note block is still up when the editor opens from it

    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(filterModeListControl);
    display.setControlHide(list1Control);
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlShow(label[i]);
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 158);
    display.refreshControl(bgLabel);
    display.setControlShow(bgLabel);

    display.setControlPosition(blankSpaceCover[0], (800 / 8) * 0 + 1, -1);
    display.setControlSize(blankSpaceCover[0], (800 / 8) * 4 - 3, 394);
    display.setControlShow(blankSpaceCover[0]);
    display.refreshControl(blankSpaceCover[0]);

    display.setControlPosition(blankSpaceCover[1], (800 / 8) * 7 + 1, -1);
    display.setControlSize(blankSpaceCover[1], (800 / 8) * 1 - 3, 394);

    ffSpeViewShow(this); // the cycle view of a plugin engine

    display.synchronizeRefresh();
    return true;
}

void cInstrumentEditor::showSaveAsKeyboard()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(barControl[i]);
    }

    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(filterModeListControl);
    display.setControlHide(blankSpaceCover[0]);
    display.setControlHide(list1Control);
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);
    display.setControlHide(noteLabel);
    display.setControlHide(nnaLabel);
    display.setControlHide(frameControl);
    display.setControlHide(paramsListControl);
    display.setControlHide(modelListControl);
    display.setControlHide(blankSpaceCover[1]);
    display.setControlHide(imgGridControl);
    hideSynthView();

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], 0);
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");
        display.setControlColors(label[i], display.getTheme().activeButtonLabelsColors);
    }
    display.setRemoveControlStyle(label[6], controlStyleShowBitmap);

    display.setControlText(label[0], "Enter");
    display.setControlText(label[1], "Auto Name");
    display.setControlText(label[6], "Cancel");
    display.setControlText(label[7], "Save");

    for (uint8_t i = 0; i < 8; i++)
    {
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 255);
    display.refreshControl(bgLabel);

    mtPopups.hideInfoPopup();

    display.synchronizeRefresh();
}

void cInstrumentEditor::showSynthPatchSection(bool refreshList)
{
    if (refreshList)
    {
        int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

        auto& patch = getSynth()->getPatch(syntPartIdx);
        const auto& metadata = patch.getMetadata();

        int idx = 0;

        // The lists are the ones of newPatchEditorLists. A section without a name leaves its entries of these two unwritten.
        memset(sectionNamesBufor, 0, kMaxSynthSectionStringsCount * kMaxSynthListStringLen);
        memset(sectionNamesList, 0, kMaxSynthSectionStringsCount * sizeof(char*));

        const char* shortName = nullptr;
        int number = 0;
        int envCount = 1;
        int lfoCount = 1;
#if !defined(FEATURE_SYNTH_OPEN) && defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
        const bool plugEngine =
          Synth::typeList().at(std::max(Synth::storedToUi(mtProject.values.synthPart[syntPartIdx].synthType), 0)).builtin < 0;
#endif

        for (const auto& section : metadata.layoutFlat.sections)
        {
            if (const auto& sectionName = section.name; sectionName != "")
            {
                polystrncpy(&sectionNamesBufor[kMaxSynthListStringLen * idx],
                            sectionName.c_str(),
                            kMaxSynthListStringLen);

#ifdef FEATURE_SYNTH_OPEN
                // one table for every open engine and card plugin, the stock chain first (synth-open/open_section_icon.h)
                if (const auto* rule = polysynth::open::sectionIconRule(sectionName.c_str()))
                {
                    using polysynth::open::SectionCount;
                    shortName = rule->label ? rule->label : section.shortName.c_str();
                    number = rule->count == SectionCount::kEnv ? envCount++ : rule->count == SectionCount::kLfo ? lfoCount++ : 0;
                    sectionImgList[idx] = kSectionBitmap[int(rule->icon)];
                }
                else
                {
                    shortName = section.shortName.c_str();
                    number = 0;
                    sectionImgList[idx] = -1;
                }
#else
#if defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
                if (plugEngine)
                {   // a plugin engine's sections as the OG editor draws them (the FEATURE_SYNTH_OPEN branch above)
                    using polysynth::open::SectionCount;
                    const auto* rule = polysynth::open::sectionIconRule(sectionName.c_str());
                    shortName = rule && rule->label ? rule->label : section.shortName.c_str();
                    number = !rule ? 0 : rule->count == SectionCount::kEnv ? envCount++ : rule->count == SectionCount::kLfo ? lfoCount++ : 0;
                    sectionImgList[idx] = rule ? kSectionBitmap[int(rule->icon)] : -1;
                }
                else
#endif
                if (sectionName.find("Amp Envelope") != std::string::npos)
                {
                    shortName = "Amp Env";
                    number = 0;
                    sectionImgList[idx] = kBitmapEnv;
                }
                else if (sectionName.find("Amplifier") != std::string::npos)
                {
                    shortName = "Amp";
                    number = 0;
                    sectionImgList[idx] = kBitmapEnv;
                }
                else if (sectionName.find("Envelope") != std::string::npos)
                {
                    shortName = "Env";
                    number = envCount;
                    envCount++;
                    sectionImgList[idx] = kBitmapEnv;
                }
                else if (sectionName.find("Filter") != std::string::npos)
                {
                    shortName = "Filter";
                    number = 0;
                    sectionImgList[idx] = kBitmapFilter;
                }
                else if (sectionName.find("Voice") != std::string::npos)
                {
                    shortName = "Voice";
                    number = 0;
                    sectionImgList[idx] = kBitmapGear;
                }
                else if (sectionName.find("LFO") != std::string::npos)
                {
                    shortName = "LFO";
                    number = lfoCount;
                    lfoCount++;
                    sectionImgList[idx] = kBitmapLfo;
                }
                else if (sectionName.find("Modulation") != std::string::npos)
                {
                    shortName = "Mod";
                    number = 0;
                    sectionImgList[idx] = kBitmapMod;
                }
                else if (sectionName.find("Oscillator") != std::string::npos)
                {
                    shortName = "Osc";
                    number = 0;
                    sectionImgList[idx] = kBitmapOsc;
                }
                else if (sectionName.find("Shaper") != std::string::npos)
                {
                    shortName = "Shp";
                    number = 0;
#ifndef FEATURE_SYNTH_OPEN
                    sectionImgList[idx] = kBitmapShaper;
#endif
                }
                else if (sectionName.find("Kick") != std::string::npos)
                {
                    shortName = "Kick";
                    number = 0;
                    sectionImgList[idx] = kBitmapKick;
                }
                else if (sectionName.find("Tom") != std::string::npos)
                {
                    shortName = "Tom";
                    number = 0;
                    sectionImgList[idx] = kBitmapTom;
                }
                else if (sectionName.find("Snare") != std::string::npos)
                {
                    shortName = "Snare";
                    number = 0;
                    sectionImgList[idx] = kBitmapSnare;
                }
                else if (sectionName.find("Hihat") != std::string::npos)
                {
                    shortName = "Hihat";
                    number = 0;
                    sectionImgList[idx] = kBitmapHihat;
                }
                else if (sectionName.find("Cymbal") != std::string::npos)
                {
                    shortName = "Cymbal";
                    number = 0;
                    sectionImgList[idx] = kBitmapCymbal;
                }
                else if (sectionName.find("Percussion") != std::string::npos)
                {
                    shortName = "Perc";
                    number = 0;
                    sectionImgList[idx] = kBitmapPercussion;
                }
                else if (sectionName.find("Mixer") != std::string::npos)
                {
                    shortName = "Mixer";
                    number = 0;
                    sectionImgList[idx] = kBitmapMixer;
                }
                else if (sectionName.find("FX") != std::string::npos)
                {
                    shortName = "FX";
                    number = 0;
                    sectionImgList[idx] = kBitmapFX;
                }
                else
                {
                    shortName = "";
                    number = 0;
                    sectionImgList[idx] = -1;
                }
#endif

                sectionNamesList[idx] = &sectionNamesGridBuff[kMaxSynthGridStringLen * idx];

                if (number > 0)
                {
                    snprintf(
                      sectionNamesList[idx], kMaxSynthGridStringLen, "%s %d", shortName, number);
                }
                else
                {
                    polystrncpy(sectionNamesList[idx], shortName, kMaxSynthGridStringLen);
                }
            }

            idx++;
            if (idx >= kMaxSynthSectionStringsCount)
            {
                break;
            }
        }

        firstMacroIdx = idx;

        int macroId = 0;
        for (const auto& macro : metadata.macros)
        {
            if (macroId != *polysynth::Patch::SystemMacroId::kPressure)
            {
                snprintf(&sectionNamesBufor[kMaxSynthListStringLen * idx],
                         kMaxSynthListStringLen,
                         "M%d %s",
                         macroId + 1,
                         macro.displayName.c_str());

                sectionNamesList[idx] = &sectionNamesGridBuff[kMaxSynthGridStringLen * idx];
                snprintf(sectionNamesList[idx], kMaxSynthGridStringLen, "M%d", macroId + 1);

                sectionIds[idx] = macroId;
                sectionImgList[idx] = kBitmapMacro;
                idx++;
                if (idx >= kMaxSynthSectionStringsCount)
                {
                    break;
                }
            }
            macroId++;
        }

        sectionListPos = clamp<int8_t>(sectionListPos, 0, idx ? idx - 1 : 0);
        sectionListLen = idx;

        while (idx < kMaxSynthSectionStringsCount)
        {
            sectionNamesList[idx] = &sectionNamesBufor[kMaxSynthListStringLen * idx];
            sectionNamesList[idx][0] = 0;
            sectionImgList[idx] = -1;
            idx++;
        }
    }

    display.setControlValue(imgGridControl, sectionListPos);
    display.refreshControl(imgGridControl);
}

void cInstrumentEditor::showSynthPatchSectionParam(bool refreshList)
{
    if (isMacroSelected())
    {
        return;
    }

    if (refreshList)
    {
        // The lists are the ones of newPatchEditorLists. A section without parameters must not show or edit one.
        std::fill_n(sectionParamsIds, kMaxSynthParamStringsCount, -1);

        int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
        auto& patch = getSynth()->getPatch(syntPartIdx);
        const auto& metadata = patch.getMetadata();
        const auto& section = metadata.layoutFlat.sections[sectionListPos];
        int idx = 0;

        for (const auto& element : section.elements)
        {
            if (element.type ==
                polysynth::Patch::Metadata::EditorLayout::EditorElement::Type::kParam)
            {
                const auto paramIdx = element.id;
                const auto& param = metadata.params[paramIdx];

#if defined(FEATURE_SYNTH_OPEN) || (defined(FEATURE_PLUG_HOST) && defined(PLATFORM_IMX))   // the wave file rows, MK66 and IMX (PLUG_EXT_FILES)
                // a wave file parameter while /Waves holds no wave: no row, the cursor never lands on it
                if (polysynth::open::waveFileRowHidden(param.displayName.c_str(), param.isEnum, float(param.minValue), float(param.maxValue)))
                {
                    continue;
                }
#endif
                sectionParamsIds[idx] = paramIdx;

                paramListNames[idx] = &paramListTextBuff[(2 * kMaxSynthListStringLen) * idx];
                paramListValues[idx] = paramListNames[idx] + kMaxSynthListStringLen;

                // get name
                polystrncpy(paramListNames[idx], param.displayName.c_str(), kMaxSynthListStringLen);

                // get value
                auto formatter = param.valueFormatter;
                auto value = patch.getParamValue(paramIdx).value_or(param.defaultValue.value_or(0));

                if (formatter != nullptr)
                {
                    polystrncpy(paramListValues[idx],
                                formatter(patch, value).c_str(),
                                kMaxSynthListStringLen);
                }
                else
                {
                    snprintf(paramListValues[idx], kMaxSynthListStringLen, "%3.f", value);
                }

                idx++;
            }
            if (idx >= kMaxSynthParamStringsCount)
            {
                break;
            }
        }

        paramListPos = clamp(paramListPos, 0, idx ? idx - 1 : 0);

        paramsListData.start = paramListPos;
        paramsListData.length = idx;
        paramsListData.linesCount = std::min<uint16_t>(idx, 14);
        paramsListData.params = paramListNames;
        paramsListData.values = paramListValues;

        display.setControlData(paramsListControl, &paramsListData);
    }

    display.setControlValue(paramsListControl, paramListPos);
    display.refreshControl(paramsListControl);

    display.setControlText(label[5], &sectionNamesBufor[kMaxSynthListStringLen * sectionListPos]);
    display.refreshControl(label[5]);
}

void cInstrumentEditor::showSynthPatchMacroParam(bool refreshList)
{
    if (!isMacroSelected())
    {
        return;
    }

    if (refreshList)
    {
        constexpr int kMacroParamsLinesCount = 2 + kMaxMacroParamMods * 2;
        static_assert(kMacroParamsLinesCount <= kMaxSynthParamStringsCount, "the macro lines use the head of newPatchEditorLists");

        for (int lineIdx = 0; lineIdx < kMacroParamsLinesCount; lineIdx++)
        {
            paramListNames[lineIdx] = &paramListTextBuff[(2 * kMaxSynthListStringLen) * lineIdx];
            paramListValues[lineIdx] = paramListNames[lineIdx] + kMaxSynthListStringLen;
        }

        int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
        auto& patch = getSynth()->getPatch(syntPartIdx);
        const auto& metadata = patch.getMetadata();
        int idx = 0;

        int macroIdx = sectionIds[sectionListPos];
        if (macroIdx >= 0 && macroIdx < std::ssize(metadata.macros))
        {
            polystrncpy(paramListNames[idx], "Macro name", kMaxSynthListStringLen);
            polystrncpy(paramListValues[idx],
                        metadata.macros[macroIdx].displayName.c_str(),
                        kMaxSynthListStringLen);

            idx++;

            polystrncpy(paramListNames[idx], "Bipolar", kMaxSynthListStringLen);
            polystrncpy(paramListValues[idx],
                        metadata.macros[macroIdx].bipolar ? "On" : "Off",
                        kMaxSynthListStringLen);

            idx++;

            for (int modifierId = 0; modifierId < kMaxMacroParamMods; modifierId++)
            {
                snprintf(
                  paramListNames[idx], kMaxSynthListStringLen, "Parameter %d", modifierId + 1);

                const auto* modifier = modifierId < std::ssize(metadata.macros[macroIdx].modifiers)
                                         ? &metadata.macros[macroIdx].modifiers[modifierId]
                                         : nullptr;
                int paramId = modifier != nullptr && modifier->paramId ? *modifier->paramId : -1;
                if (paramId >= 0)
                {
                    polystrncpy(paramListValues[idx],
                                getSynth()->getParamFullName(syntPartIdx, paramId).c_str(),
                                kMaxSynthListStringLen);
                }
                else
                {
                    polystrncpy(paramListValues[idx], "Unassigned", kMaxSynthListStringLen);
                }

                idx++;

                snprintf(paramListNames[idx], kMaxSynthListStringLen, "Amount %d", modifierId + 1);

                float amount = modifier != nullptr ? modifier->amount : 0;

                snprintf(paramListValues[idx], kMaxSynthListStringLen, "%0.2f", amount);

                idx++;

                if (modifier == nullptr)
                {
                    break;
                }

                if (idx >= kMacroParamsLinesCount)
                {
                    break;
                }
            }
        }

        paramListPos = clamp(paramListPos, 0, idx ? idx - 1 : 0);

        paramsListData.start = paramListPos;
        paramsListData.length = idx;
        paramsListData.linesCount = std::min<uint16_t>(idx, 14);
        paramsListData.params = paramListNames;
        paramsListData.values = paramListValues;

        display.setControlData(paramsListControl, &paramsListData);
    }

    display.setControlValue(paramsListControl, paramListPos);
    display.refreshControl(paramsListControl);

    display.setControlText(label[5], &sectionNamesBufor[kMaxSynthListStringLen * sectionListPos]);
    display.refreshControl(label[5]);
}

void cInstrumentEditor::showSynthPatchSectionParamValue(bool refreshList)
{
    if (isMacroSelected())
    {
        return;
    }

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    auto& patch = getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    int paramIdx = sectionParamsIds[paramListPos];
    if (paramIdx < 0 || paramIdx >= std::ssize(metadata.params))
    {
        display.setControlHide(barControl[7]);
        display.setControlHide(modelListControl);
        display.synchronizeRefresh();
        return;
    }

    const auto& param = metadata.params[paramIdx];

    if (refreshList)
    {
        // an enum shows its values as a list, a full heap leaves it on the bar like any other parameter
        if (param.isEnum && param.minValue == 0 &&
            newValueList(paramValueListTextBuff, paramValueListNames, param.maxValue + 1, kMaxSynthListStringLen))
        {
            int length = param.maxValue + 1;

            auto formatter = param.valueFormatter;

            for (int idx = 0; idx < length; idx++)
            {
                paramValueListNames[idx] = &paramValueListTextBuff[kMaxSynthListStringLen * idx];

                if (formatter != nullptr)
                {
                    polystrncpy(paramValueListNames[idx],
                                formatter(patch, idx).c_str(),
                                kMaxSynthListStringLen);
                }
                else
                {
                    snprintf(paramValueListNames[idx], kMaxSynthListStringLen, "%3.f", (float)idx);
                }
            }

            paramValueListPos =
              std::lround(patch.getParamValue(paramIdx).value_or(param.defaultValue.value_or(0)));

            paramValueListPos = clamp<int>(paramValueListPos, 0, length ? length - 1 : 0);
            modelListData.rowHeight = 0;
            modelListData.scrollText = true;
            modelListData.start = paramValueListPos;
            modelListData.length = length;
            modelListData.linesCount = std::min<uint16_t>(length, 14);
            modelListData.params = paramValueListNames;
            modelListData.imageIds = nullptr;

            display.setControlData(modelListControl, &modelListData);

            paramValueMode = kList;
        }
        else
        {
            paramValueMode = kValue;
        }
    }

    auto range = std::abs(param.maxValue - param.minValue);
    auto value = patch.getParamValue(paramIdx).value_or(param.defaultValue.value_or(0));

    if (paramValueMode == kList)
    {
        paramValueListPos = std::lround(value);

        display.setControlHide(barControl[7]);
        display.setControlShow(modelListControl);
        display.setControlValue(modelListControl, paramValueListPos);
        display.refreshControl(modelListControl);
        display.synchronizeRefresh();
    }
    else if (paramValueMode == kValue)
    {
        int barValue = 0;

        if (range > param.maxValue && param.maxValue == -param.minValue)
        {
            barValue = value * 100.0f / param.maxValue;

            display.setAddControlStyle(barControl[7], controlStyleValueLeftRight_100_100);
            display.setRemoveControlStyle(barControl[7], controlStyleValue_0_100);
        }
        else
        {
            barValue = (value - param.minValue) * 100.0f / range;

            display.setAddControlStyle(barControl[7], controlStyleValue_0_100);
            display.setRemoveControlStyle(barControl[7], controlStyleValueLeftRight_100_100);
        }

        display.setControlValue(barControl[7], barValue);
        display.setControlShow(barControl[7]);
        display.refreshControl(barControl[7]);
        display.setControlHide(modelListControl);
        display.synchronizeRefresh();
    }
    else
    {
        display.setControlHide(barControl[7]);
        display.setControlHide(modelListControl);
        display.setControlShow(blankSpaceCover[1]);
        display.refreshControl(blankSpaceCover[1]);
        display.synchronizeRefresh();
        return;
    }

    auto formatter = param.valueFormatter;
    if (formatter != nullptr)
    {
        polystrncpy(
          paramListValues[paramListPos], formatter(patch, value).c_str(), kMaxSynthListStringLen);
    }
    else
    {
        snprintf(paramListValues[paramListPos], kMaxSynthListStringLen, "%3.f", value);
    }
}

void cInstrumentEditor::showSynthPatchMacroParamValue(bool refreshList)
{
    if (!isMacroSelected())
    {
        return;
    }

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;

    auto& patch = getSynth()->getPatch(syntPartIdx);
    const auto& metadata = patch.getMetadata();

    int macroIdx = sectionIds[sectionListPos];
    if (macroIdx < 0 || macroIdx >= std::ssize(metadata.macros))
    {
        display.setControlHide(barControl[7]);
        display.setControlHide(modelListControl);
        display.synchronizeRefresh();
        return;
    }

    if (refreshList)
    {
        int macroIdx = sectionIds[sectionListPos];
        paramValueMode = kNone;

        if (macroIdx >= 0 && macroIdx < std::ssize(metadata.macros))
        {
            const polysynth::Patch::Metadata::Macro& currentMacro = metadata.macros[macroIdx];

            if (paramListPos == 0)
            {
                paramValueMode = kNone;
                display.setControlText(label[5], "Edit");
                display.refreshControl(label[5]);
            }
            else if (paramListPos == 1)
            {
                paramValueListPos = currentMacro.bipolar ? 1 : 0;
                modelListData.rowHeight = 0;
                modelListData.scrollText = false;
                modelListData.start = paramValueListPos;
                modelListData.length = 2;
                modelListData.linesCount = 2;
                modelListData.params = (char**)OffOnNames;
                modelListData.imageIds = nullptr;

                display.setControlData(modelListControl, &modelListData);

                paramValueMode = kList;
            }
            else if (paramListPos % 2 == 0 &&
                     newValueList(paramValueListTextBuff,
                                  paramValueListNames,
                                  macroPickCount(patch) + 1,
                                  kMaxSynthListStringLen)) // param, no list on a full heap
            {
                int length = macroPickCount(patch) + 1;

                for (int idx = 0; idx < length; idx++)
                {
                    paramValueListNames[idx] =
                      &paramValueListTextBuff[kMaxSynthListStringLen * idx];

                    if (idx - 1 >= 0)
                    {
                        polystrncpy(paramValueListNames[idx],
                                    getSynth()->getParamFullName(syntPartIdx, macroPickId(patch, idx)).c_str(),
                                    kMaxSynthListStringLen);
                    }
                    else
                    {
                        polystrncpy(paramValueListNames[idx], "Unassigned", kMaxSynthListStringLen);
                    }
                }

                int modifierId = paramListPos / 2 - 1;
                const auto* modifier =
                  modifierId >= 0 && modifierId < std::ssize(currentMacro.modifiers)
                    ? &currentMacro.modifiers[modifierId]
                    : nullptr;

                paramValueListPos =
                  modifier != nullptr && modifier->paramId ? macroPickEntry(patch, *modifier->paramId) : 0;

                paramValueListPos = clamp<int>(paramValueListPos, 0, length ? length - 1 : 0);
                modelListData.rowHeight = 0;
                modelListData.scrollText = true;
                modelListData.start = paramValueListPos;
                modelListData.length = length;
                modelListData.linesCount = std::min<uint16_t>(length, 14);
                modelListData.params = paramValueListNames;
                modelListData.imageIds = nullptr;

                display.setControlData(modelListControl, &modelListData);

                paramValueMode = kList;
            }
            else if (paramListPos % 2 == 1) // amount
            {
                paramValueMode = kValue;
            }
        }
    }

    if (paramValueMode == kList)
    {
        if (paramListPos == 1)
        {
            polystrncpy(paramListValues[paramListPos],
                        metadata.macros[macroIdx].bipolar ? "On" : "Off",
                        kMaxSynthListStringLen);
        }
        else
        {
            if (paramValueListPos > 0)
            {
                polystrncpy(
                  paramListValues[paramListPos],
                  getSynth()->getParamFullName(syntPartIdx, macroPickId(patch, paramValueListPos)).c_str(),
                  kMaxSynthListStringLen);
            }
            else
            {
                polystrncpy(paramListValues[paramListPos], "Unassigned", kMaxSynthListStringLen);
            }
        }

        display.setControlHide(barControl[7]);
        display.setControlHide(blankSpaceCover[1]);
        display.setControlShow(modelListControl);
        display.setControlValue(modelListControl, paramValueListPos);
        display.refreshControl(modelListControl);
        display.synchronizeRefresh();
    }
    else if (paramValueMode == kValue)
    {
        int modifierId = paramListPos / 2 - 1;
        int barValue = 50;
        float amount = 0;

        if (modifierId >= 0 && modifierId < kMaxMacroParamMods)
        {
            if (modifierId < std::ssize(metadata.macros[macroIdx].modifiers))
            {
                barValue = (metadata.macros[macroIdx].modifiers[modifierId].amount +
                            metadata.macros[macroIdx].modifiers[modifierId].kMaxAmount) *
                           100.0f /
                           (metadata.macros[macroIdx].modifiers[modifierId].kMaxAmount * 2);
                amount = metadata.macros[macroIdx].modifiers[modifierId].amount;
            }
            snprintf(paramListValues[paramListPos], kMaxSynthListStringLen, "%0.2f", amount);
        }

        display.setAddControlStyle(barControl[7], controlStyleValue_0_100);
        display.setRemoveControlStyle(barControl[7], controlStyleValueLeftRight_100_100);
        display.setControlValue(barControl[7], barValue);
        display.setControlShow(barControl[7]);
        display.refreshControl(barControl[7]);

        display.setControlHide(modelListControl);
        display.setControlHide(blankSpaceCover[1]);
        display.synchronizeRefresh();
    }
    else
    {
        display.setControlHide(barControl[7]);
        display.setControlHide(modelListControl);
        display.setControlShow(blankSpaceCover[1]);
        display.refreshControl(blankSpaceCover[1]);
        display.synchronizeRefresh();
        return;
    }
}
#include "SynthPatchEditor_view_imx.inc"
#endif
