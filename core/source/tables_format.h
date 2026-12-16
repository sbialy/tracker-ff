// Tables (Table lite, M8 style): per instrument sub-step sequences of transpose, volume and one FX. Data model and the text codec of a
// table row set. Plain C++ with no firmware dependency, so synth-open/tools/plug_mtff_test.cpp runs this very code on the Mac.
//
// 16 tables of 16 rows. A row is N (transpose in semitones, or empty = 0), V (linear percent of the voice gain, or empty = 100)
// and one FX (an id of the step FX list and its value, 0 = none: the last FX of the table stays on). A table has one speed (tic: uSteps
// per row, 48 uSteps are one step, floor kTicMin), a length (rows played, 1..16) and Loop or Once. An instrument names one table
// (binding, 0 = none): every note of that instrument (sequenced, pads, MIDI in) starts it at row 0 on its track, each track keeps its own
// position. The TBL step FX (Sequencer FX_TYPE_TABLE) starts a table on its track with or without a note (0 stops it). An Off step does not
// stop a table: Loop plays on through the release, Once holds its last row. The next note, TBL 0 and Stop end it.
//
// Full tables (m8g-tables): a row holds up to 3 FX, the first as above (the Row) and two more (Table::more). HOP, a table private "FX" (kFxHop,
// not a step FX id), may sit in any of the 3 columns: when the row's time is up the runner goes to the row y of the value instead of the
// next one, x times (value = x * 16 + y, x 0 = for ever). A HOP to a row at or past the length is ignored. Each row has its own counter,
// so loops nest.
//
// Rows A (gapfill-g1): a row may also hold TBL (step FX 53: when the row's time is up the runner goes on in that table at row 0 without a
// gap, 0 stops, the own table number is ignored), Chance FX (step FX 48, every value of its domain: percent, 1/8..8/8 style pass conditions
// of the table's own pass count, the passes counted per table start) which gates every cell to its left in the row (N, V and the FX columns
// before it), Kil (kFxKil, the voice ends, the table runs on) and Del (kFxDel, the row lasts that many uSteps longer). A 2.1.0 reader plays
// none of them (rowFxAllowed is false, the cell stays in the file).
//
// Retrigger and randomise (gapfill-g8, the M8 6.5.2C RET, ARP, RND and RNL measured in ~/prj/m8sim/CHECKS-M1357.md M7): table private ids.
// RET XY (kFxRet) retriggers the note on the voice without restarting the table: Y 1..15 every Y uSteps (the floor kTicMin, the unit of the
// TIC, so RET Y against TIC T is the M8's ratio), X 1..7 lowers and 9..15 raises the velocity of each retrigger by 4 x the step (0 and 8 keep
// it), Y 0 is one retrigger X uSteps into the row. ARP XY (kFxArp) plays the root, +X and +Y semitones over the row's N, one note every
// kArpTick uSteps (one 24 PPQN tick, the M8's default speed), as a transpose of the sounding voice (no new note). Both stay on, as any FX of
// a column, until another FX lands in their column, the table restarts or stops. They need a table that advances on time (TIC 4..192 and FF):
// a TIC 00 or map table and the held last row of a Once table run neither. RND XY (kFxRnd) sends the FX its column has on the voice
// (the previously active one) again with a random value, RNL XY (kFxRnl) the FX of the column to its left: X randomises the high and Y the low
// hex digit of the value (0 none, 15 any), then the value is clamped to the range of its FX. RNL in the first column, and RND in a column
// with no FX on the voice, randomise N (+-X semitones) and V (+-7 Y percent) of the row instead. The draws come from the sequencer's own
// generator (seqrand), so a project seed repeats a take. A 2.1.0 reader plays none of them (not rowFxAllowed, the cell stays in the file).
//
// TIC modes (gapfill-g2): besides 4..192 uSteps the tic takes 0 = per trigger (each note of the same table and instrument goes on to the next
// row, never on time), 252 octave map, 253 velocity map, 254 note map (the note picks the row once and the table never advances: octave
// note / 12, velocity layers velocity x len / 128, note in the octave note % 12, a row past the length plays the last row) and 255 tempo free
// (one row every kFreeRowUs whatever the tempo). The M8 runs FF at 200 Hz, poly at 100 Hz: the 4 uStep CPU floor of a row at 120 BPM. A 2.1.0
// reader clamps 0 to 4 and 252..255 to 192 and plays the table on time.
//
// Storage: project.mtff (core/FileManager/mtff_codec.h), lines "tbl.N <tic> <loop> <len> <hex rows>", "tbl2.N <hex>" (the 2nd and 3rd FX of the
// rows, only for a table that has one) and "instr.N.table T", written only when a table differs from the empty default or an instrument
// names a table. A project without them plays exactly as before, a build without tbl2 keeps the line and plays the first FX only.
#pragma once

