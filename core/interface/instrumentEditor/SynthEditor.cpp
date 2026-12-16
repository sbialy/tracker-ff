#include "instrumentEditor/instrumentEditor.h"
#if GUI_HANDLE_SYNTH

#include "core/interfacePopups.h"
#include "mtPadBoard.h"
#include "mtPadsBacklight.h"

#include "PolySynth/Patch.h"
#include "cr_section_macros.h"
#include "fileManager.h"
#include "mtAudioEngine.h"
#include "util_math.h"
#include "util_string.h"
#include "polyrequire.h"
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
#include "core/interface.h"
#include "elapsedMillis.h"
#include "plug_host.h"
#endif
#ifdef FEATURE_SYNTH_OPEN
#include "synth_order.h"
#else
#include "../../../synth-open/synth_order.h" // the stock list's order (the IMX core has no synth-open include path)
#include "../../synth/imx_scratch.h"              // the Model list's order file in the SDRAM scratch (Tracker+ and Mini)
#include "../../synth/engines/PsynSynthVoice.h"    // CE .psyn engines: a refused file is named when the Model list opens
#include <memory>
#include <new>
#endif

extern uint8_t externalRamScratchBuff[];
static_assert(kMaxFilesListLength * (kMaxFileNameLen + 1) + kMaxFilesListLength * sizeof(char**) <=
                SHARED_SCRATCH_MEMORY_SIZE,
              "Synth patch browser buffers exceed shared scratch size");

static const uint16_t framesPlacesSynth[1][4] = {
    { (800 / 8) * 6 + 1, 31, 800 / 4 - 3, 391 },
};

#ifdef FEATURE_SYNTH_OPEN
// SYNTH_OPEN (MK66): the run time engine list (synth-open/open_engine.h). The built-in engines show their list icon
// (engine_list.h order, EngineRef::builtin), a plugin engine its name: NewList draws the text of an entry without an image.
static const int synthBuiltinListImages[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, FACTORY, DEF, PATCH_ENGINE, MINI_ICON, ICON) \
    enDisplayBitmaps::MINI_ICON,
#include "engine_list.h"
#undef SYNTH_ENGINE
};
// Every engine of the list: a project stores the engine as one byte, so the list never holds more than 256 (built in and plugin engines
// have numbers of their own). SDRAM, filled when the picker opens (fillSynthModelList), so a long plugin library takes no internal RAM.
constexpr int kSynthModelsMax = 256;
__NOINIT(EXTERNAL_RAM) static int synthModelListImages[kSynthModelsMax];
__NOINIT(EXTERNAL_RAM) static char* synthModelListNames[kSynthModelsMax];

// The list icon of model ui. A plugin engine shows its card logo (a .plgi sidecar or a .plg trailer, synth-open/plug_logo.h, in a
// RAM_G cache, synthModelLogos) or, without one, -1: its name.
static int synthModelListImage(int ui)
{
    const polysynth::open::EngineRef& m = polysynth::open::engineAt(ui);
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
    return m.builtin >= 0 ? synthBuiltinListImages[m.builtin] : plug::synthLogoBitmap(m.def, false);
#else
    return m.builtin >= 0 ? synthBuiltinListImages[m.builtin] : -1;
#endif
}

// ---- Order and visibility of the list (synth-open/synth_order.h). The list on screen is a view of the engine list: the engines the
// user did not hide, in the order of /Plugins/synth-order.txt, and the hidden ones the open project uses at the top. A project still stores
// the stored number of an engine, so nothing here reaches a project or a patch file. Positions in this view are "pos", positions in the
// engine list (Synth::synthTypeAt, storedToUi) are "ui".
// SDRAM, all of it: the entries of the file (up to 512 lines), the view and the text of the file and of the rows of the edit mode.
constexpr const char* kSynthOrderPath = "/Plugins/synth-order.txt";
constexpr int kSynthOrderTextMax = 16384;
__NOINIT(EXTERNAL_RAM) static synthorder::List synthOrder;
__NOINIT(EXTERNAL_RAM) static int16_t synthOrderUi[synthorder::kMaxEntries]; // engine of every entry, -1: not on the card now
__NOINIT(EXTERNAL_RAM) static synthorder::View synthView;
__NOINIT(EXTERNAL_RAM) static const char* synthEngineNames[kSynthModelsMax];
__NOINIT(EXTERNAL_RAM) static bool synthEngineUsed[kSynthModelsMax];
__NOINIT(EXTERNAL_RAM) static char synthOrderText[kSynthOrderTextMax];
__NOINIT(EXTERNAL_RAM) static char synthRowText[kSynthModelsMax][12];
static bool synthListEdit; // the edit mode of the list (Shift + F1 on the Model column): the whole list, hidden marked, nothing is picked

// Reads the order file (an absent or unreadable one is the default order) and gives every engine of the synth an entry
static void synthOrderLoad()
{
    const int n = std::min(Synth::synthTypeCount(), kSynthModelsMax);
    for (int i = 0; i < n; i++)
    {
        synthEngineNames[i] = polysynth::open::engineAt(i).def->name;
    }
    int len = -1;
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
    len = plug::readText(kSynthOrderPath, synthOrderText, kSynthOrderTextMax);
#endif
    synthorder::parse(synthOrder, synthOrderText, len);
    synthorder::reconcile(synthOrder, synthEngineNames, n, synthOrderUi);
}

// The view from the order, the edit flag and the engines the parts of the open project use
static void synthViewBuild()
{
    const int n = std::min(Synth::synthTypeCount(), kSynthModelsMax);
    memset(synthEngineUsed, 0, sizeof(synthEngineUsed));
    for (int p = 0; p < kSynthInstrumentsCount; p++)
    {
        const int ui = Synth::storedToUi(mtProject.values.synthPart[p].synthType);
        if (ui >= 0 && ui < kSynthModelsMax)
        {
            synthEngineUsed[ui] = true;
        }
    }
    synthorder::buildView(synthOrder, synthOrderUi, n, synthEngineUsed, synthListEdit, synthView);
}

static void synthViewEnsure()
{
    if (synthView.n == 0)
    {
        synthOrderLoad();
        synthViewBuild();
    }
}

// Position in the view of an engine of the synth's list. An engine that is not shown is the first row
static int synthViewPosOf(int ui)
{
    synthViewEnsure();
    return std::max(synthorder::viewPos(synthView, ui), 0);
}

// The row of the engine a part plays, -1 for a part whose engine is not installed (Missing): it has no row, the list highlights none
static int synthPartPos(int part)
{
    const int ui = Synth::storedToUi(mtProject.values.synthPart[part].synthType);
    return ui < 0 ? -1 : synthViewPosOf(ui);
}

#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
// The rows the picker can show around position pos (7 on screen, pos anywhere among them) get their card logo into RAM_G before the list
// is drawn there: a card read only for an image that is not cached, never while the display list is built. The edit mode shows names.
static void synthModelLogos(int pos)
{
    if (synthListEdit)
    {
        return;
    }
    pos = std::max(pos, 0); // -1: the list of a Missing part starts at the top
    constexpr int kAround = 7;
    const polysynth::open::EngineDef* defs[2 * kAround + 1];
    const int n = synthView.n;
    int m = 0;
    for (int d = 0; d <= kAround; d++)
    {   // nearest first
        if (pos + d < n && polysynth::open::engineAt(synthView.ui[pos + d]).builtin < 0)
            defs[m++] = polysynth::open::engineAt(synthView.ui[pos + d]).def;
        if (d && pos - d >= 0 && polysynth::open::engineAt(synthView.ui[pos - d]).builtin < 0)
            defs[m++] = polysynth::open::engineAt(synthView.ui[pos - d]).def;
    }
    plug::synthLogoPrefetch(defs, m);
}
#else
static void synthModelLogos(int) {}
#endif

// The rows of the list control: the logo or the name of every engine of the view. The edit mode shows names only, a hidden engine with
// the "-" it has in the order file
static int fillSynthModelList()
{
    synthViewEnsure();
    const int n = synthView.n;
    for (int p = 0; p < n; p++)
    {
        const int ui = synthView.ui[p];
        if (synthListEdit)
        {
            // the list centres the text in a clip of synthorder::kRowPx: the name gives way, the "-" stays visible
            synthorder::fitRow(synthRowText[p], sizeof(synthRowText[p]), polysynth::open::engineAt(ui).def->name,
                               synthOrder.e[synthView.entry[p]].hidden, [](char c) { return int(fonts[0].data[uint8_t(c)]); });
            synthModelListImages[p] = -1;
            synthModelListNames[p] = synthRowText[p];
        }
        else
        {
            synthModelListImages[p] = synthModelListImage(ui);
            synthModelListNames[p] = const_cast<char*>(polysynth::open::engineAt(ui).def->name);
        }
    }
    return n;
}

// A part whose engine is a plugin that is not installed: the patch browser, the patch editor and the slots stay closed (there
// are no parameters, and the files must stay as they are until the plugin is back)
static bool synthPartMissing(int part)
{
    if (!Synth::storedIsMissing(mtProject.values.synthPart[part].synthType))
    {
        return false;
    }
    static char text[32];
    snprintf(text, sizeof(text), "%s not installed", Synth::storedName(mtProject.values.synthPart[part].synthType));
    mtPopups.show(0, text);
    return true;
}

// For the Params key (fIinstrEdit.cpp): the Macros and Automation pages of a Missing part stay closed with the same popup
bool synthPartMissingPopup(int part)
{
    return synthPartMissing(part);
}
#else
const char* const synthModelNames[Synth::kSynthTypes.size()] = {
    "ACD", "FAT", "VAP", "WTFM", "PERC", "DIRT", "CHIP",
};

static const int synthBuiltinListImages[Synth::kSynthTypes.size()] = {
    enDisplayBitmaps::kBitmapMiniACD,  enDisplayBitmaps::kBitmapMiniFAT,
    enDisplayBitmaps::kBitmapMiniVAP,  enDisplayBitmaps::kBitmapMiniWTFM,
    enDisplayBitmaps::kBitmapMiniPERC, enDisplayBitmaps::kBitmapMiniDIRT, enDisplayBitmaps::kBitmapMiniCHIP
};
// IMX port P7 H6: the stock list is the run time list (core/synth/synth_types.h): a built-in shows its icon, a plugin engine its name
// (NewList draws the text of an entry without an image)
// In SDRAM on IMX (user decision 2026-11-20, DTCM had 1,136 B free on Plus after P7 H5), written by fillSynthModelList before the
// list reads them, no zero fill needed
#if defined(PLATFORM_IMX)
__NOINIT(EXTERNAL_RAM) static int synthModelListImages[synthtypes::kMax];
__NOINIT(EXTERNAL_RAM) static char* synthModelListNames[synthtypes::kMax];
#else
static int synthModelListImages[synthtypes::kMax];
static char* synthModelListNames[synthtypes::kMax];
#endif

