// Table page of the instrument editor (Table lite, core/source/tables.h): page 4 of 4 of the instrument editor (Parameters 1/4, Automation
// 2/4, Modulators 3/4, Table 4/4, the same pages for a sample instrument and a synth part, the Modulators page is ModsPage.cpp). The header holds the instrument's table (the binding, 0 none) and
// that table's Tic, Len and Loop/Once. The grid holds its 16 rows: N (transpose), V (volume %) and 3 FX, each a name cell and a value cell
// (columns 0..7). Hop, a table's own FX, jumps to a row: its value is count * 16 + row (count 0 = for ever).
//   F1-F4    the header field to the encoder (Table, Tic, Len, Mode)
//   F5 Copy  the selected rows (grid) or the whole table (header)
//   F6 Paste the copied rows at the cursor row, or the copied table over this one
//   F7 Clear the selected rows (grid) or the whole table (header)
//   arrows   move the cursor (Down from the header enters the grid, Up from row 1 goes back), Shift+Up/Down selects rows
//   encoder  the value under the cursor (on a hex XY value Y, Shift + encoder X, Mini: the +10 and -10 keys), Delete empties the cell or resets the field
//   Fx, Vol, F8 held  the FX picker (every FX at once: encoder, arrows or a pad, the release sets it, Delete none)
//   pads     play the instrument (a live note starts its table, mtSequencer.cpp tableLiveNoteOn)
// The page writes the pool (SDRAM) directly, a byte at a time for a cell (the runner reads it in the audio interrupt), and marks the
// project changed: project.mtff gets the tables on the next save. The page state and the copy buffer are in SDRAM, no internal RAM.
#include "instrumentEditor/instrumentEditor.h"
#if GUI_TABLES

#include "core/interface.h"
#include "core/interfacePopups.h"
#include "fileManager.h"
#include "mtPadBoard.h"
#include "mtPadsBacklight.h"
#include "tableGridControl.h"
#include "tables.h"

#include <cr_section_macros.h>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include "noinit_check.h"

static cInstrumentEditor* IE = &instrumentEditor;

