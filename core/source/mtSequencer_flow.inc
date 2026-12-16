// mtSequencer.cpp, included once near the end: the flow step FX of tracker-ff (FEATURE_FF_CORE), HOP, RMX and INS. A track is only told what to do here, the
// play head moves in switchRowStep (the step change), the note of an INS goes out at the start of the step of the other track (play_microStep).
// All three act at a step boundary, the same moment for every track, so the order of the tracks inside the tick does not matter.
#ifdef FEATURE_FF_CORE

void Sequencer::flowReset(uint8_t track)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    t.flowHop = -1;
    t.flowRmx = -1;
    t.flowInsNote = -1;
    t.flowStopReq = 0;
    t.flowStopped = 0;
}

// HOP v: 1..128 the row (1 based, as the grid counts) the track plays after this step, in its next pass. 0: the track is quiet from the next step
// to the end of the pass (a loop of the pattern, a pattern change, a new Play). A value past the end of the track is no jump
void Sequencer::flowHop(uint8_t track, uint8_t value)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    if (value == 0)
    {
        t.flowStopReq = 1;
    }
    else
    {
        t.flowHop = int16_t(value) - 1;
    }
}

// RMX v: every other track plays row v (1 based) after this step, no new pass. A track whose length does not reach it keeps going
void Sequencer::flowRmx(uint8_t track, uint8_t value)
{
    if (value == 0)
        return;
    for (uint8_t t = 0; t < kAllTracks; t++)
    {
        if (t != track)
            player.track[t].flowRmx = int16_t(value) - 1;
    }
}

// INS v: the note of the step (the sounding note of the track on an empty step) is also played on the track v places to the right with the
// instrument and velocity of this step. Nothing past the last track. The other track takes it at the start of its step, when that step holds no
// note of its own (a note or an Off of its own wins)
void Sequencer::flowIns(uint8_t track, uint8_t value, const strPlayer::strPlayerTrack::strSendStep& step)
{
    const unsigned target = unsigned(track) + (value ? value : 1u);
    if (target >= unsigned(kAllTracks))
        return;
    const strPlayer::strPlayerTrack& src = player.track[track];
    const strPlayer::strPlayerTrack::strSendStep* from = nullptr;
    if (step.note >= 0)
        from = &step;
    else if (src.noteOpen && src.stepSent.note >= 0)
        from = &src.stepSent;
    if (!from)
        return;
    strPlayer::strPlayerTrack& dst = player.track[target];
    dst.flowInsNote = from->note;
    dst.flowInsInstr = from->instrument;
    dst.flowInsVol = from->volume;
}

// The step change of `track`, before its play head moves: a HOP stop asked on the step that ends now makes the track quiet (its note rings out as set).
// A stop on the last step of the pass is the wrap that clears it again, as it should
void Sequencer::flowStepBegin(uint8_t track)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    if (t.flowStopReq)
    {
        t.flowStopReq = 0;
        t.flowStopped = 1;
    }
}

// The row a HOP or RMX asked for, -1 when none or when it lies outside [firstPos, lastPos] (the track length, or the looped selection). A HOP
// starts a new pass of the track (Chance pass counter, Snap latch), an RMX does not. HOP wins when both are set. Both are used up either way
int16_t Sequencer::flowJumpTake(uint8_t track, int16_t firstPos, int16_t lastPos, bool& newPass)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    int16_t to = -1;
    newPass = false;
    if (t.flowHop >= 0)
    {
        to = t.flowHop;
        newPass = true;
    }
    else if (t.flowRmx >= 0)
    {
        to = t.flowRmx;
    }
    t.flowHop = -1;
    t.flowRmx = -1;
    if (to < firstPos || to > lastPos)
        return -1;
    return to;
}

// switchRowStep, forward play, after the play head has moved on by one: true when a HOP or RMX has put it somewhere else (the pass logic is skipped)
bool Sequencer::flowJump(uint8_t track, int16_t firstPos, int16_t lastPos)
{
    if (player.breakPattern)
        return false; // a pattern break wins, the request ends with the wrap
    bool newPass = false;
    const int16_t to = flowJumpTake(track, firstPos, lastPos, newPass);
    if (to < 0)
        return false;
    player.track[track].actual_pos = to;
    if (newPass)
    {
        player.track[track].passCount++;
        SNAP_FX_RESET(track);
    }
    return true;
}

// switchRowStep, end of the play mode switch: a request that was not taken (another play mode, a pattern break) must not wait for a later pass
void Sequencer::flowStepEnd(uint8_t track)
{
    player.track[track].flowHop = player.track[track].flowRmx = -1;
}

// play_microStep, at the start of a step: an INS of the track to the left. A step with no note of its own plays that note, instrument and velocity
void Sequencer::flowInsTake(uint8_t track, strPlayer::strPlayerTrack::strSendStep& step)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    if (t.flowInsNote < 0)
        return;
    if (step.note == STEP_NOTE_EMPTY)
    {
        step.note = int8_t(t.flowInsNote);
        step.instrument = t.flowInsInstr;
        if (t.flowInsVol >= 0)
            step.volume = t.flowInsVol;
    }
    t.flowInsNote = -1;
}

// play_microStep, every tick: a track that a HOP stop has silenced. The note that still rings is ended once. True = the track does nothing
bool Sequencer::flowQuiet(uint8_t track)
{
    strPlayer::strPlayerTrack& t = player.track[track];
    if (!t.flowStopped)
        return false;
    if (t.noteOpen)
    {
        sendNoteOff(track, &t.stepSent);
        t.noteOpen = 0;
        t.stepOpen = 0;
    }
    return true;
}

#endif