// Order and visibility (synth-open/synth_order.h, the MK66 rules): the engines the user did not hide in /Plugins/synth-order.txt in its
// order, the hidden ones a part of the open project uses at the top. Positions in this view are "pos", positions in typeList() "ui".
// The file is read when the list opens, the view stays (.bss, 1 KB), the parsed file is let go of. The edit mode (Shift + F1, P12 round 6, the
// MK66 keys and rules) holds the parsed file while it is on and writes every change at once. The parsed file lives in the list region of
// the SDRAM scratch (core/synth/imx_scratch.h), never on the heap: a failed heap block freezes the unit on IMX.
constexpr const char* kSynthOrderPath = "/Plugins/synth-order.txt";
constexpr int kSynthOrderTextMax = 4096;
static synthorder::View synthView;
struct SynthOrderBuf
{
    synthorder::List order;
    int16_t entryUi[synthorder::kMaxEntries];
    char text[kSynthOrderTextMax];
    char rows[synthtypes::kMax][12]; // the edit mode's row texts (a hidden engine with its "-")
    int cursor;                      // the edit mode's cursor row
};
static_assert(sizeof(SynthOrderBuf) <= imxscratch::kListBytes && alignof(SynthOrderBuf) <= 8, "the order file fits the list region");
static SynthOrderBuf* synthOrderEdit; // not null: the edit mode of the list is on (SDRAM scratch, synthListEditBegin / End)

static int synthOrderNames(const char** names, bool* used)
{
    const int n = std::min(Synth::synthTypeCount(), synthtypes::kMax);
    for (int ui = 0; ui < n; ui++)
    {
        names[ui] = Synth::typeList().at(ui).name;
        used[ui] = false;
    }
    for (int p = 0; p < kSynthInstrumentsCount; p++)
    {
        const int ui = Synth::storedToUi(mtProject.values.synthPart[p].synthType);
        if (ui >= 0 && ui < n)
        {
            used[ui] = true;
        }
    }
    return n;
}

// the order file into b (an absent or unreadable one is the default order), every engine of the list gets an entry
static void synthOrderRead(SynthOrderBuf& b, const char* const* names, int n)
{
    const int len = instrumentEditor.getSynth()->readCardText(kSynthOrderPath, b.text, kSynthOrderTextMax);
    synthorder::parse(b.order, b.text, len);
    synthorder::reconcile(b.order, names, n, b.entryUi);
}

static void synthViewBuild()
{
    const char* names[synthtypes::kMax];
    bool used[synthtypes::kMax];
    const int n = synthOrderNames(names, used);
    if (synthOrderEdit)
    {   // the edit mode: every engine of the held order, hidden ones too
        synthorder::buildView(synthOrderEdit->order, synthOrderEdit->entryUi, n, used, true, synthView);
        return;
    }
    // the list region of the SDRAM scratch (imx_scratch.h), not an 18,696 B heap block on every build of the view
    imxscratch::Lease lease(imxscratch::kList);
    SynthOrderBuf* const b = lease.get() ? new (lease.get()) SynthOrderBuf : nullptr;
    if (!b)
    {   // no room for the file: the list order
        synthView.n = 0;
        for (int ui = 0; ui < n; ui++)
        {
            synthView.ui[synthView.n] = int16_t(ui);
            synthView.entry[synthView.n++] = int16_t(ui);
        }
        return;
    }
    synthOrderRead(*b, names, n);
    synthorder::buildView(b->order, b->entryUi, n, used, false, synthView);
}

static void synthViewEnsure()
{
    if (synthView.n == 0)
    {
        synthViewBuild();
    }
}

// The row of the engine a part plays. -1: the part's engine is not in the list (a Missing number), no row is highlighted
static int synthPartPos(int part)
{
    const int ui = Synth::storedToUi(mtProject.values.synthPart[part].synthType);
    if (ui < 0)
    {
        return -1;
    }
    synthViewEnsure();
    return std::max(synthorder::viewPos(synthView, ui), 0);
}

// The row the Model list of part shows as the current one, -1 for none (the sim's "poke modelrow", plus_smoke step 12)
int synthModelRow(int part)
{
    return synthPartPos(part);
}

static int fillSynthModelList()
{
    synthViewEnsure();
    for (int p = 0; p < synthView.n; p++)
    {
        const synthtypes::Entry& e = Synth::typeList().at(synthView.ui[p]);
        if (synthOrderEdit)
        {   // the edit mode shows names (the MK66 rule): the list centres the text in a clip of synthorder::kRowPx, the "-" stays visible
            synthorder::fitRow(synthOrderEdit->rows[p], sizeof(synthOrderEdit->rows[p]), e.name,
                               synthOrderEdit->order.e[synthView.entry[p]].hidden, [](char c) { return int(fonts[0].data[uint8_t(c)]); });
            synthModelListImages[p] = -1;
            synthModelListNames[p] = synthOrderEdit->rows[p];
            continue;
        }
#if defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
        // a plugin engine shows its card logo (P7, Synth::cardLogoId, a RAM_G cache) or, without one, its name
        synthModelListImages[p] = e.builtin >= 0 ? synthBuiltinListImages[e.builtin]
                                                 : instrumentEditor.getSynth()->cardLogoId(synthView.ui[p], false);
#else
        synthModelListImages[p] = e.builtin >= 0 ? synthBuiltinListImages[e.builtin] : -1;
#endif
        synthModelListNames[p] = const_cast<char*>(e.name);
    }
    return synthView.n;
}

#if defined(PLATFORM_IMX) && defined(FEATURE_PLUG_HOST)
// The rows the picker can show around position pos (7 on screen) get their card logo into RAM_G before the list is drawn there (the MK66
// synthModelLogos): a card read only for an image that is not cached, never while the display list is built
static void synthModelLogos(int pos)
{
    if (synthOrderEdit)
    {
        return; // the edit mode shows names
    }
    synthViewEnsure();
    pos = std::max(pos, 0); // -1: the list of a Missing part starts at the top
    constexpr int kAround = 7;
    int uis[2 * kAround + 1];
    int m = 0;
    for (int d = 0; d <= kAround; d++)
    {   // nearest first
        if (pos + d < synthView.n)
        {
            uis[m++] = synthView.ui[pos + d];
        }
        if (d && pos - d >= 0)
        {
            uis[m++] = synthView.ui[pos - d];
        }
    }
    instrumentEditor.getSynth()->cardLogoPrefetch(uis, m);
}
#else
static void synthModelLogos(int) {}
#endif

// A part whose engine is Missing: the patch browser and the patch editor stay closed (no parameters, the files stay as they are)
static bool synthPartMissing(int part)
{
    if (!Synth::storedIsMissing(mtProject.values.synthPart[part].synthType))
    {
        return false;
    }
    static char text[32];
    snprintf(text, sizeof(text), "%s not installed", Synth::storedName(mtProject.values.synthPart[part].synthType));
    mtPopups.show(0, text);
    return true;
}

// For the Params key (fIinstrEdit.cpp): the Macros and Automation pages of a Missing part stay closed with the same popup (as on the MK66)
bool synthPartMissingPopup(int part)
{
    return synthPartMissing(part);
}
#endif

static cInstrumentEditor* IE = &instrumentEditor;
#include "SynthEditor_ff.inc" // feature hooks of this screen (patch slots, Patch FX, NNA)

#ifdef FEATURE_SYNTH_OPEN
// Heading of the patch panel on the right of the Synth screen: the open patch slot of the part (0..15, the value of the Patch FX) and,
// when it is not the default, the Morph target (Shift + encoder on the slot)
static const char* synthPatchPanelLabel(int synthPart)
{
    static char text[24];
    Synth* const s = IE->getSynth();
    const int to = s->getMorphTarget(synthPart);
    if (to != polysynth::open::kMorphDefault)
    {
        // a two digit number makes 17 or 18 characters, the panel holds 17 (175 px): one space instead of two then
        snprintf(text, sizeof(text), s->getPatchSlot(synthPart) >= 10 || to >= 10 ? "Slot %d Morph %d:" : "Slot %d  Morph %d:", s->getPatchSlot(synthPart), to);
    }
    else
    {
        snprintf(text, sizeof(text), "Slot %d:", s->getPatchSlot(synthPart));
    }
    return text;
}
#elif defined(FEATURE_SYNTH_PATCHFX)
// Tracker+ and Mini (P12): the open patch slot of the part (0..15, the value of the Patch FX), Shift + Up / Down picks it, and when it is
// not the default the Morph target (Shift + encoder on the slot place as on the MK66, on the Mini Shift + Left / Right)
static const char* synthPatchPanelLabel(int synthPart)
{
    __NOINIT(EXTERNAL_RAM) static char text[24]; // SDRAM, DTCM has about 2 KB left
    Synth* const s = IE->getSynth();
    const int to = s->getMorphTarget(synthPart);
    if (to != Synth::kMorphTarget)
    {
        // a two digit number makes 17 or 18 characters, the panel holds 17 (175 px): one space instead of two then
        snprintf(text, sizeof(text), s->getPatchSlot(synthPart) >= 10 || to >= 10 ? "Slot %d Morph %d:" : "Slot %d  Morph %d:", s->getPatchSlot(synthPart), to);
    }
    else
    {
        snprintf(text, sizeof(text), "Slot %d:", s->getPatchSlot(synthPart));
    }
    return text;
}
#else
static const char* synthPatchPanelLabel(int)
{
    return "Patch:";
}
#endif

static void functSynthActionButtons(uint8_t button);
static void functSynthLoad();
static void functSynthEditPatch();

static void functSynthListButton(uint8_t button, uint8_t state);
static void functSynthConfirmLoad();
static void functSynthCancelLoad();
static void functSynthListEncoder(int16_t value);
static void functSynthLoadMiniMiddle(uint8_t state);