namespace
{
constexpr uint32_t kMagic = 0x54424C31; // "TBL1": the SDRAM block below is set up (it is not cleared at boot)
enum Place : uint8_t
{
    kTable,
    kTic,
    kLen,
    kMode,
    kGrid,
};
struct PageState
{
    uint32_t magic;
    table_grid_data_t grid;
    uint8_t place, row, col, anchor;
    uint8_t pick;         // 1: the FX picker is open (an FX key is held)
    uint8_t pickPos;      // its entry
    uint8_t clipRows;     // rows in clip (0 = empty)
    uint8_t clipWhole;    // 1: clipTable holds a whole table
    tables::Row clip[tables::kRows];
    tables::Fx clipMore[tables::kRows][tables::kExtraFx];
    tables::Table clipTable;
    char value[8][12];    // the label values (the labels keep the pointer)
};
NOINIT_PLAIN(PageState);
__NOINIT(EXTERNAL_RAM) PageState gTbl;

PageState& st()
{
    if (gTbl.magic != kMagic)
    {
        memset(&gTbl, 0, sizeof(gTbl));
        gTbl.magic = kMagic;
        gTbl.place = kTable;
    }
    return gTbl;
}

int instr()
{
    const int i = mtProject.values.lastUsedInstrument;
    return i >= 0 && i < tables::kInstruments ? i : 0;
}

uint8_t boundTable()
{
    const uint8_t t = tables::pool().bind[instr()];
    return t <= tables::kTables ? t : 0;
}

tables::Table* curTable()
{
    const uint8_t t = boundTable();
    return t ? &tables::pool().table[t - 1] : nullptr;
}

void changed()
{
    newFileManager.setProjectStructChanged();
}

// The FX a row may take, in the order of the FX picker: position 0 = none, then four columns filled down (kTablePickRows each): level, pitch,
// Arp and Kil | filter, sends, envelopes, Del and Ret | LFOs, sample, Hop and Rnd | CC, TBL, Chance FX, Rnl and EQ bank | the send effect FX
// XDT XDF XRS XRD XRZ VMX VDE VRE (gapfill-tblpick, a 5th column after one blank slot, 51 of 55). Right and Left in the picker keep the row, so the order
// puts the common FX at the top. It holds the FX of tables::rowFxAllowed plus the ones the runner plays (tables::isRunnerFx, Hop) exactly
// (tables_sim checks both ways).
using FxT = Sequencer::strFxConsts;
constexpr uint8_t kGap = 0xFE;   // a blank slot of the grid (no FX id): it ends column 4 so that the send effect FX start column 5, never picked
constexpr uint8_t kPickFx[] = {
    0, FxT::FX_TYPE_VOLUME, FxT::FX_TYPE_PANNING, FxT::FX_TYPE_RANDOM_VOLUME, FxT::FX_TYPE_MICROTUNING, FxT::FX_TYPE_TUNE, FxT::FX_TYPE_GLIDE,
    FxT::FX_TYPE_SLIDE_UP, FxT::FX_TYPE_SLIDE_DOWN, tables::kFxArp, tables::kFxKil,
    FxT::FX_TYPE_DELAY_SEND, FxT::FX_TYPE_REVERB_SEND, FxT::FX_TYPE_FILTER_LOWPASS, FxT::FX_TYPE_FILTER_HIGHPASS, FxT::FX_TYPE_FILTER_BANDPASS,
    FxT::FX_TYPE_OVERDRIVE, FxT::FX_TYPE_BIT_DEPTH, FxT::FX_TYPE_AMP_ENV, FxT::FX_TYPE_FILTER_ENV, tables::kFxDel, tables::kFxRet,
    FxT::FX_TYPE_VOLUME_LFO, FxT::FX_TYPE_PANNING_LFO, FxT::FX_TYPE_FILTER_LFO, FxT::FX_TYPE_POSITION_LFO, FxT::FX_TYPE_FINETUNE_LFO,
    FxT::FX_TYPE_POSITION, FxT::FX_TYPE_SAMPLE_SLICE, FxT::FX_TYPE_REVERSE_PLAYBACK, FxT::FX_TYPE_GRANULAR_LENGTH, tables::kFxHop, tables::kFxRnd,
    FxT::FX_TYPE_SEND_CC_A, FxT::FX_TYPE_SEND_CC_B, FxT::FX_TYPE_SEND_CC_C, FxT::FX_TYPE_SEND_CC_D, FxT::FX_TYPE_SEND_CC_E, FxT::FX_TYPE_SEND_CC_F,
    FxT::FX_TYPE_TABLE, FxT::FX_TYPE_COND, tables::kFxRnl, FxT::FX_TYPE_EQ,
    kGap, FxT::FX_TYPE_XDT, FxT::FX_TYPE_XDF, FxT::FX_TYPE_XRS, FxT::FX_TYPE_XRD, FxT::FX_TYPE_XRZ, FxT::FX_TYPE_VMX, FxT::FX_TYPE_VDE, FxT::FX_TYPE_VRE,
};
constexpr int kPickCount = sizeof(kPickFx);
static_assert(kPickCount <= kTablePickMax, "table_grid_data_t pickName");
// FX id -> position in that list (0 none), and back
int fxToPos(uint8_t type)
{
    for (int i = 1; i < kPickCount; i++)
        if (kPickFx[i] == type) return i;
    return 0;
}
uint8_t posToFx(int pos)
{
    return pos > 0 && pos < kPickCount && kPickFx[pos] != kGap ? kPickFx[pos] : 0;
}
// A synth part ignores the Volume and Tune FX of a row, so its picker does not offer them. A row that already holds one keeps it: the
// entry stays on the held position (from) and shows there, it is only never moved onto
bool pickHidden(uint8_t fx)
{
    return (fx == FxT::FX_TYPE_VOLUME || fx == FxT::FX_TYPE_TUNE) && isSynthInstrument(instr());
}
// a position moved to from another one: the blank slots and the hidden FX are stepped over in the direction of the move
int skipGap(int pos, int from)
{
    const int dir = pos > from ? 1 : -1;
    while (pos > 0 && pos < kPickCount && (kPickFx[pos] == kGap || (pos != from && pickHidden(kPickFx[pos])))) pos += dir;
    return pos < 0 ? 0 : pos >= kPickCount ? kPickCount - 1 : pos;
}

// the letter, the name and the range of an FX of a row. The table's own FX (id from tables::kFxPrivate) have no entry in the FX lists
struct PrivFx
{
    uint8_t id;
    char letter;
    const char* name;
    const char* title;
    uint8_t max;
};
constexpr PrivFx kPriv[] = {
    {tables::kFxHop, 'o', "Hop", "Hop to a row", 255},
    {tables::kFxKil, 'k', "Kil", "Note off, 1 = cut", 1},
    {tables::kFxDel, 'q', "Del", "Delay the row, uSteps", 255},
    {tables::kFxRet, 'R', "Ret", "Retrigger, XY: ramp, uSteps", 255},
    {tables::kFxArp, 'A', "Arp", "Arpeggio, XY: +X +Y st", 255},
    {tables::kFxRnd, 'x', "Rnd", "Random, the column's FX", 255},
    {tables::kFxRnl, 'X', "Rnl", "Random, the FX to the left", 255},
};
const PrivFx* privFx(uint8_t type)
{
    for (const PrivFx& p : kPriv)
        if (p.id == type) return &p;
    return nullptr;
}
char fxLetter(uint8_t type)
{
    const PrivFx* p = privFx(type);
    return p ? p->letter : interfaceGlobals.ptrFxNames[interfaceGlobals.fxIdToName(type)][0];
}
const char* fxShort(uint8_t type)
{
    const PrivFx* p = privFx(type);
    return p ? p->name : interfaceGlobals.ptrAllFxNamesShort[1 + interfaceGlobals.fxIdToName(type)];
}
// the name in a grid cell (6 characters after the letter): the send effect FX by their M8 names, their list names (Delay time, Delay fdbk,
// Delay vol ...) are the same for 5 characters
const char* cellName(uint8_t type)
{
    static const char* const kSend[8] = { "XDT", "XDF", "XRS", "XRD", "XRZ", "VMX", "VDE", "VRE" };
    return type >= FxT::FX_TYPE_XDT && type <= FxT::FX_TYPE_VRE ? kSend[type - FxT::FX_TYPE_XDT] : fxShort(type);
}
int fxMin(uint8_t type)
{
    return privFx(type) ? 0 : sequencer.getFxMin(type);
}
int fxMax(uint8_t type)
{
    const PrivFx* p = privFx(type);
    return p ? p->max : sequencer.getFxMax(type);
}
// the FX column of a grid column 2..7 (2 3 = FX 1, 4 5 = FX 2, 6 7 = FX 3)
int fxCol(int col)
{
    return col >= 2 ? (col - 2) / 2 : 0;
}

// the row a track plays of this table (the first such track), -1 none
int8_t playingRow(uint8_t t)
{
    for (int k = 0; t && k < 16; k++)
    {
        const tables::Run& r = tables::run(k);
        if (r.table == t && r.instr == instr())
            return int8_t(r.row);
    }
    return -1;
}

// the value of a row FX as the pattern editor shows it (display only, the row keeps the raw value): Tune and Microtune as offsets through
// Sequencer::getFxValueCorrection, Pan as L50..C..R50 (the pattern editor shows it as -50..+50)
void fxValueText(char* out, size_t len, uint8_t type, uint8_t val)
{
    switch (type)
    {
        case FxT::FX_TYPE_PANNING:
        {
            const int off = sequencer.getFxValueCorrection(type, val);
            if (off < 0) snprintf(out, len, "L%d", -off);
            else if (off > 0) snprintf(out, len, "R%d", off);
            else snprintf(out, len, "C");
            break;
        }
        case FxT::FX_TYPE_TUNE:
        case FxT::FX_TYPE_MICROTUNING: snprintf(out, len, "%+d", sequencer.getFxValueCorrection(type, val)); break;
        default: snprintf(out, len, "%d", val); break;
    }
}

// Hop and the hex XY FX (Ret, Arp, Rnd, Rnl) hold two digits in one byte: the encoder moves Y, Shift + encoder the X digit (16 at a time)
bool isXy(uint8_t type)
{
    return type == tables::kFxHop || type > tables::kFxDel;
}

// The row time at the current BPM: tic uSteps of 1/192 of a beat (tic x 60 / (BPM x 192) s). "" for a mode name (Trig, Oct, Vel, Note, Free)
void rowTimeText(char* out, size_t len)
{
    const tables::Table* tb = curTable();
    const uint8_t tic = tb ? tb->tic : tables::kTicDefault;
    const float bpm = sequencer.getCurrentTempo();
    out[0] = 0;
    if (tables::ticName(tic) || bpm < 1.0f) return;
    const float ms = tic * 312.5f / bpm;   // tic x 60000 / (BPM x 192)
    if (ms < 10.0f) snprintf(out, len, "%.1fms", double(ms));
    else if (ms < 1000.0f) snprintf(out, len, "%dms", int(ms + 0.5f));
    else snprintf(out, len, "%.2fs", double(ms / 1000.0f));
}

void format()
{
    PageState& s = st();
    table_grid_data_t& g = s.grid;
    const uint8_t t = boundTable();
    const tables::Table* tb = curTable();
    if (t) snprintf(g.head[0], sizeof(g.head[0]), "Table %d", t);
    else snprintf(g.head[0], sizeof(g.head[0]), "Table Off");
    const uint8_t tic = tb ? tb->tic : tables::kTicDefault;
    if (tables::ticName(tic)) snprintf(g.head[1], sizeof(g.head[1]), "Tic %s", tables::ticName(tic));
    else snprintf(g.head[1], sizeof(g.head[1]), "Tic %d", tic);
    snprintf(g.head[2], sizeof(g.head[2]), "Len %d", tb ? tb->len : tables::kRows);
    snprintf(g.head[3], sizeof(g.head[3]), "%s", (tb ? tb->loop : 1) ? "Loop" : "Once");
    rowTimeText(g.rowTime, sizeof(g.rowTime));
    g.bound = t ? 1 : 0;
    g.rows = tb ? tb->len : tables::kRows;
    g.place = s.place;
    g.row = s.row;
    g.col = s.col;
    g.selA = s.anchor < s.row ? s.anchor : s.row;
    g.selB = s.anchor < s.row ? s.row : s.anchor;
    g.playing = playingRow(t);
    g.pickN = s.pick ? kPickCount : 0;
    g.pickSel = s.pickPos;
    if (s.pick)
    {
        for (int i = 0; i < kPickCount; i++)
        {
            const bool blank = kPickFx[i] == kGap || (i != s.pickPos && pickHidden(kPickFx[i]));
            g.pickName[i] = blank ? "" : fxShort(kPickFx[i]);
            g.pickLetter[i] = blank ? ' ' : fxLetter(kPickFx[i]);
        }
        if (const PrivFx* p = privFx(kPickFx[s.pickPos]))
            snprintf(g.pickLong, sizeof(g.pickLong), "%s", p->title);
        else if (kPickFx[s.pickPos] == FxT::FX_TYPE_VOLUME)   // V is a linear multiplier, the Volume FX a dB curve
            snprintf(g.pickLong, sizeof(g.pickLong), "Volume: 50 = 0 dB, 100 = +24 dB");
        else
            snprintf(g.pickLong, sizeof(g.pickLong), "%.31s", interfaceGlobals.ptrFxNames[interfaceGlobals.fxIdToName(kPickFx[s.pickPos])]);
        snprintf(g.pickHint, sizeof(g.pickHint), "Row %d FX%d", s.row + 1, fxCol(s.col) + 1);
    }
    for (int r = 0; r < tables::kRows; r++)
    {
        char(&c)[8][10] = g.cell[r];
        for (int k = 0; k < 8; k++) c[k][0] = 0;
        if (!tb) continue;
        const tables::Row* row = &tb->row[r];
        if (row->note != tables::kNoteEmpty) snprintf(c[0], sizeof(c[0]), "%+d", row->note);
        if (row->vol != tables::kVolEmpty) snprintf(c[1], sizeof(c[1]), "%d%%", row->vol);
        for (int f = 0; f < tables::kFxCols; f++)
        {
            const tables::Fx x = tables::fxAt(*tb, r, f);
            if (!x.type) continue;
            snprintf(c[2 + 2 * f], sizeof(c[0]), "%c %.6s", fxLetter(x.type), cellName(x.type));
            if (x.type == tables::kFxHop)   // the digits the encoder moves: count (Shift + encoder) and row (encoder)
                snprintf(c[3 + 2 * f], sizeof(c[0]), "x%d>%d", x.val >> 4, (x.val & 15) + 1);
            else if (x.type > tables::kFxDel)
                snprintf(c[3 + 2 * f], sizeof(c[0]), "%02X", x.val); // g8 RET ARP RND RNL: two hex digits X Y
            else
                fxValueText(c[3 + 2 * f], sizeof(c[0]), x.type, x.val);
        }
    }
}

void labels()
{
    PageState& s = st();
    static const char* const kNames[8] = { "Table", "Tic", "Len", "Mode", "Copy", "Paste", "Clear", "Fx list" };
    char(&v)[8][12] = s.value;
    const tables::Table* tb = curTable();
    const uint8_t t = boundTable();
    if (t) snprintf(v[0], sizeof(v[0]), "%d", t);
    else snprintf(v[0], sizeof(v[0]), "Off");
    const uint8_t tic = tb ? tb->tic : tables::kTicDefault;
    if (tables::ticName(tic)) snprintf(v[1], sizeof(v[1]), "%s", tables::ticName(tic));
    else snprintf(v[1], sizeof(v[1]), "%d", tic);
    snprintf(v[2], sizeof(v[2]), "%d", tb ? tb->len : tables::kRows);
    snprintf(v[3], sizeof(v[3]), "%s", (tb ? tb->loop : 1) ? "Loop" : "Once");
    if (s.place < kGrid) snprintf(v[4], sizeof(v[4]), "table");
    else snprintf(v[4], sizeof(v[4]), s.grid.selB > s.grid.selA ? "%d rows" : "%d row", s.grid.selB - s.grid.selA + 1);
    if (s.clipWhole) snprintf(v[5], sizeof(v[5]), "table");
    else if (s.clipRows) snprintf(v[5], sizeof(v[5]), s.clipRows > 1 ? "%d rows" : "%d row", s.clipRows);
    else v[5][0] = 0;
    snprintf(v[6], sizeof(v[6]), "%s", v[4]);
    snprintf(v[7], sizeof(v[7]), "%s", s.place == kGrid && boundTable() ? "hold Fx" : "");
    // a label is dimmed only when its key does nothing now: every F key without a table (but Table), Paste with an empty clip and Fx list
    // off the grid. The cursor is drawn by the grid, not by the labels (all eight in the inactive colours made the value line unreadable)
    const bool inGrid = s.place == kGrid && t;
    for (int i = 0; i < 8; i++)
    {
        const bool on = i == 0 || (t && (i == 7 ? inGrid : i == 5 ? (s.clipRows || s.clipWhole) : true));
        display.setControlText(IE->label[i], kNames[i]);
        display.setControlText2(IE->label[i], v[i]);
        display.setControlColors(IE->label[i], on ? display.getTheme().activeLabelsColors : display.getTheme().inactiveLabelsColors);
        display.refreshControl(IE->label[i]);
    }
}

void redraw()
{
    format();
    labels();
    display.setControlData(IE->tableGridControl, &st().grid);
    display.refreshControl(IE->tableGridControl);
}

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void changeField(int place, int delta)
{
    tables::Table* tb = curTable();
    switch (place)
    {
        case kTable: tables::pool().bind[instr()] = uint8_t(clampi(boundTable() + delta, 0, tables::kTables)); break;
        case kTic:
            if (tb) tb->tic = tables::ticStep(tb->tic, delta);   // Trig, 4..192, Oct, Vel, Note, Free
            break;
        case kLen:
            if (tb) tb->len = uint8_t(clampi(tb->len + delta, 1, tables::kRows));
            break;
        case kMode:
            if (tb && delta) tb->loop = delta > 0 ? 1 : 0;
            break;
        default: return;
    }
    changed();
}

// a new FX starts at its smallest value (Volume at the instrument's level is a value away), Pan and Microtune at the pattern editor's default
// (centre, 0 cents), Tune at 0 semitones (24: the pattern editor's default for Tune is its minimum, -24)
void setFx(tables::Table& tb, int row, int col, uint8_t type)
{
    if (type == tables::fxAt(tb, row, col).type) return;
    const int start = type == FxT::FX_TYPE_TUNE ? 24
                      : type == FxT::FX_TYPE_PANNING || type == FxT::FX_TYPE_MICROTUNING ? sequencer.getFxDefault(type) : fxMin(type);
    tables::fxSet(tb, row, col, type, type ? uint8_t(clampi(start, 0, 255)) : 0);
}

void changeCell(int delta)
{
    PageState& s = st();
    tables::Table* tb = curTable();
    if (!tb) return;
    tables::Row& r = tb->row[s.row & 15];
    if (s.col >= 2)
    {
        const int fc = fxCol(s.col);
        const tables::Fx x = tables::fxAt(*tb, s.row & 15, fc);
        if (!(s.col & 1))
            setFx(*tb, s.row & 15, fc, posToFx(skipGap(clampi(fxToPos(x.type) + delta, 0, kPickCount - 1), fxToPos(x.type))));
        else if (x.type)
            tables::fxSet(*tb, s.row & 15, fc, x.type, uint8_t(clampi(x.val + delta, fxMin(x.type), fxMax(x.type))));
        changed();
        return;
    }
    switch (s.col)
    {
        case 0: r.note = int8_t(clampi((r.note == tables::kNoteEmpty ? 0 : r.note) + delta, tables::kNoteMin, tables::kNoteMax)); break;
        case 1: r.vol = uint8_t(clampi((r.vol == tables::kVolEmpty ? 100 : r.vol) + delta, 0, tables::kVolMax)); break;
    }
    changed();
}

void clearCell()
{
    PageState& s = st();
    tables::Table* tb = curTable();
    if (!tb) return;
    tables::Row& r = tb->row[s.row & 15];
    switch (s.col)
    {
        case 0: r.note = tables::kNoteEmpty; break;
        case 1: r.vol = tables::kVolEmpty; break;
        default: tables::fxSet(*tb, s.row & 15, fxCol(s.col), 0, 0); break;
    }
    changed();
}

void resetField(int place)
{
    tables::Table* tb = curTable();
    switch (place)
    {
        case kTable: tables::pool().bind[instr()] = 0; break;
        case kTic: if (tb) tb->tic = tables::kTicDefault; break;
        case kLen: if (tb) tb->len = tables::kRows; break;
        case kMode: if (tb) tb->loop = 1; break;
        default: return;
    }
    changed();
}

void copy()
{
    PageState& s = st();
    const tables::Table* tb = curTable();
    if (!tb) return;
    if (s.place < kGrid)
    {
        s.clipTable = *tb;
        s.clipWhole = 1;
        s.clipRows = 0;
    }
    else
    {
        const int a = s.grid.selA, b = s.grid.selB;
        for (int i = a; i <= b; i++)
        {
            s.clip[i - a] = tb->row[i];
            memcpy(s.clipMore[i - a], tb->more[i], sizeof(tb->more[i]));
        }
        s.clipRows = uint8_t(b - a + 1);
        s.clipWhole = 0;
    }
}

void paste()
{
    PageState& s = st();
    tables::Table* tb = curTable();
    if (!tb) return;
    if (s.clipWhole)
        *tb = s.clipTable;
    else if (s.clipRows)
    {
        const int at = s.place < kGrid ? 0 : s.row;
        for (int i = 0; i < s.clipRows && at + i < tables::kRows; i++)
        {
            tb->row[at + i] = tables::rowSanitize(s.clip[i]);
            memcpy(tb->more[at + i], s.clipMore[i], sizeof(tb->more[0]));
        }
    }
    else
        return;
    changed();
}

void clear()
{
    PageState& s = st();
    tables::Table* tb = curTable();
    if (!tb) return;
    if (s.place < kGrid)
        tables::tableClear(*tb);
    else
        for (int i = s.grid.selA; i <= s.grid.selB; i++) tables::tableRowClear(*tb, i);
    changed();
}

bool shiftHeld()
{
    return mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift);
}