#include <stdint.h>
#include <string.h>

namespace tables
{

constexpr int kTables = 16;
constexpr int kRows = 16;
constexpr int kInstruments = 67;          // 48 sample + 16 MIDI + 3 synth (mtStructs.h kTotalInstrumentsCount with FEATURE_SYNTH)
constexpr int8_t kNoteEmpty = -128;       // N column: no transpose
constexpr int8_t kNoteMin = -24;          // the Tune range of a sample voice (MIN_INSTRUMENT_TUNE)
constexpr int8_t kNoteMax = 24;
constexpr uint8_t kVolEmpty = 0xFF;       // V column: the note's own volume
constexpr uint8_t kVolMax = 100;          // percent
constexpr uint8_t kTicMin = 4;            // uSteps per row: 1/12 step, the CPU floor (ref/m8-tables-feasibility.md section 3)
constexpr uint8_t kTicMax = 192;          // 4 steps
constexpr uint8_t kTicDefault = 12;       // a quarter step (a 64th note)
constexpr uint8_t kTicTrig = 0;           // g2 TIC 00: one row per note, no time base
constexpr uint8_t kTicOct = 252;          // g2 TIC FC: the octave of the note picks the row
constexpr uint8_t kTicVel = 253;          // g2 TIC FD: the velocity picks the row (layers over the length)
constexpr uint8_t kTicKey = 254;          // g2 TIC FE: the note in the octave picks the row (C row 0)
constexpr uint8_t kTicFree = 255;         // g2 TIC FF: tempo free, one row every kFreeRowUs
constexpr uint32_t kFreeRowUs = 10000;    // 100 Hz (the M8 FF is 200 Hz, documented divergence until a CPU check allows less)
constexpr int kRowBytes = 4;              // N, V, FX type, FX value: 8 hex digits in the file
constexpr int kExtraFx = 2;               // the 2nd and 3rd FX of a row (Table::more)
constexpr int kMoreBytes = 2 * kExtraFx;  // type and value of each: 8 hex digits per row in the tbl2 line
constexpr int kFxCols = 1 + kExtraFx;     // FX columns of a row
constexpr uint8_t kFxHop = 0xF0;          // the table's own HOP, no step FX id (the step FX ids stay below 0x80)
constexpr uint8_t kFxKil = 0xF1;          // g1 table rows A: note off of the track's voice (0 release, 1..255 cut), the table keeps running
constexpr uint8_t kFxDel = 0xF2;          // g1: delay the play head, the row lasts value uSteps longer
constexpr uint8_t kFxRet = 0xF3;          // g8: retrigger the note in the row, XY as above
constexpr uint8_t kFxArp = 0xF4;          // g8: 3 note arpeggio, root +X +Y semitones
constexpr uint8_t kFxRnd = 0xF5;          // g8: the column's FX on the voice again, random value
constexpr uint8_t kFxRnl = 0xF6;          // g8: the FX to the left random (first column: N and V)
constexpr uint8_t kArpTick = 8;           // g8: uSteps per ARP note (one 24 PPQN tick)
constexpr uint8_t kFxPrivate = kFxHop;    // ids from here are the table's own, no step FX range applies to their value
constexpr uint8_t kFxTbl = 53;            // the step FX ids a row also takes (Sequencer FX_TYPE_TABLE / FX_TYPE_COND, asserted in tables_run.inc):
constexpr uint8_t kFxCha = 48;            // TBL chains to a table at the end of the row, Chance FX gates the cells to its left (N, V, FX columns)

struct Row
{
    int8_t note;      // -24..24 or kNoteEmpty
    uint8_t vol;      // 0..100 or kVolEmpty
    uint8_t fxType;   // step FX id, 0 = none
    uint8_t fxVal;
};
static_assert(sizeof(Row) == kRowBytes, "a row is the 4 bytes of the file, in this order");

struct Fx
{
    uint8_t type;   // step FX id, kFxHop, 0 = none
    uint8_t val;
};
static_assert(sizeof(Fx) * kExtraFx == kMoreBytes, "the tbl2 bytes of a row");

struct Table
{
    Row row[kRows];
    uint8_t tic;    // uSteps per row, kTicMin..kTicMax, or a TIC mode (kTicTrig, kTicOct..kTicFree)
    uint8_t len;    // rows played, 1..kRows
    uint8_t loop;   // 1 Loop (back to row 0 after the last row), 0 Once (the last row holds)
    uint8_t spare;
    Fx more[kRows][kExtraFx];   // the 2nd and 3rd FX of each row
};

struct Pool
{
    Table table[kTables];
    uint8_t bind[kInstruments];   // per instrument index: 0 none, 1..16 the table
};

inline void rowClear(Row& r)
{
    r.note = kNoteEmpty;
    r.vol = kVolEmpty;
    r.fxType = 0;
    r.fxVal = 0;
}
inline bool rowEmpty(const Row& r)
{
    return r.note == kNoteEmpty && r.vol == kVolEmpty && r.fxType == 0 && r.fxVal == 0;
}
// FX column 0..2 of a row: the Row's own FX, then Table::more
inline Fx fxAt(const Table& t, int r, int col)
{
    return col == 0 ? Fx{t.row[r].fxType, t.row[r].fxVal} : t.more[r][col - 1];
}
inline void fxSet(Table& t, int r, int col, uint8_t type, uint8_t val)
{
    if (col == 0)
    {
        t.row[r].fxType = type;
        t.row[r].fxVal = val;
    }
    else
        t.more[r][col - 1] = Fx{type, val};
}
inline bool moreEmpty(const Table& t, int r)
{
    for (const Fx& f : t.more[r])
        if (f.type || f.val) return false;
    return true;
}
// a whole row empty: N, V and the 3 FX
inline bool tableRowEmpty(const Table& t, int r)
{
    return rowEmpty(t.row[r]) && moreEmpty(t, r);
}
inline void tableRowClear(Table& t, int r)
{
    rowClear(t.row[r]);
    memset(t.more[r], 0, sizeof(t.more[r]));
}
inline void tableClear(Table& t)
{
    memset(t.more, 0, sizeof(t.more));
    for (Row& r : t.row) rowClear(r);
    t.tic = kTicDefault;
    t.len = kRows;
    t.loop = 1;
    t.spare = 0;
}
// The table as a new project has it: written to no file
inline bool tableEmpty(const Table& t)
{
    if (t.tic != kTicDefault || t.len != kRows || t.loop != 1) return false;
    for (int i = 0; i < kRows; i++)
        if (!tableRowEmpty(t, i)) return false;
    return true;
}
inline void poolClear(Pool& p)
{
    for (Table& t : p.table) tableClear(t);
    memset(p.bind, 0, sizeof(p.bind));
}
inline bool poolAny(const Pool& p)
{
    for (const Table& t : p.table)
        if (!tableEmpty(t)) return true;
    for (uint8_t b : p.bind)
        if (b) return true;
    return false;
}
inline uint8_t clampTic(uint32_t v)
{
    if (v == kTicTrig || (v >= kTicOct && v <= kTicFree)) return uint8_t(v);
    return uint8_t(v < kTicMin ? kTicMin : v > kTicMax ? kTicMax : v);
}
// The map modes and per trigger: the row comes from the note, the runner has no time base (tableStart takes it off g_runMask)
inline bool ticNoTime(uint8_t tic)
{
    return tic == kTicTrig || (tic >= kTicOct && tic <= kTicKey);
}
// The row of a map mode table for a note (0..127) and a velocity (0..127), inside the length
inline int mapRow(uint8_t tic, int note, int velo, int len)
{
    const int r = tic == kTicOct ? note / 12 : tic == kTicVel ? velo * len / 128 : note % 12;
    return r < 0 ? 0 : r >= len ? len - 1 : r;
}
// The editor's order of the tic values: Trig, 4..192, Oct, Vel, Note, Free. One encoder step of d from t
inline uint8_t ticStep(uint8_t t, int d)
{
    constexpr int kTimed = kTicMax - kTicMin + 1;
    int i = t == kTicTrig ? 0 : t >= kTicOct ? 1 + kTimed + (t - kTicOct) : 1 + (clampTic(t) - kTicMin);
    i += d;
    i = i < 0 ? 0 : i > kTimed + 4 ? kTimed + 4 : i;
    return uint8_t(i == 0 ? kTicTrig : i <= kTimed ? kTicMin + i - 1 : kTicOct + (i - 1 - kTimed));
}
// The Tic field text: a mode name or the uSteps
inline const char* ticName(uint8_t t)
{
    switch (t)
    {
        case kTicTrig: return "Trig";
        case kTicOct: return "Oct";
        case kTicVel: return "Vel";
        case kTicKey: return "Note";
        case kTicFree: return "Free";
        default: return nullptr;
    }
}
// A row as read from anywhere (file, editor): every field into its range
inline Row rowSanitize(Row r)
{
    if (r.note != kNoteEmpty) r.note = int8_t(r.note < kNoteMin ? kNoteMin : r.note > kNoteMax ? kNoteMax : r.note);
    if (r.vol != kVolEmpty && r.vol > kVolMax) r.vol = kVolMax;
    return r;
}
// The FX values of every row, the first FX and the 2nd and 3rd (Table::more), clamped to the range of their type, as the Table page edits them:
// project.mtff stores the bytes as written, the runner hands a value to the step FX as it is (poly-neon-review-210 finding 16). lo(type) and
// hi(type) give the range (Sequencer::getFxMin / getFxMax), HOP keeps 0..255, a row with no FX is left as it is. The type is not
// touched: the runner only plays the ones a row may hold (rowFxAllowed). Returns the values changed
template <class Lo, class Hi> int fxSanitize(Table& t, Lo lo, Hi hi)
{
    int changed = 0;
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < kFxCols; c++)
        {
            const Fx f = fxAt(t, r, c);
            if (f.type == 0 || f.type >= kFxPrivate) continue;
            const int a = lo(f.type), b = hi(f.type);
            const int v = f.val < a ? a : f.val > b ? b : f.val;
            if (v == f.val || v < 0 || v > 255) continue;
            fxSet(t, r, c, f.type, uint8_t(v));
            changed++;
        }
    return changed;
}
// Rows that the tbl line needs: up to the last row whose N, V or first FX is not empty (the rest read back as empty)
inline int usedRows(const Table& t)
{
    int n = kRows;
    while (n > 0 && rowEmpty(t.row[n - 1])) n--;
    return n;
}
// Rows that the tbl2 line needs: up to the last row with a 2nd or 3rd FX, 0 = no line
inline int usedMoreRows(const Table& t)
{
    int n = kRows;
    while (n > 0 && moreEmpty(t, n - 1)) n--;
    return n;
}
// The row the runner goes to when row r of the table ends: -1 = the next one. HOP count x: counters[r] is 0 until the row has been left once
// (armed with x + 1), each hop takes one, at 1 the HOP is spent (reset to 0, the table falls through to the next row). x 0 hops for ever.
// A target at or past the length is no HOP. counters is the runner's (kRows bytes)
inline int hopTarget(const Table& t, int r, uint8_t* counters)
{
    for (int c = 0; c < kFxCols; c++)
    {
        const Fx f = fxAt(t, r, c);
        if (f.type != kFxHop) continue;
        const int to = f.val & 15, x = f.val >> 4;
        if (to >= t.len) return -1;
        if (x == 0) return to;
        if (counters[r] == 0) counters[r] = uint8_t(x + 1);
        if (counters[r] > 1)
        {
            counters[r]--;
            return to;
        }
        counters[r] = 0;
        return -1;
    }
    return -1;
}
// The row after row r as the runner takes it at the end of a row: HOP, else the next, at the end Loop goes to 0 and Once holds (TIC 00)
inline int nextRow(const Table& t, int r, uint8_t* counters)
{
    if (r >= t.len) return 0;
    const int h = hopTarget(t, r, counters);
    if (h >= 0) return h;
    return r + 1 < t.len ? r + 1 : t.loop ? 0 : r;
}
// The value of a TBL step FX: 0 stop, 1..16 the table
constexpr uint8_t kFxValueMax = kTables;
// An FX the runner itself plays (not the voice): TBL, Chance FX, Kil, Del, RET, ARP, RND, RNL. HOP has its own path (hopTarget)
inline bool isRunnerFx(uint8_t type)
{
    return type == kFxTbl || type == kFxCha || (type >= kFxKil && type <= kFxRnl);
}
// g8 RET XY: uSteps to the next retrigger, 0 = none (Y 0 single: X uSteps, once)
inline uint8_t retInterval(uint8_t xy)
{
    const uint8_t y = xy & 15;
    return y ? (y < kTicMin ? kTicMin : y) : uint8_t(xy >> 4);
}
// g8 RET XY: the velocity of the next retrigger after v (X 1..7 down, 9..15 up, 4 per step of X; Y 0 keeps v)
inline uint8_t retVelocity(uint8_t xy, uint8_t v)
{
    const int x = xy >> 4;
    if (!(xy & 15) || x == 0 || x == 8) return v;
    const int n = int(v) + (x < 8 ? -4 * x : 4 * (x - 8));
    return uint8_t(n < 0 ? 0 : n > 127 ? 127 : n);
}
// g8 ARP XY: the offset in semitones of arpeggio note 0, 1, 2 (root, +X, +Y)
inline int arpOffset(uint8_t xy, uint8_t phase)
{
    return phase == 0 ? 0 : phase == 1 ? (xy >> 4) : (xy & 15);
}
// g8 RND and RNL XY on an FX value: X random steps up the high hex digit, Y the low one (each wraps in 0..15). rng: seqrand::Rng or any
// object with below(n) = 0..n-1
template <class R> uint8_t rndValue(uint8_t v, uint8_t xy, R& rng)
{
    const uint32_t x = xy >> 4, y = xy & 15;
    const uint32_t hi = ((v >> 4) + (x ? rng.below(x + 1) : 0)) & 15, lo = ((v & 15) + (y ? rng.below(y + 1) : 0)) & 15;
    return uint8_t(hi << 4 | lo);
}
// g8 RNL in the first column (RND with no FX on its column): N +-X semitones (an empty N is 0), V +-7 Y percent, both in range
template <class R> void rndNoteVol(uint8_t xy, int8_t& semis, uint8_t& vol, R& rng)
{
    const int x = xy >> 4, y = 7 * (xy & 15);
    if (x)
    {
        const int n = semis + int(rng.below(uint32_t(2 * x + 1))) - x;
        semis = int8_t(n < kNoteMin ? kNoteMin : n > kNoteMax ? kNoteMax : n);
    }
    if (y)
    {
        const int n = vol + int(rng.below(uint32_t(2 * y + 1))) - y;
        vol = uint8_t(n < 0 ? 0 : n > kVolMax ? kVolMax : n);
    }
}

} // namespace tables