static void functSynthEncoder(int16_t value);
static void functSynthUp();
static void functSynthDown();
static void functSynthDelete();
static void functSynthMiniMiddle(uint8_t state);
static void functSynthPads(uint8_t pad, uint8_t state, int16_t velo);
static void functSynthLeft();
static void functSynthRight();
static void functSynthShift(uint8_t state);
static void functSynthInsert();

#ifdef FEATURE_SYNTH_OPEN
// ---- Edit mode of the Model list (Shift + F1 on the Model column, again Shift + F1, F1, Left, Right or any other button to leave).
// The list shows every engine in the order of the file, as names, a hidden one with a "-" (the mark it has in the file). Nothing is
// picked: Up / Down and the encoder move the cursor, Shift + Up / Down move the engine under it in the order, Delete hides it, Insert
// shows it. Every change is written to /Plugins/synth-order.txt at once.
static int synthListCursor; // row of the cursor in the edit mode
static void synthModelPendClear(); // below

// The control shows the rows of the view again with pos as the selected one
static void synthListReload(int pos)
{
    IE->modelListData.length = fillSynthModelList();
    IE->modelListData.linesCount = std::min<uint16_t>(IE->modelListData.length, 7);
    IE->modelListData.rowHeight = 50;
    IE->modelListData.params = synthModelListNames;
    IE->modelListData.imageIds = synthModelListImages;
    IE->modelListData.scrollText = true;
    IE->modelListData.start = pos;
    synthModelLogos(pos);
    display.setControlData(IE->modelListControl, &IE->modelListData);
    display.setControlValue(IE->modelListControl, pos);
    display.refreshControl(IE->modelListControl);
}

static void synthListLabel(const char* text)
{
    display.setControlText(IE->label[0], text);
    display.refreshControl(IE->label[0]);
}

// The order goes to the card. False: it is not there (no /Plugins folder, a card error), the change stays until the screen is shown again
static bool synthOrderSave()
{
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
    const int n = synthorder::format(synthOrder, synthOrderText, kSynthOrderTextMax);
    if (plug::writeText(kSynthOrderPath, synthOrderText, n))
    {
        return true;
    }
#endif
    mtPopups.show(0, "Order not saved");
    return false;
}

static void synthListEditBegin()
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    synthListEdit = true;
    synthModelPendClear(); // an engine the list was resting on is not picked any more
    synthViewBuild();
    synthListCursor = synthPartPos(part);
    IE->selectedPlace[mtInstEditModeSynth] = 0;
    IE->activateLabelsBorder();
    synthListLabel("Edit list");
    synthListReload(synthListCursor);
    mtPopups.show(0, "Del hide, Ins show", "Shift+Up/Dn move");
}

static void synthListEditEnd()
{
    if (!synthListEdit)
    {
        return;
    }
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    synthListEdit = false;
    synthViewBuild();
    synthListLabel("Model");
    synthListReload(synthPartPos(part));
}

// Up (-1) and Down (+1) in the edit mode, true when the key was taken. Shift moves the engine, else the cursor goes round the ends
static bool synthListEditArrow(int dir)
{
    if (!synthListEdit)
    {
        return false;
    }
    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        if (synthListCursor < 0)
        {
            return true; // a Missing part: no row under the cursor yet, there is nothing to move
        }
        if (synthorder::moveEntry(synthOrder, synthOrderUi, synthView.entry[synthListCursor], dir))
        {
            synthListCursor += dir; // the view holds the engines that are there in the order of the file: one place
            synthViewBuild();
            synthOrderSave();
        }
    }
    else
    {
        synthListCursor = synthorder::step(synthListCursor, dir, synthView.n, true);
    }
    synthListReload(synthListCursor);
    return true;
}

static bool synthListEditEncoder(int16_t value)
{
    if (!synthListEdit)
    {
        return false;
    }
    synthListCursor = synthorder::step(synthListCursor, interfaceGlobals.invertValForList ? -value : value, synthView.n, false);
    synthListReload(synthListCursor);
    return true;
}

// Delete (hide) and Insert (show) in the edit mode, true when the key was taken
static bool synthListEditHide(bool hide)
{
    if (!synthListEdit)
    {
        return false;
    }
    if (synthListCursor < 0)
    {
        return true; // a Missing part: no row under the cursor until an arrow key or the encoder puts it on one, so Delete hides nothing
    }
    bool& h = synthOrder.e[synthView.entry[synthListCursor]].hidden;
    if (h != hide)
    {
        h = hide;
        synthViewBuild();
        synthOrderSave();
        synthListReload(synthListCursor);
    }
    return true;
}
#else
// ---- Tracker+ and Mini (P12 round 6): the MK66 edit mode of the Model list over the stock list (Shift + F1 on the Model column, again
// Shift + F1, F1, Left, Right or any other column button, Load or Edit Patch to leave). Every engine in the order of the file as a name,
// a hidden one with a "-". Nothing is picked: Up / Down (round the ends) and the encoder (stops at the ends) move the cursor, Shift + Up /
// Down move the engine under it, Delete hides it, Insert shows it. Every change is written to /Plugins/synth-order.txt at once. The parsed
// file is held in the SDRAM scratch while the edit mode is on (synthOrderEdit), nothing in DTCM but its pointer.
static void synthListReload(int pos)
{
    IE->modelListData.length = fillSynthModelList();
    IE->modelListData.linesCount = std::min<uint16_t>(IE->modelListData.length, 7);
    IE->modelListData.rowHeight = 50;
    IE->modelListData.params = synthModelListNames;
    IE->modelListData.imageIds = synthModelListImages;
    IE->modelListData.scrollText = true;
    IE->modelListData.start = pos;
    synthModelLogos(pos);
    display.setControlData(IE->modelListControl, &IE->modelListData);
    display.setControlValue(IE->modelListControl, pos);
    display.refreshControl(IE->modelListControl);
}

static void synthListLabel(const char* text)
{
    display.setControlText(IE->label[0], text);
    display.refreshControl(IE->label[0]);
}

// The order goes to the card. False: it is not there (no /Plugins folder, a card error), the change stays until the screen is shown again
static bool synthOrderSave()
{
    SynthOrderBuf& b = *synthOrderEdit;
    const int n = synthorder::format(b.order, b.text, kSynthOrderTextMax);
    if (n >= 0 && IE->getSynth()->writeCardText(kSynthOrderPath, b.text, n))
    {
        return true;
    }
    mtPopups.show(0, "Order not saved");
    return false;
}

// The edit mode's file goes (no redraw): synthListEditEnd, or the scratch is needed by a pick or a scan after the screen was left
static void synthListEditRevoke()
{
    if (synthOrderEdit)
    {
        synthOrderEdit = nullptr;
        imxscratch::give(imxscratch::kList);
    }
}

static void synthListEditBegin()
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    // held in the list region of the SDRAM scratch while the edit mode is on. A pick or a card scan that needs the bytes ends the edit
    // mode first (synthListEditRevoke): neither runs on this screen while it is on, only after the screen is left with it on.
    uint8_t* const mem = imxscratch::take(imxscratch::kList);
    if (!mem)
    {
        mtPopups.show(0, "No memory for the list");
        return;
    }
    imxscratch::setRevocable(imxscratch::kList, synthListEditRevoke);
    SynthOrderBuf* b = new (mem) SynthOrderBuf;
    const char* names[synthtypes::kMax];
    bool used[synthtypes::kMax];
    const int n = synthOrderNames(names, used);
    synthOrderRead(*b, names, n);
    synthOrderEdit = b;
    synthViewBuild();
    b->cursor = synthPartPos(part);
    IE->selectedPlace[mtInstEditModeSynth] = 0;
    IE->activateLabelsBorder();
    synthListLabel("Edit list");
    synthListReload(b->cursor);
    mtPopups.show(0, "Del hide, Ins show", "Shift+Up/Dn move");
}

// Ends the edit mode (and frees the held file). redraw false: the screen is being built anew (showSynthScreen)
static void synthListEditEnd(bool redraw = true)
{
    if (!synthOrderEdit)
    {
        return;
    }
    synthListEditRevoke();
    if (!redraw)
    {
        return;
    }
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    synthViewBuild();
    synthListLabel("Model");
    synthListReload(synthPartPos(part));
}

// Up (-1) and Down (+1) in the edit mode, true when the key was taken. Shift moves the engine, else the cursor goes round the ends
static bool synthListEditArrow(int dir)
{
    if (!synthOrderEdit)
    {
        return false;
    }
    SynthOrderBuf& b = *synthOrderEdit;
    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        if (b.cursor < 0)
        {
            return true; // a Missing part: no row under the cursor yet, there is nothing to move
        }
        if (synthorder::moveEntry(b.order, b.entryUi, synthView.entry[b.cursor], dir))
        {
            b.cursor += dir; // the view holds the engines that are there in the order of the file: one place
            synthViewBuild();
            synthOrderSave();
        }
    }
    else
    {
        b.cursor = synthorder::step(b.cursor, dir, synthView.n, true);
    }
    synthListReload(b.cursor);
    return true;
}

static bool synthListEditEncoder(int16_t value)
{
    if (!synthOrderEdit)
    {
        return false;
    }
    SynthOrderBuf& b = *synthOrderEdit;
    b.cursor = synthorder::step(b.cursor, interfaceGlobals.invertValForList ? -value : value, synthView.n, false);
    synthListReload(b.cursor);
    return true;
}

// Delete (hide) and Insert (show) in the edit mode, true when the key was taken
static bool synthListEditHide(bool hide)
{
    if (!synthOrderEdit)
    {
        return false;
    }
    SynthOrderBuf& b = *synthOrderEdit;
    if (b.cursor < 0)
    {
        return true; // a Missing part: no row under the cursor until an arrow key or the encoder puts it on one, so Delete hides nothing
    }
    bool& h = b.order.e[synthView.entry[b.cursor]].hidden;
    if (h != hide)
    {
        h = hide;
        synthViewBuild();
        synthOrderSave();
        synthListReload(b.cursor);
    }
    return true;
}

// The rows of the Model list as the user sees them and the edit flag, for the sim's order trace (host_poke.cpp UISHOT_TRACE_ORDER)
bool synthListEditOn()
{
    return synthOrderEdit != nullptr;
}
#endif

void cInstrumentEditor::exitSynthEditor()
{
    if (!isSynthInstrument(mtProject.values.lastUsedInstrument))
    {
        return;
    }

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    if (buttons->isButtonPressed(interfaceButton4))
    {
        IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote1, false);
    }

    if (buttons->isButtonPressed(interfaceButton5))
    {
        IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote2, false);
    }
}