void moveRow(int delta)
{
    PageState& s = st();
    if (s.place < kGrid)
    {
        if (delta > 0 && boundTable())
        {
            s.place = kGrid;
            s.anchor = s.row;
        }
        return;
    }
    if (delta < 0 && s.row == 0 && !shiftHeld())
    {
        s.place = uint8_t(s.col < 4 ? int(s.col) : int(kTable));
        return;
    }
    s.row = uint8_t(clampi(s.row + delta, 0, tables::kRows - 1));
    if (!shiftHeld()) s.anchor = s.row;
}

// The FX picker (an FX key held: Fx, Vol or F8, as the pattern editor opens its FX list by a held key): every FX a row takes at once, the
// cursor starts on the row's FX. The encoder, the arrows (Up Down one, Left Right a column) and a pad (pad N = entry N, as in the pattern
// editor's list) move it, Delete picks none, the release sets the FX on the row. The page state keeps the picker, the grid control draws it
void pickLight()
{
    padsBacklight.clearGlobalPads(0, 1, 1);
    if (st().pickPos < 48)   // gapfill-tblpick: the 48 pads light entries 0..47, the last send FX (48..51) have no pad (arrows and encoder)
        padsBacklight.setBackLayer(1, mtConfig.values.padsLightBack, st().pickPos);
}

