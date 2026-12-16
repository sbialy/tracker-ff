// Modulators page of the instrument editor (G11, M8 style): the third page of a sample instrument (Parameters, Automation, Modulators,
// Table). Five columns of 160 px: the 4 free slots of instrMods.h (G10) and the note and velocity tracking amounts (round 1, instr.N.mods).
// A slot column lists Type, Dest, Amount and the type's parameters (Off: Type only), the Tracking column the 8 amounts.
//   F1-F5        the column (a second press on the same column steps its row down, wrapping)
//   Left Right   the column, Up Down the row of the column
//   encoder      the value of the row, Delete its default (Delete on Type turns the slot Off and clears it)
//   pads         play the instrument
// The page writes instrmods::store() (SDRAM) a byte at a time (the audio side reads it at note on and once per block) and marks the project
// changed: project.mtff gets the instr.N.mod.K and instr.N.mods lines on the next save. The page state is in SDRAM, no internal RAM, and the
// page creates no control: it lays the editor's lists and labels out in five columns and start() puts them back (leaveModsLayout).
#include "instrMods.h"
#include "instrumentEditor/instrumentEditor.h"

#include "core/interface.h"
#include "fileManager.h"
#include "mtPadBoard.h"
#include "mtPadsBacklight.h"

#include <cr_section_macros.h>
#include <cstdio>
#include <cstring>
#include <new>
#include "noinit_check.h"

static cInstrumentEditor* IE = &instrumentEditor;