void cInstrumentEditor::setSynthParamsScreenFunct()
{
    setBaseScreenFunct();

    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();

    for (uint8_t i = interfaceButton0; i < interfaceButton6; i++)
    {
        ip->setButtonObj(i, buttonPress, functSynthActionButtons);
    }

    ip->setButtonObj(interfaceButton6, buttonPress, functSynthLoad);
    ip->setButtonObj(interfaceButton7, buttonPress, functSynthEditPatch);

    ip->setPotObj(interfacePot0, functSynthEncoder);

    ip->setButtonObj(interfaceButtonShift, functSynthShift);

    ip->setButtonObj(interfaceButtonLeft, buttonPress, functSynthLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functSynthRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functSynthUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functSynthDown);

    ip->setButtonObj(interfaceButtonDelete, buttonPress, functSynthDelete);
    ip->setButtonObj(interfaceButtonMiniMiddle, functSynthMiniMiddle);
    ip->setPadsGlobal(functSynthPads);
    ip->setButtonObj(interfaceButtonInsert, buttonPress, functSynthInsert);
}

void cInstrumentEditor::changeSynthParamValue(int value, ValueChangeSource source)
{
    bool invert = source != kEncoder || interfaceGlobals.invertValForList;

    switch (selectedPlace[mtInstEditModeSynth])
    {
        case 0:
        {
            // the arrow keys go round the ends of the list (up on the first engine is the last), the encoder stops there
            const bool roll = rollListOver;
            rollListOver = roll || source == kArrowButton;
            changeSynthModel(invert ? -value : value);
            rollListOver = roll;
            break;
        }
        case 1: changeSynthPolyphony(value); break;
        case 2: changeSynthGain(value); break;
        case 3: changeSynthPanning(value); break;
        case 4: changeSynthReverbSend(value); break;
        case 5: changeSynthDelaySend(value); break;
#if defined(FEATURE_SYNTH_OPEN) || defined(SE_NNA_IMX)
        case 6:
            if (buttons->isButtonPressed(interfaceButtonShift))
            {
                changeSynthMorphTarget(value);
            }
            else
            {
                changeSynthSlot(value);
            }
            break;
        case 7: changeSynthNna(value); break;
#endif
    }
}

static void functSynthMiniMiddle(uint8_t state)
{
    IE->synthCommonPreviewButtonFunct(state);
}

static void functSynthPads(uint8_t pad, uint8_t state, int16_t)
{
    IE->playSynthNoteByPad(pad, state);
}

void cInstrumentEditor::synthCommonPreviewButtonFunct(uint8_t state)
{
    static uint8_t lastState = buttonRelease;

    if (state == lastState)
    {
        return;
    }

    lastState = state;

    IE->playSynthNoteByPad(12, state);
}

void cInstrumentEditor::playSynthNoteByPad(uint8_t pad, uint8_t state, uint8_t customLightPad)
{
    if (state == buttonPress)
    {
        padsBacklight.setFrontLayer(
          1, mtConfig.values.padsLightFront, customLightPad < 48 ? customLightPad : pad);
        uint8_t noteFromPad = mtPadBoard.getNoteFromPad(pad);
        sequencer.handleNoteOn(Sequencer::GRID_OUTSIDE_PATTERN, noteFromPad, -1, pad);
    }
    else if (state == buttonRelease)
    {
        padsBacklight.setFrontLayer(0, 0, customLightPad < 48 ? customLightPad : pad);
        uint8_t noteFromPad = mtPadBoard.getNoteFromPad(pad);
        sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, noteFromPad, 0, pad);
    }
}

static void functSynthEncoder(int16_t value)
{
    if (synthListEditEncoder(value))
    {
        return;
    }
    IE->changeSynthParamValue(value, IE->kEncoder);
}

static void functSynthUp()
{
    if (synthListEditArrow(-1))
    {
        return;
    }
    if (ffSeShiftSlot(IE, 1))
    {
        return;
    }
    IE->changeSynthParamValue(1);
}

static void functSynthDown()
{
    if (synthListEditArrow(1))
    {
        return;
    }
    if (ffSeShiftSlot(IE, -1))
    {
        return;
    }
    IE->changeSynthParamValue(-1);
}

// Insert has no use on the Synth screen but in the edit mode of the Model list (shows the engine)
static void functSynthInsert()
{
    synthListEditHide(false);
}

#include "SynthEditor_slotdelete.inc" // Delete of a patch slot (the confirm popup) and its hooks

static void functSynthDelete()
{
    if (synthListEditHide(true))
    {
        return;
    }
    if (ffSeShiftDelete())
    {
        return;
    }
    switch (IE->selectedPlace[mtInstEditModeSynth])
    {
        // case 0: IE->setDefaultSynthModel(); break;
        // case 1: IE->setDefaultSynthPolyphony(); break;
        case 2: IE->setDefaultSynthGain(); break;
        case 3: IE->setDefaultSynthPanning(); break;
        case 4: IE->setDefaultSynthReverb(); break;
        case 5: IE->setDefaultSynthDelay(); break;
        case 6: ffSeDeleteSlotPlace(); break; // the slot selector, the 7th place
        default: break;
    }
}

static void functSynthLeft()
{
    synthListEditEnd();
    if (ffSeShiftMorph(IE, -1))
    {
        return;
    }
    if (IE->selectedPlace[mtInstEditModeSynth] > 0)
    {
        IE->selectedPlace[mtInstEditModeSynth]--;
    }

    IE->activateLabelsBorder();
}

static void functSynthRight()
{
    synthListEditEnd();
    if (ffSeShiftMorph(IE, 1))
    {
        return;
    }
    if (IE->selectedPlace[mtInstEditModeSynth] < ffSeLastPlace(IE))
    {
        IE->selectedPlace[mtInstEditModeSynth]++;
    }

    IE->activateLabelsBorder();
}

static void functSynthShift(uint8_t state)
{
    if (state == buttonPress)
    {
        if (mtPopups.isNoteKeyboardPopupActive())
        {
            mtPopups.toggleNoteKeyboardPopup(InterfacePopups::noteKeyboardOption::kShowEditButtons);
        }
    }
    else if (state == buttonRelease)
    {
        if (mtPopups.isNoteKeyboardPopupActive())
        {
            mtPopups.toggleNoteKeyboardPopup(InterfacePopups::noteKeyboardOption::kForceShow);
        }
    }
}

static void functSynthActionButtons(uint8_t button)
{
    if (IE->mode != mtInstEditModeSynth)
    {
        return;
    }

#ifdef FEATURE_SYNTH_OPEN
    if (button == 0 && !synthListEdit && IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        synthListEditBegin(); // Shift + F1
        return;
    }
    if (synthListEdit)
    {
        synthListEditEnd(); // F1 again, or another column
        if (button == 0)
        {
            return;
        }
    }
#else
    if (button == 0 && !synthListEditOn() && IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        synthListEditBegin(); // Shift + F1 (Tracker+ and Mini, the MK66 keys)
        return;
    }
    if (synthListEditOn())
    {
        synthListEditEnd(); // F1 again, or another column
        if (button == 0)
        {
            return;
        }
    }
#endif

    if (button == 0 && IE->selectedPlace[IE->mode] == 0)
    {
        IE->rollListOver = true;
        IE->changeSynthModel(1);
        IE->rollListOver = false;
    }

    IE->selectedPlace[IE->mode] = button;

    IE->activateLabelsBorder();
}

static void functSynthLoad()
{
    synthListEditEnd();
    if (synthPartMissing(mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX))
    {
        return;
    }
    IE->browsePatchList();
    IE->showSynthPatchBrowser();

    IE->ip->clearAllPots();
    IE->ip->clearAllButtons();

    IE->setPlayButtonAction();
    IE->ip->setButtonObj(interfaceButton4, functSynthListButton);
    IE->ip->setButtonObj(interfaceButton5, functSynthListButton);
    IE->ip->setButtonObj(interfaceButton6, buttonPress, functSynthCancelLoad);
    IE->ip->setButtonObj(interfaceButton7, buttonPress, functSynthConfirmLoad);

    IE->ip->setButtonObj(interfaceButtonUp, functSynthListButton);
    IE->ip->setButtonObj(interfaceButtonDown, functSynthListButton);

    IE->ip->setPotObj(interfacePot0, functSynthListEncoder);
    IE->ip->setButtonObj(interfaceButtonMiniMiddle, functSynthLoadMiniMiddle);
}

static void functSynthConfirmLoad()
{
    if (IE->list2Data.length == 0)
    {
        return;
    }

    int syntPartIdx = instrumentIdxToMidiChannel(mtProject.values.lastUsedInstrument) - 1;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote1, false);
    IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote2, false);

    assert(!isOutOfRange(syntPartIdx, 0, kSynthParts - 1));

    if (IE->previousPatchName == IE->getSynth()->getPatchName(syntPartIdx))
    {
        // force reload current patch from Patches folder
        // to be sure to update the patch editor parameters
        if (!IE->getSynth()->loadPatch(syntPartIdx, IE->patchListDataName[IE->patchListPosition]))
        {
            mtPopups.show(0, "Error loading patch");
        }
    }

    if (ffSeStoresPatchName(IE, syntPartIdx))
    {
        polystrncpy(mtProject.values.synthPart[syntPartIdx].patchName,
                    IE->getSynth()->getPatchName(syntPartIdx).c_str(),
                    sizeof(SynthPartSettings::patchName));
    }

    ffSePatchNameChanged(IE, syntPartIdx);

    IE->getSynth()->initSynthPartMacrosValues(syntPartIdx, mtProject.values.synthPart[syntPartIdx]);
    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx], syntPartIdx);

    if (!IE->getSynth()->savePatchToWorkspace(syntPartIdx))
    {
        mtPopups.show(0, "Error saving patch"); // the patch stays dirty, a later save writes it
    }

    newFileManager.setProjectStructChanged();

    IE->showSynthParamsScreen();
    IE->setSynthParamsScreenFunct();
}

static void functSynthCancelLoad()
{
    IE->revertPatch();

    int syntPartIdx = instrumentIdxToMidiChannel(mtProject.values.lastUsedInstrument) - 1;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote1, false);
    IE->getSynth()->triggerTestNote(syntPartIdx, IE->kSynthPreviewNote2, false);

    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx], syntPartIdx);

    IE->showSynthParamsScreen();
    IE->setSynthParamsScreenFunct();
}

