// mtSequencer.cpp, included where the Snap block is: groove tables (core/source/groove_format.h, FEATURE_FF_CORE). Without the feature every
// call below is an empty macro (mtSequencer_ff.inc) and grvLen stays 48, so inc_uStep wraps at the plain 48 uSteps as it always did
#ifdef FEATURE_FF_CORE
// The groove of a track now: the GRV FX latch while it holds one, else the project setting (project.mtff track.N.grv)
uint8_t Sequencer::grooveOf(uint8_t track) const
{
    const uint8_t latch = player.track[track].grvFx;
    if (latch != 0xFF)
        return latch;
    return track < grooves::kTracks ? grooves::store.sel[track] : 0;
}

// grvLen = the length in uSteps of the step the track is on. 0 (a skipped step) counts 1 here: the step ends at once and plays nothing
// (grooveSkipHere), the stepping that follows in inc_uStep skips the real run of zeros without time
AUDIO_CORE_RAM void Sequencer::grooveSync(uint8_t track)
{
    strPlayer::strPlayerTrack& pt = player.track[track];
    const uint8_t g = grooveOf(track);
    if (g == 0)
    {
        pt.grvLen = grooves::kUStepsInStep;
        return;
    }
    const uint8_t len = grooves::stepLen(g, pt.actual_pos);
    pt.grvLen = len ? len : 1;
}

AUDIO_CORE_RAM bool Sequencer::grooveSkipHere(uint8_t track)
{
    const uint8_t g = grooveOf(track);
    return g != 0 && grooves::stepLen(g, player.track[track].actual_pos) == 0;
}
#endif