namespace
{
using namespace instrmods;
constexpr int kCols = kFree + 1;      // Mod 1..4, Tracking
constexpr int kTrackCol = kFree;
constexpr int kColW = 800 / kCols;    // 160 px
constexpr int kRowsMax = kAmt;        // the Tracking column has the most rows (8)
constexpr int kTextLen = 20;
constexpr uint32_t kMagic = 0x4D4F4431;   // "MOD1": the SDRAM block below is set up (it is not cleared at boot)
struct PageState
{
    uint32_t magic;
    uint8_t col;
    uint8_t row[kCols];
    uint8_t layout;   // 1: the lists and labels are in the five column layout (leaveModsLayout puts them back)
    char text[kCols][kRowsMax][kTextLen];
    char* ptr[kCols][kRowsMax];
    char value[kCols][12];
    alignas(strList) unsigned char list[kCols][sizeof(strList)];   // the five lists' data (strList has member initialisers: built by st())
};
NOINIT_PLAIN(PageState);
__NOINIT(EXTERNAL_RAM) PageState gMods;

PageState& st()
{
    if (gMods.magic != kMagic)
    {
        memset(&gMods, 0, sizeof(gMods));
        for (int c = 0; c < kCols; c++) new (gMods.list[c]) strList();
        gMods.magic = kMagic;
    }
    return gMods;
}

const uint16_t kFrames[kCols][4] = {
    { kColW * 0 + 1, 31, kColW - 3, 391 }, { kColW * 1 + 1, 31, kColW - 3, 391 }, { kColW * 2 + 1, 31, kColW - 3, 391 },
    { kColW * 3 + 1, 31, kColW - 3, 391 }, { kColW * 4 + 1, 31, kColW - 3, 391 },
};

const char* const kTypeNames[kTCount] = { "Off", "AHD", "ADSR", "Drum", "LFO", "Track", "Trig" };
const char* const kDestNames[kDCount] = { "Off", "Volume", "Pan", "Cutoff", "Reso", "Pitch", "Position", "Loop St",
                                          "Length", "Delay", "Reverb", "Mod 1", "Mod 2", "Mod 3", "Mod 4" };
const char* const kShapeNames[kLfoShapes] = { "Tri", "Sine", "Ramp Up", "Ramp Dn", "Square", "S&H", "Exp Up", "Exp Dn", "Drunk" };
const char* const kTrigNames[4] = { "Free", "Retrig", "Hold", "Once" };
const char* const kTrackNames[kAmt] = { "Note Cut", "Note Pan", "Note Pos", "Note Fine", "Vel Cut", "Vel Pan", "Vel Pos", "Vel Fine" };

// the parameters of a type: count, names, the largest value and the value a new slot starts at
constexpr uint8_t kParamCount[kTCount] = { 0, 3, 4, 3, 3, 3, 4 };
const char* const kParamNames[kTCount][4] = {
    { "", "", "", "" },          { "Attack", "Hold", "Decay", "" },    { "Attack", "Decay", "Sustain", "Release" },
    { "Peak", "Body", "Decay", "" }, { "Shape", "Trig", "Rate", "" }, { "Source", "Low", "High", "" },
    { "Attack", "Hold", "Decay", "Track" },
};
constexpr uint8_t kParamDefault[kTCount][4] = {
    { 0, 0, 0, 0 }, { 0, 0, 64, 0 }, { 0, 64, 128, 64 }, { 8, 128, 64, 0 }, { 0, kLFree, 96, 0 }, { 0, 0, 255, 0 }, { 0, 0, 40, 0 },
};
uint8_t paramMax(uint8_t type, int i)
{
    if (type == kTLfo && i == 0) return kLfoShapes - 1;
    if (type == kTLfo && i == 1) return kLOnce;
    if (type == kTTrack && i == 0) return 1;
    if (type == kTTrig && i == 3) return kTrigTracks - 1;
    return 255;
}
enum ParamKind : uint8_t { kTime, kLevel, kShape, kTrig, kRate, kSource, kBipolar, kTrack };
ParamKind paramKind(uint8_t type, int i)
{
    switch (type)
    {
        case kTAdsr: return i == 2 ? kLevel : kTime;
        case kTDrum: return i == 1 ? kLevel : kTime;
        case kTLfo: return i == 0 ? kShape : (i == 1 ? kTrig : kRate);
        case kTTrack: return i == 0 ? kSource : kBipolar;
        case kTTrig: return i == 3 ? kTrack : kTime;
        default: return kTime;
    }
}
void paramText(char* out, int n, uint8_t type, int i, uint8_t p)
{
    switch (paramKind(type, i))
    {
        case kTime:
        {
            const int ms = (p * p + 8) / 16;   // msOf(p) rounded
            if (ms < 1000) snprintf(out, n, "%dms", ms);
            else snprintf(out, n, "%d.%02ds", ms / 1000, (ms % 1000) / 10);
            break;
        }
        case kLevel: snprintf(out, n, "%d%%", (p * 100 + 127) / 255); break;
        case kShape: snprintf(out, n, "%s", kShapeNames[p % kLfoShapes]); break;
        case kTrig: snprintf(out, n, "%s", kTrigNames[p & 3]); break;
        case kRate:
        {
            const int c = int(lfoHz(p) * 100.0f + 0.5f);   // centi Hz
            if (c < 1000) snprintf(out, n, "%d.%02dHz", c / 100, c % 100);
            else snprintf(out, n, "%d.%dHz", c / 100, (c % 100) / 10);
            break;
        }
        case kSource: snprintf(out, n, "%s", p ? "Vel" : "Note"); break;
        case kBipolar: snprintf(out, n, "%+d%%", (int(p) - 128) * 100 / 127); break;
        case kTrack: snprintf(out, n, "Trk %d", p + 1); break;
    }
}

int instr()
{
    const int i = mtProject.values.lastUsedInstrument;
    return i >= 0 && i < kInstr ? i : 0;
}

Slot& slot(int k)
{
    return store().slot[instr()][k];
}

int rowCount(int col)
{
    if (col == kTrackCol) return kAmt;
    const Slot& x = slot(col);
    return slotOn(x) ? 3 + kParamCount[x.type] : 1;
}

void changed()
{
    newFileManager.setProjectStructChanged();
}

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// one column's texts: "<name> <value>" per row
void format(int col)
{
    PageState& s = st();
    char(&t)[kRowsMax][kTextLen] = s.text[col];
    if (col == kTrackCol)
    {
        const int8_t* a = store().amt[instr()];
        int on = 0;
        for (int r = 0; r < kAmt; r++)
        {
            snprintf(t[r], kTextLen, "%s %+d%%", kTrackNames[r], a[r]);
            on += a[r] != 0;
        }
        if (on) snprintf(s.value[col], sizeof(s.value[col]), "%d on", on);
        else snprintf(s.value[col], sizeof(s.value[col]), "Off");
        return;
    }
    const Slot& x = slot(col);
    const uint8_t type = slotOn(x) ? x.type : uint8_t(kTOff);
    snprintf(t[0], kTextLen, "Type %s", kTypeNames[type]);
    snprintf(s.value[col], sizeof(s.value[col]), "%s", kTypeNames[type]);
    if (type == kTOff) return;
    snprintf(t[1], kTextLen, "Dest %s", kDestNames[x.dest < kDCount ? x.dest : 0]);
    snprintf(t[2], kTextLen, "Amt %+d%%", x.amount);
    for (int i = 0; i < kParamCount[type]; i++)
    {
        char v[12];
        paramText(v, sizeof(v), type, i, x.p[i]);
        snprintf(t[3 + i], kTextLen, "%s %s", kParamNames[type][i], v);
    }
}

// the page's own list data: the editor's strList members stay as the other pages set them (the Filter type list is filled once at init)
strList* listData(int col)
{
    return std::launder(reinterpret_cast<strList*>(st().list[col]));
}
strList* editorListData(int col)
{
    switch (col)
    {
        case 0: return &IE->list1Data;
        case 1: return &IE->list2Data;
        case 2: return &IE->list3Data;
        case 3: return &IE->list4Data;
        default: return &IE->filterModeList;
    }
}
hControl listControl(int col)
{
    switch (col)
    {
        case 0: return IE->list1Control;
        case 1: return IE->list2Control;
        case 2: return IE->list3Control;
        case 3: return IE->list4Control;
        default: return IE->filterModeListControl;
    }
}

void redraw()
{
    PageState& s = st();
    if (s.col >= kCols) s.col = 0;
    for (int c = 0; c < kCols; c++)
    {
        format(c);
        const int n = rowCount(c);
        if (s.row[c] >= n) s.row[c] = uint8_t(n - 1);
        for (int r = 0; r < kRowsMax; r++) s.ptr[c][r] = s.text[c][r];
        strList& d = *listData(c);
        d.start = s.row[c];
        d.length = uint16_t(n);
        d.linesCount = kRowsMax;
        d.lineWidthMax = 0;
        d.lineTextLenMax = 0;
        d.data = s.ptr[c];
        const hControl h = listControl(c);
        display.setControlData(h, &d);
        display.setControlValue(h, s.row[c]);
        display.setControlColors(h, c == s.col ? display.getTheme().activeListColors : display.getTheme().inactiveListColors);
        display.refreshControl(h);

        display.setControlText2(IE->label[c], s.value[c]);
        display.setControlColors(IE->label[c], c == s.col ? display.getTheme().activeLabelsColors : display.getTheme().inactiveLabelsColors);
        display.refreshControl(IE->label[c]);
    }
    IE->selectedPlace[mtInstEditModeMods] = s.col;
    IE->activateLabelsBorder();
}

// ---- edits
void setType(Slot& x, uint8_t type)
{
    if (type == kTOff)
    {
        x = Slot{ 0, 0, 0, { 0, 0, 0, 0, 0 } };
        return;
    }
    if (type == x.type) return;
    const bool wasOff = !slotOn(x);
    x.type = type;
    for (int i = 0; i < 5; i++) x.p[i] = i < 4 ? kParamDefault[type][i] : 0;
    if (wasOff)
    {   // a new slot is heard at once: full amount (the duck of the Trig env is a negative amount on Volume)
        x.dest = type == kTTrig ? uint8_t(kDVol) : uint8_t(kDCut);
        x.amount = type == kTTrig ? -100 : 100;
    }
}

void change(int delta)
{
    PageState& s = st();
    const int c = s.col, r = s.row[c];
    if (c == kTrackCol)
    {
        int8_t& a = store().amt[instr()][r];
        a = int8_t(clampi(a + delta, -100, 100));
        changed();
        return;
    }
    Slot& x = slot(c);
    switch (r)
    {
        case 0: setType(x, uint8_t(clampi((slotOn(x) ? x.type : 0) + delta, 0, kTCount - 1))); break;
        case 1: x.dest = uint8_t(clampi(x.dest + delta, 0, kDCount - 1)); break;
        case 2: x.amount = int8_t(clampi(x.amount + delta, -100, 100)); break;
        default:
        {
            const int i = r - 3;
            x.p[i] = uint8_t(clampi(x.p[i] + delta, 0, paramMax(x.type, i)));
            break;
        }
    }
    changed();
}

void reset()
{
    PageState& s = st();
    const int c = s.col, r = s.row[c];
    if (c == kTrackCol)
        store().amt[instr()][r] = 0;
    else
    {
        Slot& x = slot(c);
        switch (r)
        {
            case 0: setType(x, kTOff); break;
            case 1: x.dest = kDOff; break;
            case 2: x.amount = 0; break;
            default: x.p[r - 3] = kParamDefault[x.type < kTCount ? x.type : 0][r - 3]; break;
        }
    }
    changed();
}

// ---- input
void functButtons(uint8_t button)
{
    PageState& s = st();
    if (button >= kCols) return;
    if (s.col == button)
        s.row[button] = uint8_t((s.row[button] + 1) % rowCount(button));
    s.col = button;
    redraw();
}

void functEncoder(int16_t value)
{
    change(value);
    redraw();
}

void functUp()
{
    PageState& s = st();
    if (s.row[s.col] > 0) s.row[s.col]--;
    redraw();
}

void functDown()
{
    PageState& s = st();
    if (s.row[s.col] + 1 < rowCount(s.col)) s.row[s.col]++;
    redraw();
}

void functLeft()
{
    PageState& s = st();
    if (s.col > 0) s.col--;
    redraw();
}

void functRight()
{
    PageState& s = st();
    if (s.col + 1 < kCols) s.col++;
    redraw();
}

void functDelete()
{
    reset();
    redraw();
}

} // namespace