static void functSynthListButton(uint8_t button, uint8_t state)
{
    switch (button)
    {
        case interfaceButton4:
        case interfaceButton5:
        {
            if (IE->list2Data.length == 0)
            {
                return;
            }

            int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
            assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);
            int note = button == interfaceButton5 ? 60 : 60 - 2 * 12;
            if (state == buttonPress)
            {
                IE->getSynth()->triggerTestNote(syntPartIdx, note, true);
            }
            else if (state == buttonRelease)
            {
                IE->getSynth()->triggerTestNote(syntPartIdx, note, false);
            }
            break;
        }
        case interfaceButtonUp:
        {
            if (state == buttonPress)
            {
                IE->changeSynthPatchListPos(-1);
            }
            break;
        }
        case interfaceButtonDown:
        {
            if (state == buttonPress)
            {
                IE->changeSynthPatchListPos(1);
            }
            break;
        }
        default: break;
    }
}

static void functSynthListEncoder(int16_t value)
{
    IE->changeSynthPatchListPos(interfaceGlobals.invertValForList ? -value : value);
}

static void functSynthLoadMiniMiddle(uint8_t state)
{
    if (state == buttonPress)
    {
        functSynthConfirmLoad();
    }
}

static void functSynthEditPatch()
{
    synthListEditEnd();
    if (synthPartMissing(mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX))
    {
        return;
    }
    sequencer.stopManualNotes();
    ffSeRestorePatchFx(IE, mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX);
    IE->mode = mtInstEditModeSynthPatchEdit;
    IE->lightUpPadBoard();
    if (IE->showSynthPatchEditorScreen()) // false: a full heap, the Synth page stays
    {
        IE->setSynthPatchEditorScreenFunct();
    }
}

#include "SynthEditor_modelrest.inc" // the Model list rests before a plugin engine installs (synthModelTick)

void cInstrumentEditor::changeSynthModel(int16_t value)
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

#ifdef FEATURE_SYNTH_OPEN
#if !(defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN))
    // Without the plugin host there is no rest before a pick, so a stray step would replace the engine at once: the list stays closed
    if (synthPartMissing(syntPartIdx))
    {
        return;
    }
#endif
    // With the plugin host a part whose engine is not installed (Missing) is not trapped on it: the list stands on no row, the first
    // step puts it on a row (a step forward on the first row, a step back on the last) and the engine of that row is picked after the
    // rest of the list like for any part. The stored engine and the patch files stay as they are until that pick, and slot 0 is kept
    // as <P>-b.patch (see backupSlotZero below), so the engine comes back with its patch when the user picks it again.
    synthViewEnsure();
    const int modelMaxValue = synthView.n - 1; // the rows of the list, not every engine: some may be hidden
#else
    synthViewEnsure();
    const int modelMaxValue = synthView.n - 1; // the rows of the list: hidden engines are not among them
#endif

    // The project stores the engine's canonical number, the list on screen is the engines of this build
    int32_t previousSynthType = mtProject.values.synthPart[syntPartIdx].synthType;
#ifdef FEATURE_SYNTH_OPEN
    const int currentUi = Synth::storedToUi(previousSynthType); // -1: a Missing part
    const int currentPos = currentUi < 0 ? -1 : synthViewPosOf(currentUi);
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
    // while the list waits on an engine that is not installed, the next step goes on from there
    const int previousPos =
      !s_applyModel && s_pendModel.part == syntPartIdx && s_pendModel.ui >= 0 ? synthViewPosOf(s_pendModel.ui) : currentPos;
#else
    const int previousPos = currentPos;
#endif
    // IE->rollListOver: the arrow keys and the top button of the column go round the ends of the list (the encoder stops there)
    const int newPos = synthorder::step(previousPos, value, modelMaxValue + 1, IE->rollListOver);
    if (newPos < 0)
    {
        return; // no step on a part that stands on no row
    }
    const int newUi = synthView.ui[newPos];
#else
    // the rows of the ordered list (synth_order.h): a Missing part stands on no row, its first step puts it on one
    const int newPos = synthorder::step(synthPartPos(syntPartIdx), value, modelMaxValue + 1, IE->rollListOver);
    if (newPos < 0)
    {
        return;
    }
    const int newUi = synthView.ui[newPos];
#endif
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // synth engine plugins (MK66 bank), not the insert host
    if (!s_applyModel)
    {
        if (newUi != currentUi)
        {   // Every step of the list, onto any engine (built in, attached or not installed): the list shows it, synthModelTick picks it
            // when the list has rested for kModelRestMs after the last step. The one place that restarts the rest, whatever the input
            // (arrows, their key repeat, the encoder, F1): scrolling past engines loads none of them.
            s_pendModel = { syntPartIdx, newUi };
            if (s_initMsgUp)
            {   // "Init patch loaded" of the engine change before this step is still up (2 s): it is not the message of the pick that
                // follows the rest, so it goes now. The new one comes with the pick, and a skip with short rests shows none.
                s_initMsgUp = false;
                mtPopups.hide();
            }
            synthModelLogos(newPos); // card reads for the logos around the row: part of the step, the rest starts after them
            display.setControlValue(modelListControl, newPos);
            display.refreshControl(modelListControl);
            s_pendTimer = 0;
            return;
        }
        s_pendModel = {}; // back on the current one: no wait
        showSynthModel(syntPartIdx);
    }
#endif
    mtProject.values.synthPart[syntPartIdx].synthType = Synth::uiToStored(newUi);

    if (previousSynthType == mtProject.values.synthPart[syntPartIdx].synthType)
    {
        return;
    }

#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    // An engine change keeps the slot files of the old engine (see Synth::setInstrumentType): an edited slot 1..15 is
    // written before the engine goes. Slot 0 is replaced by the new Init patch as it always was, but its file is kept first as
    // the one backup of the part (<P>-b.patch), and it comes back as slot 0 when the part returns to an engine the backup is of.
    // If the edits cannot be written the engine stays: they would be lost with the patch.
    if (!synth->flushPatchSlot(syntPartIdx) ||
        !synth->backupSlotZero(syntPartIdx, mtProject.values.synthPart[syntPartIdx].patchName))
    {
        mtProject.values.synthPart[syntPartIdx].synthType = previousSynthType;
        showSynthModel(syntPartIdx);
        mtPopups.show(0, "Error saving patch");
        return;
    }
#endif
#ifdef FEATURE_SYNTH_OPEN
    synth->setInstrumentType(syntPartIdx, Synth::synthTypeAt(newUi));
#else
    synth->setPartEngine(syntPartIdx, Synth::uiToStored(newUi)); // a plugin that is not attached makes the part Missing
#endif

    changeSynthPolyphony(0);

    showSynthModel(syntPartIdx);

#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    initCurrentPatch(synth->restoreSlotZeroBackup(syntPartIdx));
#else
    initCurrentPatch();
#endif
    lightUpPadBoard();
    newFileManager.setProjectStructChanged();
}

#if defined(FEATURE_SYNTH_OPEN) || defined(SE_NNA_IMX)
// New Note Action of the part (right panel, "New note"): what the earlier note of a track does when a new note starts on it
static const char* const synthNnaNames[] = { "Release", "Continue", "Cut", "Fade" };
// the values in the order the encoder walks them (SynthNna of mtStructs.h)
static const uint8_t synthNnaOrder[] = { kNnaRelease, kNnaContinue, kNnaCut, kNnaFade };

// The block exists for every part on the original Tracker. On Tracker+ and Mini only a part that plays a plugin engine has it: the stock
// engines of the closed library cannot end a note early, they keep Release (Synth::plugPart), so the row is hidden for them
static bool synthNnaShown(int part)
{
#ifdef SE_NNA_IMX
    return IE->getSynth()->plugPart(part);
#else
    (void)part;
    return true;
#endif
}

void cInstrumentEditor::changeSynthNna(int16_t value)
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    POLY_REQUIRE(part >= 0 && part < kSynthParts);
    if (synthPartMissing(part) || !synthNnaShown(part))
    {
        return;
    }
    SynthPartSettings& synthPart = mtProject.values.synthPart[part];
    const uint8_t was = synthNnaMode(synthPart);
    int pos = 0;
    for (int i = 0; i < int(sizeof(synthNnaOrder)); i++)
    {
        pos = synthNnaOrder[i] == was ? i : pos;
    }
    synthNnaSet(synthPart, synthNnaOrder[clamp<int>(pos + value, 0, int(sizeof(synthNnaOrder)) - 1)]);
    newFileManager.setProjectStructChanged();
    showSynthNna(part);
}

void cInstrumentEditor::showSynthNna(uint8_t syntPartIdx)
{
    if (!synthNnaShown(syntPartIdx))
    {
        display.setControlHide(nnaLabel);
        if (selectedPlace[mtInstEditModeSynth] > 6)
        {   // the engine changed under the cursor: back to the slot place, the last one of a stock engine part
            selectedPlace[mtInstEditModeSynth] = 6;
            activateLabelsBorder();
        }
        return;
    }
    display.setControlText(nnaLabel, "New note:");
    display.setControlText2(nnaLabel, synthNnaNames[synthNnaMode(mtProject.values.synthPart[syntPartIdx])]);
    display.setControlStyle(nnaLabel, controlStyleShow | controlStyleCenterY | controlStyleFont4);
    display.setControlStyle2(nnaLabel, controlStyleShow | controlStyleCenterY | controlStyleFont2);
    display.setControlColors(nnaLabel, display.getTheme().activeButtonLabelsColors);
    display.setControlValue(nnaLabel, 1);
    display.setControlPosition(nnaLabel, 625, 243);
    display.setControlSize(nnaLabel, 170, 30);
    display.setControlShow(nnaLabel);
    display.refreshControl(nnaLabel);
}
#endif

#ifdef FEATURE_SYNTH_OPEN
// Morph target (Shift + encoder or Shift + up/down on the slot selector): the slot 0..15 a Morph FX of the part blends to when its step
// has no Patch FX in the other FX column. Saved in the part's names file only when it is not the default (slot 1).
void cInstrumentEditor::changeSynthMorphTarget(int16_t value)
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(part >= 0 && part < kSynthInstrumentsCount);
    if (synthPartMissing(part))
    {
        return;
    }
    const int to = clamp<int>(synth->getMorphTarget(part) + (value < 0 ? -1 : 1), 0, Synth::kPatchSlots - 1); // one slot a detent
    synth->setMorphTarget(part, to);
    static char text[20];
    snprintf(text, sizeof(text), "Morph target: %d", to);
    mtPopups.show(0, text);
    showSynthPatchName(part);
}

