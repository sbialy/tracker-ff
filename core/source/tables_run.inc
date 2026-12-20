// Tables (Table lite): the runner of each track, Sequencer::table* and namespace tables, included at the end of mtSequencer.cpp (the runner calls
// stay inlined into the audio tick, as they were when the code lived in that file). The hooks into the stock sequencer are in ff_hooks.h
// (ffHookSeqTable*). Without Table lite (ff_config.h FEATURE_TABLES) this file is empty.
#ifdef FEATURE_TABLES   // ff_config.h (via ff_hooks.h)
// ---- Tables (tables.h, tables_format.h): one runner per track, Table lite (ref/m8-tables-feasibility.md section 4)
namespace tables
{
static_assert(kFxTbl == Sequencer::strFxConsts::FX_TYPE_TABLE && kFxCha == Sequencer::strFxConsts::FX_TYPE_COND, "tables_format.h ids of the step FX a row takes");
NOINIT_PLAIN(Pool);
NOINIT_PLAIN(Run);
#ifdef TABLE_DWT
NOINIT_PLAIN(DwtBlock);
#endif
__NOINIT(EXTERNAL_RAM) static Pool s_pool;
__NOINIT(EXTERNAL_RAM) static Run s_run[kAllTracks];
uint16_t g_runMask;
__NOINIT(EXTERNAL_RAM) uint8_t s_idleTicks;
__NOINIT(EXTERNAL_RAM) float s_idleSec; // time kept for the idle advance without clock pulses
#ifdef TABLE_DWT
__NOINIT(EXTERNAL_RAM) DwtBlock g_dwt;
#endif

Pool& pool()
{
    return s_pool;
}
Run& run(int track)
{
    return s_run[track];
}
void init()
{
    poolClear(s_pool);
    memset(s_run, 0, sizeof(s_run));
    g_runMask = 0;
    s_idleTicks = 0;
    s_idleSec = 0.0f;
}
// gapfill-tblpick: a send effect step FX (send_fx.h). A row plays it on the master send effects, not on the voice of the track
static inline bool isSendFx(uint8_t type)
{
    return type >= sendfx::kFirst && type <= sendfx::kLast;
}
bool rowFxAllowed(uint8_t type)
{
    using F = Sequencer::strFxConsts;
    switch (type)
    {
        case F::FX_TYPE_OFF:
        case F::FX_TYPE_VOLUME:
        case F::FX_TYPE_RANDOM_VOLUME:
        case F::FX_TYPE_PANNING:
        case F::FX_TYPE_MICROTUNING:
        case F::FX_TYPE_GLIDE:
        case F::FX_TYPE_POSITION:
        case F::FX_TYPE_SAMPLE_SLICE:
        case F::FX_TYPE_REVERSE_PLAYBACK:
        case F::FX_TYPE_FILTER_LOWPASS:
        case F::FX_TYPE_FILTER_HIGHPASS:
        case F::FX_TYPE_FILTER_BANDPASS:
        case F::FX_TYPE_DELAY_SEND:
        case F::FX_TYPE_REVERB_SEND:
        case F::FX_TYPE_OVERDRIVE:
        case F::FX_TYPE_BIT_DEPTH:
        case F::FX_TYPE_TUNE:
        case F::FX_TYPE_SLIDE_UP:
        case F::FX_TYPE_SLIDE_DOWN:
        case F::FX_TYPE_VOLUME_LFO:
        case F::FX_TYPE_PANNING_LFO:
        case F::FX_TYPE_FILTER_LFO:
        case F::FX_TYPE_POSITION_LFO:
        case F::FX_TYPE_FINETUNE_LFO:
        case F::FX_TYPE_AMP_ENV:
        case F::FX_TYPE_FILTER_ENV:
        case F::FX_TYPE_GRANULAR_LENGTH:
        case F::FX_TYPE_SEND_CC_A:
        case F::FX_TYPE_SEND_CC_B:
        case F::FX_TYPE_SEND_CC_C:
        case F::FX_TYPE_SEND_CC_D:
        case F::FX_TYPE_SEND_CC_E:
        case F::FX_TYPE_SEND_CC_F:
        case F::FX_TYPE_EQ: return true;   // gapfill-g6: the row picks the EQ bank of the track (latched, a 2.1 reader plays nothing)
        default: return isSendFx(type);    // gapfill-tblpick: the send effect FX 64..71 (XDT XDF XRS XRD XRZ VMX VDE VRE), see tableApply
    }
}
// Two FX that act on one player parameter: the same id, the three filters together
static bool sameParam(uint8_t a, uint8_t b)
{
    using F = Sequencer::strFxConsts;
    const auto filter = [](uint8_t t) { return t == F::FX_TYPE_FILTER_LOWPASS || t == F::FX_TYPE_FILTER_HIGHPASS || t == F::FX_TYPE_FILTER_BANDPASS; };
    return a == b || (filter(a) && filter(b));
}
} // namespace tables

