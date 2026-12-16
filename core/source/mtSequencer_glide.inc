// mtSequencer.cpp, included after mtSequencer_nna.inc: MIDI Glide (Config > MIDI > MIDI Glide). All of it is flash code (no AUDIO_CORE_RAM), the
// audio interrupt only calls in when the setting is not Off.
//
// Legato (MIDI and synth notes): a step with a Glide FX (G, any value) on a note that replaces a sounding note of the same MIDI channel or the same
// synth part sends its note-on before the note-off of the old note. A mono synth set to legato or fingered portamento slides into the new note, a
// synth part keeps its envelopes going. The old note-off carries the old note id (ref/synth-nna-design.md), so on a part it releases the voice
// the old note started and nothing else: the new note-on may take that very voice over (a mono part, a full pool) and the late off then finds
// nothing. It is the New Note Action Continue with the release moved to just after the new note-on, so it only applies when the old note's New Note
// Action is Release (Continue parked the note already, Cut and Fade ramp it out). The order stays the stock one (off, then on) when:
// the new step has no note or no G, the old note is not sounding any more (its gate ended it, or an Off step), a note has Chord or Arp, the kinds
// differ (MIDI and synth, two synth parts, a sample), the channels differ, the track is the follower of a stereo pair, or the new note has the
// old one's pitch (an off for 60 after an on for 60 would end the new note). Nothing is kept between calls: the old note lives in locals.
//
// Bend (MIDI notes): the step's G value is the glide time (the sample glide's mapping, 0 = none). The old note ends as stock, the new note-on is
// preceded by a pitch bend that puts the new note at the old pitch (RPN 0,0 widens the wheel range to cover the interval, at least 2 semitones) and a
// linear ramp to the centre every 10 ms. Up to 4 ramps, one per channel. A ramp ends with its note (the replace that ends it, or the first 10 ms step that finds
// no track holding the note), at Stop and when it has run out. The range goes back to the default when the ramp ends.
#include "mtMidi.h"

namespace
{
bool glideStepHas(const Sequencer::strPlayer::strPlayerTrack::strSendStep& s, uint8_t type1, uint8_t type2, int& value)
{
    bool found = false;
    for (const auto& f : s.fx)
    {
        if (f.type == type1 || f.type == type2)
        {
            found = true;
            value = f.value;
        }
    }
    return found;
}
} // namespace

static void midiGlideSendRange(uint8_t channel, uint8_t semitones);

static void midiGlideSendRange(uint8_t channel, uint8_t semitones);

// The note-off of the old note when a new step replaces it (every replace while the setting is not Off). True: Legato holds it back, the caller skips it
// and midiGlideAfterOn sends it after the new note-on. For Bend it arms the channel when the replace is a glide
bool Sequencer::midiGlideReplace(uint8_t row, const strPlayer::strPlayerTrack::strSendStep& next, bool noteOpen, uint8_t nna)
{
    const auto& old = player.track[row].stepSent;
    const uint8_t mode = mtConfig.midi.glideMode;
    if (mode == kMidiGlideBend && noteOpen && isMidiInstrument(old.instrument))
    {
        // the ramp of the old note ends with it, unless this replace goes on with it below
        midiGlideMask &= uint8_t(~kMidiGlideArmed);
        const uint8_t channel = instrumentIdxToMidiChannel(old.instrument);
        int glide = 0;
        int dummy = 0;
        if (old.note >= 0 && next.note >= 0 && old.note != next.note && isMidiInstrument(next.instrument) &&
            instrumentIdxToMidiChannel(next.instrument) == channel && glideStepHas(next, fx.FX_TYPE_GLIDE, fx.FX_TYPE_GLIDE, glide) && glide > 0 &&
            !glideStepHas(old, fx.FX_TYPE_MIDI_CHORD, fx.FX_TYPE_ARP, dummy) && !glideStepHas(next, fx.FX_TYPE_MIDI_CHORD, fx.FX_TYPE_ARP, dummy) &&
            !stereopairs::isFollower(row))
        {
            midiGlideFromNote = old.note; // armed: midiGlideBeforeOn starts the ramp under the new note
            midiGlideArmCh = channel;
            midiGlideMask |= kMidiGlideArmed;
            return false;
        }
        for (uint8_t i = 0; i < kMidiGlideRamps; i++)
        {
            if (midiGlide[i].channel == channel && midiGlide[i].note == old.note)
            {
                midiGlideRampEnd(i);
            }
        }
        return false;
    }
    if (mode != kMidiGlideLegato || !noteOpen || nna != kNnaRelease || old.note < 0 || next.note < 0 || stereopairs::isFollower(row))
    {
        return false;
    }
    const bool midi = isMidiInstrument(old.instrument) && isMidiInstrument(next.instrument) &&
                      instrumentIdxToMidiChannel(old.instrument) == instrumentIdxToMidiChannel(next.instrument);
    const bool synth = isSynthInstrument(old.instrument) && old.instrument == next.instrument;
    int glide = 0;
    int dummy = 0;
    if ((!midi && !synth) || !glideStepHas(next, fx.FX_TYPE_GLIDE, fx.FX_TYPE_GLIDE, glide) || glideStepHas(old, fx.FX_TYPE_MIDI_CHORD, fx.FX_TYPE_ARP, dummy) ||
        glideStepHas(next, fx.FX_TYPE_MIDI_CHORD, fx.FX_TYPE_ARP, dummy))
    {
        return false;
    }
    midiGlideHeldNote = old.note;
    midiGlideHeldInstrument = old.instrument;
#if SEQ_NNA
    midiGlideHeldId = noteId[row]; // the id of the old note-on: its note-off releases that voice and no other
#endif
    midiGlideMask |= kMidiGlideHeld;
    return true;
}