// Slot selector (7th place of the Synth screen, encoder or up/down). Opens slot 0..15 of the part: the open slot is saved if it was
// edited, the slot's file is loaded, a slot without a file starts as a copy of the open one. A slot that holds a file of another
// engine cannot be opened (the engine was changed after it was made), the selector steps over it.
void cInstrumentEditor::changeSynthSlot(int16_t value)
{
    using polysynth::open::SlotSelect;

    const int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    if (synthPartMissing(syntPartIdx))
    {
        return;
    }
    const int step = value < 0 ? -1 : 1;
    const int from = synth->getPatchSlot(syntPartIdx);
    SlotSelect result = SlotSelect::kSame;
    int target = from + value;

    getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote1, false);
    getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote2, false);

    for (target = clamp<int>(target, 0, Synth::kPatchSlots - 1); target != from; target += step)
    {
        result = synth->selectPatchSlot(syntPartIdx, target);
        if (result != SlotSelect::kOtherEngine || target + step < 0 || target + step >= Synth::kPatchSlots)
        {
            break;
        }
    }

    if (result == SlotSelect::kOtherEngine)
    {
        mtPopups.show(0, "Slot has other engine");
        return;
    }
    if (result == SlotSelect::kError)
    {
        mtPopups.show(0, "Error loading slot");
        return;
    }
    if (result == SlotSelect::kSaveFailed)
    {
        mtPopups.show(0, "Error saving patch"); // the edited slot stays open
        return;
    }
    if (result == SlotSelect::kSame)
    {
        return;
    }

    // a loaded patch resets the macro knobs, as every patch load does
    synth->initSynthPartMacrosValues(syntPartIdx, mtProject.values.synthPart[syntPartIdx]);
    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx], syntPartIdx);
    newFileManager.setProjectStructChanged();
    showSynthPatchName(syntPartIdx);
}
#elif defined(FEATURE_SYNTH_PATCHFX)
// Tracker+ and Mini (P12): Shift + Up / Down on the Synth screen opens the next / previous patch slot 0..15 of the part. The open slot is
// saved if it was edited, the slot's file is loaded, a slot without a file starts as a copy of the open one, a slot of another engine is
// stepped over.
void cInstrumentEditor::changeSynthSlot(int16_t value)
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    if (part < 0 || part >= kSynthInstrumentsCount || synthPartMissing(part))
    {
        return;
    }
    const int step = value < 0 ? -1 : 1;
    const int from = synth->getPatchSlot(part);
    Synth::SlotSelect result = Synth::SlotSelect::kSame;

    getSynth()->triggerTestNote(part, kSynthPreviewNote1, false);
    getSynth()->triggerTestNote(part, kSynthPreviewNote2, false);

    for (int target = clamp<int>(from + step, 0, Synth::kPatchSlots - 1); target != from; target += step)
    {
        result = synth->selectPatchSlot(part, target);
        if (result != Synth::SlotSelect::kOtherEngine || target + step < 0 || target + step >= Synth::kPatchSlots)
        {
            break;
        }
    }
    switch (result)
    {
        case Synth::SlotSelect::kSame: return;
        case Synth::SlotSelect::kOtherEngine: mtPopups.show(0, "Slot has other engine"); return;
        case Synth::SlotSelect::kError: mtPopups.show(0, "Error loading slot"); return;
        case Synth::SlotSelect::kSaveFailed: mtPopups.show(0, "Error saving patch"); return;
        default: break;
    }
    // a loaded patch resets the macro knobs, as every patch load does
    synth->initSynthPartMacrosValues(part, mtProject.values.synthPart[part]);
    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[part], part);
    newFileManager.setProjectStructChanged();
    showSynthPatchName(part);
}

// Tracker+ (Shift + encoder on the slot place) and Mini (Shift + Left / Right) (P12): the Morph target, the slot 0..15 a Morph FX of the part blends to when its step has no
// Patch FX in the other FX column. Written to the part's <P>.names (m= line) only when it is not the default (slot 1), as on the MK66
void cInstrumentEditor::changeSynthMorphTarget(int16_t value)
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    if (part < 0 || part >= kSynthInstrumentsCount || synthPartMissing(part))
    {
        return;
    }
    const int to = clamp<int>(synth->getMorphTarget(part) + (value < 0 ? -1 : 1), 0, Synth::kPatchSlots - 1);
    synth->setMorphTarget(part, to);
    __NOINIT(EXTERNAL_RAM) static char text[20]; // SDRAM, DTCM has about 2 KB left
    snprintf(text, sizeof(text), "Morph target: %d", to);
    mtPopups.show(0, text);
    showSynthPatchName(part);
}
#endif

void cInstrumentEditor::changeSynthPolyphony(int16_t value)
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    // steps from the shown value: a stored Voices above the cap (5 to 8 from a 1.4.0 test build) shows and plays as the cap
    const int maxVoices = synth->getMaxVoiceCount(syntPartIdx);
    mtProject.values.synthPart[syntPartIdx].voiceCount =
      clamp<int>(std::min<int>(mtProject.values.synthPart[syntPartIdx].voiceCount, maxVoices) + value, 0, maxVoices);

    synth->setVoiceCount(syntPartIdx, mtProject.values.synthPart[syntPartIdx].voiceCount);

    showSynthPolyphony(syntPartIdx);
    titleBar->showCurrentInstrumentOnRightLabel();

    newFileManager.setProjectStructChanged();
}

void cInstrumentEditor::changeSynthGain(int16_t value)
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    mtProject.values.synthPart[syntPartIdx].gainDb =
      clamp<float>(mtProject.values.synthPart[syntPartIdx].gainDb + (value * 0.5),
                   Synth::kGainSilence,
                   Synth::kGainMax);

    setSynthGain(syntPartIdx, mtProject.values.synthPart[syntPartIdx].gainDb);
}

void cInstrumentEditor::changeSynthPanning(int16_t value)
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    mtProject.values.synthPart[syntPartIdx].panning =
      clamp<float>(mtProject.values.synthPart[syntPartIdx].panning + value,
                   -Synth::kPanningMax,
                   Synth::kPanningMax);

    setSynthPanning(syntPartIdx, mtProject.values.synthPart[syntPartIdx].panning);
}

void cInstrumentEditor::setSynthPanning(int synthPartIdx, float value, bool show)
{
    engine.setSynthParam(audioEngine::SynthParam::kPanning,
                         synthPartIdx,
                         value,
                         audioEngine::SynthValuesSource::kInstrument);

    if (show)
    {
        showSynthPanning(synthPartIdx);
    }

    newFileManager.setProjectStructChanged();
}

void cInstrumentEditor::setSynthGain(int synthPartIdx, float value, bool show)
{
    engine.setSynthParam(audioEngine::SynthParam::kVolume,
                         synthPartIdx,
                         value,
                         audioEngine::SynthValuesSource::kInstrument);

    if (show)
    {
        showSynthGain(synthPartIdx);
    }

    newFileManager.setProjectStructChanged();
}

void cInstrumentEditor::changeSynthReverbSend(int16_t value)
{
    // int, not uint8_t: -1 (not a synth instrument) must not wrap to 255 and index synthPart[]
    const int synthPartIdx = instrumentIdxToSynthIdx(mtProject.values.lastUsedInstrument);
    POLY_REQUIRE(synthPartIdx >= 0 && synthPartIdx < kSynthParts);
    SynthPartSettings& synthPart = mtProject.values.synthPart[synthPartIdx];

    synthPart.reverbSend = clamp<float>(synthPart.reverbSend + value, 0.0f, 100.0f);

    setSynthReverbSend(synthPartIdx, synthPart.reverbSend);
}

void cInstrumentEditor::changeSynthDelaySend(int16_t value)
{
    // int, not uint8_t: -1 (not a synth instrument) must not wrap to 255 and index synthPart[]
    const int synthPartIdx = instrumentIdxToSynthIdx(mtProject.values.lastUsedInstrument);
    POLY_REQUIRE(synthPartIdx >= 0 && synthPartIdx < kSynthParts);
    SynthPartSettings& synthPart = mtProject.values.synthPart[synthPartIdx];
    synthPart.delaySend = clamp<float>(synthPart.delaySend + value, 0.0f, 100.0f);

    setSynthDelaySend(synthPartIdx, synthPart.delaySend);
}

void cInstrumentEditor::setSynthReverbSend(int synthPartIdx, float value, bool show)
{
    engine.setSynthParam(audioEngine::SynthParam::kReverbSend,
                         synthPartIdx,
                         value,
                         audioEngine::SynthValuesSource::kInstrument);

    newFileManager.setProjectStructChanged();

    if (show)
    {
        showSynthReverbSend(synthPartIdx);
    }
}

void cInstrumentEditor::setSynthDelaySend(int synthPartIdx, float value, bool show)
{
    engine.setSynthParam(audioEngine::SynthParam::kDelaySend,
                         synthPartIdx,
                         value,
                         audioEngine::SynthValuesSource::kInstrument);

    newFileManager.setProjectStructChanged();

    if (show)
    {
        showSynthDelaySend(synthPartIdx);
    }
}

void cInstrumentEditor::setDefaultSynthReverb()
{
    // int, not uint8_t: -1 (not a synth instrument) must not wrap to 255 and index synthPart[]
    const int synthPartIdx = instrumentIdxToSynthIdx(mtProject.values.lastUsedInstrument);
    POLY_REQUIRE(synthPartIdx >= 0 && synthPartIdx < kSynthParts);
    SynthPartSettings& synthPart = mtProject.values.synthPart[synthPartIdx];

    synthPart.reverbSend = Synth::kSendDefaultValue;

    setSynthReverbSend(synthPartIdx, synthPart.reverbSend);
}

void cInstrumentEditor::setDefaultSynthDelay()
{
    // int, not uint8_t: -1 (not a synth instrument) must not wrap to 255 and index synthPart[]
    const int synthPartIdx = instrumentIdxToSynthIdx(mtProject.values.lastUsedInstrument);
    POLY_REQUIRE(synthPartIdx >= 0 && synthPartIdx < kSynthParts);
    SynthPartSettings& synthPart = mtProject.values.synthPart[synthPartIdx];

    synthPart.delaySend = Synth::kSendDefaultValue;

    setSynthDelaySend(synthPartIdx, synthPart.delaySend);
}