// TBL on a step without a note (play_microStep, FX_TYPE_TABLE): 0 stops the table of the track (the voice gets back what the table changed),
// 1..16 starts that table on the note that sounds (noteSounds: nothing when the track has none)
AUDIO_CORE_RAM_COLD void Sequencer::tableFxStep(uint8_t row, int fxIndex, uint8_t value, bool noteSounds, int instrument)
{
    killFxOnSlot(row, fxIndex);
    if (value == 0 || value > tables::kTables)
    {
        if (tables::run(row).table)
            tableStop(row, true);
    }
    else if (noteSounds)
    {
        const strPlayer::strPlayerTrack::strSendStep& sent = player.track[row].stepSent;
        tableStart(row, value, instrument, sent.note, sent.volume);
    }
}

// A step note went out on the track: its TBL FX (the last slot read, 0 = no table even when the instrument names one), else the
// instrument's table. The old runner ends first (the note-on already reset the sample voice, a synth part is reset here)
AUDIO_CORE_RAM_COLD void Sequencer::tableNoteOn(uint8_t track, const strPlayer::strPlayerTrack::strSendStep& step, int fxSlots)
{
    int t = -1;
    for (int k = fxSlots - 1; k >= 0; k--)
    {
        if (step.fx[k].type == fx.FX_TYPE_TABLE)
            t = step.fx[k].value;
    }
    if (t < 0)
        t = step.instrument < tables::kInstruments ? tables::s_pool.bind[step.instrument] : 0;
    if (t < 1 || t > tables::kTables || step.note < 0)
    {
        if (tables::s_run[track].table)
            tableStop(track, false);
        return;
    }
    tableStart(track, uint8_t(t), step.instrument, step.note, step.volume);
}

#ifdef TABLE_DWT
namespace
{
struct DwtScope
{
    tables::DwtStamp& st;
    uint32_t t0;
    explicit DwtScope(tables::DwtStamp& s) : st(s), t0(*reinterpret_cast<volatile uint32_t*>(0xE0001004)) {}
    ~DwtScope()
    {
        const uint32_t d = *reinterpret_cast<volatile uint32_t*>(0xE0001004) - t0;
        st.count++;
        st.sum += d;
        st.blockSum += d;
        if (d > st.max)
            st.max = d;
    }
};
void dwtBlockEnd(tables::DwtStamp& s)
{
    if (s.blockSum > s.blockMax)
        s.blockMax = s.blockSum;
    s.blockSum = 0;
}
} // namespace

// once per audio block (Sequencer::tick): the longest per block sum, and the first call zeroes the block
void Sequencer::tableDwtBlockEnd()
{
    if (tables::g_dwt.magic != 0x54445754)
    {
        memset(&tables::g_dwt, 0, sizeof(tables::g_dwt));
        tables::g_dwt.magic = 0x54445754;
    }
    tables::g_dwt.blocks++;
    dwtBlockEnd(tables::g_dwt.advance);
    dwtBlockEnd(tables::g_dwt.apply);
    dwtBlockEnd(tables::g_dwt.live);
}
#define TABLE_DWT_SCOPE(field) DwtScope dwtScope_(tables::g_dwt.field)
#else
#define TABLE_DWT_SCOPE(field)
#endif

// A live note (pads, MIDI in on a track, edit preview) went out on the track: the instrument's table from row 0 (user 2026-11-20). USB
// and DIN note-ons run here inside the audio callback (Tracker.cpp:247): one SDRAM byte (the binding) when the instrument has no table
AUDIO_CORE_RAM_COLD void Sequencer::tableLiveNoteOn(uint8_t track, int instrument, int note, int velo)
{
    TABLE_DWT_SCOPE(live);
    const uint8_t t = instrument >= 0 && instrument < tables::kInstruments ? tables::s_pool.bind[instrument] : 0;
    if (!(t >= 1 && t <= tables::kTables) && !tables::s_run[track].table)
        return; // no table to start or stop: the usual case costs this byte only
    // pads come from the main loop, which the audio callback (tableAdvance) preempts: the runner changes with interrupts masked. PRIMASK is
    // saved and restored, not enabled (USB and DIN MIDI notes arrive inside the callback), as NnaIrqLock does
#if defined(__arm__)
    uint32_t primask;
    __asm__ volatile("mrs %0, primask\n\tcpsid i" : "=r"(primask)::"memory");
#endif
    if (t >= 1 && t <= tables::kTables)
        tableStart(track, t, instrument, note, velo);
    else
        tableStop(track, false);
#if defined(__arm__)
    __asm__ volatile("msr primask, %0" ::"r"(primask) : "memory");
#endif
}

// The live note on the track went off (pad release, MIDI note off): its table runs on through the release and ends once the voice is
// silent (tableReleaseCheck, only while the sequencer is stopped: a playing sequencer ends it with its own steps, Stop or Off like before)
AUDIO_CORE_RAM_COLD void Sequencer::tableLiveNoteOff(uint8_t track)
{
    if (track < kAllTracks && tables::s_run[track].table)
        tables::s_run[track].rel = 1;
}