void pickOpen()
{
    PageState& s = st();
    tables::Table* tb = curTable();
    if (!tb || s.pick) return;
    if (s.place < kGrid)
    {
        s.place = kGrid;
        s.anchor = s.row;
    }
    s.col = s.col < 2 ? 2 : uint8_t(s.col & 6);   // the name cell of the FX column the cursor is on (FX 1 from N or V)
    s.pickPos = uint8_t(fxToPos(tables::fxAt(*tb, s.row & 15, fxCol(s.col)).type));
    s.pick = 1;
    pickLight();
}

void pickMove(int pos)
{
    st().pickPos = uint8_t(skipGap(clampi(pos, 0, kPickCount - 1), st().pickPos));
    pickLight();
}

void pickClose()
{
    PageState& s = st();
    if (!s.pick) return;
    s.pick = 0;
    IE->lightUpPadBoard();
    tables::Table* tb = curTable();
    if (tb)
    {
        setFx(*tb, s.row & 15, fxCol(s.col), posToFx(s.pickPos));
        changed();
    }
}

void functPickKey(uint8_t state)
{
    if (state == buttonPress) pickOpen();
    else if (state == buttonRelease) pickClose();
    else return;
    redraw();
}

// ---- input
void functButtons(uint8_t button)
{
    PageState& s = st();
    if (s.pick) return;
    switch (button)
    {
        case 0:
        case 1:
        case 2:
        case 3: s.place = button; break;
        case 4: copy(); break;
        case 5: paste(); break;
        case 6: clear(); break;
        default: return;
    }
    redraw();
}