[[maybe_unused]] void cInstrumentEditor::setDefaultSynthModel()
{
    int modelMaxValue = Synth::synthTypeCount() - 1;
    changeSynthModel(-modelMaxValue);
}

[[maybe_unused]] void cInstrumentEditor::setDefaultSynthPolyphony()
{
    changeSynthPolyphony(-kSynthMaxVoices);
}

void cInstrumentEditor::setDefaultSynthGain()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    mtProject.values.synthPart[syntPartIdx].gainDb =
      clamp<float>(Synth::kGainDefault, Synth::kGainSilence, Synth::kGainMax);

    setSynthGain(syntPartIdx, mtProject.values.synthPart[syntPartIdx].gainDb);
}

void cInstrumentEditor::setDefaultSynthPanning()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    mtProject.values.synthPart[syntPartIdx].panning =
      clamp<float>(Synth::kPanningDefault, -Synth::kPanningMax, Synth::kPanningMax);

    setSynthPanning(syntPartIdx, mtProject.values.synthPart[syntPartIdx].panning);
}

void cInstrumentEditor::changeSynthPatchListPos(int16_t value)
{
    patchListPosition =
      clamp(patchListPosition + value, 0, list2Data.length ? list2Data.length - 1 : 0);

    showSynthPatchList();

    if (list2Data.length == 0)
    {
        return;
    }

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    bool previewStart = true;

    if (!synth->loadPatch(syntPartIdx, patchListDataName[patchListPosition]))
    {
        previewStart = false;
        mtPopups.show(0, "Error loading patch");
    }
    else
    {
        SynthPartSettings tempSettings = mtProject.values.synthPart[syntPartIdx];
        getSynth()->initSynthPartMacrosValues(syntPartIdx, tempSettings);

        engine.refreshSynthInstrumentParams(tempSettings, syntPartIdx);
    }

    if (buttons->isButtonPressed(interfaceButton4))
    {
        getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote1, false);
        if (previewStart)
        {
            getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote1, true);
        }
    }

    if (buttons->isButtonPressed(interfaceButton5))
    {
        getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote2, false);
        if (previewStart)
        {
            getSynth()->triggerTestNote(syntPartIdx, kSynthPreviewNote2, true);
        }
    }
}

bool cInstrumentEditor::browsePatchList()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    engine.getSdPlayer()->stop();
    patchfileNamesBuffer = reinterpret_cast<char*>(externalRamScratchBuff);
    patchListDataName =
      reinterpret_cast<char**>(externalRamScratchBuff + kMaxFilesListLength * (kMaxFileNameLen + 1));

    patchListPosition = 0;
    list2Data.start = 0;
    list2Data.linesCount = 14;
    list2Data.lineWidthMax = 800 / 4 - 30; // the open row scrolls a name wider than the list (a name takes up to 31 characters)

    previousPatchName = synth->getPatchName(syntPartIdx);
    patchListPosition = loadPatchList();

    if (list2Data.length == 0)
    {
        return false;
    }

    if (previousPatchName == "" || previousPatchName == Synth::kInitPatchName)
    {
        if (!synth->loadPatch(syntPartIdx, patchListDataName[patchListPosition]))
        {
            mtPopups.show(0, "Error loading patch");
        }
    }
    return true;
}

int cInstrumentEditor::loadPatchList()
{
    assert(patchfileNamesBuffer);
    assert(patchListDataName);
    assert(synth);

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    memset(patchListDataName, 0, kMaxFilesListLength);

    auto patchList = synth->getPatchList(syntPartIdx);

    int idx = 0;
    int previousPatchIdx = 0;
    char* destHead = patchfileNamesBuffer;
    for (auto& patchName : patchList)
    {
        patchListDataName[idx] = destHead;
        const auto len = patchName.length() + 1;
        polystrncpy(destHead, patchName.data(), len);
        destHead += len;

        if (previousPatchName == patchName)
        {
            previousPatchIdx = idx;
        }

        idx++;
    }

    list2Data.start = previousPatchIdx;
    list2Data.data = patchListDataName;
    list2Data.length = patchList.size();

    return previousPatchIdx;
}

void cInstrumentEditor::revertPatch()
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    synth->revertCurrentPatch(syntPartIdx, previousPatchName);
#else
    synth->loadPatchFromWorkspace(syntPartIdx, previousPatchName);
#endif
}

void cInstrumentEditor::initCurrentPatch(bool backupRestored)
{
    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    if (!backupRestored)
    {
        IE->getSynth()->initPatch(syntPartIdx);
    }

    IE->getSynth()->initSynthPartMacrosValues(syntPartIdx, mtProject.values.synthPart[syntPartIdx]);
    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[syntPartIdx], syntPartIdx);

    if (ffSeStoresPatchName(IE, syntPartIdx))
    {
        polystrncpy(mtProject.values.synthPart[syntPartIdx].patchName,
                    IE->getSynth()->getPatchName(syntPartIdx).c_str(),
                    sizeof(SynthPartSettings::patchName));
    }
    ffSePatchNameChanged(IE, syntPartIdx);

    newFileManager.setProjectStructChanged();

    mtPopups.show(0, backupRestored ? "Previous patch restored" : "Init patch loaded");
    ffSeInitMsgRaised();

    IE->showSynthPatchName(syntPartIdx);
}

// ------------------------------------------------------------------------------------------
// ------------------------------       GUI     ---------------------------------------------
// ------------------------------------------------------------------------------------------

void cInstrumentEditor::showSynthParamsScreen()
{
    // a song that ran the Patch FX may have left another slot's values in the part: the editor shows the open slot's own
    ffSeRestorePatchFx(IE, mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX);
    showTitleBar();
    refreshFramePosition();

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlColors(label[i], display.getTheme().activeLabelsColors);
        display.setControlColors(barControl[i], localActiveBarColors);
        display.setRemoveControlStyle(label[i], controlStyleLimitTextWidth);
    }

    display.setRemoveControlStyle(label[6], controlStyleShowBitmap);
    display.setRemoveControlStyle(label[7], controlStyleSpecialFx2);
    display.setRemoveControlStyle(label[6], controlStyleBackground);
    display.setRemoveControlStyle(label[7], controlStyleBackground);

    display.setControlColors(label[6], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[7], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(modelListControl, display.getTheme().activeListColors);

    display.setControlText(label[0], "Model");
    display.setControlText(label[1], "Polyphony");
    display.setControlText(label[2], "Gain");
    display.setControlText(label[3], "Panning");
    display.setControlText(label[4], "Reverb send");
    display.setControlText(label[5], "Delay send");
    display.setControlText(label[6], "Load");
    display.setControlText(label[7], "Edit");

    display.setControlText2(label[0], "");
    display.setControlText2(label[1], "");
    display.setControlText2(label[2], "");
    display.setControlText2(label[3], "");
    display.setControlText2(label[4], "");
    display.setControlText2(label[5], "");
    display.setControlText2(label[6], "Patch");
    display.setControlText2(label[7], "Patch");
    display.setControlPosition(label[4], (800 / 8) * 4 + (800 / 16), -1);

    int syntPartIdx = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    assert(syntPartIdx >= 0 && syntPartIdx < kSynthInstrumentsCount);

    showSynthPolyphony(syntPartIdx);
    showSynthGain(syntPartIdx);
    showSynthPanning(syntPartIdx);
    showSynthReverbSend(syntPartIdx);
    showSynthDelaySend(syntPartIdx);
    showSynthPatchName(syntPartIdx);
    ffSeShowNna(this, syntPartIdx);

    display.setControlText(noteLabel, synthPatchPanelLabel(syntPartIdx));
    display.setControlStyle(noteLabel, controlStyleShow | controlStyleCenterY | controlStyleFont4);
    display.setControlStyle2(noteLabel, controlStyleShow | controlStyleCenterY | controlStyleFont2 | controlStyleWrapText); // a long patch name runs on in the lines below
    display.setControlColors(noteLabel, display.getTheme().activeButtonLabelsColors);
    display.setControlValue(noteLabel, 1);
    display.setControlPosition(noteLabel, 625, 45);
    display.setControlSize(noteLabel, 170, 30);

#ifdef FEATURE_SYNTH_OPEN
    // the order file is read again every time the screen comes up (a card edit takes effect here), the edit mode never survives it
    synthListEdit = false;
    synthOrderLoad();
    synthViewBuild();
    modelListData.start = synthPartPos(syntPartIdx);
    synthModelLogos(modelListData.start);
    modelListData.length = fillSynthModelList();
    modelListData.linesCount = std::min<uint16_t>(modelListData.length, 7);
    modelListData.rowHeight = 50;
    modelListData.params = synthModelListNames;
#else
    // the card's plugin engines and the order file are read when the list opens, a Missing part starts on no row (-1), the edit mode
    // never survives a new visit of the screen (the MK66 rule)
    synthListEditEnd(false);
    synth->scanCardEngines();
#if defined(FF_PSYN_HOST)
    {
        // a .psyn this firmware cannot play (wrong PSYN_API_VERSION, bad file, factory engine): said once per file. The popup keeps the
        // two pointers and draws from them for as long as it shows, so the lines live in the host's SDRAM state (2.1 delta review finding 12)
        const char* l1 = nullptr;
        const char* l2 = nullptr;
        if (polysynth::psynimx::refusalPopup(l1, l2))
        {
            mtPopups.show(0, l1, l2);
        }
    }
#endif
    synthView.n = 0;
    modelListData.start = synthPartPos(syntPartIdx);
    synthModelLogos(modelListData.start);
    modelListData.length = fillSynthModelList();
    modelListData.linesCount = std::min<uint16_t>(modelListData.length, 7);
    modelListData.rowHeight = 50;
    modelListData.params = synthModelListNames;
#endif
    modelListData.imageIds = synthModelListImages;
    modelListData.scrollText = true;

    display.setControlData(modelListControl, &modelListData);
    display.setControlPosition(modelListControl, (800 / 8) * 0 + 1, -1);
    display.setControlSize(modelListControl, 800 / 8 - 3, -1);
    display.setControlShow(modelListControl);
    display.refreshControl(modelListControl);

    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(filterModeListControl);
    display.setControlHide(blankSpaceCover[0]);
    display.setControlHide(list1Control);
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);
    display.setControlHide(paramsListControl);
    display.setControlHide(imgGridControl);
    hideSynthView();

    display.setControlHide(barControl[0]);
    display.setControlShow(barControl[1]);
    display.setControlShow(barControl[2]);
    display.setControlShow(barControl[3]);
    display.setControlShow(barControl[4]);
    display.setControlShow(barControl[5]);
    display.setControlHide(barControl[6]);
    display.setControlHide(barControl[7]);

    uint32_t shadow = (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0);
    uint32_t gradient = (display.getTheme().barShadow > 0 ? controlStyleGradient : 0);

    display.setControlStyle(barControl[1],
                            (controlStyleShow | controlStyleValue_0_100 | controlStyleBackground) |
                              shadow | gradient);
    display.setControlStyle(barControl[2],
                            (controlStyleShow | controlStyleValue_0_100 | controlStyleBackground) |
                              shadow | gradient);
    display.setControlStyle(
      barControl[3],
      (controlStyleShow | controlStyleValueLeftRight_100_100 | controlStyleBackground) | shadow |
        gradient);
    display.setControlStyle(barControl[4],
                            (controlStyleShow | controlStyleValue_0_100 | controlStyleBackground) |
                              shadow | gradient);
    display.setControlStyle(barControl[5],
                            (controlStyleShow | controlStyleValue_0_100 | controlStyleBackground) |
                              shadow | gradient);

    display.refreshControl(barControl[1]);
    display.refreshControl(barControl[2]);
    display.refreshControl(barControl[3]);
    display.refreshControl(barControl[4]);
    display.refreshControl(barControl[5]);

    for (uint8_t i = 0; i < 8; i++)
    {
        if (i == 0)
            display.setControlValue(label[i], 0);
        else
            display.setControlValue(label[i], 1);

        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY |
                                   (i < 6 ? controlStyleFont2 : controlStyleFont3));
        display.setControlShow(label[i]);
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 255);
    display.refreshControl(bgLabel);
    display.setControlShow(bgLabel);

    display.setControlPosition(blankSpaceCover[0], (800 / 8) * 6 + 1, -1);
    display.setControlSize(blankSpaceCover[0], (800 / 8) * 2 - 3, 394);
    display.setControlShow(blankSpaceCover[0]);
    display.refreshControl(blankSpaceCover[0]);

    display.synchronizeRefresh();
}