// Just before the note-on of `next` (tune, Random note and snap are in, stepSent is still the old note). A held Legato note-off that the step no longer
// allows (same pitch, a chord) goes out now as stock. Bend: the armed channel starts its ramp
void Sequencer::midiGlideBeforeOn(uint8_t row, const strPlayer::strPlayerTrack::strSendStep& next)
{
    int dummy = 0;
    if ((midiGlideMask & kMidiGlideHeld) &&
        (next.note == midiGlideHeldNote || playingChordSlot(&next) >= 0 || glideStepHas(next, fx.FX_TYPE_MIDI_CHORD, fx.FX_TYPE_ARP, dummy)))
    {
        sendNoteOff(row, &player.track[row].stepSent); // the old note ends first, with its own id
        midiGlideMask &= uint8_t(~kMidiGlideHeld);
    }
    if (midiGlideMask & kMidiGlideArmed)
    {
        const uint8_t channel = midiGlideArmCh;
        int glide = 0;
        if (isMidiInstrument(next.instrument) && instrumentIdxToMidiChannel(next.instrument) == channel && next.note != midiGlideFromNote &&
            playingChordSlot(&next) < 0 && glideStepHas(next, fx.FX_TYPE_GLIDE, fx.FX_TYPE_GLIDE, glide) && glide > 0)
        {
            const int maxFx = getFxMax(fx.FX_TYPE_GLIDE);
            const int minFx = getFxMin(fx.FX_TYPE_GLIDE);
            const int half = maxFx / 2;
            const int ms = glide > half ? mapClamped<int>(glide, half, maxFx, 1000, GLIDE_MAX) : mapClamped<int>(glide, minFx, half, GLIDE_MIN, 1000);
            int slot = -1; // the channel's own ramp (it goes on from where it is), else a free one
            for (int i = 0; i < kMidiGlideRamps; i++)
            {
                if (midiGlide[i].channel == channel)
                {
                    slot = i;
                    break;
                }
                if (slot < 0 && midiGlide[i].channel == 0)
                {
                    slot = i;
                }
            }
            if (ms > 0 && slot >= 0)
            {
                MidiGlideRamp& g = midiGlide[slot];
                const bool running = g.channel == channel;
                // where the pitch is now, in cents above the new note: from the old note, or from the middle of a ramp that was running
                int32_t start = (int32_t(midiGlideFromNote) - next.note) * 100;
                if (running)
                {
                    start = (int32_t(g.note) - next.note) * 100 + int32_t(g.bend) * (int32_t(g.range) * 100) / 8192;
                }
                const int32_t interval = ((start < 0 ? -start : start) + 99) / 100;
                const uint8_t range = uint8_t(clamp<int32_t>(interval, kMidiGlideBendRangeDefault, kMidiGlideBendRangeMax));
                const uint8_t was = running ? g.range : uint8_t(kMidiGlideBendRangeDefault);
                if (range != was)
                {
                    midiGlideSendRange(channel, range);
                }
                g.range = range;
                g.channel = channel;
                g.startBend = int16_t(clamp<int32_t>(start * 8192 / (int32_t(range) * 100), kMidiPitchbendMin, kMidiPitchbendMax));
                g.bend = g.startBend;
                g.totalMs = uint16_t(ms);
                g.elapsedMs = 0;
                g.note = int8_t(next.note);
                midiGlideMask |= uint8_t(1u << slot);
                sendGlideBend(g.bend, int8_t(channel), range);
            }
        }
        midiGlideMask &= uint8_t(~kMidiGlideArmed);
        midiGlideFromNote = -1;
    }
}