// A voice that is on (a releasing one too) keeps the table. Not a synth part or sample track: nothing to wait for
AUDIO_CORE_RAM_COLD bool Sequencer::tableVoiceSilent(uint8_t track)
{
    const tables::Run& r = tables::s_run[track];
    if (isSynthInstrument(r.instr))
    {
#if defined(FEATURE_SYNTH) && defined(FEATURE_SYNTH_OPEN)
        const int part = instrumentIdxToMidiChannel(r.instr) - 1;
        return !polysynth::open::partActive(part);
#elif defined(FEATURE_SYNTH) && defined(PLATFORM_IMX)
        // Tracker+ and Mini: a plugin engine reports its voices (PlugSynthVoice partActive), so the table runs through the release tail as on
        // the original. A stock engine has no voice state in the closed lib: its table ends at the note release
        const int part = instrumentIdxToMidiChannel(r.instr) - 1;
        return !TrackerImpl::getInstance()->getSynth().plugPartActive(part);
#else
        return true;
#endif
    }
    if (isSampleInstrument(r.instr) && isSampleTrack(track))
        return instrumentPlayer[track].getWaveStartAddressIfPlaying(0) == nullptr;
    return true;
}

AUDIO_CORE_RAM_COLD void Sequencer::tableReleaseCheck()
{
    for (uint8_t t = 0; t < kAllTracks; t++)
    {
        if ((tables::g_runMask & (1u << t)) && tables::s_run[t].rel && tableVoiceSilent(t))
            tableStop(t, true);
    }
}

// The sequencer is stopped (internal clock still ticks): a table a live note started advances on its own uStep count, 12 ticks each
AUDIO_CORE_RAM_COLD void Sequencer::tableIdleTick()
{
    if (++tables::s_idleTicks < 12)
        return;
    tables::s_idleTicks = 0;
    tableReleaseCheck();
    for (uint8_t t = 0; t < kAllTracks; t++)
    {
        if (tables::g_runMask & (1u << t))
            tableAdvance(t);
    }
}

// The same advance for an external clock that has gone quiet: one table step per uStep (60 / (tempo x 192) s) of the last known tempo
AUDIO_CORE_RAM_COLD void Sequencer::tableIdleFallback(float intervalSeconds)
{
    const float tempo = lastKnownExternalTempo > 1.0f ? lastKnownExternalTempo : DEFAULT_TEMPO;
    const float uStepSec = 60.0f / (tempo * float(kStepsPerBeat * kuStepsInStep));
    tables::s_idleSec += intervalSeconds;
    tableReleaseCheck();
    for (int guard = 0; tables::s_idleSec >= uStepSec && guard < 16; guard++)
    {
        tables::s_idleSec -= uStepSec;
        for (uint8_t t = 0; t < kAllTracks; t++)
        {
            if (tables::g_runMask & (1u << t))
                tableAdvance(t);
        }
    }
    if (tables::s_idleSec >= uStepSec)
        tables::s_idleSec = 0.0f;
}

// An Arp, Roll or Stutter note: the running table (or the instrument's) from row 0, as a new note of a table instrument
AUDIO_CORE_RAM_COLD void Sequencer::tableRetrigger(uint8_t track, const strPlayer::strPlayerTrack::strSendStep& step)
{
    const uint8_t t = tables::s_run[track].table ? tables::s_run[track].table
                                                  : (step.instrument < tables::kInstruments ? tables::s_pool.bind[step.instrument] : 0);
    if (t >= 1 && t <= tables::kTables && step.note >= 0)
        tableStart(track, t, step.instrument, step.note, step.volume);
}

// note and velo: the note that starts the table (a step's volume -1 is full velocity). TIC 00 (per trigger): a note of the same table and
// instrument goes on to the next row (HOP, Loop and Once as at the end of a timed row). The map modes pick the row by the note. Both leave
// g_runMask clear: they never advance on time
#if defined(FEATURE_SYNTH) && (defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX))
// The slots a table put an FX on, on a synth part: a note on does not clear them (a sample voice's note on does), so the runner lets go of
// them when it restarts or ends (tableStart, tableStop), whatever the restore flag. Cold and out of line for the ITC of Tracker+ and Mini
__attribute__((noinline)) AUDIO_CORE_RAM_COLD static void tableReleaseSynthSlots(uint8_t fxMask, int part)
{
    for (uint8_t n = 0; n < Sequencer::kSeqFxSlots; n++)
        if (fxMask & (1u << n))
            engine.seqSynthFx(Sequencer::strFxConsts::FX_TYPE_OFF, 0, n, part);
}
#endif