void cInstrumentEditor::showSynthModel(uint8_t synthPart)
{
#ifdef FEATURE_SYNTH_OPEN
    const int pos = synthPartPos(synthPart); // a row of the list, not an index of the engine list
    synthModelLogos(pos);
    display.setControlValue(modelListControl, pos);
#else
    synthModelLogos(synthPartPos(synthPart));
    display.setControlValue(modelListControl, synthPartPos(synthPart)); // -1, a Missing part: no row
#endif
    display.refreshControl(modelListControl);
    titleBar->showCurrentInstrumentOnRightLabel();
#ifdef SE_NNA_IMX
    if (mode == mtInstEditModeSynth)
    {
        showSynthNna(synthPart); // the engine changed: a plugin part gets the New note row, a stock engine loses it
    }
#endif
}

void cInstrumentEditor::showSynthPolyphony(uint8_t synthPart)
{
    int valueMax = synth->getMaxVoiceCount(synthPart);
    int value = std::min<int>(mtProject.values.synthPart[synthPart].voiceCount, valueMax);   // shown as it plays

    snprintf(labelText[1], sizeof(labelText[1]), "%d", value > 0 && valueMax > 0 ? value : 0);

    display.setControlText2(label[1], labelText[1]);
    display.refreshControl(label[1]);

    display.setControlValue(barControl[1],
                            value > 0 && valueMax > 0 ? (100 * value / valueMax) : 0);
    display.refreshControl(barControl[1]);
}

void cInstrumentEditor::showSynthGain(uint8_t synthPart)
{
    float value = mtProject.values.synthPart[synthPart].gainDb;

    snprintf(labelText[0], sizeof(labelText[0]), "%0.02f dB", value);

    display.setControlText2(label[2], labelText[0]);
    display.refreshControl(label[2]);

    display.setControlValue(barControl[2],
                            map<int>(value, Synth::kGainSilence, Synth::kGainMax, 0, 100));
    display.refreshControl(barControl[2]);
}

void cInstrumentEditor::showSynthPanning(uint8_t synthPart)
{
    float value = mtProject.values.synthPart[synthPart].panning;

    snprintf(labelText[3], sizeof(labelText[3]), "%0.0f ", value);

    display.setControlText2(label[3], labelText[3]);
    display.refreshControl(label[3]);

    display.setControlValue(barControl[3], value);
    // map<int>(value, -Synth::kPanningMax, Synth::kPanningMax, 0, 100);
    display.refreshControl(barControl[3]);
}

void cInstrumentEditor::showSynthReverbSend(uint8_t syntPartIdx)
{
    float sendInDecybels =
      calcInstrumentSendsDecybelValue(mtProject.values.synthPart[syntPartIdx].reverbSend);

    snprintf(labelText[4], sizeof(labelText[4]), "%0.02f dB", sendInDecybels);

    display.setControlText2(label[4], labelText[4]);
    display.refreshControl(label[4]);

    display.setControlValue(barControl[4], mtProject.values.synthPart[syntPartIdx].reverbSend);
    display.refreshControl(barControl[4]);
}

void cInstrumentEditor::showSynthDelaySend(uint8_t syntPartIdx)
{
    float sendInDecybels =
      calcInstrumentSendsDecybelValue(mtProject.values.synthPart[syntPartIdx].delaySend);

    snprintf(labelText[5], sizeof(labelText[5]), "%0.02f dB", sendInDecybels);

    display.setControlText2(label[5], labelText[5]);
    display.refreshControl(label[5]);

    display.setControlValue(barControl[5], mtProject.values.synthPart[syntPartIdx].delaySend);
    display.refreshControl(barControl[5]);
}

void cInstrumentEditor::showSynthPatchName(uint8_t synthPart)
{
    polystrncpy(
      synthPatchNameText, synth->getPatchName(synthPart).c_str(), sizeof(synthPatchNameText));
    if (Synth::storedIsMissing(mtProject.values.synthPart[synthPart].synthType))
    {   // the engine is a plugin that is not installed: say which (the project keeps the part, the patch name stays saved)
        snprintf(synthPatchNameText, sizeof(synthPatchNameText), "Missing: %s",
                 Synth::storedName(mtProject.values.synthPart[synthPart].synthType));
    }
    display.setControlText(noteLabel, synthPatchPanelLabel(synthPart));
    display.setControlText2(noteLabel, synthPatchNameText);
    display.setControlShow(noteLabel);
    display.refreshControl(noteLabel);
}

void cInstrumentEditor::showSynthPatchBrowser()
{
    display.setControlValue(list2Control, patchListPosition);
    display.setControlData(list2Control, &list2Data);
    display.setControlPosition(list2Control, (800 / 8) * 6 + 1, -1);
    display.setControlSize(list2Control, (800 / 8) * 2 - 3, -1);
    display.setControlShow(list2Control);
    display.refreshControl(list2Control);

    display.setControlColors(label[0], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[1], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[2], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[3], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[4], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[5], display.getTheme().inactiveLabelsColors);
    display.setControlColors(barControl[1], localInactiveBarColors);
    display.setControlColors(barControl[2], localInactiveBarColors);
    display.setControlColors(barControl[3], localInactiveBarColors);
    display.setControlColors(barControl[4], localInactiveBarColors);
    display.setControlColors(barControl[5], localInactiveBarColors);
    display.setControlColors(modelListControl, display.getTheme().inactiveListColors);
    display.refreshControl(modelListControl);

    if (IE->list2Data.length == 0)
    {
        display.setControlColors(label[4], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[7], display.getTheme().inactiveButtonLabelsColors);
    }
    else
    {
        display.setControlColors(label[4], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[7], display.getTheme().activeButtonLabelsColors);
    }

    display.setControlText(label[4], "Preview");
    display.setControlText(label[5], "");
    display.setControlText(label[6], "Cancel");
    display.setControlText(label[7], "Confirm");
    display.setControlText2(label[4], "");
    display.setControlText2(label[5], "");
    display.setControlValue(label[4], 0);
    display.setControlValue(label[6], 0);
    display.setControlValue(label[7], 0);
    display.setControlPosition(label[4], (800 / 8) * 5, -1);

    display.setControlHide(noteLabel);
    display.setControlHide(nnaLabel);
    display.setControlHide(blankSpaceCover[0]);

    frameData.placesCount = 1;
    frameData.startPlace = 0;
    frameData.places[0] = &framesPlacesSynth[0][0];
    display.setControlValue(frameControl, 0);
    display.setControlShow(frameControl);
    display.refreshControl(frameControl);

    for (uint8_t i = 1; i < 6; i++)
    {
        display.refreshControl(barControl[i]);
    }

    for (uint8_t i = 0; i < 8; i++)
    {
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 222);
    display.refreshControl(bgLabel);

    display.synchronizeRefresh();
}

void cInstrumentEditor::showSynthPatchList()
{
    display.setControlValue(list2Control, patchListPosition);
    display.refreshControl(list2Control);
}

void cInstrumentEditor::showSynthPatchInitPopup()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");

        display.refreshControl(label[i]);
        display.setControlShow(label[i]);
    }

    display.setControlValue(label[6], 0);
    display.setControlValue(label[7], 0);
    display.setControlText(label[7], "Yes");
    display.setControlText(label[6], "Cancel");
    display.setControlColors(label[6], display.getTheme().highlightedButtonLabelsColors);
    display.setControlColors(label[7], display.getTheme().highlightedButtonLabelsColors);
    display.setRemoveControlStyle(label[6], controlStyleShowBitmap);
    display.setAddControlStyle(label[6], controlStyleBackground);
    display.setAddControlStyle(label[7], controlStyleBackground);

    display.refreshControl(label[6]);
    display.refreshControl(label[7]);

    display.setControlHide(frameControl);

    mtPopups.showInfoPopup("Are you sure you want to load Init Patch?", nullptr);

    display.setControlValue(bgLabel, 255);
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    display.synchronizeRefresh();
}

#endif