void functEncoder(int16_t value)
{
    PageState& s = st();
    if (!s.pick && s.place == kGrid && (s.col & 1) && s.col >= 3 && value)
    {   // a hex XY value: Shift + encoder (Mini: the +10 and -10 keys) moves the X digit, 16 at a time, the encoder alone Y
        const tables::Table* tb = curTable();
        if (tb && isXy(tables::fxAt(*tb, s.row & 15, fxCol(s.col)).type))
        {
#ifdef TRACKER_MINI
            if (value == 10 || value == -10) value = int16_t(value * 8 / 5);
#else
            if (shiftHeld()) value = value > 0 ? 16 : -16;
#endif
        }
    }
    if (s.pick)
    {
        pickMove(s.pickPos + value);
        redraw();
        return;
    }
    if (s.place < kGrid) changeField(s.place, value);
    else changeCell(value);
    redraw();
}

void functUp()
{
    if (st().pick) pickMove(st().pickPos - 1);
    else moveRow(-1);
    redraw();
}

void functDown()
{
    if (st().pick) pickMove(st().pickPos + 1);
    else moveRow(1);
    redraw();
}

void functLeft()
{
    PageState& s = st();
    if (s.pick) pickMove(s.pickPos - kTablePickRows);
    else if (s.place < kGrid)
    {
        if (s.place > 0) s.place--;
    }
    else if (s.col > 0)
        s.col--;
    redraw();
}