AUDIO_CORE_RAM_COLD void Sequencer::tableStart(uint8_t track, uint8_t table, int instrument, int note, int velo)
{
    if (stereopairs::isFollower(track) || !(isSynthInstrument(instrument) || isSampleInstrument(instrument)))
        return; // the second track of a linked pair plays nothing, a MIDI instrument has no table
    tables::Run& r = tables::s_run[track];
    const bool synth = isSynthInstrument(instrument);
    const tables::Table& tb = tables::s_pool.table[table - 1];
    const bool next = tb.tic == tables::kTicTrig && r.table == table && r.instr == instrument;
    const uint8_t prevRow = r.row;
    if (r.table && (!synth || r.instr != instrument))
        tableStop(track, false); // another part, or a sample voice (the note-on has reset its tune, FX and table gain)
#if defined(FEATURE_SYNTH) && (defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX))
    else if (r.table && r.fx)
    {   // the same synth part again: its slots keep the FX of the last pass, a new note puts the part's own values back first (as a sample voice does)
        const int part = instrumentIdxToMidiChannel(instrument) - 1;
        if (part >= 0 && part < kSynthParts)
            tableReleaseSynthSlots(r.fx, part);
    }
#endif
    r.table = table;
    r.key = uint8_t(note < 0 ? 0 : note > 127 ? 127 : note);
    r.velo = uint8_t(velo < 0 || velo > 127 ? 127 : velo);
    r.row = 0;
    r.rel = 0;
    r.timer = 0xFF; // the advance of this very uStep makes it 0: row 1 starts tic uSteps after the note
    r.freeUs = 0;
    r.instr = uint8_t(instrument);
    r.fx = 0;
    r.chain = 0;
    r.delay = 0;
    r.ret = 0; // g8: a note ends RET and ARP, the voice is new
    r.arp = 0;
    r.cols = uint8_t(0xF | (velo < 0 ? 0x10 : 0)); // bit 4: the note had no step volume (RET ramps from the level it plays at)
    memset(r.cur, 0, sizeof(r.cur));
    if (next)
    {   // TIC 00: the pass count and the HOP counters go on with the rows
        r.row = uint8_t(tables::nextRow(tb, prevRow, r.hop));
    }
    else
    {
        r.pass = 0xFF; // row 0 makes it 0 (tableApply)
        memset(r.hop, 0, sizeof(r.hop));
        if (tb.tic >= tables::kTicOct && tb.tic <= tables::kTicKey)
            r.row = uint8_t(tables::mapRow(tb.tic, r.key, r.velo, tb.len));
    }
    // a synth part keeps its transpose across notes: row 0 always applies. A sample voice's tune is the note's own after the note-on,
    // its table gain is 1 (tableStop) or the last table's: V always applies
    r.semis = synth ? tables::kNoteEmpty : 0;
    r.base = 0;
    r.vol = tables::kVolEmpty;
    if (tables::ticNoTime(tb.tic))
        tables::g_runMask = uint16_t(tables::g_runMask & ~(1u << track)); // the row holds until the next note (a Once table's end)
    else
        tables::g_runMask = uint16_t(tables::g_runMask | (1u << track));
    tableApply(track);
}

// TIC FF: one uStep (60 s / (tempo x 192)) more on the row's clock, true when kFreeRowUs are up (the rest carries into the next row). Cold:
// a running table calls it once per uStep only in this mode
__attribute__((noinline)) AUDIO_CORE_RAM_COLD bool Sequencer::tableFreeDue(uint8_t track)
{
    tables::Run& r = tables::s_run[track];
    const float tempo = getCurrentTempo();
    const uint32_t us = r.freeUs + uint32_t(60.0e6f / ((tempo > 1.0f ? tempo : DEFAULT_TEMPO) * float(kStepsPerBeat * kuStepsInStep)));
    if (us < tables::kFreeRowUs)
    {
        r.freeUs = uint16_t(us);
        return false;
    }
    r.freeUs = uint16_t(us - tables::kFreeRowUs < tables::kFreeRowUs ? us - tables::kFreeRowUs : 0);
    return true;
}

AUDIO_CORE_RAM void Sequencer::tableAdvance(uint8_t track)
{
    TABLE_DWT_SCOPE(advance);
    tables::Run& r = tables::s_run[track];
    const tables::Table& tb = tables::s_pool.table[r.table - 1];
    if (r.ret | r.arp)
        tableFxTick(track); // g8: RET and ARP run on every uStep, through a Del too
    if (r.delay)
    {   // Del: the play head waits
        r.delay--;
        return;
    }
    if (tb.tic == tables::kTicFree ? !tableFreeDue(track) : ++r.timer < (tb.tic < tables::kTicMin ? tables::kTicMin : tb.tic))
        return;
    r.timer = 0;
    const int hop = tables::hopTarget(tb, r.row, r.hop);
    if (hop >= 0)
    {
        r.row = uint8_t(hop);   // HOP: the row of the FX instead of the next one (also in a Once table)
    }
    else if (r.chain)
    {
        tableChain(track);   // TBL in the row: the other table from row 0 now, or the stop
        return;
    }
    else if (r.row + 1 >= tb.len)
    {
        if (!tb.loop)
        {   // Once: the last row holds until the next note, a TBL FX, an Off step or Stop
            tables::g_runMask = uint16_t(tables::g_runMask & ~(1u << track));
            return;
        }
        r.row = 0;
    }
    else
    {
        r.row++;
    }
    tableApply(track);
}

#if defined(FEATURE_SYNTH) && !defined(FEATURE_SYNTH_OPEN) && defined(PLATFORM_IMX)
// Tracker+ and Mini: the stock synth parts have no table transpose and no bend range setter, a full wheel is kLibBendSemis semitones
// (core/source/synthPlayRouter.cpp), so the row's transpose goes out as the part's pitch bend and ends at that range (the row's volume
// is not taken: the stock part has no per note gain the table could own). A part that plays a plugin engine takes both through
// Synth::plugTable (PlugSynthVoice partTable), any transpose and the volume, as the original does
static constexpr int kTableLibBendSemis = 2;
AUDIO_CORE_RAM static void tableSynthTranspose(int part, int semis)
{
    const int b = semis * 8192 / kTableLibBendSemis;
    sendPitchbend(int16_t(b < -8192 ? -8192 : (b > 8191 ? 8191 : b)), int8_t(part + 1), true);
}
#endif