// the pads play the sample instrument (this page and the Table page)
void instrEditPadPlay(uint8_t pad, uint8_t state, int16_t)
{
    const bool slice = mtProject.values.lastUsedInstrument < kSampleInstrumentsCount &&
                       mtProject.instrument[mtProject.values.lastUsedInstrument].playMode == playModeBeatSlice;
    const uint8_t note = mtPadBoard.getNoteFromPad(pad, slice);
    if (state == buttonPress)
    {
        padsBacklight.setFrontLayer(1, mtConfig.values.padsLightFront, pad);
        sequencer.handleNoteOn(Sequencer::GRID_OUTSIDE_PATTERN, note, -1, pad);
    }
    else if (state == buttonRelease)
    {
        padsBacklight.setFrontLayer(0, 0, pad);
        sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, note, 0, pad);
    }
}

void cInstrumentEditor::setModsPageFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++) ip->setButtonObj(i, buttonPress, functButtons);
    ip->setPotObj(interfacePot0, functEncoder);
    ip->setButtonObj(interfaceButtonLeft, buttonPress, functLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functDown);
    ip->setButtonObj(interfaceButtonDelete, buttonPress, functDelete);
    ip->setPadsGlobal(instrEditPadPlay);
    ip->clearButton(interfaceButtonInsert);
}