void functRight()
{
    PageState& s = st();
    if (s.pick) pickMove(s.pickPos + kTablePickRows);
    else if (s.place < kGrid)
    {
        if (s.place < kMode) s.place++;
    }
    else if (s.col < 7)
        s.col++;
    redraw();
}

void functDelete()
{
    PageState& s = st();
    if (s.pick) pickMove(0);
    else if (s.place < kGrid) resetField(s.place);
    else clearCell();
    redraw();
}

void functPads(uint8_t pad, uint8_t state, int16_t)
{
    if (st().pick)
    {
        if (state == buttonPress && pad < kPickCount)
        {
            pickMove(pad);
            redraw();
        }
        return;
    }
    if (isSynthInstrument(mtProject.values.lastUsedInstrument))
    {
        IE->playSynthNoteByPad(pad, state);
        return;
    }
    instrEditPadPlay(pad, state, 0);   // ModsPage.cpp
}

} // namespace

void cInstrumentEditor::setTablePageFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    for (uint8_t i = interfaceButton0; i <= interfaceButton6; i++) ip->setButtonObj(i, buttonPress, functButtons);
    ip->setPotObj(interfacePot0, functEncoder);
    ip->setButtonObj(interfaceButton7, functPickKey);
    ip->setButtonObj(interfaceButtonFx1, functPickKey);
    ip->setButtonObj(interfaceButtonFx2, functPickKey);
    ip->setButtonObj(interfaceButtonLeft, buttonPress, functLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functDown);
    ip->setButtonObj(interfaceButtonDelete, buttonPress, functDelete);
    ip->setPadsGlobal(functPads);
    ip->clearButton(interfaceButtonInsert);
}