// The columns of a row sit on slots of different rank and the more significant slot wins a parameter, so an FX that an empty cell of another
// column keeps on (or that the other cell changed to another FX) would outvote the one written now: the last one written wins. The other
// columns that the table put an FX on and that hold the same parameter are released first, unless their cell of this row has that parameter
// too (then the rank rule stands). Cold on purpose: a few bytes less in the ITC of the Tracker+ and Mini (their link has ~100 B to spare)
__attribute__((noinline)) AUDIO_CORE_RAM_COLD static void tableReleaseOthers(uint8_t track, const tables::Table& tb, tables::Run& r, int c, uint8_t type, bool synth, int part)
{
    for (int c2 = 0; c2 < tables::kFxCols; c2++)
    {
        const uint8_t slot2 = tables::fxSlotOf(synth, c2);
        if (c2 == c || !(r.fx & (1u << slot2)) || tables::sameParam(tables::fxAt(tb, r.row, c2).type, type))
            continue;
        if (synth)
        {
#ifdef FEATURE_SYNTH
            if (tables::sameParam(engine.synthFxOn(part, slot2), type))
            {
                engine.seqSynthFx(Sequencer::strFxConsts::FX_TYPE_OFF, 0, slot2, part);
                r.cur[c2].type = 0;
            }
#endif
        }
        else if (tables::sameParam(instrumentPlayer[track].seqFxOn(slot2), type))
        {
            instrumentPlayer[track].seqFx(0, 0, slot2);
            r.cur[c2].type = 0;
        }
    }
    (void)part;
}

// Rows A: the cells of the row that the runner plays itself, once as the row starts (cold: tableApply runs from flash on Tracker+ and Mini).
// Pass count first (row 0 reached), then the Chance FX cells in column order (each gates every cell to its left, N and V included, the value of
// Chance FX is the step's: percent, With last, Not last, play/skip cycles and 1..8 of 8 / 1..16 of 16 passes, here of the table's own pass count),
// then Kil, Del and TBL of the cells that were not gated. Returns the gate mask for tableApply. The TBL cell is kept in r.chain and taken at the
// end of the row (tableAdvance), the own table number is no chain. Self-contained on purpose: no new call from the hot tableAdvance
__attribute__((noinline)) AUDIO_CORE_RAM_COLD uint8_t Sequencer::tableRunnerFx(uint8_t track)
{
    tables::Run& r = tables::s_run[track];
    const tables::Table& tb = tables::s_pool.table[r.table - 1];
    if (r.row == 0)
        r.pass++;
    r.chain = 0;
    uint8_t gate = 0;
    strPlayer::strPlayerTrack& pt = player.track[track];
    for (int c = 0; c < tables::kFxCols; c++)
    {
        const tables::Fx f = tables::fxAt(tb, r.row, c);
        if (f.type != tables::kFxCha)
            continue;
        // evaluateChanceFx counts the passes of the pattern: lend it the table's, and put the pattern's back
        const uint32_t keepPass = pt.passCount;
        pt.passCount = r.pass;
        const bool fired = evaluateChanceFx(track, f.val);
        pt.passCount = keepPass;
        if (!fired)
            gate = uint8_t(gate | ((4u << c) - 1));
    }
    for (int c = 0; c < tables::kFxCols; c++)
    {
        const tables::Fx f = tables::fxAt(tb, r.row, c);
        if (gate & (4u << c))
            continue;
        if (f.type == tables::kFxDel)
            r.delay = uint8_t(r.delay + f.val > 255 ? 255 : r.delay + f.val);
        else if (f.type == tables::kFxTbl && f.val != r.table && f.val <= tables::kTables)
            r.chain = uint8_t(f.val + 1);
        else if (f.type == tables::kFxKil && pt.stepSent.instrument == r.instr)
            sendNoteOff(track, &pt.stepSent, f.val ? STEP_NOTE_OFF_CUT : STEP_NOTE_OFF_DEFAULT, f.val ? uint8_t(kNnaCut) : uint8_t(kNnaRelease));
        // g8: RET and ARP take their column until another FX lands in it. The first count is one longer in the uStep of the note (the
        // advance of that uStep follows tableStart)
        if (f.type == tables::kFxRet)
        {
            r.ret = tables::retInterval(f.val) ? f.val : 0;
            r.retCnt = uint8_t(tables::retInterval(f.val) + (r.timer == 0xFF));
            r.retVel = tableRetBase(track);
            r.cols = uint8_t((r.cols & ~3u) | unsigned(c));
        }
        else if (f.type == tables::kFxArp)
        {
            r.arp = f.val;
            r.arpCnt = uint8_t(tables::kArpTick + (r.timer == 0xFF));
            r.arpPh = 0;
            r.cols = uint8_t((r.cols & ~12u) | unsigned(c << 2));
        }
        else if (f.type)
        {
            if ((r.cols & 3) == c)
                r.ret = 0;
            if (((r.cols >> 2) & 3) == c)
                r.arp = 0;
        }
    }
    return gate;
}