// The other pages place the lists and labels they use from the init geometry (gInstrEdit.cpp initDisplayControls): put back what this page moved
void cInstrumentEditor::leaveModsLayout()
{
    PageState& s = st();
    if (!s.layout) return;
    s.layout = 0;
    for (uint8_t i = 0; i < 8; i++) display.setControlPosition(label[i], (800 / 8) * i + (800 / 16), -1);
    // list1 spans places 0-1, list2..list4 sit on places 2..4, the Filter type list on place 4
    static const uint8_t kPlace[kCols] = { 0, 2, 3, 4, 4 };
    for (int c = 0; c < kCols; c++)
    {
        const hControl h = listControl(c);
        display.setControlPosition(h, (800 / 8) * kPlace[c] + 1, -1);
        display.setControlSize(h, (c == 0 ? 2 : 1) * (800 / 8) - 3, -1);
        display.setControlColors(h, display.getTheme().activeListColors);
        display.setControlData(h, editorListData(c));
    }
}

// The Table page and this page: every control of the other pages hidden, the 8 labels on their 8 places with the centred two line style
void cInstrumentEditor::hidePageControls()
{
    display.setControlHide(frameControl);
    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(filterModeListControl);
    display.setControlHide(blankSpaceCover[0]);
    display.setControlHide(blankSpaceCover[1]);
    display.setControlHide(list1Control);
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);
    display.setControlHide(noteLabel);
    display.setControlHide(nnaLabel);
    display.setControlHide(paramsListControl);
    display.setControlHide(modelListControl);
    display.setControlHide(imgGridControl);
#if GUI_HANDLE_SYNTH
    hideSynthView();
#endif
    for (int i = 0; i < 6; i++) display.setControlHide(ccNameListControl[i]);
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(barControl[i]);
        display.setControlValue(label[i], 1);
        display.setControlStyle2(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setRemoveControlStyle(label[i], controlStyleShowBitmap);
        display.setRemoveControlStyle(label[i], controlStyleSpecialFx2);
        display.setControlPosition(label[i], (800 / 8) * i + (800 / 16), -1);
        display.setControlShow(label[i]);
    }
}

void cInstrumentEditor::showModsPage()
{
    PageState& s = st();
    showTitleBar();
    hidePageControls();
#if GUI_TABLES
    display.setControlHide(tableGridControl);
#endif

    s.layout = 1;
    static const char* const kNames[kCols] = { "Mod 1", "Mod 2", "Mod 3", "Mod 4", "Tracking" };
    for (uint8_t i = kCols; i < 8; i++) display.setControlHide(label[i]);
    for (int c = 0; c < kCols; c++)
    {
        display.setControlPosition(label[c], kColW * c + kColW / 2, -1);
        display.setControlText(label[c], kNames[c]);
        const hControl h = listControl(c);
        display.setControlPosition(h, kColW * c + 1, -1);
        display.setControlSize(h, kColW - 3, -1);
        display.setControlShow(h);
    }

    frameData.placesCount = kCols;
    frameData.startPlace = 0;
    for (int c = 0; c < kCols; c++) frameData.places[c] = &kFrames[c][0];

    display.setControlValue(bgLabel, 0);   // no dividers: the bar's dividers sit on the 100 px grid, the columns are 160 px
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    redraw();
    display.synchronizeRefresh();
}
