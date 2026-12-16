// Tables (Table lite): the firmware side of core/source/tables_format.h. The pool and the per track runners live in external RAM
// (SDRAM), the runner itself is Sequencer::table* (mtSequencer.cpp). Only in builds with the plugin host (project.mtff stores the
// tables, core/FileManager/mtff_codec.h).
#pragma once

#include "tables_format.h"

namespace tables
{

// The project's tables and bindings: project.mtff reads into it, the sequencer plays from it
Pool& pool();
// One track's runner
struct Run
{
    uint8_t table;   // 1..16 while a table runs or holds (Once, last row), 0 none
    uint8_t row;     // the row that sounds
    uint8_t timer;   // uSteps since that row started
    uint8_t instr;   // the instrument of the note the table runs on
    uint8_t rel;     // a live note (pad, MIDI in) was released: the table ends when its voice has gone silent (stopped sequencer)
    int8_t semis;    // what the voice has now: transpose, kNoteEmpty = forced apply on the next row (synth)
    uint8_t vol;     // ... volume in percent, kVolEmpty = forced apply
    uint8_t fx;      // bit n: the table put an FX on player slot n (to end on a stop)
    uint8_t chain;   // rows A: the TBL cell of this row, read when the row starts: 0 none, 1 stop, 2..17 chain to table 1..16 at the end of the row
    uint8_t delay;   // rows A: uSteps the play head still waits (Del)
    uint8_t pass;    // rows A: passes of the table (row 0 reached), 0xFF before the first, for the Chance FX pass conditions
    uint8_t hop[tables::kRows];   // the HOP counters of the rows (tables_format.h hopTarget), 0 at a start
    uint8_t key;     // g2: the note (0..127) the table started on, a map mode picks its row by it (a chain into a map table too)
    uint8_t velo;    // g2: ... and its velocity (0..127)
    uint16_t freeUs; // g2 TIC FF: microseconds since the row started
    uint8_t ret;     // g8: RET XY that retriggers the voice, 0 none
    uint8_t retCnt;  // g8: uSteps to the next retrigger
    uint8_t retVel;  // g8: velocity of the next retrigger (the ramp)
    uint8_t arp;     // g8: ARP XY on the voice, 0 none
    uint8_t arpCnt;  // g8: uSteps to the next ARP note
    uint8_t arpPh;   // g8: ARP note 0 1 2 (root, +X, +Y)
    int8_t base;     // g8: the row's transpose under the ARP offset
    uint8_t cols;    // g8: bits 0-1 the column of RET, bits 2-3 of ARP (3 none)
    tables::Fx cur[tables::kFxCols];   // g8: the FX each column has on the voice now (RND, and back onto a sample voice after a RET)
};
Run& run(int track);
// Bit t: track t has a table that advances. Read on every uStep of every track, so it sits in internal RAM (2 B)
extern uint16_t g_runMask;
// Pool and runners empty: boot (the SDRAM is not cleared) and a project without tables
void init();
// Sample tracks: the Tune FX of the table's transpose and the table's FX go to the player slots of ranks 3 and 4 (FX3 and FX4, shared with
// the 4 FX project switch: the last one written wins). Synth parts: the FX slot of rank 4
constexpr uint8_t kTuneSlot = 2;
constexpr uint8_t kFxSlot = 3;
// The slot of FX column 0..2 of a row (m8g-tables). Column 0 keeps the slot it always had. A sample voice puts column 1 and 2 on the slots of
// the step's FX2 and FX1 (rank 3 holds the Tune of N), a synth part on ranks 3 and 2 (it has no Tune slot). The table's FX replace the step's
// on the slot from the first row on: the last one written wins, as for the 4 FX project switch
inline uint8_t fxSlotOf(bool synth, int col)
{
    static constexpr uint8_t kSample[kFxCols] = {3, 1, 0};
    static constexpr uint8_t kSynth[kFxCols] = {3, 2, 1};
    return synth ? kSynth[col] : kSample[col];
}
// The FX a table row may hold: the ones the sample player or the synth part act on mid-note. Sequencer FX (Tempo, Roll, Arp, Chance,
// Break, MIDI Chord, Strum, Patch, Morph, Tape, Snap, TBL ...) are ignored in a row
bool rowFxAllowed(uint8_t type);

#ifdef TABLE_DWT
// Measurement only (build with CUSTOM_DEFINES "... -DTABLE_DWT", off in every release image): DWT->CYCCNT cycles (180 MHz, 5.56 ns) at entry and
// exit of tableAdvance, tableApply and tableLiveNoteOn. One block in SDRAM (tables::g_dwt), read with the console peek. Per function: the
// call count, the cycle sum, the longest call and the longest sum of one audio block. Writing 0 to the magic zeroes it at the next block
struct DwtStamp
{
    uint32_t count, sum, max, blockSum, blockMax;
};
struct DwtBlock
{
    uint32_t magic;       // 0x54445754 "TDWT" when the block is valid
    uint32_t blocks;      // audio blocks seen since the reset
    DwtStamp advance, apply, live;
};
extern DwtBlock g_dwt;
#endif

} // namespace tables