// The TBL cell of the row that has just ended: the table of the cell from its row 0, in the uStep the row ended (no gap, the voice keeps what
// the last table put on it, so the first row of the new one sets back what it leaves empty), or 0 stops the table and the voice gets back its own
__attribute__((noinline)) AUDIO_CORE_RAM_COLD void Sequencer::tableChain(uint8_t track)
{
    tables::Run& r = tables::s_run[track];
    const uint8_t to = r.chain - 1;
    r.chain = 0;
    if (to == 0)
    {
        tableStop(track, true);
        return;
    }
    r.table = to;
    r.row = 0;
    r.timer = 0;
    r.freeUs = 0;
    r.pass = 0xFF;
    r.delay = 0;
    memset(r.hop, 0, sizeof(r.hop));
    const tables::Table& tb = tables::s_pool.table[to - 1];
    if (tables::ticNoTime(tb.tic))
    {   // g2: a chain into a map or per trigger table: the row of the note the first table started on, then it holds
        if (tb.tic != tables::kTicTrig)
            r.row = uint8_t(tables::mapRow(tb.tic, r.key, r.velo, tb.len));
        tables::g_runMask = uint16_t(tables::g_runMask & ~(1u << track));
    }
    tableApply(track);
}

// g8: N and V of the row onto the voice, only what changed (r.semis, r.vol hold what the voice has). Cold, also the ARP note of tableFxTick
__attribute__((noinline)) AUDIO_CORE_RAM_COLD void Sequencer::tableSetVoice(uint8_t track, int8_t semis, uint8_t vol)
{
    tables::Run& r = tables::s_run[track];
    if (isSynthInstrument(r.instr))
    {
#if defined(FEATURE_SYNTH) && (defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX))
        const int part = instrumentIdxToMidiChannel(r.instr) - 1;
        if (part < 0 || part >= kSynthParts)
            return;
#ifdef FEATURE_SYNTH_OPEN
        if (semis != r.semis || vol != r.vol)
            polysynth::open::partTable(part, semis, float(vol) * 0.01f);
#else
        // a plugin engine takes the row's transpose (any number of semitones) and volume, a stock engine only the transpose as a pitch bend
        if ((semis != r.semis || vol != r.vol) && !TrackerImpl::getInstance()->getSynth().plugTable(part, semis, float(vol) * 0.01f) && semis != r.semis)
            tableSynthTranspose(part, semis);
#endif
#endif
    }
    else if (isSampleInstrument(r.instr) && isSampleTrack(track))
    {
        playerEngine& pl = instrumentPlayer[track];
        if (semis != r.semis)
        {
            if (semis == 0)
                pl.seqFx(0, 0, tables::kTuneSlot); // back to the instrument's tune
            else
            {   // the Tune FX is a forced tune (it replaces the instrument's): the instrument's tune plus the row, -24..24
                const int tune = clamp<int>(mtProject.instrument[r.instr].tune + semis, MIN_INSTRUMENT_TUNE, MAX_INSTRUMENT_TUNE);
                pl.seqFx(fx.FX_TYPE_TUNE, uint8_t(tune - MIN_INSTRUMENT_TUNE), tables::kTuneSlot);
            }
        }
        if (vol != r.vol)
            pl.setTableGain(vol); // linear: V % of the voice gain, like a synth part (user 2026-11-20)
    }
    r.semis = semis;
    r.vol = vol;
}

// g8: RNL in the first column (and RND on a column with no FX on the voice) draw N and V of the row, then the ARP offset goes on top
// (r.base keeps the row's own transpose for the next ARP note)
__attribute__((noinline)) AUDIO_CORE_RAM_COLD void Sequencer::tableNoteVolFx(uint8_t track, uint8_t gate, int8_t& semis, uint8_t& vol)
{
    tables::Run& r = tables::s_run[track];
    const tables::Table& tb = tables::s_pool.table[r.table - 1];
    for (int c = 0; c < tables::kFxCols; c++)
    {
        const tables::Fx f = tables::fxAt(tb, r.row, c);
        if (!(gate & (4u << c)) && ((f.type == tables::kFxRnl && c == 0) || (f.type == tables::kFxRnd && r.cur[c].type == 0)))
            tables::rndNoteVol(f.val, semis, vol, rng);
    }
    r.base = semis;
    if (r.arp)
        semis = int8_t(clamp<int>(semis + tables::arpOffset(r.arp, r.arpPh), -127, 127));
}

// g8: the FX that column c of the row sends to the voice: the cell, or for RND the column's FX on the voice with a random value, a cell
// with RNL to its right with a random value. 0 = nothing (an empty cell, a gated one, an RND with no FX before it). Type | value << 8
__attribute__((noinline)) AUDIO_CORE_RAM_COLD uint16_t Sequencer::tableCellFx(uint8_t track, uint8_t gate, int c)
{
    const tables::Run& r = tables::s_run[track];
    const tables::Table& tb = tables::s_pool.table[r.table - 1];
    if (gate & (4u << c))
        return 0;
    tables::Fx f = tables::fxAt(tb, r.row, c);
    uint8_t xy = 0;
    if (f.type == tables::kFxRnd)
    {
        xy = f.val;
        f = r.cur[c];
    }
    else if (c + 1 < tables::kFxCols && !(gate & (4u << (c + 1))) && tables::fxAt(tb, r.row, c + 1).type == tables::kFxRnl)
        xy = tables::fxAt(tb, r.row, c + 1).val;
    if (xy && f.type && tables::rowFxAllowed(f.type))
        f.val = uint8_t(clamp<int>(tables::rndValue(f.val, xy, rng), getFxMin(f.type), getFxMax(f.type)));
    return uint16_t(f.type | (f.val << 8));
}