// The live playhead (called from update() while the page is shown): the mark follows the runner. Every 40 ms the playing row is read
// (a few SDRAM bytes), the control is redrawn only when the row changed or the runner ended, never otherwise
void cInstrumentEditor::tablePageTick(uint32_t nowMs)
{
    static uint32_t last;
    if (nowMs - last < 40) return;
    last = nowMs;
    PageState& s = st();
    const int8_t p = playingRow(boundTable());
    char rt[sizeof(s.grid.rowTime)];   // the row time follows the tempo (a Tempo FX, the master tempo, MIDI clock)
    rowTimeText(rt, sizeof(rt));
    const bool timeChanged = strcmp(rt, s.grid.rowTime) != 0;
    if (p == s.grid.playing && !timeChanged) return;
    s.grid.playing = p;
    if (timeChanged) memcpy(s.grid.rowTime, rt, sizeof(rt));
    display.refreshControl(tableGridControl);
}

void cInstrumentEditor::showTablePage()
{
    PageState& s = st();
    s.pick = 0;
    s.place = kTable;    // the page always opens with the cursor on the Table field (the last visit's field is not kept)

    showTitleBar();
    hidePageControls();   // shared with the Modulators page (ModsPage.cpp)

    display.setControlValue(bgLabel, 255);
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    display.setControlShow(tableGridControl);
    redraw();
    display.synchronizeRefresh();
}

#endif