// The held note-off, after the new note-on
void Sequencer::midiGlideAfterOn()
{
    if (!(midiGlideMask & kMidiGlideHeld))
    {
        return;
    }
    midiGlideMask &= uint8_t(~kMidiGlideHeld);
    const bool synth = isSynthInstrument(midiGlideHeldInstrument);
#if SEQ_NNA
    if (synth)
    {
        SEQ_NOTE_TAG(midiGlideHeldId);
    }
#endif
    sendMidiNoteOff(uint8_t(midiGlideHeldNote), 0, instrumentIdxToMidiChannel(midiGlideHeldInstrument), synth);
#if SEQ_NNA
    if (synth)
    {
        SEQ_NOTE_TAG(0);
    }
#endif
}

// RPN 0,0 (pitch bend range in semitones), then RPN null
static void midiGlideSendRange(uint8_t channel, uint8_t semitones)
{
    if (mpeOutMembers())
    {
        return;   // MPE out: the notes bend on member channels of +-48 semitones, the ramp's own range rides with each bend (R2-21)
    }
    sendCC(101, 0, channel, false);
    sendCC(100, 0, channel, false);
    sendCC(6, semitones, channel, false);
    sendCC(38, 0, channel, false);
    sendCC(101, 127, channel, false);
    sendCC(100, 127, channel, false);
}

// A ramp ends: wheel centred, range back to the default
void Sequencer::midiGlideRampEnd(uint8_t slot)
{
    MidiGlideRamp& g = midiGlide[slot];
    sendPitchbend(0, int8_t(g.channel), false);
    if (g.range != kMidiGlideBendRangeDefault)
    {
        midiGlideSendRange(g.channel, kMidiGlideBendRangeDefault);
    }
    g.channel = 0;
    midiGlideMask &= uint8_t(~(1u << slot));
}

// tick(): every 10 ms the ramps move on. A ramp whose note no track holds any more (a gate or an Off step ended it) ends. noinline: GCC
// otherwise splits the head of it into tick(), which is ITC code on the Tracker+ and the Mini (26 B of a nearly full ITC)
__attribute__((noinline)) void Sequencer::midiGlideStep(uint32_t dtUs)
{
    midiGlideAfterOn(); // a held note-off never outlives its step (not expected to happen: midiGlideAfterOn follows the note-on at once)
    if (!player.isPlay)
    {
        return;
    }
    const uint32_t acc = midiGlideAccumUs + dtUs;
    if (acc < 10000)
    {
        midiGlideAccumUs = uint16_t(acc);
        return;
    }
    const uint16_t ms = uint16_t(acc / 1000);
    midiGlideAccumUs = uint16_t(acc - uint32_t(ms) * 1000);
    for (uint8_t i = 0; i < kMidiGlideRamps; i++)
    {
        MidiGlideRamp& g = midiGlide[i];
        if (g.channel == 0)
        {
            continue;
        }
        bool held = false;
        for (uint8_t t = 0; t < kAllTracks && !held; t++)
        {
            const auto& pt = player.track[t];
            held = pt.noteOpen && isMidiInstrument(pt.stepSent.instrument) && pt.stepSent.note == g.note &&
                   instrumentIdxToMidiChannel(pt.stepSent.instrument) == g.channel;
        }
        g.elapsedMs = uint16_t(g.elapsedMs + ms > g.totalMs ? g.totalMs : g.elapsedMs + ms);
        if (!held || g.elapsedMs >= g.totalMs)
        {
            midiGlideRampEnd(i);
        }
        else
        {
            const int16_t raw = int16_t(int32_t(g.startBend) * int32_t(g.totalMs - g.elapsedMs) / int32_t(g.totalMs));
            if (raw != g.bend)
            {
                g.bend = raw;
                sendGlideBend(raw, int8_t(g.channel), g.range);
            }
        }
    }
}

// Stop: every ramp ends, nothing stays armed or held
void Sequencer::midiGlideClearAll()
{
    for (uint8_t i = 0; i < kMidiGlideRamps; i++)
    {
        if (midiGlide[i].channel != 0)
        {
            midiGlideRampEnd(i);
        }
    }
    midiGlideMask = 0;
    midiGlideFromNote = -1;
    midiGlideAccumUs = 0;
}