// The row of the runner onto the voice: N and V only when they change, the FX every time it is there (an empty FX cell keeps the last).
// Once per row change of a running table (a row lasts tic uSteps), never per sample: AUDIO_CORE_RAM_COLD, so on Tracker+ and Mini it runs
// from flash and frees its 1,192 B of SRAM_ITC (it only calls into the resident voice code). The MK66 image is unchanged
AUDIO_CORE_RAM_COLD void Sequencer::tableApply(uint8_t track)
{
    TABLE_DWT_SCOPE(apply);
    tables::Run& r = tables::s_run[track];
    const tables::Table& tb = tables::s_pool.table[r.table - 1];
    const tables::Row& row = tb.row[r.row];
    const uint8_t gate = tableRunnerFx(track); // bit 0 N, bit 1 V, bit 2+c the FX column c: left out of this row by a failed Chance FX
    int8_t semis = (gate & 1) ? r.base : row.note == tables::kNoteEmpty ? 0 : row.note;
    uint8_t vol = (gate & 2) ? r.vol : row.vol == tables::kVolEmpty ? 100 : row.vol;
    tableNoteVolFx(track, gate, semis, vol);
    // gapfill-tblpick: the cells of the row once (RND and RNL draw), the send effect FX of them go to the master sends whatever the
    // instrument is, as the step FX do: nothing on the voice, no FX slot, Stop puts the project's values back (sendfx::clearSeq)
    uint16_t cell[tables::kFxCols];
    for (int c = 0; c < tables::kFxCols; c++)
    {
        cell[c] = tableCellFx(track, gate, c);
        if (tables::isSendFx(uint8_t(cell[c])))
            sendfx::step(uint8_t(cell[c]), uint8_t(cell[c] >> 8));
    }
    if (isSynthInstrument(r.instr))
    {
#if defined(FEATURE_SYNTH) && (defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX))
        const int part = instrumentIdxToMidiChannel(r.instr) - 1;
        if (part < 0 || part >= kSynthParts)
            return;
        tableSetVoice(track, semis, vol);
        for (int c = 0; c < tables::kFxCols; c++)
        {
            const uint16_t e = cell[c];
            const tables::Fx f{uint8_t(e), uint8_t(e >> 8)};
            if (f.type && tables::rowFxAllowed(f.type) && !tables::isSendFx(f.type) && engine.isSynthFx(f.type))
            {
                const uint8_t slot = tables::fxSlotOf(true, c);
                tableReleaseOthers(track, tb, r, c, f.type, true, part);
                engine.seqSynthFx(f.type, f.val, slot, part);
                r.fx = uint8_t(r.fx | (1u << slot));
                if (tables::fxAt(tb, r.row, c).type != tables::kFxRnd)
                    r.cur[c] = f; // RND keeps the value it draws around
            }
        }
#else
        r.semis = semis;
        r.vol = vol;
#endif
    }
    else if (isSampleInstrument(r.instr) && isSampleTrack(track))
    {
        tableSetVoice(track, semis, vol);
        playerEngine& pl = instrumentPlayer[track];
        for (int c = 0; c < tables::kFxCols; c++)
        {
            const uint16_t e = cell[c];
            const tables::Fx f{uint8_t(e), uint8_t(e >> 8)};
            const bool cc = (f.type >= fx.FX_TYPE_SEND_CC_A && f.type <= fx.FX_TYPE_SEND_CC_E) || f.type == fx.FX_TYPE_SEND_CC_F;
            if (f.type && tables::rowFxAllowed(f.type) && !cc && !tables::isSendFx(f.type)) // CC A-F are synth macros (or MIDI CCs): nothing on a sample voice
            {
                const uint8_t slot = tables::fxSlotOf(false, c);
                tableReleaseOthers(track, tb, r, c, f.type, false, 0);
                pl.seqFx(f.type, f.val, slot);
                r.fx = uint8_t(r.fx | (1u << slot));
                if (tables::fxAt(tb, r.row, c).type != tables::kFxRnd)
                    r.cur[c] = f;
            }
        }
    }
    else
    {
        r.semis = semis;
        r.vol = vol;
    }
}

// g8: once per uStep of a track whose table has RET or ARP on (tableAdvance, cold: the hot path only tests the two bytes). ARP: the next
// note of the 3 as a transpose of the voice. RET: the note again on its count (tableRetrigNote)
__attribute__((noinline)) AUDIO_CORE_RAM_COLD void Sequencer::tableFxTick(uint8_t track)
{
    tables::Run& r = tables::s_run[track];
    if (r.arp && --r.arpCnt == 0)
    {
        r.arpCnt = tables::kArpTick;
        r.arpPh = uint8_t(r.arpPh >= 2 ? 0 : r.arpPh + 1);
        tableSetVoice(track, int8_t(clamp<int>(r.base + tables::arpOffset(r.arp, r.arpPh), -127, 127)), r.vol);
    }
    if (r.ret && --r.retCnt == 0)
        tableRetrigNote(track);
}

// g8 RET: the level the ramp starts from, in step volume percent. A step with a volume plays at it (r.velo). A step without one plays at the
// instrument's own level (a sample instrument's volume, a synth part and MIDI at their default velocity), not at full: the first ramped
// retrigger of such a note was +13 dB over it (device round r3, RR2)
AUDIO_CORE_RAM_COLD uint8_t Sequencer::tableRetBase(uint8_t track)
{
    const tables::Run& r = tables::s_run[track];
    if (!(r.cols & 0x10))
        return r.velo;
    if (isSampleInstrument(r.instr))
        return mtProject.instrument[r.instr].volume;
    return uint8_t(mapClamped<int>(getInstrumentVelo(r.instr), 0, 127, 0, 100));
}

// g8 RET: the note the table runs on again, as a Stutter repeat does, but the table goes on where it is (no ffHookSeqNoteRepeated, no
// row 0). The step's note with its own FX (a live note: the table's key, no step FX), the velocity ramp of RET X. A sample voice's
// note-on resets its tune, gain and FX slots: the table's N, V and the FX its columns have on the voice go back on
__attribute__((noinline)) AUDIO_CORE_RAM_COLD void Sequencer::tableRetrigNote(uint8_t track)
{
    tables::Run& r = tables::s_run[track];
    if (r.ret & 15)
        r.retCnt = tables::retInterval(r.ret);
    else
        r.ret = 0; // Y 0: the single retrigger is done
    strPlayer::strPlayerTrack& pt = player.track[track];
    strPlayer::strPlayerTrack::strSendStep st = pt.stepSent;
    if (st.instrument != r.instr || st.note != int8_t(r.key))
    {   // a live note (pads, MIDI in): the table's own note
        st.instrument = r.instr;
        st.note = int8_t(r.key);
        st.volume = int8_t(r.velo);
        for (auto& f : st.fx)
            f.type = f.value = 0;
    }
    const uint8_t ramped = tables::retVelocity(r.ret, r.retVel);
    if (ramped != r.retVel)
    {
        r.retVel = ramped;
        st.volume = int8_t(ramped);
    }
    else if (r.retVel != tableRetBase(track))
        st.volume = int8_t(r.retVel);
    if (pt.noteOpen)
        stopOpenNoteOnTrack(track, true);
    sendNoteOn(track, &st);
    if (isPlay())
    {
        pt.noteOpen = 1;
        pt.noteTimer = 0;
        pt.stepSent = st;
    }
    if (isSampleInstrument(r.instr) && isSampleTrack(track))
    {
        const int8_t semis = r.semis;
        const uint8_t vol = r.vol;
        r.semis = 0;
        r.vol = 100;
        tableSetVoice(track, semis, vol);
        for (int c = 0; c < tables::kFxCols; c++)
            if (r.cur[c].type)
                instrumentPlayer[track].seqFx(r.cur[c].type, r.cur[c].val, tables::fxSlotOf(false, c));
    }
}

AUDIO_CORE_RAM_COLD void Sequencer::tableStop(uint8_t track, bool restore)
{
    tables::Run& r = tables::s_run[track];
    tables::g_runMask = uint16_t(tables::g_runMask & ~(1u << track));
    if (!r.table)
        return;
    if (isSynthInstrument(r.instr))
    {
#if defined(FEATURE_SYNTH) && (defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX))
        const int part = instrumentIdxToMidiChannel(r.instr) - 1;
        if (part >= 0 && part < kSynthParts)
        {
#ifdef FEATURE_SYNTH_OPEN
            if (r.semis != 0 || r.vol != 100)
                polysynth::open::partTable(part, 0, 1.0f);
#else
            if ((r.semis != 0 || r.vol != 100) && !TrackerImpl::getInstance()->getSynth().plugTable(part, 0, 1.0f) && r.semis != 0)
                tableSynthTranspose(part, 0);
#endif
            tableReleaseSynthSlots(r.fx, part); // also without restore: a synth part's note on does not clear them
        }
#endif
    }
    else if (isSampleInstrument(r.instr) && isSampleTrack(track))
    {
        playerEngine& pl = instrumentPlayer[track];
        if (r.vol != 100)
            pl.setTableGain(100); // back to the voice's own gain (a stop without a new note)
        if (restore)
        {
            if (r.semis != 0)
                pl.seqFx(0, 0, tables::kTuneSlot);
            for (uint8_t n = 0; n < Sequencer::kSeqFxSlots; n++)
                if (r.fx & (1u << n))
                    pl.seqFx(0, 0, n);
        }
    }
    r.table = 0;
    r.fx = 0;
    r.chain = 0;
    r.delay = 0;
    r.ret = 0;
    r.arp = 0;
    memset(r.cur, 0, sizeof(r.cur));
    // The last table of a pad or MIDI note ended with the sequencer stopped: its send FX (XRZ, VDE ...) and EQ bank have no Stop to give the project's
    // values back. A table that ends while the sequencer plays is cleared by its Stop. A restart of the same track (restore false) leaves them
    if (restore && !player.isPlay)
    {
        for (uint8_t t = 0; t < kAllTracks; t++)
        {
            if (tables::s_run[t].table)
                return;
        }
        sendfx::clearSeq();
        trackeq::resetLive();
    }
}

AUDIO_CORE_RAM_COLD void Sequencer::tableStopAll()
{
    for (uint8_t t = 0; t < kAllTracks; t++)
    {
        if (tables::s_run[t].table)
            tableStop(t, true);
    }
}
#endif
