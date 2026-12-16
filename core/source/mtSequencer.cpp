#include "ff_host_seam.h"
#include "interruptsControl.h"
#include <algorithm>
#include <numeric>

#include "Profiler.h"
#include "stereoPairs.h"
#ifdef FEATURE_SYNTH
#include "Synth.h"
#ifdef FEATURE_SYNTH_OPEN
#include "open_load.h"
#elif defined(PLATFORM_IMX)
#include "engines/PlugSynthVoice.h" // note ids and end modes of the plugin engines (SEQ_NOTE_TAG)
#endif
#endif
#include "fileManager.h"
#include "fx34.h"
#include "djf_dsp.h"
#include "track_eq.h"
#include "send_fx.h"
#include "../../synth-open/strum_depth.h"   // the Strum velocity ramp (plug/strum_ramp.h) and the project's depth of it
#include "log.h"
#include "mtAudioEngine.h"
#include "mtFollowChord.h"
#include "mtTranspose.h"
#include "mtCapture.h"
#include "mtSequencer.h"
#include "seqPatchRoll.h"
#include "Platform.h"
#include "TrackerImpl.h"
#include "mtStructs.h"
#include "mtTuning.h"
#include "tapeFx.h"
#include "sampleRecorder/sampleRecorder.h"

#include "configEditor/configEditor.h"
#include "core/songTimer.h"

#include "patternEditor/patternEditor.h"

#include "core/interfacePopups.h"

#include "config.h"
#include "core/interface.h"
#include "util.h"
#include "util_math.h"

#include "polyassert.h"
#include "polyrequire.h"
#include "fx34_io.h"

#include <cr_section_macros.h>
#include "noinit_check.h"

Sequencer sequencer;
#if defined(SEQ_NNA_IMX)
// the note id and Continue state of the Tracker+ / Mini (mtSequencer.h): SRAM_OC on the unit, CPU only data, out of the DTC
#if defined(UI_SHOT_HOST)
#define SEQ_NNA_RAM
#else
#define SEQ_NNA_RAM __attribute__((section(".data.$RAM3")))
#endif
SEQ_NNA_RAM uint16_t Sequencer::noteSerial = 0;
SEQ_NNA_RAM uint16_t Sequencer::noteId[kAllTracks] = {};
SEQ_NNA_RAM uint16_t Sequencer::strumId[Sequencer::kStrumSlots] = {};
SEQ_NNA_RAM Sequencer::NnaPark Sequencer::nnaParked[Sequencer::kNnaParkMax] = {};
SEQ_NNA_RAM uint8_t Sequencer::nnaParkCount = 0;
#endif

// MIDI Glide state (mtSequencer.h): static so the Sequencer keeps its size (extras layout lock), SRAM_OC on the Tracker+ and Mini (CPU only data)
#if defined(SEQ_NNA_IMX)
#define SEQ_GLIDE_RAM SEQ_NNA_RAM
#else
#define SEQ_GLIDE_RAM
#endif
SEQ_GLIDE_RAM Sequencer::MidiGlideRamp Sequencer::midiGlide[Sequencer::kMidiGlideRamps] = {};
SEQ_GLIDE_RAM uint8_t Sequencer::midiGlideMask = 0;
SEQ_GLIDE_RAM int8_t Sequencer::midiGlideFromNote = 0;
SEQ_GLIDE_RAM uint8_t Sequencer::midiGlideArmCh = 0;
SEQ_GLIDE_RAM int8_t Sequencer::midiGlideHeldNote = 0;
SEQ_GLIDE_RAM uint8_t Sequencer::midiGlideHeldInstrument = 0;
SEQ_GLIDE_RAM uint16_t Sequencer::midiGlideHeldId = 0;
SEQ_GLIDE_RAM uint16_t Sequencer::midiGlideAccumUs = 0;

__NOINIT(EXTERNAL_RAM)
Sequencer::strPattern seq[2];

#include "playModeDefs.h"

extern audioEngine engine;
extern cPatternEditor patternEditor;

extern cSampleRecorder sampleRecorder;
cSampleRecorder* SR = &sampleRecorder;

#include "performanceMode/performanceMode.h"

// scale snap (scales.h) before a note is sent, nothing without the plugin host build
#include "mtSequencer_ff.inc"
extern cPerformanceMode performanceMode;
#include "ff_hooks.h"
static cPerformanceMode* PM = &performanceMode;

extern void cbkSetCurrentExporterOnLastStep();
extern void cbkEndExporterNow(); // the end of a render the sequencer forces: it is the last step whatever the repeat count

const float Sequencer::MAX_TEMPO = 800.0f;
const float Sequencer::MIN_TEMPO = 40.0f;

const float Sequencer::TEMPO_FX_STP = 4.0f;
const float Sequencer::MIN_TEMPO_FX = 5.0f;
const float Sequencer::MAX_TEMPO_FX = 200.0f;

Sequencer::Sequencer()
{
}

void Sequencer::init()
{
    currentPattern = &seq[0];
    bufferPattern = &seq[1];

    playOrderInit();   // the custom play orders (SDRAM), before the first tick
    ffHookSeqInit();   // the table pool and runners (SDRAM), before the first tick
    clearAllPatternSlots();
    clearCopyPasteBuffer();

    std::fill(
      std::begin(player.performance.trackLength), std::end(player.performance.trackLength), 8);
    liveRecHeldNotesCount = 0;
}

void Sequencer::update()
{
    reloadPatternAfterStop();
    processPendingMidiProgramChange();
    updatePatternManagment();
    ffHookSeqUpdate();
}
void Sequencer::initAfterReadConfig()
{
    setExternalClockComp(mtConfig.midi.slaveClockComp);
}

void Sequencer::clearAllPatternSlots()
{
    for (strPattern& pattern : seq)
    {
        clearPattern(&pattern);
    }
}

// Plays the waiting external clock pulses until about kExternalClockBudgetUs of this audio block are spent, at least one pulse when
// any waits. What is left stays in externalClocksToPlay (tick plays it in the next blocks, handleMidiInStop drops it).
AUDIO_CORE_RAM void Sequencer::playExternalClockPulses(int nanoTicksInClockPulse)
{
    Platform* plat = TrackerImpl::getInstance()->getPlatform();
    Timer* timer = (plat != nullptr && !renderMode) ? plat->getTimer() : nullptr;   // the offline render has no real time limit
    const uint32_t startUs = (timer != nullptr) ? timer->micros() : 0;
    while (externalClocksToPlay > 0)
    {
        for (int tick = 0; tick < nanoTicksInClockPulse; tick++)
        {
            tick_uStep();
        }
        externalClocksToPlay--;
        if (timer != nullptr && externalClocksToPlay > 0 && timer->micros() - startUs > kExternalClockBudgetUs)
            break;
    }
}

AUDIO_CORE_RAM void Sequencer::tick(float intervalSeconds)
{
#ifdef TABLE_DWT
    tableDwtBlockEnd();
#endif
    seqClockUs += uint32_t(intervalSeconds * 1.0e6f + 0.5f);
    if (midiGlideMask)
    {
        midiGlideStep(uint32_t(intervalSeconds * 1.0e6f + 0.5f)); // MIDI Glide Bend: the ramps of the channels
    }
    if (strumPending)
    {
        strumService();
    }

    updateExternalClockTempo((seqtimesec_t)intervalSeconds);

    if (isSetInternalClock() || player.selectionMode)
    {
        // Integer clock, same ticks and offsets as the double accumulator it replaced (internalTickClock.h), except that the period
        // follows a swing phase toggle or a Tempo FX of a tick at once (the stock loop kept the old period to the end of the block)
        internalTickClock.advance(
          intervalSeconds,
          [this]()
          {
              return InternalTickClock::Inputs{ getCurrentTempo(),
                                                player.swing.isActive ? player.swing.getTempoCorrection() : 0.0f };
          },
          [this]() { return getTimerPeriod_us(); },
          [this](uint32_t offsetUs)
          {
              midiSetClockSubBlockOffsetUs(offsetUs);
              tick_uStep();
          });
    }
    else
    {
        midiSetClockSubBlockOffsetUs(0U);
        static const int nanoTicksInClockPulse =
          kStepsPerBeat * kuStepsInStep * kNanoStepsInUStep / kExternalClockPpqn;

        if (externalClockPulses > 0)
        {
            externalClocksToPlay += externalClockPulses + clockSignalsToCompensate;
            clockSignalsToCompensate = 0;
            externalClockPulses = 0;
        }

        // External pulses are played until about kExternalClockBudgetUs of the audio block are spent (at least one pulse), the rest stays
        // in externalClocksToPlay and is played in the next blocks in order (a pulse is always played whole, the position stays right).
        // A pulse of a dense project costs milliseconds, so a count cap alone cannot hold the block (poly-midi-isr-harden round 3). A real
        // clock is far below this (kMaxExternalBPM 999 is about 1.2 pulses per block, the start compensation adds a few once), a host
        // that floods the clock only gets the backlog played late, and the backlog itself is kept to kMaxExternalClockBacklog pulses.
        if (externalClocksToPlay > kMaxExternalClockBacklog)
            externalClocksToPlay = kMaxExternalClockBacklog;
        playExternalClockPulses(nanoTicksInClockPulse);
        ffHookSeqClockGap(*this, player.isPlay, timeWithoutClockPulse, intervalSeconds); // stopped on an external clock that sends no pulses
    }
}

/* note: returns "false" if track only has one step */
bool Sequencer::isFirstPatternStep(void)
{
    int8_t trackLength = getPatternLengthWithSel();

    if (trackLength == 0)
        return false;
    if (player.selectionMode)
        return player.globalPos == 0;

    return player.track[0].actual_pos_absolute == 0;
}

bool Sequencer::isLastPatternStep(void)
{
    int8_t currentPos = 0;
    int8_t trackLength = getPatternLengthWithSel();
    if (player.selectionMode)
    {
        currentPos = player.globalPos;
    }
    else
    {
        currentPos = player.track[0].actual_pos_absolute;
    }

    return player.endOfPattern || currentPos >= trackLength;
}

AUDIO_CORE_RAM bool Sequencer::isMetronomeApplicableForActualRecordingSource(void)
{
    return SR->recorderConfig.source == SR->sourceTypeMicLG ||
           SR->recorderConfig.source == SR->sourceTypeMicHG ||
           SR->recorderConfig.source == SR->sourceTypeLineIn

#ifdef PLATFORM_IMX
           || SR->recorderConfig.source == SR->sourceTypeUsb
#endif

      ;
}

AUDIO_CORE_RAM void Sequencer::tick_uStep(void)
{
    /*
     1 step sekwencji = 48 x uStep = 48 x 12 nanoStep(576)
     6912 nanoStep = 12 stepów
     */

    if (SR->recordInProgressFlag == 1 || player.preRecMetronomeActive)
    {
        if (isMetronomeApplicableForActualRecordingSource() || (player.preRecMetronomeActive))
        {
            if (timerTicks % kTicksInStep == 0)
            {
                bool isActiveRecordingMetronome =
                  isMetronomeActive() || (SR->waitForPreRollEnd && !isMetronomeActive());

                if ((player.preRecMetronomeActive || isActiveRecordingMetronome) &&
                    player.extRecMetronomeStep %
                        (getMetronomeDenominator() * getMetronomeNumerator()) ==
                      0)
                {
                    engine.makeMetronomeTick(1);
                }
                else if ((player.preRecMetronomeActive || isActiveRecordingMetronome) &&
                         player.extRecMetronomeStep % getMetronomeDenominator() == 0)
                {
                    engine.makeMetronomeTick(0);
                }

                player.extRecMetronomeStep++;

                int preRollLengthStep = getMetronomeDenominator() * getMetronomeNumerator();

                if (player.extRecMetronomeStep > preRollLengthStep)
                {
                    if (player.preRecMetronomeActive)
                    {
                        player.preRecMetronomeActive = 0;
                        playPattern(false); // audio was cleared when metronome preroll started
                    }

                    if (SR->recordInProgressFlag)
                    {
                        if (player.preRollMetronomeEndCalback != nullptr)
                        {
                            player.preRollMetronomeEndCalback();
                        }
                    }
                }
            }

            if (!isPlay())
            {
                timerTicks++;
            }
        }
    }
    else
    {
        player.extRecMetronomeStep = 0;
    }

    if (player.isPlay)
    {
        timerTicks++;

        if (timerTicks % 12 == 1)
        {
            inc_uStepGlobal();
            if (followchord::sourceMask)
            {
                followChordUpdate(); // before any track plays: a follower before its chord track hears this step's chord
            }
            // the FX3 / FX4 set of the playing pattern, looked up once for the 16 tracks. nullptr (the usual case) when the project switch
            // is off or the pattern has no sidecar entries: then no track touches the external RAM set
            playExtra = nullptr;
            if (fx34::enabled())
            {
                const fx34::Set* extra = fx34::setOf(currentPattern);
                if (extra && extra->n)
                    playExtra = extra;
            }
            for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
            {
                play_microStep(trackIdx);
                inc_uStep(trackIdx);
            }
        }
    }
    else
    {
        ffHookSeqStoppedTick(*this); // stopped: what a pad or MIDI note started keeps running
    }
}

AUDIO_CORE_RAM void Sequencer::play_microStep(int row)
{
    assert(row < kAllTracks);

    strPattern::strTrack& patternRow = currentPattern->track[row];
    strPlayer::strPlayerTrack& playerRow = player.track[row];

    strPlayer::strPlayerTrack::strSendStep& stepToSend = player.track[row].stepToSend;
    strPlayer::strPlayerTrack::strSendStep& stepSent = player.track[row].stepSent;

    GROOVE_STEP_START(row, playerRow); // groove tables: the length of the step that starts, a step with no length does not play

    // slots the loops below run over: the 2 of the pattern file, the 4 only while the step holds an FX in rank 2 or 3 (the 4 FX project
    // switch). Ranks 2 and 3 of the step are cleared at every step start, so without the switch this is always 2. Set again below
    // once the step is read
    int fxSlots = (stepToSend.fx[2].type | stepToSend.fx[3].type) ? kSeqFxSlots : kStepFxSlots;

    bool insTaken = false; // the note of this step is the pitch of an INS of the track to the left (set at the step start)
    bool forceFirstRollWhenNoNote = 0; // potrzebne jak rolka wchodzi jako efekt bez nuty

    if (row == 0 && playerRow.uStep == 1 && isRec())
    {
        if (isMetronomeActive() &&
            playerRow.actual_pos % (getMetronomeDenominator() * getMetronomeNumerator()) == 0)
        {
            engine.makeMetronomeTick(1);
        }
        else if (isMetronomeActive() && playerRow.actual_pos % getMetronomeDenominator() == 0)
        {
            engine.makeMetronomeTick(0);
        }
    }

    if (playerRow.uStep == 1)
    {
        // replace record: the playhead erases the armed track as it passes (before the step is read, so the old step does not sound)
        if (player.isREC && playerRow.isRecordingArmed && recReplaceOn() && !player.preRecMetronomeActive &&
            recReplaceTrack(uint8_t(row)))
            recReplaceEraseStep(uint8_t(row), playerRow.actual_pos);

        {
            const strPattern::strTrack::strStep& src = patternRow.step[playerRow.actual_pos];
            stepToSend.note = src.note;
            stepToSend.instrument = src.instrument;
            stepToSend.fx[0].type = src.fx[0].type;
            stepToSend.fx[0].value = src.fx[0].value;
            stepToSend.fx[1].type = src.fx[1].type;
            stepToSend.fx[1].value = src.fx[1].value;
            stepToSend.volume = src.volume;
            stepToSend.micromove = src.micromove;
        }
        // FX3 and FX4 (ranks 2 and 3) of the 4 FX project switch. Without the switch, or for a pattern with no sidecar, nothing of the
        // external RAM set is read here
        stepToSend.fx[2].type = stepToSend.fx[2].value = stepToSend.fx[3].type = stepToSend.fx[3].value = 0;
        if (playExtra)
        {
            fx34::Fx e[2];
            if (fx34::getStep(playExtra, uint8_t(row), playerRow.actual_pos, e))
            {
                stepToSend.fx[2].type = e[0].type;
                stepToSend.fx[2].value = e[0].value;
                stepToSend.fx[3].type = e[1].type;
                stepToSend.fx[3].value = e[1].value;
            }
        }

        // INS of the track to the left (mtSequencer_flow.inc): a step with no note of its own plays that note. The INS note is the pitch the
        // other track plays (project transpose, Part transpose and Follow chord included), so it takes no second transform here
        const bool insFree = stepToSend.note == STEP_NOTE_EMPTY;
        FLOW_INS_TAKE(row, stepToSend);
        insTaken = insFree && stepToSend.note != STEP_NOTE_EMPTY;

        if (isCustomPlayMode(row))
        {
            if (playerRow.custom_fx)
            {
                // the Performance FX takes the first empty slot, ranks 2 and 3 only with the 4 FX switch
                const int customSlots = fx34::enabled() ? kSeqFxSlots : kStepFxSlots;
                for (int slot = 0; slot < customSlots; slot++)
                {
                    if (stepToSend.fx[slot].type == fx.FX_TYPE_NONE)
                    {
                        stepToSend.fx[slot].type = playerRow.custom_fx;
                        stepToSend.fx[slot].value = playerRow.custom_fx_value;
                        break;
                    }
                }
            }
        }

        fxSlots = (stepToSend.fx[2].type | stepToSend.fx[3].type) ? kSeqFxSlots : kStepFxSlots;

        // Follow chord: the step note against the chord its chord track plays now (the pattern keeps the written note)
        if (followchord::setting.mode[row] != followchord::kOff && stepToSend.note >= 0 && !insTaken)
        {
            const uint8_t src = followchord::setting.source[row];
            stepToSend.note = followchord::mapNote(
              stepToSend.note, followchord::setting.mode[row], followchord::live.pcs[src], followchord::live.root[src]);
        }

        //		playerRow.micromove.isActive = 0;
        playerRow.cancelStep = 0;
    }

    //	******************************************************************************
    // 	odliczamy odpaloną nutę i stepa, step może zawierać kilka nut
    //	******************************************************************************

    if (playerRow.stepOpen)
    {
        playerRow.stepTimer++;

        //
        // wyłączamy nutę jeśli się skończyła
        //

        if ((playerRow.stepTimer >= playerRow.stepLength))
        {

            playerRow.stepOpen = 0;
            playerRow.roll.reset();
        }
    }
    if (playerRow.noteOpen)
    {
        playerRow.noteTimer++;
        int instrument = playerRow.stepSent.instrument;
        if ((playerRow.noteLength != -1 && playerRow.noteTimer >= playerRow.noteLength) ||
            (isTrackEngineMuted(row) &&
             (isMidiInstrument(instrument) || isSynthInstrument(instrument))))
        {
            sendNoteOff(row, &playerRow.stepSent);
            playerRow.noteOpen = 0;
        }
    }
    FF_SEQ_NNA_NOTE_ENDED(row, playerRow); // New Note Action: the parked notes end with the track's newest note

    //	**************************
    // 	wysyłamy zegar
    //	**************************

    if ((playerRow.uStep > 0) && player.isPlay && row == 0 &&
        (!player.selectionMode || player.selectionModeLooped))
    {
        if (((playerRow.uStep - 1) % 8) == 0)
            sendMidiClock();
    }

    // jeśli zbliżamy się do końca patternu, zażądaj ładowania kolejnego patternu
    // Match switchRowStep(): endOfPattern is decided on row == kAllTracks - 1 using
    // actual_pos_absolute (or actual_pos in selectionModeLooped) and the effective
    // track/performance length. Scale lead time to ~200 ms for high BPMs.
    if (playerRow.uStep == 1 && player.isPlay && row == kAllTracks - 1)
    {
        uint8_t effectiveTrackLength = currentPattern->track[0].length;
        if (player.performanceMode && isPerformanceTrack(row))
        {
            effectiveTrackLength = player.performance.trackLength[row];
        }
        if (player.performance.patternLength > -1)
        {
            effectiveTrackLength = player.performance.patternLength;
        }

        // stepPeriodMs = 15000 / BPM  =>  200 / stepPeriodMs = BPM * (200 / 15000).
        static constexpr float kPreloadLookaheadMs = 200.0f;
        static constexpr float kStepsPerMsFactor = kPreloadLookaheadMs / 15000.0f;
        int lookaheadSteps = 1 + static_cast<int>(getCurrentTempo() * kStepsPerMsFactor);

        int remainingSteps;
        if (player.selectionModeLooped)
        {
            int lastPos = std::min<int>(player.loopSelection.lastStep, effectiveTrackLength);
            remainingSteps = lastPos - playerRow.actual_pos;
        }
        else
        {
            remainingSteps = effectiveTrackLength - playerRow.actual_pos_absolute;
        }

        if (remainingSteps < lookaheadSteps)
        {
            if (player.sequencialSwitch_isArmed > 0)
            {
                uint8_t targetPattern = player.sequencialSwitch_pattern;
                if (targetPattern > 0)
                {
                    if (!canReuseCurrentPattern(targetPattern) &&
                        !newFileManager.isPatternReadyOrLoading(targetPattern))
                    {
                        loadNextPattern(targetPattern);
                    }
                    player.sequencialSwitch_loaded = true;
                }
            }
            else if (player.songMode && !player.selectionModeLooped &&
                     !ffPartsPlaying()) // a Part: assembled on the main loop, one Part ahead
            {
                uint8_t nextPattern = newFileManager.getNextSongPattern();
                if (nextPattern > 0 && !canReuseCurrentPattern(nextPattern) &&
                    !newFileManager.isPatternReadyOrLoading(nextPattern))
                {
                    loadNextPattern(nextPattern);
                }
            }
        }
    }

    if (playerRow.micromove.isActive)
    {
        playerRow.micromove.timer++;
    }

    if (playerRow.arp.isOn)
    {
        playerRow.arp.timer++;
    }

    // ************************************
    // 			jesli zmutowany albo nieaktywny(playSelection)
    //			to reszta sie nie wykonuje
    // ************************************

    if (!playerRow.isActive)
        return;
    if (isTrackEngineMuted(row))
        return;
    if (FLOW_QUIET(row)) // HOP stop: quiet to the end of the pass
        return;

    // ************************************
    // 		 PRE EFEKTY i operacje na uStep == 1
    // ************************************

    uint8_t startStep = 0;

    // the value of a Random value FX, one per pair of slots (ranks 0 and 1, ranks 2 and 3): it randomises the other slot of its own pair
    int16_t randomisedValue[2] = { -1, -1 };
    int16_t gateLength = -1;

    if (playerRow.uStep == 1)
    {

        for (int pair = 0; pair < fxSlots / 2; pair++)
        {
            const auto& slotA = stepToSend.fx[pair * 2];
            const auto& slotB = stepToSend.fx[pair * 2 + 1];
            const bool aRandom = slotA.type == fx.FX_TYPE_RANDOM_VALUE;
            if (aRandom || slotB.type == fx.FX_TYPE_RANDOM_VALUE)
            {
                const auto& rolled = aRandom ? slotB : slotA;  // the FX that gets the rolled value
                const auto& amount = aRandom ? slotA : slotB;  // the Random FX, its value is the reach
                if (ffHookSeqRandomRoll(*this, rolled.type, rolled.value, amount.value, stepToSend.instrument, rng, randomisedValue[pair]))
                {
                    continue; // Random next to a Patch FX: drawn among the filled slots of the part
                }
                int16_t lowVal = clamp<int>(rolled.value - amount.value,
                                            getFxMin(rolled.type, true),
                                            getFxMax(rolled.type, true));

                int16_t hiVal = clamp<int>(rolled.value + amount.value,
                                           getFxMin(rolled.type, true),
                                           getFxMax(rolled.type, true));

                randomisedValue[pair] = rng.range(lowVal, hiVal + 1);
            }
        }

        uint8_t atLeastOneFx = 0;
        uint8_t setBreakPattern = 0;
        uint8_t offsetValue = 0;

        // pętla na potrzeby wszechnadrzędnego FX_TYPE_CHANCE
        bool chanceEvaluated = false;
        bool condEvaluated[2] = { false, false };   // one Chance FX per pair of slots gates the other slot of its pair
        int8_t condSlot[2] = { -1, -1 }; // tracker-ff Chance FX: the slot of a failed condition, its step still plays but without the FX of the other slot
        for (int8_t fxIndex = fxSlots - 1; fxIndex >= 0; fxIndex--)
        {
            strPlayer::strPlayerTrack::strSendStep::strFx _fx = stepToSend.fx[fxIndex];

            switch (_fx.type)
            {

                case fx.FX_TYPE_CHANCE:
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    if (!chanceEvaluated)
                    {
                        chanceEvaluated = true;
                        if (!evaluateChanceFx(row, _fx.value))
                            playerRow.cancelStep = 1;
                    }

                    break;

                case fx.FX_TYPE_COND:
                    // the gate of the FX in the other slot. It does not count as an FX of the step (atLeastOneFx), a step with a
                    // note and no other FX is the same as without it
                    killFxOnSlot(row, fxIndex);

                    if (!condEvaluated[fxIndex >> 1])
                    {
                        condEvaluated[fxIndex >> 1] = true;
                        if (!evaluateChanceFx(row, _fx.value))
                            condSlot[fxIndex >> 1] = fxIndex;
                    }

                    break;
            }
        }

        for (int pair = 0; pair < fxSlots / 2; pair++)
        {
            if (condSlot[pair] >= 0 && !playerRow.cancelStep)
            {   // failed Chance FX: the note plays, the other slot of its pair is as if it were empty (every later reader of the step sees the same)
                stepToSend.fx[condSlot[pair] ^ 1].type = fx.FX_TYPE_NONE;
                stepToSend.fx[condSlot[pair] ^ 1].value = 0;
            }
        }

        // Transpose (m8g-tsp): a TSP FX on the step sets the transpose of all tracks (a step without a note sets it too), then the note moves by it
        // and by the transpose of this track in the playing Part. The ignore set (drums) keeps the written note. Only a step that plays: a muted
        // track, a HOP stop, a failed Chance or Chance FX never get here, and the Random value of the pair is the value. The tracks run one
        // after the other, so a TSP moves its own track and the tracks after it from this row on, not the tracks before it
        if (!playerRow.cancelStep)
        {
            for (int slot = 0; slot < fxSlots; slot++)
            {
                if (stepToSend.fx[slot].type == fx.FX_TYPE_TSP)
                {
                    const int v = randomisedValue[slot >> 1] != -1 ? randomisedValue[slot >> 1] : stepToSend.fx[slot].value;
                    tsp::live = int8_t(tsp::fxShift(v));
                }
            }
            if (stepToSend.note >= 0 && !insTaken)
            {
                int partShift = ffHookPartTrackTranspose(row);
                stepToSend.note = tsp::shifted(stepToSend.note, partShift, stepToSend.instrument);
            }
        }

        if (!playerRow.cancelStep)
        {
            if (isMidiInstrument(stepToSend.instrument))
            {
                if (getInstrumentMidiOffset(stepToSend.instrument) != 0)
                {
                    offsetValue =
                      map(getInstrumentMidiOffset(stepToSend.instrument) + 1, 0, 100, 1, 46);

                    playerRow.micromove.set(offsetValue);
                }
            }

            // per track groove (project.mtff track.N.groove): odd steps late by a percent of a step (positive) or the recorded micromove pulled toward
            // the grid (negative). Zero (the default, and every project without a groove key) takes exactly the stock branch
            const int8_t groove = trackGroove[row];
            if (groove == 0)
            {
                if (stepToSend.micromove >= 0)
                {
                    uint16_t micromoveVal = map(stepToSend.micromove + 1, 0, 100, 1, 48) + offsetValue;
                    playerRow.micromove.set(clamp<int>(micromoveVal, 0, 48 * 2));
                }
            }
            else
            {
                int ticks = stepToSend.micromove >= 0 ? map(stepToSend.micromove + 1, 0, 100, 1, 48) : 0;
                if (groove < 0)
                    ticks = ticks * (kGrooveMax + groove) / kGrooveMax;
                else if ((playerRow.actual_pos & 1) && stepToSend.note != STEP_NOTE_EMPTY)
                    ticks += (groove * kuStepsInStep + 50) / 100;
                if (ticks > kuStepsInStep - 1)
                    ticks = kuStepsInStep - 1; // swing never pushes a note past the next step (the stock micromove would drop it)
                ticks += offsetValue;
                if (ticks > 0)
                    playerRow.micromove.set(clamp<int>(ticks, 0, 48 * 2));
            }

            if (stepToSend.volume >= 0)
            {
                if (stepToSend.note >= 0)
                {
                    stepSent.volume = stepToSend.volume;
                }
                else if (stepToSend.note == STEP_NOTE_EMPTY && isSampleTrack(row))
                {
                    instrumentPlayer[row].setStepVelocity(stepToSend.volume);
                }
            }
            else if (stepToSend.volume == STEP_VELO_OFF)
            {
                stepToSend.volume = STEP_VELO_DEFAULT;
                stepSent.volume = STEP_VELO_DEFAULT;
                if (stepToSend.note == STEP_NOTE_EMPTY && isSampleTrack(row))
                {
                    instrumentPlayer[row].setStepVelocity(STEP_VELO_DEFAULT);
                }
            }
        }

        for (int8_t fxIndex = fxSlots - 1; fxIndex >= 0; fxIndex--)
        {
            strPlayer::strPlayerTrack::strSendStep::strFx _fx = stepToSend.fx[fxIndex];

            if (playerRow.cancelStep)
                break;

            if (randomisedValue[fxIndex >> 1] != -1)
            {
                _fx.value = randomisedValue[fxIndex >> 1];
                stepToSend.fx[fxIndex].value = _fx.value;
            }
#ifdef FEATURE_SYNTH
            if (isSynthInstrument(stepToSend.instrument) && engine.isSynthFx(_fx.type))
            {
                int synthIdx = instrumentIdxToMidiChannel(stepToSend.instrument) - 1;
                assert(!isOutOfRange(synthIdx, 0, kSynthParts - 1));

                engine.seqSynthFx(_fx.type, _fx.value, fxIndex, synthIdx);

                continue;
            }
#endif

            uint8_t ccIndex = 0;
            switch (_fx.type)
            {

                case fx.FX_TYPE_MICROMOVE:
                {
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    uint16_t micromoveVal = map(_fx.value + 1, 0, 100, 1, 48);

                    micromoveVal += offsetValue;

                    micromoveVal = clamp<int>(micromoveVal, 0, 48 * 2);

                    playerRow.micromove.set(micromoveVal);

                    break;
                }
                case fx.FX_TYPE_VOLUME:
                    if (stepToSend.note >= 0)
                    {
                        killFxOnSlot(row, fxIndex);
                        atLeastOneFx = 1;

                        if (!isSampleInstrument(stepToSend.instrument)) // a sample voice takes the V FX itself (noteOn seqFx), only MIDI and synth read the step volume
                        {
                            stepToSend.volume = _fx.value;
                            stepSent.volume = stepToSend.volume;
                        }
                    }
                    break;
                case fx.FX_TYPE_GATE_LENGTH:
                    gateLength = mapClamped<int>(_fx.value, 0, 100, 0, 47);
                    break;
#include "mtSequencer_fx_ff.inc"
                case fx.FX_TYPE_OFF:
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    if (fxIndex == playerRow.roll.fxSlot)
                    {
                        playerRow.micromove.reset();
                        playerRow.cancelStep = 0;
                        playerRow.roll.reset();
                    }
#ifdef FEATURE_SYNTH
                    if (isSynthInstrument(stepSent.instrument) && engine.isSynthFx(_fx.type))
                    {
                        int synthIdx = instrumentIdxToMidiChannel(stepSent.instrument) - 1;
                        assert(!isOutOfRange(synthIdx, 0, kSynthParts - 1));

                        engine.seqSynthFx(_fx.type, 0, fxIndex, synthIdx);
                    }
                    else
#endif
                    {
                        // the follower row of a linked stereo pair has no engine of its own: its step FX would move the right chain only
                        if (isSampleTrack(row) && !stereopairs::isFollower(row))
                        {
                            instrumentPlayer[row].seqFx(0, 0, fxIndex);
                        }
                    }

                    break;

                case fx.FX_TYPE_SEND_CC_F:
                {
                    ccIndex += 1;
                    [[fallthrough]];
                }
                case fx.FX_TYPE_SEND_CC_E:
                {
                    ccIndex += 1;
                    [[fallthrough]];
                }
                case fx.FX_TYPE_SEND_CC_D:
                {
                    ccIndex += 1;
                    [[fallthrough]];
                }
                case fx.FX_TYPE_SEND_CC_C:
                {
                    ccIndex += 1;
                    [[fallthrough]];
                }
                case fx.FX_TYPE_SEND_CC_B:
                {
                    ccIndex += 1;
                    [[fallthrough]];
                }
                case fx.FX_TYPE_SEND_CC_A:
                {
                    // todo or last used on track?
                    int instrument = stepToSend.instrument;
                    uint8_t ccChannel = 0;
                    ccChannel = instrumentIdxToMidiChannel(instrument);

                    if (ccChannel == kNoChannel)
                    {
                        continue;
                    }
                    bool isSynth = isSynthInstrument(instrument);
                    bool isMidi = isMidiInstrument(instrument);

                    if (isSynth)
                    {
                        // synth macro is handled by engine few lines above
                        assert(false);
                    }
                    else if (isMidi)
                    {
                        assert(ccIndex < std::size(mtProject.values.midiInstrument[0].ccOut));

                        ccIndex = mtProject.values.midiInstrument[ccChannel - 1].ccOut[ccIndex];

                        killFxOnSlot(row, fxIndex);
                        atLeastOneFx = 1;
                        if (ccIndex < 128)
                        {
                            sendCC(ccIndex, _fx.value, ccChannel, isSynth);
                        }
                        else if (ccIndex == MIDI_CC_SPECIAL_PC)
                        {
                            sendProgramChange(_fx.value, ccChannel, isSynth);
                        }
                        else if (ccIndex == MIDI_CC_SPECIAL_CHAN_AT)
                        {
                            sendAfterTouch(_fx.value, ccChannel, isSynth);
                        }
                        else if (ccIndex == MIDI_CC_SPECIAL_POLY_AT)
                        {
                            sendPolyPressure(stepToSend.note, _fx.value, ccChannel, isSynth);
                        }
                    }
                    else
                    {
                        continue;
                    }
                }
                break;
                case fx.FX_TYPE_MICROTUNING:
                {
                    int instrument = stepToSend.instrument;
                    bool isSynth = isSynthInstrument(instrument);
                    bool isMidi = isMidiInstrument(instrument);
                    if (isMidi || isSynth)
                    {
#if defined(PLATFORM_IMX)
                        // Tracker+ and Mini: the wheel of a synth part (stock engines and plugin engines) is 2 semitones for +-8192, so the
                        // M range is half of it to read +-1 semitone like the sample domain's fine tune (z3phyr2, 99e90c98)
                        constexpr int kSynthBendDiv = 2;
#else
                        // Original: the open parts and their plugin engines take a 1 semitone wheel (open_synth.cpp kBendRange), the full range is +-1 st
                        constexpr int kSynthBendDiv = 1;
#endif
                        const int minPitchbend = isSynth ? kMidiPitchbendMin / kSynthBendDiv : -4000;
                        const int maxPitchbend = isSynth ? kMidiPitchbendMax / kSynthBendDiv : 4000;

                        atLeastOneFx = 1;
                        killFxOnSlot(row, fxIndex);

                        sendPitchbend(mapClamped<int>((int16_t)_fx.value,
                                                      getFxMin(fx.FX_TYPE_MICROTUNING),
                                                      getFxMax(fx.FX_TYPE_MICROTUNING),
                                                      minPitchbend,
                                                      maxPitchbend),
                                      instrumentIdxToMidiChannel(instrument),
                                      isSynth);
                    }
                }
                break;

                case fx.FX_TYPE_TEMPO:
                {
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    float tempoToSet = getFxValueCorrection(fx.FX_TYPE_TEMPO, _fx.value);
                    if (_fx.value <= TEMPO_FX_STP)
                    {
                        player.tempoFx.stopAfterCurrentStep = 1;
                    }
                    else
                    {
                        player.tempoFx.set(tempoToSet);
                    }
                    break;
                }

                case fx.FX_TYPE_SWING:
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    player.swing.setSwing(_fx.value);

                    break;

                case fx.FX_TYPE_BREAK_PATTERN:
                    killFxOnSlot(row, fxIndex);
                    atLeastOneFx = 1;

                    setBreakPattern = 1;
                    player.breakPattern = 1;
                    break;

                case fx.FX_TYPE_RANDOM_VOLUME:
                    if (stepToSend.note >= 0)
                    {
                        killFxOnSlot(row, fxIndex);
                        atLeastOneFx = 1;

                        if (!isSampleInstrument(stepToSend.instrument))
                        {
                            stepToSend.volume =
                              clamp<int>(rng.range(0, _fx.value + 1), 0, 127);
                            stepSent.volume = stepToSend.volume;
                        }
                    }
                    break;

                default: break;
            }

            if (stepToSend.note == STEP_NOTE_EMPTY && !atLeastOneFx)
            {
                // wysyłam tylko fxa jeśli nie ma nuty
                switch (_fx.type)
                {
                    case fx.FX_TYPE_NONE: break;
                    case fx.FX_TYPE_COND: break; // the gate itself, its slot was handled above
                    case fx.FX_TYPE_ROLL:
                        killFxOnSlot(row, fxIndex);

                        playerRow.stepTimer = 1; // trza wyzerować na potrzeby przeliczania volume

                        if (rollValToPeriod(_fx.value) == fx.ROLL_PERIOD_NONE)
                            break;

                        forceFirstRollWhenNoNote = 1;

                        playerRow.roll.isOn = 1;
                        playerRow.roll.fxSlot = fxIndex;
                        playerRow.roll.val = _fx.value;
                        playerRow.roll.type = getRollType(_fx.value);
                        playerRow.roll.period = _fx.value;
                        playerRow.roll.volumeOption = rollValToVolumeOption(_fx.value);
                        playerRow.roll.startingVolume = -1;
                        if (playerRow.roll.volumeOption != rollVolumeOption_const)
                        {
                            playerRow.roll.length = calcStepLength(row, playerRow.actual_pos);

                            if (isSampleInstrument(stepSent.instrument) && isSampleTrack(row))
                            {
                                playerRow.roll.startingVolume =
                                  instrumentPlayer[row].getMostSignificantVolume();
                            }
                            else
                            {
                                playerRow.roll.startingVolume = stepSent.volume;
                            }
                        }

                        break;

                    case fx.FX_TYPE_ARP: playerRow.arp.reset(); break;
                    case fx.FX_TYPE_TABLE: // tracker-ff TBL (R12): the hook takes it, a stock build leaves it to the default
                        if (ffHookSeqFxOnTrack(*this, row, fxIndex, _fx.value, playerRow.noteOpen && stepSent.note >= 0, stepSent.instrument))
                            break;
                        [[fallthrough]];

                    default: killFxOnSlot(row, fxIndex);
#ifdef FEATURE_SYNTH
                        if (isSynthInstrument(stepSent.instrument) && engine.isSynthFx(_fx.type))
                        {
                            int synthIdx = instrumentIdxToMidiChannel(stepSent.instrument) - 1;
                            assert(!isOutOfRange(synthIdx, 0, kSynthParts - 1));

                            engine.seqSynthFx(_fx.type, _fx.value, fxIndex, synthIdx);
                        }
                        else
#endif
                        {
                            if (isSampleTrack(row) && !stereopairs::isFollower(row))   // see above
                            {
                                instrumentPlayer[row].seqFx(_fx.type, _fx.value, fxIndex);
                            }
                        }
                        break;
                }
            }
        }

        if (setBreakPattern && player.songMode && !ffPartsPlaying())
        {
            uint8_t nextPattern = newFileManager.getNextSongPattern();
            if (nextPattern > 0 && !canReuseCurrentPattern(nextPattern) &&
                !newFileManager.isPatternReadyOrLoading(nextPattern))
            {
                loadNextPattern(nextPattern);
            }
        }

        if (!playerRow.cancelStep)
        {
            playerRow.micromove.arm(playerRow.stepToSend);
        }
    }

    // **************************
    // 		odpalamy step?
    // **************************

    if (stepToSend.note != STEP_NOTE_EMPTY)
    {
        // !micromove
        if (!playerRow.micromove.isActive && playerRow.uStep == 1 && !playerRow.cancelStep)
        {
            startStep = 1;
            playerRow.micromove.reset();
        }
    }
    // micromove
    if (playerRow.micromove.isMicromoveReady())
    {
        playerRow.micromove.reset();
        startStep = 1;
        playerRow.stepToSend = playerRow.micromove.stepToMove;
    }

    // **************************
    // 		odpalamy stepa
    // **************************
    if (startStep && !playerRow.recOpen)
    {
        const bool glide = mtConfig.midi.glideMode != 0; // MIDI Glide (mtSequencer_glide.inc): Legato sends the old note's note-off after the new note-on
        if (playerRow.stepOpen && playerRow.stepToSend.note >= 0)
        {
            // looks weird but keeps logic from commit
            // "Send NOTE OFF to held MIDI notes on track when track muted or sample played"
            if (isMidiInstrument(playerRow.stepToSend.instrument) ||
                isSynthInstrument(playerRow.stepToSend.instrument) ||
                isMidiInstrument(playerRow.stepSent.instrument) ||
                isSynthInstrument(playerRow.stepSent.instrument))
            {
                const uint8_t nna = nnaReplaceMode(playerRow.stepSent, stepToSend);
                if (glide && midiGlideReplace(row, stepToSend, playerRow.noteOpen, nna))
                {
                    // Legato: the note-off is held back, midiGlideAfterOn sends it
                }
                else
#if SEQ_NNA
                if (nna == kNnaContinue && playerRow.noteOpen)
                {
                    nnaParkNote(row, true); // the old note keeps sounding, it is released with the track's newest note
                }
                else
#endif
                {
                    sendNoteOff(row, &playerRow.stepSent, STEP_NOTE_OFF_DEFAULT, nna == kNnaContinue ? uint8_t(kNnaRelease) : nna);
                }
            }

            playerRow.stepOpen = 0;
            playerRow.noteOpen = 0;

            playerRow.roll.reset();
            playerRow.arp.reset();
        }

        // EFEKTY WŁAŚCIWE
        for (int8_t fxIndex = fxSlots - 1; fxIndex >= 0; fxIndex--)
        {
            strPlayer::strPlayerTrack::strSendStep::strFx _fx = stepToSend.fx[fxIndex];
            strPlayer::strPlayerTrack::strSendStep::strFx _fxBis = stepToSend.fx[fxIndex ^ 1];

            if (randomisedValue[fxIndex >> 1] != -1)
                _fx.value = randomisedValue[fxIndex >> 1];

            switch (_fx.type)
            {
                case fx.FX_TYPE_ROLL:
                    killFxOnSlot(row, fxIndex);

                    if (rollValToPeriod(_fx.value) == fx.ROLL_PERIOD_NONE)
                        break;

                    playerRow.roll.isOn = 1;
                    playerRow.roll.fxSlot = fxIndex;
                    playerRow.roll.val = _fx.value;
                    playerRow.roll.type = getRollType(_fx.value);
                    playerRow.roll.period = _fx.value;
                    playerRow.roll.volumeOption = rollValToVolumeOption(_fx.value);
                    playerRow.roll.startingVolume = -1;
                    if (playerRow.roll.volumeOption != rollVolumeOption_const)
                    {
                        playerRow.roll.length = calcStepLength(row, playerRow.actual_pos);

                        if (_fxBis.type == fx.FX_TYPE_VOLUME)
                        {
                            playerRow.roll.startingVolume = _fxBis.value;
                        }
                        else
                        {
                            playerRow.roll.startingVolume = stepToSend.volume;
                        }
                    }

                    break;

                case fx.FX_TYPE_ARP:
                    if (_fxBis.type == fx.FX_TYPE_MIDI_CHORD && _fx.value > 0)
                    {
                        uint8_t value = _fx.value - 1;

                        playerRow.arp.period = value % fx.arpPeriodsCount;
                        playerRow.arp.option = value / fx.arpPeriodsCount;
                        playerRow.arp.length = arpPeriodToMicrosteps(playerRow.arp.period);
                        playerRow.arp.chord = _fxBis.value;
                        playerRow.arp.baseNote = stepToSend.note;
                        playerRow.arp.start();

                        stepToSend.note = getNextArpNote(&playerRow);

                        //					Serial.printf("arp: val: %d per %d, mode %d\n",
                        //									value,
                        //									playerRow.arp.period,
                        //									playerRow.arp.option);
                    }
                    else
                    {
                        playerRow.arp.reset();
                    }

                    break;
                case fx.FX_TYPE_RANDOM_NOTE:
                    killFxOnSlot(row, fxIndex);
                    for (uint8_t a = 0; a < 100; a++)
                    {
                        stepToSend.note =
                          clamp<int>(rng.range(stepToSend.note - _fx.value,
                                                            stepToSend.note + _fx.value + 1),
                                     0,
                                     127);
                        if (inProjectScale(uint8_t(stepToSend.note), mtProject.values.padBoardRootNote, mtProject.values.padBoardScale))
                            break;
                    }
                    break;
                case fx.FX_TYPE_RANDOM_INSTRUMENT:
                    killFxOnSlot(row, fxIndex);
                    if (isSampleInstrument(stepToSend.instrument))
                    {
                        stepToSend.instrument =
                          clamp<int>(rng.range(stepToSend.instrument - _fx.value,
                                                            stepToSend.instrument + _fx.value + 1),
                                     0,
                                     kSampleInstrumentsCount - 1);
                    }
                    else if (isMidiInstrument(stepToSend.instrument))
                    {
                        static constexpr int kMidiInstrumentStartIdx = kSampleInstrumentsCount;
                        static constexpr int kMidiInstrumentEndIdx =
                          kMidiInstrumentStartIdx + kMidiInstrumentsCount - 1;

                        stepToSend.instrument =
                          clamp<int>(rng.range(stepToSend.instrument - _fx.value,
                                                            stepToSend.instrument + _fx.value + 1),
                                     kMidiInstrumentStartIdx,
                                     kMidiInstrumentEndIdx);
                    }
                    else if (isSynthInstrument(stepToSend.instrument))
                    {
                        static constexpr int kSynthInstrumentStartIdx =
                          kSampleInstrumentsCount + kMidiInstrumentsCount;
                        static constexpr int kSynthInstrumentEndIdx =
                          kSynthInstrumentStartIdx + kSynthInstrumentsCount - 1;

                        stepToSend.instrument =
                          clamp<int>(rng.range(stepToSend.instrument - _fx.value,
                                                            stepToSend.instrument + _fx.value + 1),
                                     kSynthInstrumentStartIdx,
                                     kSynthInstrumentEndIdx);
                    }
                    break;

                default: break;
            }
        }

        // ustawiamy całego stepa
        playerRow.stepOpen = 1;
        playerRow.stepTimer = 0; // od tej pory timer liczy w górę

        // ustawiamy nute
        playerRow.noteLength = gateLength; // ustawiany z fxa, -1 to nieskonczonosc
        playerRow.noteTimer = 0;           // od tej pory timer liczy w górę

        if (player.track[row].noteOpen && !player.track[row].recOpen && stepToSend.note >= 0)
        {
            const uint8_t nna = nnaReplaceMode(playerRow.stepSent, stepToSend);
#if SEQ_NNA
            if (nna == kNnaContinue)
            {
                nnaParkNote(row, true);
                playerRow.stepOpen = 0;
                playerRow.noteOpen = 0;
            }
            else
#endif
            {
                stopOpenNoteOnTrack(row, false, nna);
            }
        }

        // jeśli rolka to nuty są krótsze od stepa
        if (playerRow.roll.isOn)
        {
            playerRow.roll.period = playerRow.roll.val;
            playerRow.noteLength = rollValToMicroSteps(playerRow.roll.period) / 2;
            playerRow.stepOpen = 1;
        }

        if (stepToSend.note >= 0)
        {
            if (playerRow.roll.type == fx.rollType_noteRandom && playerRow.roll.isOn)
            {
                playerRow.stepToSend.note =
                  clamp<int>(rng.range(playerRow.stepToSend.note - 12,
                                                    playerRow.stepToSend.note + 12 + 1),
                             0,
                             127);
            }
            if (playerRow.roll.isOn && playerRow.roll.volumeOption != rollVolumeOption_const)
            {
                uint8_t rollVelo = getRollVelo(row, &stepToSend);
                if (isSampleInstrument(stepToSend.instrument))
                {
                    // the ramp rides on the Roll's own slot. A roll that runs on from a step with no note (the Performance custom FX Roll) names a
                    // slot of that step, and this step may hold another FX there (cc5330374 writes the slot unchecked, a Delay send would turn into a V)
                    auto& rollSlot = stepToSend.fx[playerRow.roll.fxSlot];
                    if (rollSlot.type == fx.FX_TYPE_ROLL || rollSlot.type == fx.FX_TYPE_NONE)
                    {
                        rollSlot.type = fx.FX_TYPE_VOLUME;
                        rollSlot.value = rollVelo > 100 ? 100 : rollVelo;
                    }
                }
                else
                {
                    stepToSend.volume = rollVelo;
                }
            }

            if ((isMidiInstrument(stepToSend.instrument) ||
                 isSynthInstrument(stepToSend.instrument)) &&
                playerRow.tuneMidi.isActive)
            {
                stepToSend.note = clamp<int>(stepToSend.note + playerRow.tuneMidi.tune, 0, 127);
            }

            SNAP_STEP_NOTE(row, &stepToSend);
            if (glide)
            {
                midiGlideBeforeOn(row, stepToSend);
            }
            sendNoteOn(row, &stepToSend);
            if (glide)
            {
                midiGlideAfterOn();
            }

            playerRow.stepOpen = 1;
            playerRow.noteOpen = 1;
            playerRow.stepLength = 9999;

            playerRow.stepSent = playerRow.stepToSend;
            ffHookSeqNoteSent(*this, uint8_t(row), playerRow.stepSent, fxSlots); // after the note-on: the voice is reset, row 0 goes on top
        }
        else if (stepToSend.note == STEP_NOTE_OFF_DEFAULT || stepToSend.note == STEP_NOTE_OFF_CUT ||
                 stepToSend.note == STEP_NOTE_OFF_FADE)
        {

            sendNoteOff(row, &playerRow.stepSent, stepToSend.note);
            FF_SEQ_NNA_FLUSH_TRACK(row); // Off, Cut and Fade steps end the parked notes too
            // an Off, Cut or Fade step leaves the table running (user 2026-11-20): a Loop table plays on through the release, a Once table
            // ends on its own. The next note, a TBL 0 and Stop end it
            playerRow.noteOpen = 0;
            playerRow.stepOpen = 0;
            playerRow.roll.reset();

            playerRow.stepSent = playerRow.stepToSend;
        }
    }

    // **************************
    // 		kontynuowanie nuty
    // **************************
    if (playerRow.stepSent.note != STEP_NOTE_EMPTY && playerRow.performanceStepRepeater != 0)
    {
        uint16_t period = stutterValToPeriod(playerRow.performanceStepRepeater);
        if (period)
        {
            if ((playerRow.stepTimer % period) == 1)
            {
                playerRow.stepToSend = playerRow.stepSent;

                if ((isMidiInstrument(stepToSend.instrument) ||
                     isSynthInstrument(stepToSend.instrument)) &&
                    playerRow.tuneMidi.isActive)
                {
                    stepToSend.note = clamp<int>(stepToSend.note + playerRow.tuneMidi.tune, 0, 127);
                }

                if (player.track[row].noteOpen)
                {
                    stopOpenNoteOnTrack(row, true);
                }

                SNAP_STEP_NOTE(row, &playerRow.stepToSend);
                sendNoteOn(row, &playerRow.stepToSend);
                playerRow.noteOpen = 1;
                playerRow.noteTimer = 0;

                playerRow.stepSent = playerRow.stepToSend;
                ffHookSeqNoteRepeated(*this, row, playerRow.stepSent);
            }
        }
    }

    // getChordBitmask(playerRow.arp.chord)
    else if (playerRow.stepOpen && playerRow.arp.isOn)
    {
        if (playerRow.arp.timer >= playerRow.arp.length)
        {
            playerRow.arp.timer = 0;

            playerRow.stepToSend = playerRow.stepSent;
            playerRow.stepToSend.note = playerRow.arp.baseNote;

            playerRow.stepToSend.note = getNextArpNote(&playerRow);

            if (playerRow.noteOpen)
            {
                sendNoteOff(row, &playerRow.stepSent);
            }

            if ((isMidiInstrument(stepToSend.instrument) ||
                 isSynthInstrument(stepToSend.instrument)) &&
                playerRow.tuneMidi.isActive)
            {
                stepToSend.note = clamp<int>(stepToSend.note + playerRow.tuneMidi.tune, 0, 127);
            }

            if (player.track[row].noteOpen)
            {
                stopOpenNoteOnTrack(row, true);
            }
            SNAP_STEP_NOTE(row, &playerRow.stepToSend);
            sendNoteOn(row, &playerRow.stepToSend);
            playerRow.noteOpen = 1;
            playerRow.noteTimer = 0;

            playerRow.stepSent = playerRow.stepToSend;
            ffHookSeqNoteRepeated(*this, row, playerRow.stepSent);
        }
    }
    // rolka z patternu
    else if (playerRow.stepOpen && playerRow.roll.isOn)
    {
        if (playerRow.roll.period != fx.ROLL_PERIOD_NONE)
        {
            // sprawdzamy timer microstepów, czy jest wielokrotrością rolki
            uint16_t microsteps = rollValToMicroSteps(playerRow.roll.period);
            if (microsteps)
            {
                if (((playerRow.stepTimer % microsteps) == 1) &&
                    (playerRow.stepTimer != 1 || forceFirstRollWhenNoNote))
                {
                    playerRow.stepContRoll = playerRow.stepSent;

                    playerRow.noteLength = rollValToMicroSteps(playerRow.roll.period) / 2;

                    if (playerRow.roll.type == fx.rollType_noteUp)
                    {
                        playerRow.stepContRoll.note =
                          clamp<int>(playerRow.stepContRoll.note + 1, 0, 127);
                    }
                    else if (playerRow.roll.type == fx.rollType_noteDown)
                    {
                        playerRow.stepContRoll.note =
                          clamp<int>(playerRow.stepContRoll.note - 1, 0, 127);
                    }
                    else if (playerRow.roll.type == fx.rollType_noteRandom)
                    {
                        playerRow.stepContRoll.note =
                          clamp<int>(rng.range(playerRow.stepContRoll.note - 12,
                                                            playerRow.stepContRoll.note + 12 + 1),
                                     0,
                                     127);
                    }

                    if (playerRow.roll.isOn &&
                        playerRow.roll.volumeOption != rollVolumeOption_const)
                    {
                        uint8_t rollVelo = getRollVelo(row, &playerRow.stepContRoll);
                        if (isSampleInstrument(playerRow.stepContRoll.instrument))
                        {
                            // the step the roll runs on may hold another FX in the slot the roll named (see the first note of the roll above)
                            auto& fxItem = playerRow.stepContRoll.fx[playerRow.roll.fxSlot];
                            if (fxItem.type == fx.FX_TYPE_ROLL || fxItem.type == fx.FX_TYPE_VOLUME ||
                                fxItem.type == fx.FX_TYPE_NONE)
                            {
                                fxItem.type = fx.FX_TYPE_VOLUME;
                                fxItem.value = rollVelo > 100 ? 100 : rollVelo;
                            }
                        }
                        else
                        {
                            playerRow.stepContRoll.volume = rollVelo > 127 ? 127 : rollVelo;
                        }
                    }

                    if ((isMidiInstrument(stepToSend.instrument) ||
                         isSynthInstrument(stepToSend.instrument)) &&
                        playerRow.tuneMidi.isActive)
                    {
                        stepToSend.note =
                          clamp<int>(stepToSend.note + playerRow.tuneMidi.tune, 0, 127);
                    }

                    if (player.track[row].noteOpen)
                    {
                        stopOpenNoteOnTrack(row, true);
                    }
                    SNAP_ROLL_NOTE(row, &playerRow.stepContRoll, playerRow.roll.type);
                    sendNoteOn(row, &playerRow.stepContRoll);
                    playerRow.noteOpen = 1;
                    playerRow.noteTimer = 0;

                    playerRow.stepSent = playerRow.stepContRoll;
                    ffHookSeqNoteRepeated(*this, row, playerRow.stepContRoll);
                }
            }
        }
    }
    ffHookSeqTrackTick(*this, row); // the track's table: one more uStep
}

// Follow chord: the chord of every chord track that starts a step now (uStep 1, as play_microStep reads it). A note step sets the chord:
// its MIDI Chord FX, else the chord type of the previous chord step (major before the first). With no chord known yet (Play just
// started) the last note step at or before the position counts, the pattern wrapping round, so Play from any step hears its chord.
void Sequencer::followChordUpdate()
{
    for (int t = 0; t < kAllTracks; t++)
    {
        if (!((followchord::sourceMask >> t) & 1) || player.track[t].uStep != 1)
        {
            continue;
        }
        const strPattern::strTrack& tr = currentPattern->track[t];
        const int len = clamp<int>(tr.length, 0, MAXSTEP) + 1;
        const int pos = player.track[t].actual_pos;
        const int looks = followchord::live.pcs[t] ? 1 : len;
        for (int i = 0; i < looks; i++)
        {
            const strPattern::strTrack::strStep& st = tr.step[((pos - i) % len + len) % len];
            if (st.note < 0)
            {
                continue;
            }
            uint8_t type = followchord::live.pcs[t] ? followchord::live.lastType[t] : followchord::kMajorTriad;
            for (int f = 0; f < 2; f++)
            {
                if (st.fx[f].type == fx.FX_TYPE_MIDI_CHORD)
                {
                    type = st.fx[f].value;
                }
            }
            if (fx34::enabled())
            {   // a chord in FX3 or FX4
                fx34::Fx e[2];
                if (fx34::getStep(fx34::setOf(currentPattern), uint8_t(t), uint8_t(((pos - i) % len + len) % len), e))
                {
                    for (int f = 0; f < 2; f++)
                        if (e[f].type == fx.FX_TYPE_MIDI_CHORD)
                            type = e[f].value;
                }
            }
            followchord::live.lastType[t] = type;
            followchord::live.pcs[t] = followchord::chordPitchClasses(st.note, type);
            followchord::live.root[t] = followchord::chordRoot(st.note, type);
            break;
        }
    }
}

// The key offsets of the chord mask, bottom up. In a tuning with fewer than 12 notes two semitones can land on one key: it is played once
static uint8_t chordOffsets(uint16_t mask, int16_t* out)
{
    uint8_t cnt = 0;
    for (uint8_t a = 0; a < CHORD_FOR_MAX; a++)
    {
        const int16_t k = tuning::chordStep(a);
        if ((mask & (0x0001 << a)) && (cnt == 0 || out[cnt - 1] != k))
            out[cnt++] = k;
    }
    return cnt;
}

// The Arp walks the 12 semitone positions of the chord mask. In a tuning of fewer than 12 notes a position whose key a lower position of the mask already has is
// skipped, so a key reached twice in one cycle plays once, as in a chord. 12 notes or more: never a duplicate
static bool arpKeyRepeated(uint16_t mask, uint16_t pos)
{
    if (tuning::cfg.n >= 12)
        return false;
    const int k = tuning::chordStep(pos);
    for (uint16_t q = 0; q < pos; q++)
        if ((mask & (0x0001 << q)) && tuning::chordStep(q) == k)
            return true;
    return false;
}

AUDIO_CORE_RAM uint8_t Sequencer::getNextArpNote(strPlayer::strPlayerTrack* playerRow)
{
    int16_t noteToRet = playerRow->arp.baseNote;
    uint16_t chordBitmask = getChordBitmaskForArp(playerRow->arp.chord);

    switch (playerRow->arp.option)
    {
        case fx.arpOption_up:

            for (uint8_t a = 0; a < 12; a++)
            {
                uint16_t posInBitmaskToCheck = (playerRow->arp.nextPosInBitmask + a) % 12;

                if ((chordBitmask & (0x0001 << posInBitmaskToCheck)) &&
                    !arpKeyRepeated(chordBitmask, posInBitmaskToCheck))
                {
                    noteToRet = playerRow->arp.baseNote + tuning::chordStep(posInBitmaskToCheck);
                    playerRow->arp.nextPosInBitmask = posInBitmaskToCheck + 1;
                    break;
                }
            }

            break;

        case fx.arpOption_down:

            for (int8_t a = 0; a < 12; a++)
            {
                int16_t posInBitmaskToCheck = (playerRow->arp.nextPosInBitmask - a + 12) % 12;

                if ((chordBitmask & (0x0001 << posInBitmaskToCheck)) &&
                    !arpKeyRepeated(chordBitmask, posInBitmaskToCheck))
                {
                    noteToRet = playerRow->arp.baseNote + tuning::chordStep(posInBitmaskToCheck);
                    playerRow->arp.nextPosInBitmask = (int16_t)(posInBitmaskToCheck - 1 + 12) % 12;
                    break;
                }
            }

            break;

        case fx.arpOption_random:
        {
            int16_t posInBitmaskToCheck =
              (playerRow->arp.nextPosInBitmask + rng.range(0, 11) + 12) % 12;

            for (uint8_t a = 0; a < 12; a++)
            {
                if ((chordBitmask & (0x0001 << posInBitmaskToCheck)) &&
                    !arpKeyRepeated(chordBitmask, posInBitmaskToCheck))
                {
                    noteToRet = playerRow->arp.baseNote + tuning::chordStep(posInBitmaskToCheck);
                    playerRow->arp.nextPosInBitmask = (int16_t)(posInBitmaskToCheck + 1 + 12) % 12;
                    break;
                }
                posInBitmaskToCheck = (posInBitmaskToCheck + 1) % 12;
            }

            break;
        }

        default: break;
    }

    return clamp<int>(noteToRet, 0, 127);
}

void Sequencer::setStepRepeater(uint8_t track, int8_t stepRepeat)
{
    player.track[track].performanceStepRepeater = stepRepeat;
}
void Sequencer::setPerformancePlayMode(uint8_t track, int8_t playmode)
{
    // The value indexes the custom play orders. Stored performance values are
    // loaded from the project and the config without the range of their effect.
    player.track[track].performancePlayMode =
      clamp<int>(playmode, PLAYMODE_MIN, PLAYMODE_CUSTOM_20);
}

// zamienia fx val na enRollPeriod
AUDIO_CORE_RAM int8_t Sequencer::rollValToPeriod(int8_t rollVal)
{
    return rollVal % (fx.ROLL_PERIOD_MAX + 1);
}

AUDIO_CORE_RAM uint16_t Sequencer::arpPeriodToMicrosteps(int8_t period)
{
    switch (period)
    {
        case fx.arpPeriod_8: return 8 * 48;
        case fx.arpPeriod_6: return 6 * 48;
        case fx.arpPeriod_4: return 4 * 48;
        case fx.arpPeriod_3: return 3 * 48;
        case fx.arpPeriod_2: return 2 * 48;
        case fx.arpPeriod_1: return 1 * 48;

        case fx.arpPeriod_1_2: return 48 / 2;
        case fx.arpPeriod_1_3: return 48 / 3;
        case fx.arpPeriod_1_4: return 48 / 4;
        case fx.arpPeriod_1_6: return 48 / 6;
        case fx.arpPeriod_1_8: return 48 / 8;

        default: return 48;
    }
}
uint16_t Sequencer::rollValToMicroSteps(int8_t rollVal)
{

    rollVal = rollVal % (fx.ROLL_PERIOD_MAX + 1);
    switch (rollVal)
    {
        case fx.ROLL_PERIOD_NONE: return 0;
        case fx.ROLL_PERIOD_1_1: return 48;
        case fx.ROLL_PERIOD_1_2: return 24;
        case fx.ROLL_PERIOD_1_3: return 16;
        case fx.ROLL_PERIOD_1_4: return 12;
        case fx.ROLL_PERIOD_1_6: return 8;
        case fx.ROLL_PERIOD_1_8: return 6;
        case fx.ROLL_PERIOD_1_12: return 4;
        case fx.ROLL_PERIOD_1_16: return 3;
        default: return 0;
    }
    return 0;
}

uint16_t Sequencer::stutterValToPeriod(int8_t rollVal)
{

    rollVal = rollVal % (fx.STUTTER_PERIOD_MAX + 1);
    switch (rollVal)
    {
        case fx.STUTTER_PERIOD_NONE: return 0;

        case fx.STUTTER_PERIOD_16_1: return 16 * 48;
        case fx.STUTTER_PERIOD_12_1: return 12 * 48;
        case fx.STUTTER_PERIOD_8_1: return 8 * 48;
        case fx.STUTTER_PERIOD_6_1: return 6 * 48;
        case fx.STUTTER_PERIOD_4_1: return 4 * 48;
        case fx.STUTTER_PERIOD_3_1: return 3 * 48;
        case fx.STUTTER_PERIOD_2_1: return 2 * 48;

        case fx.STUTTER_PERIOD_1_1: return 48;
        case fx.STUTTER_PERIOD_1_2: return 24;
        case fx.STUTTER_PERIOD_1_3: return 16;
        case fx.STUTTER_PERIOD_1_4: return 12;
        case fx.STUTTER_PERIOD_1_6: return 8;
        case fx.STUTTER_PERIOD_1_8: return 6;
        case fx.STUTTER_PERIOD_1_12: return 4;
        case fx.STUTTER_PERIOD_1_16: return 3;
        default: return 0;
    }
    return 0;
}

void Sequencer::play(void)
{
    play(0);
}
AUDIO_CORE_RAM void Sequencer::play(uint8_t fromPos)
{
    fromPos = clamp<int>(fromPos, 0, MAXSTEP);

    LOGF("sequencer play from step %d (%s mode)\n", fromPos, player.songMode ? "song" : "pattern");

    if (!(isRec() && isPreRollConfigOn()))
    {
        stopAllOpenNotes();
    }

    songTimer.start();

    // every Play starts a fresh audio load reading (max, overruns, the synth's governor and admission counters)
    Profiler::getInstance()->resetMeasuringAudio();
    FF_SEQ_PLAY_RESET_LOAD();

    engine.endAllFx();

    reset_actual_pos();
    resetChanceState();
    followchord::resetLive();
    tsp::resetLive();

    player.isStop = 0;
    player.isPlay = 1;
    timerTicks = 1;
    internalTickClock.reset();

    player.uStep = 1;
    player.globalPos = fromPos;
    for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        player.track[trackIdx].uStep = 1;
        // polymeter: a shorter track starts where it would be after fromPos steps from the top
        player.track[trackIdx].actual_pos =
          isPolymeter(currentPattern) ? fromPos % (getTrackLastStep(currentPattern, trackIdx) + 1) : fromPos;
        player.track[trackIdx].actual_pos_absolute = fromPos;
        FF_SEQ_SNAP_PLAY_FROM(trackIdx); // Play from the cursor: the Snap FX above it already holds

        if (isCustomPlayMode(trackIdx))
        {
            applyRowCustomFx(trackIdx, fromPos);
        }
    }

    sendMidiStart();
}

void Sequencer::playSelection(bool looped) // potrzebuje aktualnego zaznaczenia
{
    if (player.isPlay && !player.selectionMode)
        return;

    if (!isSelectionCorrect(&selection))
    {
        assert(false);
        return;
    }

    songTimer.start();

    player.loopSelection = selection;

    songTimer.start();
    engine.endAllFx();

    reset_actual_pos();
    resetChanceState();
    for (uint8_t trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        player.track[trackIdx].uStep = 1;
        player.track[trackIdx].actual_pos = player.loopSelection.firstStep;
        player.track[trackIdx].actual_pos_absolute = player.loopSelection.firstStep;
        player.track[trackIdx].isActive = 0;
    }

    for (uint8_t a = player.loopSelection.firstTrack; a <= player.loopSelection.lastTrack; a++)
    {
        player.track[a].isActive = 1;
    }

    player.songMode = 0;
    player.selectionMode = 1;
    player.selectionModeLooped = looped;
    player.selectionModeLastStep = player.loopSelection.lastStep;

    timerTicks = 1;

    player.uStep = 1;

    player.globalPos = player.loopSelection.firstStep;

    player.isStop = 0;
    player.isPlay = 1;

    if (looped)
    {
        sendMidiStart();
    }
}

float Sequencer::getPlaySelectionProgress(void) // potrzebuje aktualnego zaznaczenia
{
    if (player.selectionMode && isSelectionCorrect(&selection))
    {
        strSelection* s = &selection;
        float retVal =
          (float(player.globalPos - s->firstStep) / float(s->lastStep - s->firstStep)) * 100.0f;
        return clamp(retVal, 0.0f, 100.0f);
    }
    else
    {
        return 0.0f;
    }
}

void Sequencer::playPattern()
{
    playPattern(0);
}

AUDIO_CORE_RAM void Sequencer::playPattern(uint8_t fromPos)
{
    player.songMode = 0;
    play(fromPos);
}

void Sequencer::playSong(void)
{
    FF_SEQ_PARTS_PLAY_SONG_OR_RETURN(); // the Song screen is in its Parts view: Play Song and the Song export play the Parts list
    playSongFromPosition(0);
}

#include "mtSequencer_parts.inc"

void Sequencer::playSongFromPosition(uint8_t fromPos)
{
    uint8_t patternToStart = newFileManager.getSongPattern(fromPos);
    uint8_t currentPatternIdx = mtProject.values.actualPattern;

    newFileManager.saveWorkspacePatternNow(currentPatternIdx);

    if (patternToStart != currentPatternIdx)
    {
        newFileManager.loadWorkspacePatternNow(patternToStart);
        DISABLE_GLOBAL_INTERRUPTS();
        newFileManager.setSongPos(fromPos);
        switchRamPatternsNow();
        ENABLE_GLOBAL_INTERRUPTS();
    }
    else
    {
        newFileManager.setSongPos(fromPos);
    }

    player.songMode = 1;
    play();
}

void Sequencer::loopCurrentPattern(uint8_t songPos)
{
    if (player.isPlay == 0)
    {
        playSongFromPosition(songPos);
    }

    DISABLE_GLOBAL_INTERRUPTS();
    newFileManager.setSongPos(songPos);
    player.songMode = 0;
    ENABLE_GLOBAL_INTERRUPTS();
}

void Sequencer::continueSong(uint8_t songPos)
{
    if (player.isPlay == 0)
    {
        playSongFromPosition(songPos);
        return;
    }

    DISABLE_GLOBAL_INTERRUPTS();
    newFileManager.setSongPos(songPos);
    player.songMode = 1;
    ENABLE_GLOBAL_INTERRUPTS();
}

AUDIO_CORE_RAM_COLD void Sequencer::stopAllMidiOpenNotes(void)
{
    for (uint8_t trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        int instrument = player.track[trackIdx].stepSent.instrument;
        if (isMidiInstrument(instrument) || isSynthInstrument(instrument))
        {
            sendNoteOff(trackIdx, &player.track[trackIdx].stepSent);
        }
    }
}

void Sequencer::stopAllOpenNotes(void)
{
    for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        stopOpenNoteOnTrack(trackIdx);
    }
    liveRecHeldNotesCount = 0;
    recJoin.count = 0;
    FF_SEQ_NNA_FLUSH_ALL(); // Stop, Play, record start and the other callers: no parked note survives (stopOpenNoteOnTrack skips idle tracks)
}

void Sequencer::stopOpenNoteOnTrack(int track, bool leaveStepOpen, uint8_t endMode)
{
    assert(track >= 0);
    assert(track < kAllTracks);

    if (player.track[track].recOpen || player.track[track].stepOpen || player.track[track].noteOpen)
    {
        player.track[track].stepOpen = leaveStepOpen;
        player.track[track].noteOpen = 0;
        player.track[track].recOpen = 0;
        sendNoteOff(track, &player.track[track].stepSent, STEP_NOTE_OFF_DEFAULT, endMode);
        if (!leaveStepOpen)
        {
            FF_SEQ_NNA_FLUSH_TRACK(track); // the track's newest note ends (Stop, clear, record, pattern edit, a replace that is not Continue)
        }
    }
}

#include "mtSequencer_nna.inc"
#include "mtSequencer_glide.inc"

AUDIO_CORE_RAM_COLD void Sequencer::stopManualNotes(void)
{
    for (uint8_t tr = 0; tr < kAllTracks; tr++)
    {
        if (player.track[tr].noteOpen && player.track[tr].recOpen)
        {
            int instrument = player.track[tr].stepSent.instrument;
            bool isMidi = isMidiInstrument(instrument);
            bool isSynth = isSynthInstrument(instrument);

            if (isMidi || isSynth)
            {
                sendMidiNoteOff(player.track[tr].stepSent.note,
                                0,
                                instrumentIdxToMidiChannel(instrument),
                                isSynth);
            }
            else if (isSampleTrack(tr))
            {
                instrumentPlayer[tr].noteOff();
            }
            player.track[tr].noteOpen = 0;
            player.track[tr].recOpen = 0;
            player.track[tr].noteSource = -1;
        }
    }
}

void Sequencer::stop(void)
{
    stop(StopContext::mainLoop);
}

void Sequencer::stop(StopContext context)
{
    LOG("sequencer stop");

    songTimer.stop();
    // The teardown and the end of play are one step for the audio interrupt: tick() steps the MIDI Glide ramps and the FX on the same state
    // while isPlay is 1, so a ramp could end twice or start again after the clear (finding 6). Nested masks count, the audio callback's own
    // stop is fine too
    DISABLE_AUDIO_INTERRUPTS();
    strumCancel(-1); // before the note-offs: no strummed note may start after them
    stopAllOpenNotes();
    FF_SEQ_NNA_STOP(); // D11: Stop leaves no gated voice, whatever the New Note Action did with the notes
    midiGlideClearAll(); // MIDI Glide Bend: the wheels back to the centre
    FF_HOST_PREEMPT(FF_PREEMPT_SEQ_STOP);
    djf::clearSeq();   // m8g-djf: the DJ filter goes back to its MIDI knob
    trackeq::resetLive();   // gapfill-g6: the EQ bank FX lets go, every track plays the bank of the Track EQ page again
    sendfx::clearSeq();     // gapfill-g12: delay, reverb and return volumes back to the project's values
    cancelFxes();

    player.isPlay = 0;
    player.isStop = 1;
    ENABLE_AUDIO_INTERRUPTS();
    player.isREC = 0;
    player.startRecOnExtClk = 0;

    player.uStep = 0;
    player.selectionMode = false;
    player.selectionModeLooped = false;

    player.swing.resetSwing();

    player.preRecMetronomeActive = 0;

    player.breakPattern = 0;

    timerTicks = 0;
    internalTickClock.reset();

    if (player.onPatternOrSelectionEnd == cbkTurnOffPerformanceMode)
    {
        player.onPatternOrSelectionEnd();
        if (sequencialSwitch_GetNext() > 0)
        {
            if (context == StopContext::audioCallback)
            {
                player.reloadPatternAfterStop = true;
            }
            else
            {
                newFileManager.loadWorkspacePatternNow(mtProject.values.actualPattern);
                sequencer.switchRamPatternsNow();
            }
        }
    }
    player.onGlobalStep = nullCallback;

    sequencialSwitch_Reset();

    for (int a = 0; a < kAllTracks; a++)
    {
        player.track[a].uStep = 0;

        player.track[a].roll.isOn = 0;
        player.track[a].isActive = 1;

        player.track[a].stepSent.note = STEP_NOTE_EMPTY;
    }

    reset_actual_pos();
    resetChanceState();

    player.tempoFx.reset();

    sendMidiStop();

    patternEditor.refreshEditStateFromOutsideModule();

    for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        player.track[trackIdx].stepSent.note = STEP_NOTE_EMPTY;
    }
}

void Sequencer::reloadPatternAfterStop()
{
    if (!player.reloadPatternAfterStop)
    {
        return;
    }
    player.reloadPatternAfterStop = false;

    newFileManager.loadWorkspacePatternNow(mtProject.values.actualPattern);
    // Playback may have been started again since the stop.
    DISABLE_GLOBAL_INTERRUPTS();
    switchRamPatternsNow();
    ENABLE_GLOBAL_INTERRUPTS();
}

// A MIDI Program Change arrives in the audio interrupt (midiUpdate), where a stopped sequencer must not load a pattern from the card. The
// request waits for the main loop (update)
void Sequencer::requestStoppedPatternSwitch(uint8_t patternNumber)
{
    player.midiProgramChange_pendingStoppedPattern =
      clamp<int>(patternNumber, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);
}

void Sequencer::processPendingMidiProgramChange()
{
    if (player.midiProgramChange_pendingStoppedPattern == 0)
    {
        return;
    }

    if (newFileManager.getStatus() != fmIdle)
    {
        return;
    }

    DISABLE_GLOBAL_INTERRUPTS();
    uint8_t targetPattern = player.midiProgramChange_pendingStoppedPattern;
    player.midiProgramChange_pendingStoppedPattern = 0;
    ENABLE_GLOBAL_INTERRUPTS();

    if (targetPattern == 0)
    {
        return;
    }

    if (isPlay())
    {
        sequencialSwitch_queuePattern(targetPattern);
        return;
    }

    sequencialSwitch_Reset();
    setOnGlobalStep(nullCallback);

    if (targetPattern == mtProject.values.actualPattern)
    {
        return;
    }

    if (mtInterface.isPatternScreenActive())
    {
        patternEditor.setActualPattern(targetPattern);
    }
    else
    {
        if (getSeqState() != SEQ_STATE_PLAY_PERFORMANCE)
        {
            newFileManager.saveWorkspacePatternNow(mtProject.values.actualPattern);
        }

        mtProject.values.actualPattern = targetPattern;
        newFileManager.loadWorkspacePatternNow(mtProject.values.actualPattern);

        DISABLE_GLOBAL_INTERRUPTS();
        switchRamPatternsNow();
        ENABLE_GLOBAL_INTERRUPTS();

        if (mtInterface.isPerformanceModeScreenActive())
        {
            for (uint8_t a = 0; a < kPerformanceTracks; a++)
            {
                mtProject.perfTracksPatterns[a] = mtProject.values.actualPattern;
            }
            PM->refreshTrackPattern = 1;
        }
    }
}

void Sequencer::updatePatternManagment()
{
    static bool last_isPlay = false;

    if (isPlay() != last_isPlay)
    {
        if (!isPlay())
        {
            for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
            {
                if (isPerformanceMode())
                {
                    if (player.track[trackIdx].performanceSourcePattern != -1)
                    {
                        setTrackToLoadOnSwitch(trackIdx,
                                               player.track[trackIdx].performanceSourcePattern);
                        switchPerformanceTrackNow(trackIdx);
                    }
                }
                else
                {
                    player.track[trackIdx].performanceSourcePattern = -1;
                }
            }
        }

        last_isPlay = isPlay();
    }
}

bool Sequencer::startRecOnExtClk_Active(void)
{
    return player.startRecOnExtClk;
}
void Sequencer::startRecOnExtClk_Reset(void)
{
    player.startRecOnExtClk = 0;
}
void Sequencer::recStart(void)
{
    if (!player.isREC && recReplaceOn())
    {
        newFileManager.storePatternUndoRevision(); // the whole take is one undo step: the first erase comes before the first note
        memset(recKeepStep, 0, sizeof(recKeepStep));
    }
    player.isREC = 1;
    stopAllOpenNotes();

    if (!isSetInternalClock())
    {
        player.startRecOnExtClk = 1;
    }

    if (isPreRollConfigOn() && isSetInternalClock())
    {
        engine.endAllFx();
        reset_actual_pos();
        resetChanceState();
        player.preRecMetronomeActive = 1;
        showPreRollPopup();
    }
    else
    {
        if (isSetInternalClock())
        {
            playPattern();
        }
    }
}

void Sequencer::showPreRollPopup()
{
    uint8_t stepSec = (uint8_t)clamp<>(
      ((float)getMetronomeNumerator() * (float)getMetronomeDenominator() * getStepPeriodMs()) /
        1000.0f,
      0.0f,
      (float)std::numeric_limits<uint8_t>::max());

    mtPopups.show(0, "Counting in", std::max<uint8_t>(1, stepSec));
}

void Sequencer::recEnable(bool enable)
{
    if (enable && !player.isREC && recReplaceOn())
    {
        newFileManager.storePatternUndoRevision();
        memset(recKeepStep, 0, sizeof(recKeepStep));
    }
    player.isREC = enable;
    if (!enable)
    {
        liveRecHeldNotesCount = 0;
        recJoin.count = 0;
    }
}

AUDIO_CORE_RAM uint8_t Sequencer::isCustomPlayMode(uint8_t row)
{
    return player.performanceMode && player.track[row].performancePlayMode >= PLAYMODE_CUSTOM_1;
}

void Sequencer::switchRowStep(uint8_t row) // przełączamy stepy w zależności od trybu grania
{
    assert(row < kAllTracks);
    FLOW_STEP_BEGIN(row); // a HOP stop asked on the step that ends now

    int8_t playMode = PLAYMODE_FORWARD;
    // length => lastStepIndex
    uint8_t trackLength = currentPattern->track[0].length;

    if (row == kAllTracks - 1) // operacje dla ostatniego
    {
        player.swing.toogle();

        if (player.tempoFx.stopAfterCurrentStep)
        {
            player.tempoFx.reset();

            // if exporting end export here
            if (player.onPatternOrSelectionEnd == cbkSetCurrentExporterOnLastStep ||
                player.onSongEnd == cbkSetCurrentExporterOnLastStep)
            {
                cbkEndExporterNow();
                return;
            }

            stop(StopContext::audioCallback);
            return;
        }
    }

    // the track's own length (polymeter): the step of this track wraps on it, the pattern end stays on trackLength.
    // Equal to trackLength in an unmarked pattern, in performance mode and while a selection loops.
    uint8_t rowLength = trackLength;

    if (player.performanceMode && isPerformanceTrack(row))
    {
        playMode = player.track[row].performancePlayMode;
        trackLength = player.performance.trackLength[row];
        rowLength = trackLength;
    }
    else if (!player.selectionModeLooped)
    {
        rowLength = getTrackLastStep(currentPattern, row);
    }

    if (player.performance.patternLength > -1)
    {
        trackLength = player.performance.patternLength;
        rowLength = trackLength;
    }

    player.endOfPattern = false;
    switch (playMode)
    {
        case PLAYMODE_FORWARD:
        {
            int startPos = player.selectionModeLooped ? player.loopSelection.firstStep : 0;
            int lastPos = player.selectionModeLooped
                            ? std::min(player.loopSelection.lastStep, trackLength)
                            : trackLength;
            int rowLastPos = player.selectionModeLooped ? lastPos : rowLength;

            // check if length was changed meantime
            if (player.selectionModeLooped && lastPos < player.loopSelection.firstStep)
            {
                stop(StopContext::audioCallback);
                return;
            }

            player.track[row].actual_pos_absolute++;

            if ((player.track[row].actual_pos_absolute > lastPos) || (player.breakPattern))
            {
                player.track[row].actual_pos_absolute = startPos;
                if (row == kAllTracks - 1)
                {
                    player.endOfPattern = true;
                }
                player.track[row].actual_pos_absolute = 0;
            }

            player.track[row].actual_pos++;
            // HOP (a jump into the next pass of the track) and RMX (the play head set by another track), see mtSequencer_flow.inc. A pattern break wins
            if (!FLOW_JUMP(row, startPos, rowLastPos) && ((player.track[row].actual_pos > rowLastPos) || (player.breakPattern)))
            {
                player.track[row].actual_pos = startPos;
                player.track[row].passCount++;
                SNAP_FX_RESET(row); // a loop of the pattern or of the selection

                if (player.track[row].performanceSourcePattern != -1)
                {
                    switchPerformanceTrackNow(row);
                    cancelFxes(row);

                    player.track[row].performanceSourcePattern = -1;
                }

                if (row == kAllTracks - 1)
                {
                    player.endOfPattern = true;
                }
            }
        }
        break;
        case PLAYMODE_BACKWARD:

            player.track[row].actual_pos_absolute++;
            if ((player.track[row].actual_pos_absolute > trackLength) || (player.breakPattern))
            {
                player.track[row].actual_pos_absolute = 0;
                if (row == kAllTracks - 1)
                {
                    player.endOfPattern = true;
                }
            }

            player.track[row].actual_pos--;
            if ((player.track[row].actual_pos < 0))
            {
                reset_actual_pos(row);
                player.track[row].passCount++;

                if (player.track[row].performanceSourcePattern != -1)
                {
                    switchPerformanceTrackNow(row);
                    cancelFxes(row);
                    player.track[row].performanceSourcePattern = -1;
                }

                if ((player.onPatternOrSelectionEnd != NULL) && (row == kAllTracks - 1))
                    player.onPatternOrSelectionEnd();
            }
            break;

        case PLAYMODE_RANDOM:
            player.track[row].actual_pos = rng.range(0, trackLength + 1);

            player.track[row].actual_pos_absolute++;
            if ((player.track[row].actual_pos_absolute > trackLength) || (player.breakPattern))
            {
                player.track[row].actual_pos_absolute = 0;
                player.track[row].passCount++;
                SNAP_FX_RESET(row);
                if (row == kAllTracks - 1)
                {
                    player.endOfPattern = true;
                }

                if (player.track[row].performanceSourcePattern != -1)
                {
                    switchPerformanceTrackNow(row);
                    cancelFxes(row);
                    player.track[row].performanceSourcePattern = -1;
                }
            }
            break;

        default:
            if (playMode >= PLAYMODE_CUSTOM_1)
            {
                uint8_t customPlayMode = player.track[row].performancePlayMode - PLAYMODE_CUSTOM_1;

                player.track[row].actual_pos_absolute++;
                if ((player.track[row].actual_pos_absolute > trackLength) || (player.breakPattern))
                {
                    player.track[row].actual_pos_absolute = 0;
                    player.track[row].passCount++;
                    SNAP_FX_RESET(row);
                    if (row == kAllTracks - 1)
                    {
                        player.endOfPattern = true;
                    }

                    if (player.track[row].performanceSourcePattern != -1)
                    {
                        switchPerformanceTrackNow(row);
                        cancelFxes(row);
                        player.track[row].performanceSourcePattern = -1;
                    }
                }

                uint8_t nextStepInOrder =
                  player.track[row].actual_pos_absolute % playOrderWithFxLength;

                // 0 nie mozna
                if (playOrderWithFx[customPlayMode][nextStepInOrder].stepNumberToPlay != 0)
                {
                    player.track[row].actual_pos =
                      playOrderWithFx[customPlayMode][nextStepInOrder].stepNumberToPlay - 1;
                    player.track[row].actual_pos = player.track[row].actual_pos % (trackLength + 1);
                }
                else
                {
                    player.track[row].actual_pos = 0;
                }

                applyRowCustomFx(row, nextStepInOrder);
            }
            break;
    }

    FLOW_STEP_END(row); // a jump that was not taken (another play mode, a pattern break) is no stale jump

    if (player.endOfPattern)
    {
        bool isNextPatternAvailable = 0; // jeśli 0 to song sie skonczyl
        bool patternSwitched = false;
#ifdef FEATURE_PARTS
        bool partsSongEnded = false;   // the last Part ended and the song does not loop
#endif
        player.breakPattern = 0;

        if (player.sequencialSwitch_isArmed && player.sequencialSwitch_loaded)
        {
            uint8_t targetPattern = player.sequencialSwitch_pattern;
            bool reuseCurrent = canReuseCurrentPattern(targetPattern);
            if (!reuseCurrent && !newFileManager.isPatternPreloaded(targetPattern))
            {
                stopForMissingNextPattern();
                return;
            }

            player.songMode = 0;

            reset_actual_pos();
            if (reuseCurrent)
            {
                cancelFxes();
            }
            else
            {
                switchRamPatternsNow();
            }
            patternSwitched = true;
            ffHookSeqPatternSwitched();

            uint16_t pendingPattern = player.sequencialSwitch_pendingPattern;
            sequencialSwitch_Reset();
            if (pendingPattern > 0)
            {
                player.sequencialSwitch_pattern = pendingPattern;
                player.sequencialSwitch_isArmed = true;
            }
        }
#ifdef FEATURE_PARTS
        else if (parts::playing() && (player.songMode || parts::queuedPart() >= 0))
        {
            bool swap = false;
            isNextPatternAvailable = parts::onPassEnd(swap, player.onSongEnd == cbkSetCurrentExporterOnLastStep, !player.songMode);
            if (swap)
            {
                reset_actual_pos();
                switchToPartImage();
                patternSwitched = true;
            }
            else if (!isNextPatternAvailable)
                partsSongEnded = true;
        }
#endif
        else if (player.songMode)
        {
            uint8_t nextPattern = newFileManager.getNextSongPattern();
            bool reuseCurrent = canReuseCurrentPattern(nextPattern);
            if (!reuseCurrent && !newFileManager.isPatternPreloaded(nextPattern))
            {
                stopForMissingNextPattern();
                return;
            }

            isNextPatternAvailable = newFileManager.switchNextPatternInSong();

            reset_actual_pos();
            if (reuseCurrent)
            {
                cancelFxes();
            }
            else
            {
                switchRamPatternsNow();
            }
            patternSwitched = true;

            if (player.performanceMode)
            {
                for (uint8_t a = 0; a < kPerformanceTracks; a++)
                {
                    player.performance.trackLength[a] = getTrackLastStep(getActualPattern(), a);
                }
            }
        }

        player.onPatternOrSelectionEnd();
        if (!isNextPatternAvailable)
            player.onSongEnd();
#ifdef FEATURE_PARTS
        if (partsSongEnded && isPlay()) // Play Song stops after the last Part (a Song export stopped in onSongEnd already)
        {
            stop(StopContext::audioCallback);
            return;
        }
#endif

        if (patternSwitched && mtInterface.isPerformanceModeScreenActive())
        {
            for (uint8_t a = 0; a < kPerformanceTracks; a++)
            {
                mtProject.perfTracksPatterns[a] = mtProject.values.actualPattern;
            }
            PM->refreshTrackPattern = 1;
        }
    }
}

// The next pattern is asked for one step before it is needed and loaded by the main loop.
// When it is not in the buffer pattern by then, switching would play whatever the buffer
// holds under the next pattern's number, and a later save would write that into its file.
void Sequencer::stopForMissingNextPattern()
{
    if (player.onPatternOrSelectionEnd == cbkSetCurrentExporterOnLastStep ||
        player.onSongEnd == cbkSetCurrentExporterOnLastStep)
    {
        cbkEndExporterNow();
        return;
    }

    stop(StopContext::audioCallback);
}

AUDIO_CORE_RAM bool Sequencer::canReuseCurrentPattern(uint8_t patternNumber)
{
    // perfMixedTracks: the image is not a whole pattern from its file (switchRamPatternsNow clears it)
    return patternNumber > 0 && patternNumber == mtProject.values.actualPattern &&
           !isPerformancePatternChanged() && player.perfMixedTracks == 0;
}

AUDIO_CORE_FLASH void Sequencer::applyRowCustomFx(uint8_t tr, uint8_t stepInCustomOrder)
{
    uint8_t customPlayMode = player.track[tr].performancePlayMode - PLAYMODE_CUSTOM_1;

    switch (playOrderWithFx[customPlayMode][stepInCustomOrder].fxOption)
    {
        case playModeFx_none:
            player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            player.track[tr].custom_fx_value = 0;
            break;
        case playModeFx_rollFlat_1_4_P30:
            if (rng.range(0, 100) < 30)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollFlat_1_4_P60:
            if (rng.range(0, 100) < 60)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            break;
        case playModeFx_rollFlat_1_4_P100:
            if (rng.range(0, 100) < 100)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            break;

            //****************

        case playModeFx_rollDecVelo_1_4_P30:
            if (rng.range(0, 100) < 30)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollDecVelo_1_4_P60:
            if (rng.range(0, 100) < 60)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollDecVelo_1_4_P100:
            if (rng.range(0, 100) < 100)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_4 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

            //****************

        case playModeFx_rollDecVelo_1_2_P30:
            if (rng.range(0, 100) < 30)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_2 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollDecVelo_1_2_P60:
            if (rng.range(0, 100) < 60)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_2 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollDecVelo_1_2_P100:
            if (rng.range(0, 100) < 100)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_2 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

            //****************

        case playModeFx_rollFlatVelo_1_1_P30:
            if (rng.range(0, 100) < 30)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollFlatVelo_1_1_P60:
            if (rng.range(0, 100) < 60)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;
        case playModeFx_rollFlatVelo_1_1_P100:
            if (rng.range(0, 100) < 100)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_const * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

        case playModeFx_rollDecVelo_1_1_P30:
            if (rng.range(0, 100) < 30)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

        case playModeFx_rollDecVelo_1_1_P60:
            if (rng.range(0, 100) < 60)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

        case playModeFx_rollDecVelo_1_1_P100:
            if (rng.range(0, 100) < 100)
            {
                player.track[tr].custom_fx = fx.FX_TYPE_ROLL;
                player.track[tr].custom_fx_value =
                  fx.ROLL_PERIOD_1_1 + fx.rollType_volDown * (fx.ROLL_PERIOD_MAX + 1);
            }
            else
            {
                player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            }
            break;

        default:
            player.track[tr].custom_fx = fx.FX_TYPE_NONE;
            player.track[tr].custom_fx_value = 0;
            break;
    }
}

void Sequencer::alignToGlobalPos(uint8_t row)
{
    player.track[row].actual_pos = player.globalPos;
}

AUDIO_CORE_RAM_COLD void Sequencer::reset_actual_pos(void)
{
    for (int row = 0; row < kAllTracks; row++)
    {
        reset_actual_pos(row);
    }

    player.globalPos = 0;
}

AUDIO_CORE_RAM_COLD void Sequencer::reset_actual_pos(uint8_t row, uint8_t delta /* = 0 */)
{
    SNAP_FX_RESET(row); // the playhead goes back to the first step: Play, Stop, a pattern change and a backward wrap

    if (player.track[row].performancePlayMode == PLAYMODE_FORWARD)
    {
        player.track[row].actual_pos = MINSTEP + delta;
    }

    else if (player.track[row].performancePlayMode == PLAYMODE_BACKWARD)
    {
        player.track[row].actual_pos = currentPattern->track[row].length - delta;
    }

    else if (player.track[row].performancePlayMode == PLAYMODE_PINGPONG)
    {
        player.track[row].actual_pos = MINSTEP + delta;
    }
}

uint8_t Sequencer::rerollRandomSeed(void)
{
    randomSeed = seqrand::rerolledSeed(randomSeed, uint32_t(utilMathRandom::random()));
    return randomSeed;
}

AUDIO_CORE_RAM_COLD void Sequencer::resetChanceState(void)
{
    // a new take: Play, Play Selection, Stop and the pre-roll start here. A project seed starts its own stream, Off the stream of
    // a draw of the shared generator (the clock re-seeds that one)
    rng.reseed(randomSeed, uint32_t(utilMathRandom::random()));
    player.activePatternIdx = mtProject.values.actualPattern;
    for (int row = 0; row < kAllTracks; row++)
    {
        player.track[row].passCount = 0;
        player.track[row].lastCondFired = true;
        SNAP_FX_RESET(row);
    }
}

AUDIO_CORE_RAM bool Sequencer::evaluateChanceFx(uint8_t row, uint8_t value)
{
    assert(row < kAllTracks);
    strPlayer::strPlayerTrack& playerRow = player.track[row];

    if (value <= fx.CHANCE_PROB_MAX)
    {
        bool fired = (rng.range(0, fx.CHANCE_PROB_MAX) < value);
        playerRow.lastCondFired = fired;
        return fired;
    }
    else if (value == fx.CHANCE_GROUP_WITH_LAST)
    {
        return playerRow.lastCondFired;
    }
    else if (value == fx.CHANCE_NOT_LAST)
    {
        return !playerRow.lastCondFired;
    }
    else if (value >= fx.CHANCE_PLAY_SKIP_START && value <= fx.CHANCE_PLAY_SKIP_END)
    {
        uint8_t idx = value - fx.CHANCE_PLAY_SKIP_START;
        uint8_t n = 1 + idx / fx.CHANCE_CYCLE_STEPS;
        uint8_t m = 1 + idx % fx.CHANCE_CYCLE_STEPS;
        bool fired = (playerRow.passCount % (n + m)) < n;
        playerRow.lastCondFired = fired;
        return fired;
    }
    else if (value >= fx.CHANCE_SKIP_PLAY_START && value <= fx.CHANCE_SKIP_PLAY_END)
    {
        uint8_t idx = value - fx.CHANCE_SKIP_PLAY_START;
        uint8_t n = 1 + idx / fx.CHANCE_CYCLE_STEPS;
        uint8_t m = 1 + idx % fx.CHANCE_CYCLE_STEPS;
        bool fired = (playerRow.passCount % (n + m)) >= n;
        playerRow.lastCondFired = fired;
        return fired;
    }
    else if (value >= fx.CHANCE_PASS8_START && value <= fx.CHANCE_PASS8_END)
    {   // pass k of 8: the k-th pass of every 8, k = 8 is every 8th pass
        bool fired = (playerRow.passCount % 8) == uint32_t(value - fx.CHANCE_PASS8_START);
        playerRow.lastCondFired = fired;
        return fired;
    }
    else if (value >= fx.CHANCE_PASS16_START && value <= fx.CHANCE_PASS16_END)
    {
        bool fired = (playerRow.passCount % 16) == uint32_t(value - fx.CHANCE_PASS16_START);
        playerRow.lastCondFired = fired;
        return fired;
    }

    return true;
}

float Sequencer::getCurrentTempo()
{
    if (isSetInternalClock() || renderMode || player.selectionMode)
    {
        if (player.tempoFx.isActive)
        {
            return player.tempoFx.tempo;
        }
        else
        {
            return mtProject.values.globalTempo;
        }
    }
    else if (player.tempoFx.isActive)
    {
        return player.tempoFx.tempo;
    }
    else
    {
        return externalTempo;
    }
}

uint32_t Sequencer::getSeqTimer()
{
    return timerTicks;
}

void Sequencer::detachFromTimer(void) // make time abstract
{
    renderMode = 1;
}
void Sequencer::attachToTimer(void) // make time abstract
{
    renderMode = 0;
}

AUDIO_CORE_RAM float Sequencer::getStepPeriodMs(void)
{
    float timerPeriodUs = (312500.0f / getCurrentTempo()) / 12.0f;
    float timerPeriodMs = timerPeriodUs / 1000.0f;

    float stepPeriodMs = 12 * 48 * timerPeriodMs;

    return stepPeriodMs;
}

AUDIO_CORE_RAM float Sequencer::getTimerPeriod_us(void)
{
    if (player.swing.isActive)
    {
        return ((3125.0 * player.swing.getTempoCorrection()) / getCurrentTempo()) / 12.0;
    }
    else
    {
        return (312500.0 / getCurrentTempo()) / 12.0;
    }
}

AUDIO_CORE_RAM void Sequencer::inc_uStepGlobal()
{
    player.uStep++;

    if (player.uStep > 48)
    {
        player.uStep = 1;
        player.globalPos++;

        if (player.selectionMode && !player.selectionModeLooped)
        {
            if (player.globalPos > player.selectionModeLastStep)
            {
                stop(StopContext::audioCallback);
                player.onPatternOrSelectionEnd();
            }
        }

        if (player.globalPos > getPatternLengthWithSel())
        {
            player.globalPos = 0;
        }

        player.onGlobalStep();
    }
}
AUDIO_CORE_RAM void Sequencer::inc_uStep(uint8_t row)
{
    player.track[row].uStep++;

    if (player.track[row].uStep > player.track[row].grvLen)   // 48 unless a groove (mtSequencer_groove.inc) set the step shorter or longer
    {
        player.track[row].uStep = 1;
        switchRowStep(row);
        GROOVE_AFTER_STEP(row);
    }
}

AUDIO_CORE_RAM bool Sequencer::isPlay(void)
{
    return player.isPlay;
}

AUDIO_CORE_RAM bool Sequencer::isRec(void)
{
    return player.isREC;
}

uint8_t Sequencer::isStop(void)
{
    return player.isStop;
}

uint16_t Sequencer::getChordBitmask(uint8_t chord)
{
    if (chord > MAX_CHORD)
        chord = MIN_CHORD;

    return chordDef[chord];
}
uint16_t Sequencer::getChordBitmaskForArp(uint8_t chord)
{
    if (chord > MAX_CHORD)
        chord = MIN_CHORD;

    if (chord == MIN_CHORD)
        return 0b1111111111111111;

    return chordDef[chord];
}

AUDIO_CORE_RAM void Sequencer::sendMidiChordOn(uint8_t track,
                                               strPlayer::strPlayerTrack::strSendStep* step)
{
    uint8_t chordNumber = 0;
    const int8_t chordIdx = playingChordSlot(step);
    if (chordIdx >= 0)
    {
        chordNumber = step->fx[chordIdx].value;
    }
    else
        return;

    uint8_t instrumentVelo = getInstrumentVelo(step->instrument);
    uint16_t chordBitmask = getChordBitmask(chordNumber);

#ifdef FEATURE_SYNTH_OPEN
    // Paraphony (PLUG_EXT_CHORD): a synth part whose patch is at Para plays the whole chord as ONE note-on of the step note, the
    // chord value rides with it into the engine's Chord parameter. The note-off then is the step note's alone (sendMidiChordOff).
    const uint32_t trackBit = track < 32 ? (1u << track) : 0u;
    chordParaTracks &= ~trackBit;
    if (isSynthInstrument(step->instrument) && trackBit)
    {
        const int part = instrumentIdxToMidiChannel(step->instrument) - 1;
        if (polysynth::open::partChordPara(part, chordNumber) && step->note >= STEP_NOTE_MIN)
        {
            chordParaTracks |= trackBit;
            polysynth::open::partNoteChord(
              part, uint8_t(step->note), chordNumber > MAX_CHORD ? MIN_CHORD : chordNumber, stepStrum(step));
            chordBitmask = 0x0001;
        }
    }
#elif defined(FEATURE_SYNTH) && defined(PLATFORM_IMX)
    // Paraphony of a plugin engine on Tracker+ / Mini (PLUG_EXT_CHORD, JU6 and ALCO): as above, through the IMX plugin host
    const uint32_t trackBit = track < 32 ? (1u << track) : 0u;
    chordParaTracks &= ~trackBit;
    if (isSynthInstrument(step->instrument) && trackBit)
    {
        const int part = instrumentIdxToMidiChannel(step->instrument) - 1;
        Synth& synth = TrackerImpl::getInstance()->getSynth();
        if (synth.plugChordPara(part, chordNumber) && step->note >= STEP_NOTE_MIN)
        {
            chordParaTracks |= trackBit;
            synth.plugNoteChord(part, uint8_t(step->note), chordNumber > MAX_CHORD ? MIN_CHORD : chordNumber, stepStrum(step));
            chordBitmask = 0x0001;
        }
    }
#endif

    // Strum FX in the other slot: the notes start one after another (bottom up, or top down for a negative strum)
    const int8_t strum = stepStrum(step);
    uint8_t nNotes = 0, k = 0;
    int16_t offs[CHORD_FOR_MAX];
    const uint8_t nOffs = chordOffsets(chordBitmask, offs);
    if (strum != 0)
    {
        for (uint8_t a = 0; a < nOffs; a++)
        {
            const int16_t n = step->note + offs[a];
            nNotes += n <= STEP_NOTE_MAX && n >= STEP_NOTE_MIN;
        }
    }

    for (uint8_t a = 0; a < nOffs; a++)
    {
        int16_t noteToSend = step->note + offs[a];
        if (noteToSend <= STEP_NOTE_MAX && noteToSend >= STEP_NOTE_MIN)

        {
            int velocity = step->volume < 0 // default and !OFF both play the instrument velocity
                             ? instrumentVelo
                             : mapClamped<int>(step->volume, 0, 100, 0, kMaxMidiVelocity);

            int deltaPerformanceVelocityFx =
              mapClamped(player.track[track].performanceMidiVolumeFx.value,
                         player.track[track].performanceMidiVolumeFx.minValue,
                         player.track[track].performanceMidiVolumeFx.maxValue,
                         -kMaxMidiVelocity,
                         kMaxMidiVelocity);
            velocity = clamp(velocity + deltaPerformanceVelocityFx, 0, kMaxMidiVelocity);

            const uint8_t order = strum > 0 ? k : uint8_t(nNotes - 1 - k);
            k++;
            // Strum velocity ramp (strum_ramp.h): time order position and direction, only with a strum (Strum 0 keeps the velocity)
            if (strum != 0) velocity = strumramp::velocity(velocity, order, strum, strumramp::depthPct());
            if (strum != 0 && order > 0)
            {
                strumQueue(track,
                           uint8_t(noteToSend),
                           uint8_t(velocity),
                           instrumentIdxToMidiChannel(step->instrument),
                           isSynthInstrument(step->instrument),
                           uint32_t(order) * uint32_t(strum > 0 ? strum : -strum) * kStrumUnitUs);
                continue;
            }

            sendMidiNoteOn(noteToSend,
                           velocity,
                           instrumentIdxToMidiChannel(step->instrument),
                           isSynthInstrument(step->instrument));
        }
    }
}

void Sequencer::sendMidiChordOff(uint8_t track,
                                 strPlayer::strPlayerTrack::strSendStep* step,
                                 int8_t para)
{
    uint8_t chordNumber = 0;
    const int8_t chordIdx = playingChordSlot(step);
    if (chordIdx >= 0)
    {
        chordNumber = step->fx[chordIdx].value;
    }
    else
        return;

    uint16_t chordBitmask = getChordBitmask(chordNumber);
    if (strumPending && para < 0)
    {
        strumCancel(track); // strummed notes that have not started yet never start
    }
#ifdef FEATURE_SYNTH_OPEN
    // the note-on went out as one paraphonic note (sendMidiChordOn): only the step note is sounding
    if (para >= 0)
    {
        chordBitmask = para ? int16_t(0x0001) : chordBitmask; // a parked note: its own flag
    }
    else if (track < 32 && (chordParaTracks & (1u << track)))
    {
        chordParaTracks &= ~(1u << track);
        chordBitmask = 0x0001;
    }
#endif
#if defined(FEATURE_SYNTH) && defined(PLATFORM_IMX) && !defined(FEATURE_SYNTH_OPEN)
    // a plugin engine's paraphonic note on (Tracker+ / Mini, sendMidiChordOn): only the step note is sounding. No parked notes here
    (void)para;
    if (track < 32 && (chordParaTracks & (1u << track)))
    {
        chordParaTracks &= ~(1u << track);
        chordBitmask = 0x0001;
    }
#endif

    int16_t offs[CHORD_FOR_MAX];
    const uint8_t nOffs = chordOffsets(chordBitmask, offs);
    for (uint8_t a = 0; a < nOffs; a++)
    {
        int16_t noteToSend = step->note + offs[a];

        if (noteToSend <= STEP_NOTE_MAX && noteToSend >= STEP_NOTE_MIN)
        {
            sendMidiNoteOff(noteToSend,
                            0,
                            instrumentIdxToMidiChannel(step->instrument),
                            isSynthInstrument(step->instrument));
        }
    }
}

// The slot of the MIDI Chord FX of a step that plays: a chord with an Arp in the other slot of its pair is the Arp's, not played as a chord.
// The pairs are ranks 0 and 1, ranks 2 and 3 (the 4 FX switch), the first one that has a chord decides
int8_t Sequencer::playingChordSlot(const strPlayer::strPlayerTrack::strSendStep* step)
{
    for (int i = 0; i < kSeqFxSlots; i++)
    {
        if (step->fx[i].type == fx.FX_TYPE_MIDI_CHORD && step->fx[i ^ 1].type != fx.FX_TYPE_ARP)
        {
            return int8_t(i);
        }
    }
    return -1;
}

// The Strum FX of a MIDI Chord step: the other slot's value as signed units (0 none)
int8_t Sequencer::stepStrum(const strPlayer::strPlayerTrack::strSendStep* step)
{
    const uint8_t strumType = fx.FX_TYPE_STRUM;
    for (int i = 0; i < kSeqFxSlots; i++)
    {
        if (step->fx[i].type == strumType && step->fx[i ^ 1].type == fx.FX_TYPE_MIDI_CHORD)
        {
            return strumUnits(step->fx[i].value);
        }
    }
    return 0;
}

void Sequencer::strumQueue(uint8_t track, uint8_t note, uint8_t velocity, uint8_t channel, bool synth, uint32_t delayUs)
{
    for (strStrumNote& q : strumQ)
    {
        if (q.channel == 0)
        {
            q.dueUs = seqClockUs + delayUs;
            q.track = track;
            q.note = note;
            q.velocity = velocity;
#ifdef FEATURE_SYNTH_OPEN
            q.id = synth ? noteId[track] : uint16_t(0);
#elif defined(SEQ_NNA_IMX)
            strumId[&q - strumQ] = synth ? noteId[track] : uint16_t(0);
#endif
            q.channel = uint8_t((channel & 0x7F) | (synth ? 0x80 : 0)); // last: the slot is live from here on
            strumPending++;
            return;
        }
    }
    sendMidiNoteOn(note, velocity, channel, synth); // no room: unstrummed
}

// Audio callback, every block while a strummed note waits: start the notes that are due. Not playing: drop them.
void Sequencer::strumService()
{
    for (strStrumNote& q : strumQ)
    {
        if (q.channel == 0)
        {
            continue;
        }
        if (!player.isPlay || int32_t(seqClockUs - q.dueUs) >= 0)
        {
            const uint8_t ch = q.channel;
            q.channel = 0;
            strumPending = strumPending ? uint8_t(strumPending - 1) : 0;
            if (player.isPlay)
            {
#ifdef FEATURE_SYNTH_OPEN
                polysynth::open::noteTag(q.id);
#elif defined(SEQ_NNA_IMX)
                SEQ_NOTE_TAG(strumId[&q - strumQ]);
#endif
                sendMidiNoteOn(q.note, q.velocity, ch & 0x7F, (ch & 0x80) != 0);
#ifdef FEATURE_SYNTH_OPEN
                polysynth::open::noteTag(0);
#elif defined(SEQ_NNA_IMX)
                SEQ_NOTE_TAG(0);
#endif
            }
        }
    }
}

void Sequencer::strumCancel(int track)
{
    for (strStrumNote& q : strumQ)
    {
        if (q.channel != 0 && (track < 0 || q.track == track))
        {
            q.channel = 0;
            strumPending = strumPending ? uint8_t(strumPending - 1) : 0;
        }
    }
}

#include "mtSequencer_snap.inc"
#include "mtSequencer_groove.inc"
#include "mtSequencer_flow.inc"

AUDIO_CORE_RAM void Sequencer::sendNoteOn(uint8_t track,
                                          strPlayer::strPlayerTrack::strSendStep* step)
{
    if (stereopairs::isFollower(track))
        return; // the second track of a linked stereo pair plays nothing, its steps are kept (stereoPairs.h)
    if (track < kSampleTracks)
    {
        player.trackLastInstrument[track] = step->instrument;
    }

    bool toMidi = isMidiInstrument(step->instrument);
    bool toSynth = isSynthInstrument(step->instrument);

    if (toSynth && synthsMuteState == MuteState::kMuted)
    {
        return;
    }

    if (toMidi || toSynth)
    {
#if SEQ_NNA
        if (toSynth)
        {
            noteId[track] = nextNoteId();
            SEQ_NOTE_TAG(noteId[track]); // the synth part reads it in the sends below, cleared at the end of this block
        }
#endif
        if (playingChordSlot(step) >= 0)
        {
            sendMidiChordOn(track, step);
        }
        else
        {
            uint8_t instrumentVelo = getInstrumentVelo(step->instrument);

            int velocity = step->volume < 0 // default and !OFF both play the instrument velocity
                             ? instrumentVelo
                             : mapClamped<int>(step->volume, 0, 100, 0, kMaxMidiVelocity);

            int deltaPerformanceVelocityFx =
              mapClamped(player.track[track].performanceMidiVolumeFx.value,
                         player.track[track].performanceMidiVolumeFx.minValue,
                         player.track[track].performanceMidiVolumeFx.maxValue,
                         -kMaxMidiVelocity,
                         kMaxMidiVelocity);

            velocity = clamp(velocity + deltaPerformanceVelocityFx, 0, kMaxMidiVelocity);

            sendMidiNoteOn(
              step->note, velocity, instrumentIdxToMidiChannel(step->instrument), toSynth);
        }
#if SEQ_NNA
        if (toSynth)
        {
            SEQ_NOTE_TAG(0);
        }
#endif
    }
    else if (isSampleInstrument(step->instrument) && isSampleTrack(track))
    {
        instrumentPlayer[track].noteOn(step->instrument,
                                       step->note,
                                       step->volume,
                                       step->fx[0].type,
                                       step->fx[0].value,
                                       step->fx[1].type,
                                       step->fx[1].value,
                                       step->fx[2].type,
                                       step->fx[2].value,
                                       step->fx[3].type,
                                       step->fx[3].value);
    }
}

uint8_t Sequencer::nnaReplaceMode(const strPlayer::strPlayerTrack::strSendStep& old,
                                  const strPlayer::strPlayerTrack::strSendStep& next) const
{
    // the NNA of the replaced note's part, only when the new step is a synth note too (an Arp, Roll or Stutter retrigger never asks)
    if (!isSynthInstrument(old.instrument) || !isSynthInstrument(next.instrument))
    {
        return kNnaRelease;
    }
#if !defined(SEQ_NNA_IMX)
    // the NNA step FX on the replaced note's step wins over the setting of its part, for this note only
    for (const auto& f : old.fx)
    {
        if (f.type == fx.FX_TYPE_NNA)
        {
            return nnaFxMode(f.value);
        }
    }
#endif
    const int part = instrumentIdxToSynthIdx(old.instrument);
#if defined(SEQ_NNA_IMX)
    // Tracker+ / Mini: only a part that plays a plugin engine (PlugSynthVoice.cpp) has the New Note Action, the stock engines keep Release.
    // A mono part releases as on the original Tracker (open_synth.cpp noteOff: no second voice to ramp out on)
    if (part < 0 || part >= kSynthParts || !TrackerImpl::getInstance()->getSynth().plugPart(part))
    {
        return kNnaRelease;
    }
    for (const auto& f : old.fx)
    {
        if (f.type == fx.FX_TYPE_NNA)
        {
            const uint8_t m = nnaFxMode(f.value);
            return (m == kNnaCut || m == kNnaFade) && mtProject.values.synthPart[part].voiceCount <= 1 ? uint8_t(kNnaRelease) : m;
        }
    }
    const uint8_t m = synthNnaMode(mtProject.values.synthPart[part]);
    return (m == kNnaCut || m == kNnaFade) && mtProject.values.synthPart[part].voiceCount <= 1 ? uint8_t(kNnaRelease) : m;
#else
    return part >= 0 && part < kSynthParts ? synthNnaMode(mtProject.values.synthPart[part]) : uint8_t(kNnaRelease);
#endif
}

AUDIO_CORE_RAM void Sequencer::sendNoteOff(uint8_t track,
                                           strPlayer::strPlayerTrack::strSendStep* step,
                                           int8_t offOption,
                                           [[maybe_unused]] uint8_t endMode)
{

    if (stereopairs::isFollower(track))
        return;
    int instrument = step->instrument;
    bool isMidi = isMidiInstrument(instrument);
    bool isSynth = isSynthInstrument(instrument);
    if (isMidi || isSynth)
    {
#if SEQ_NNA
        if (isSynth)
        {
            // only the voice of the track's latest note-on ends (0: none, by pitch). endMode: Cut or Fade of the New Note Action
            SEQ_NOTE_TAG(noteId[track], endMode);
        }
#endif
        if (playingChordSlot(step) >= 0)
        {
            sendMidiChordOff(track, step);
        }
        else
        {

            sendMidiNoteOff(step->note, 0, instrumentIdxToMidiChannel(instrument), isSynth);
        }
#if SEQ_NNA
        if (isSynth)
        {
            SEQ_NOTE_TAG(0);
        }
#endif
    }
    else if (isSampleTrack(track))
    {
        instrumentPlayer[track].noteOff(offOption < 0 ? offOption : step->note);
    }
}

int8_t Sequencer::velocityToVolume(int8_t velo)
{
    if (velo < 0)
        return velo;

    velo = clamp<int>(velo, 0, 127);
    return (int8_t)std::roundf(mapClamped<float>(velo, 0, 127, 0, 100));
}

int8_t Sequencer::volumeToVelocity(int8_t vol)
{
    if (vol < 0)
        return vol;

    vol = clamp<int>(vol, 0, 100);
    return (int8_t)std::roundf(mapClamped<float>(vol, 0, 100, 0, 127));
}

AUDIO_CORE_RAM void Sequencer::loadNextPattern(uint8_t patternNumber)
{
    assert(patternNumber > 0);
    newFileManager.loadWorkspacePattern(patternNumber);
}

bool Sequencer::recReplaceOn() const
{
    return mtConfig.common.recReplace != 0;
}

// noinline: inlined into the ITC resident play_microStep and tick it grows SRAM_ITC by 8 B on Plus and Mini, which have no room
__attribute__((noinline)) bool Sequencer::recReplaceTrack(uint8_t track)
{
    // several armed (the default is all 16): only the armed track under the cursor is replaced, erasing every armed track would wipe the pattern on
    // each take (groove_sim R6b). Notes that the spread puts on other armed tracks overdub their empty steps
    return int16_t(track) == getActualTrack() && isRecArmedOnTrack(track) != 0;
}

// The playhead is at step `step` of the armed track: that step is cleared, unless the take itself wrote it ahead of the head
// (recReplaceKeep: a quantized note or note off of the second half of the previous step)
AUDIO_CORE_RAM void Sequencer::recReplaceEraseStep(uint8_t track, uint8_t step)
{
    for (uint8_t& k : recKeepStep[track])
    {
        if (k == uint8_t(step + 1))
        {
            k = 0;
            return;
        }
    }
    strPattern::strTrack::strStep* st = &currentPattern->track[track].step[step];
    if (st->note == STEP_NOTE_EMPTY && st->instrument == 0 && st->fx[0].type == 0 && st->fx[1].type == 0 &&
        st->volume == STEP_VELO_DEFAULT && st->micromove == -1 && !fx34::hasExtra(st))
        return;
    clearStep(st);
    newFileManager.setActualPatternStructChanged();
}

void Sequencer::setTrackGroove(uint8_t track, int v)
{
    if (track < kAllTracks)
        trackGroove[track] = int8_t(clamp<int>(v, -kGrooveMax, kGrooveMax));
}

bool Sequencer::anyTrackGroove() const
{
    for (int t = 0; t < kAllTracks; t++)
        if (trackGroove[t] != 0)
            return true;
    return false;
}

uint8_t Sequencer::getDestRecordingStep(uint8_t track, bool quantize, bool noteOff)
{
    int destPos = player.track[track].actual_pos;
    const int trackLen = getTrackLastStep(getActualPattern(), track) + 1;   // polymeter: the track's own length

    if (quantize && player.track[track].uStep > player.track[track].grvLen / 2)   // 24 on the plain 48
    {
        destPos = (destPos + 1) % trackLen;
    }

    if (noteOff && destPos == player.track[track].recNoteOnStepIdx)
    {
        destPos = (destPos + 1) % trackLen;
    }

    return destPos;
}

uint8_t Sequencer::recMicrotiming()
{
    return mtConfig.general.recOptions == recOptions_microtimingAndVelocity ||
           mtConfig.general.recOptions == recOptions_microtiming;
}
uint8_t Sequencer::recVelocity()
{
    return mtConfig.general.recOptions == recOptions_microtimingAndVelocity ||
           mtConfig.general.recOptions == recOptions_velocity;
}

AUDIO_CORE_FLASH void Sequencer::handleNoteOn(
  byte channel, // pochodzenie grida np. GRID_OUTSIDE_PATTERN
  byte note,
  int8_t velocity, // 0-127, historyczna wartosc specjalna -1 jest tozsama z 127
  int16_t source)  // nr pada, jesli midi to source = nuta+100,
{
    if (!recVelocity() || velocity < 0)
    {
        velocity = 127;
    }

    // Capture: the pads (MIDI is tapped in mtMidi.cpp, on every path, before it gets here), not an instrument pick
    if (source < 100 && channel != GRID_INSIDE_PATTERN_INSTRUMENT)
    {
        captureTap(note, uint8_t(velocity), true, capSrc(kCapSrcPad));
    }

    strSelection* sel = &selection;
    if (!isSelectionCorrect(sel))
        return;

    if (!isPlay() && !player.preRecMetronomeActive)
    {
        // TRK-518 synth fxes are not closed on stop(), so we need to end them here
        engine.endAllFx(true);
    }

    bool wasChangeInPattern = false;
    bool padInstrumentEdit = false;

    if (channel == GRID_INSIDE_PATTERN_INSTRUMENT)
    {
        padInstrumentEdit = true;
        channel = GRID_OUTSIDE_PATTERN;
    }

    if (isEditMode() && channel != GRID_OUTSIDE_PATTERN)
    {
        strPattern::strTrack::strStep* step =
          &currentPattern->track[sel->firstTrack].step[sel->firstStep];
        if (!isMultiSelection())
        {
            newFileManager.storePatternUndoRevision();

            if (step->isNoteEmpty())
            {
                // xxx: ignorujemy source?
                step->instrument = changeInstrumentInSpecificOrder(
                  mtProject.values.lastUsedInstrument, 0, !isSampleTrack(sel->firstTrack));
            }
            step->note = note;

            wasChangeInPattern = true;
        }

        velocity = mapClamped<int>(velocity, 0, 127, 0, getInstrumentVelo(step->instrument));

        bool isSynth = isSynthInstrument(step->instrument);

        if (isMidiInstrument(step->instrument) || isSynth)
        {
            sendMidiNoteOn(
              step->note, velocity, instrumentIdxToMidiChannel(step->instrument), isSynth);
        }
        else if (isSampleTrack(sel->firstTrack))
        {
            player.trackLastInstrument[sel->firstTrack] = step->instrument;
            instrumentPlayer[sel->firstTrack].noteOff();
            instrumentPlayer[sel->firstTrack].noteOn(step->instrument,
                                                     step->note,
                                                     velocityToVolume(velocity),
                                                     0,
                                                     0,
                                                     0,
                                                     0);

            engine.setLastUsedVoice(sel->firstTrack);
        }
        ffHookSeqLiveNoteOn(*this, sel->firstTrack, step->instrument, step->note, velocity);
    }
    else if (isRec())
    {
        // one armed track records there (a note that cannot join is dropped, as stock does). Several armed: the stock spread, each note goes to the
        // next armed free track from the cursor track. Record join is an overlay (recJoinTry): a note joins the group's step only when an exact
        // chord forms, any other note takes the path above. Instr pads, a sample or kit instrument and Config > Record join Off: no join at all
        int8_t singleArmedTrack = getSingleArmedTrack();
        const int8_t armedTrack = singleArmedTrack;
        int startTrack = (armedTrack >= 0) ? armedTrack : getActualTrack();
        int endTrack = (armedTrack >= 0) ? (armedTrack + 1) : kAllTracks;
        const bool joinOn = (armedTrack >= 0) || (!padInstrumentEdit && recJoinInstrumentOk(mtProject.values.lastUsedInstrument));
        bool groupLive = false;

        if (joinOn)
        {
            recHeldAdd(source, note);

            // record join: a note within the window of the group's first (still held) note becomes part of its step's chord
            groupLive = recJoinLive();
            if (groupLive && recJoinTry(recJoin.track, note, velocity))
            {
                newFileManager.setActualPatternStructChanged();
                return;
            }
        }
        bool noteWritten = false;

        bool isAnticipatedBeat1 = false;
        if (player.preRecMetronomeActive && isSetInternalClock())
        {
            uint8_t threshold = std::min<uint8_t>(mtConfig.general.recThreshold, recThreshold_max) * 4;
            if (threshold > 0)
            {
                int preRollLengthStep = getMetronomeDenominator() * getMetronomeNumerator();
                if (player.extRecMetronomeStep == preRollLengthStep)
                {
                    int stepTick = timerTicks % kTicksInStep;
                    int uStep = clamp<int>(stepTick / 12 + 1, 1, 48);
                    int microValue = mapClamped<int>(uStep, 1, 48, 0, 100);
                    if (microValue >= (100 - threshold))
                    {
                        isAnticipatedBeat1 = true;
                    }
                }
            }
        }

        for (int tr = startTrack; tr < endTrack; tr++)
        {
            if (armedTrack < 0 && stereopairs::isFollower(tr))
                continue; // a take that spreads over the tracks leaves out the second track of a linked pair (it plays nothing)
            uint8_t destinationStep = isAnticipatedBeat1 ? 0 : getDestRecordingStep(tr, !recMicrotiming());

            strPattern::strTrack::strStep* step = &currentPattern->track[tr].step[destinationStep];

            bool doPreview = true;

            if (!isPlay() && !player.preRecMetronomeActive)
            {
                doPreview = false;
            }

            /*
             * spr warunek wejscia w track
             */
            bool isPrerollPreviewOnly = player.preRecMetronomeActive && !isAnticipatedBeat1;
            // replace record: a step AHEAD of the playhead (a note of the second half of a step is quantized to the next one) is
            // free for the take unless the take already wrote it. The step under the head was cleared when the head arrived
            const bool replaceAhead = recReplaceOn() && !isPrerollPreviewOnly && recReplaceTrack(uint8_t(tr)) &&
                                      destinationStep != player.track[tr].actual_pos && !recReplaceKept(uint8_t(tr), destinationStep);
            if ((isPrerollPreviewOnly || replaceAhead || (step->isNoteEmpty() && !step->hasAnyFx())) && isRecArmedOnTrack(tr))
            {
                if (armedTrack < 0 && player.track[tr].noteOpen && !padInstrumentEdit)
                {
                    // jezeli ten track jest zajety to omijamy go,
                    // chyba, ze nagrywamy instrumenty padami
                    continue;
                }

                if (armedTrack >= 0 && doPreview && player.track[tr].noteOpen)
                {
                    int prevInstrument = player.track[tr].stepSent.instrument;
                    bool isMidi = isMidiInstrument(prevInstrument);
                    bool isSynth = isSynthInstrument(prevInstrument);

                    if (isMidi || isSynth)
                    {
                        sendMidiNoteOff(player.track[tr].stepSent.note,
                                        0,
                                        instrumentIdxToMidiChannel(prevInstrument),
                                        isSynth);
                    }
                    else if (isSampleTrack(tr))
                    {
                        instrumentPlayer[tr].noteOff();
                    }
                }

                int newInstrument =
                  padInstrumentEdit ? source : mtProject.values.lastUsedInstrument;
                int inst =
                  changeInstrumentInSpecificOrder(newInstrument, 0, !isSampleTrack(tr));
                velocity =
                  mapClamped<int>(velocity, 0, 127, 0, getInstrumentVelo(inst));

                if (!player.preRecMetronomeActive || isAnticipatedBeat1)
                {
                    if (!recReplaceOn())
                        newFileManager.storePatternUndoRevision(); // replace: one revision for the whole take, at its start
                    else if (replaceAhead)
                    {
                        clearStep(step);
                        recReplaceKeep(uint8_t(tr), destinationStep);
                    }
                    step->note = note;
                    step->instrument = inst;
                    wasChangeInPattern = true;

                    player.track[tr].recOpen = 1;
                    player.track[tr].recNoteOnStepIdx = destinationStep;
                    if (joinOn)
                    {
                        if (groupLive && (tr != recJoin.track || destinationStep != recJoin.step))
                        {
                            // spread to another track, or the group's own track on the next step (the roll crossed a step boundary): waits for the note that completes a chord
                            recJoinPendAdd(uint8_t(tr), note);
                        }
                        else
                        {
                            recJoinStart(uint8_t(tr), destinationStep, note);
                        }
                    }
                    noteWritten = true;

                    if (recMicrotiming())
                    {
                        step->micromove =
                          isAnticipatedBeat1
                            ? 0
                            : clamp<int>(mapClamped<int>(player.uStep, 1, 48, 0, 100),
                                         getFxMin(fx.FX_TYPE_MICROMOVE),
                                         getFxMax(fx.FX_TYPE_MICROMOVE));

                        wasChangeInPattern = true;
                    }

                    if (recVelocity())
                    {
                        step->volume = velocityToVolume(velocity);
                        wasChangeInPattern = true;
                    }
                }

#if SEQ_NNA
                noteId[tr] = 0; // a live note owns the track now: its off (Stop, release) goes out without an id, by pitch
#endif
                player.track[tr].stepSent.note = note;
                player.track[tr].stepSent.instrument = inst;
                if (tr < kSampleTracks)
                {
                    player.trackLastInstrument[tr] = inst;
                }

                if (doPreview)
                {
                    player.track[tr].noteOpen = 1;

                    bool isSynth = isSynthInstrument(inst);

                    if (isMidiInstrument(inst) || isSynth)
                    {
                        sendMidiNoteOn(note,
                                       velocity,
                                       instrumentIdxToMidiChannel(inst),
                                       isSynth);
                    }
                    else if (isSampleTrack(tr))
                    {
                        instrumentPlayer[tr].noteOff();
                        instrumentPlayer[tr].noteOn(inst,
                                                    note,
                                                    velocityToVolume(velocity),
                                                    0,
                                                    0,
                                                    0,
                                                    0);

                        engine.setLastUsedVoice(tr);
                    }
                    ffHookSeqLiveNoteOn(*this, tr, inst, note, velocity);
                }
                break;
            }
        }
        if (joinOn && groupLive && !noteWritten)
        {
            recJoinPendAdd(kRecJoinNoTrack, note);   // dropped (no free track): it can still complete an exact chord with the notes after it
        }
    }
    else // czyli playMode / dogrywanie / wgrywanie akordów w edit
    {
        int instrument = mtProject.values.lastUsedInstrument;

        for (int tryIdx = 0; tryIdx < kAllTracks; tryIdx++)
        {
            int trackIdx = (sel->firstTrack + tryIdx) % kAllTracks;

            if (stereopairs::isFollower(trackIdx))
            {
                continue; // a chord spreads over the leaders only: the second track of a linked stereo pair plays nothing and is hidden
            }

            if (isSampleInstrument(instrument) && !isSampleTrack(trackIdx))
            {
                continue;
            }

            if (!isTrackEngineMuted(trackIdx) &&
                ((isEditMode() && !player.track[trackIdx].recOpen) ||
                 !player.track[trackIdx].noteOpen))
            {
                player.track[trackIdx].noteOpen = 1;
                player.track[trackIdx].noteLength = -1;
                player.track[trackIdx].recOpen = true;
                player.track[trackIdx].noteSource = source;

#if SEQ_NNA
                noteId[trackIdx] = 0; // a live note owns the track now: its off (Stop, release) goes out without an id, by pitch
#endif
                player.track[trackIdx].stepSent.note = note;
                player.track[trackIdx].stepSent.instrument = instrument;
                if (trackIdx < kSampleTracks)
                {
                    player.trackLastInstrument[trackIdx] = instrument;
                }

                velocity = mapClamped<int>(velocity, 0, 127, 0, getInstrumentVelo(instrument));
                bool isMidi = isMidiInstrument(instrument);
                bool isSynth = isSynthInstrument(instrument);

                if (isMidi || isSynth)
                {
                    sendMidiNoteOn(note, velocity, instrumentIdxToMidiChannel(instrument), isSynth);
                }
                else if (isSampleTrack(trackIdx))
                {
                    instrumentPlayer[trackIdx].noteOff();
                    instrumentPlayer[trackIdx].noteOn(mtProject.values.lastUsedInstrument,
                                                      note,
                                                      velocityToVolume(velocity),
                                                      0,
                                                      0,
                                                      0,
                                                      0);

                    engine.setLastUsedVoice(trackIdx);
                }
                ffHookSeqLiveNoteOn(*this, trackIdx, instrument, note, velocity);

                if (isEditMode() && trackIdx >= sel->firstTrack && trackIdx <= sel->lastTrack &&
                    mtInterface.isPatternScreenActive() &&
                    mtPopups.getStepPopupState() == stepPopupNone)
                {
                    strPattern::strTrack::strStep* step =
                      &currentPattern->track[trackIdx].step[sel->firstStep];

                    newFileManager.storePatternUndoRevision();

                    step->note = note;
                    step->instrument = changeInstrumentInSpecificOrder(
                      mtProject.values.lastUsedInstrument, 0, !isSampleTrack(trackIdx));

                    wasChangeInPattern = true;

                    if (recVelocity())
                    {
                        step->volume = velocityToVolume(velocity);
                    }
                }
                break;
            }
        }
    }

    // chord capture: a MIDI note that comes while the first note of this step entry is still held joins it (mtSequencer_chord.cpp)
    if (channel == GRID_OUTSIDE_PATTERN && source >= 100 && isEditMode() && !isRec())
    {
        chordCaptureMidiOn(note, wasChangeInPattern);
    }

    if (wasChangeInPattern)
    {
        newFileManager.setActualPatternStructChanged();
    }
}
void Sequencer::handleTrackMidiNoteOn(uint8_t track, uint8_t note, uint8_t velocity)
{
    if (track >= kSampleTracks || isTrackEngineMuted(track))
        return;

    if (!isPlay() && !player.preRecMetronomeActive)
    {
        engine.endAllFx(true);
    }

    // Nothing has sounded on this track yet: fall back to instrument N for track N.
    int instrument =
      player.trackLastInstrument[track] >= 0 ? player.trackLastInstrument[track] : track;
    player.trackMidiInNote[track] = note;

    int velo = mapClamped<int>(velocity, 0, 127, 0, getInstrumentVelo(instrument));
    bool isMidi = isMidiInstrument(instrument);
    bool isSynth = isSynthInstrument(instrument);

    if (isMidi || isSynth)
    {
        sendMidiNoteOn(note, velo, instrumentIdxToMidiChannel(instrument), isSynth);
    }
    else
    {
        instrumentPlayer[track].noteOff();
        instrumentPlayer[track].noteOn(
          instrument, note, velocityToVolume(velo), 0, 0, 0, 0);

        engine.setLastUsedVoice(track);
    }
    ffHookSeqLiveNoteOn(*this, track, instrument, note, velo);
}

void Sequencer::handleTrackMidiNoteOff(uint8_t track)
{
    if (track >= kSampleTracks)
        return;

    if (player.trackMidiInNote[track] < 0)
        return;

    int instrument =
      player.trackLastInstrument[track] >= 0 ? player.trackLastInstrument[track] : track;
    int8_t note = player.trackMidiInNote[track];
    player.trackMidiInNote[track] = -1;

    bool isMidi = isMidiInstrument(instrument);
    bool isSynth = isSynthInstrument(instrument);

    if (isMidi || isSynth)
    {
        sendMidiNoteOff(note, 0, instrumentIdxToMidiChannel(instrument), isSynth);
    }
    else
    {
        instrumentPlayer[track].noteOff();
    }
    ffHookSeqLiveNoteOff(*this, track);
}

// the end of a group recorded on one track: its preview stops and the pattern gets the OFF (the body of the single armed release)
bool Sequencer::recGroupOff(uint8_t tr, bool padInstrumentEdit)
{
    bool wasChangeInPattern = false;
    bool shouldOff = player.track[tr].recOpen || player.track[tr].noteOpen;
    if (shouldOff)
    {
        bool wasRecOpen = player.track[tr].recOpen;
        player.track[tr].recOpen = 0;

        bool doPreview = true;

        if (!isPlay() && !player.preRecMetronomeActive)
        {
            doPreview = false;
        }
        ffHookSeqLiveNoteOff(*this, tr);

        if (doPreview)
        {
            int instrument = player.track[tr].stepSent.instrument;
            bool isMidi = isMidiInstrument(instrument);
            bool isSynth = isSynthInstrument(instrument);

            if (isMidi || isSynth)
            {
                sendMidiNoteOff(player.track[tr].stepSent.note,
                                0,
                                instrumentIdxToMidiChannel(instrument),
                                isSynth);
            }
            else if (isSampleTrack(tr))
            {
                instrumentPlayer[tr].noteOff();
            }

            player.track[tr].noteOpen = 0;
        }

        if (wasRecOpen && !padInstrumentEdit && !player.preRecMetronomeActive)
        {
            uint8_t destinationStep = getDestRecordingStep(tr, !recMicrotiming(), true);
            strPattern::strTrack::strStep* step =
              &currentPattern->track[tr].step[destinationStep];

            if (recReplaceOn() && recReplaceTrack(uint8_t(tr)) && destinationStep != player.track[tr].actual_pos &&
                !recReplaceKept(uint8_t(tr), destinationStep))
            {   // the note off lands on the next step (quantized): replace record clears it for the take
                clearStep(step);
                recReplaceKeep(uint8_t(tr), destinationStep);
            }

            if (step->isNoteEmpty())
            {
                wasChangeInPattern = true;

                step->note = STEP_NOTE_OFF_DEFAULT;

                if (recMicrotiming() && destinationStep == player.track[tr].actual_pos)
                {
                    step->micromove =
                      clamp<int>(mapClamped<int>(player.uStep, 1, 48, 0, 100),
                                 getFxMin(fx.FX_TYPE_MICROMOVE),
                                 getFxMax(fx.FX_TYPE_MICROMOVE));
                }
            }
        }
    }
    return wasChangeInPattern;
}

void Sequencer::handleNoteOff(byte channel, // pochodzenie grida np. GRID_OUTSIDE_PATTERN itd
                              byte note,
                              [[maybe_unused]] byte velocity,
                              int16_t source) // nr pada, jesli midi to source = nuta+100,
{
    if (source < 100 && channel != GRID_INSIDE_PATTERN_INSTRUMENT)
    {
        captureTap(note, 0, false, capSrc(kCapSrcPad));
    }

    if (source >= 100)
    {
        chordCaptureMidiOff(note);
    }

    strSelection* sel = &selection;
    if (!isSelectionCorrect(sel))
        return;

    bool wasChangeInPattern = false;
    bool padInstrumentEdit = false;

    if (channel == GRID_INSIDE_PATTERN_INSTRUMENT)
    {
        padInstrumentEdit = true;
        channel = GRID_OUTSIDE_PATTERN;
    }

    if (isEditMode() && channel != GRID_OUTSIDE_PATTERN)
    {
        if (!isMultiSelection())
        {
            int instrument = player.track[sel->firstTrack].stepSent.instrument;
            bool isMidi = isMidiInstrument(instrument);
            bool isSynth = isSynthInstrument(instrument);

            if (isMidi || isSynth)
            {
                sendMidiNoteOff(player.track[sel->firstTrack].stepSent.note,
                                0,
                                instrumentIdxToMidiChannel(instrument),
                                isSynth);
            }
            else if (isSampleTrack(sel->firstTrack))
            {
                instrumentPlayer[sel->firstTrack].noteOff();
            }
            ffHookSeqLiveNoteOff(*this, sel->firstTrack);
        }
    }
    else if (isRec())
    {
        int8_t singleArmedTrack = getSingleArmedTrack();
        if (singleArmedTrack >= 0)
        {
            recJoinOff(uint8_t(singleArmedTrack), note); // a joined note's preview ends with its own release
            recHeldRemove(source, note);

            // Only write the OFF once the last pad is released
            if (liveRecHeldNotesCount == 0)
            {
                recJoin.count = 0;
                wasChangeInPattern |= recGroupOff(uint8_t(singleArmedTrack), padInstrumentEdit);
            }
        }
        else
        {
            // several armed: a note that went through record join (recHeldAdd at its note on) and is a member of the open group's step ends like the
            // single armed one, the group's OFF waits for the release of its last member. A spread note and every other release (Instr pads,
            // a sample or kit instrument, Record join Off) is the stock one
            bool groupDone = false;
            if (!padInstrumentEdit && recHeldRemove(source, note))
            {
                if (recJoin.count > 0 && recJoinMember(note))   // a group really started (not in the pre-roll, not a dropped note)
                {
                    groupDone = true;
                    const uint8_t groupTrack = recJoin.track;
                    recJoinOff(groupTrack, note);
                    if (!recJoinMemberHeld())
                    {
                        recJoin.count = 0;
                        wasChangeInPattern |= recGroupOff(groupTrack, false);
                    }
                }
            }
            for (uint8_t tr = 0; tr < kAllTracks && !groupDone; tr++)
            {
                uint8_t destinationStep = getDestRecordingStep(tr, !recMicrotiming(), true);
                bool shouldOff = (player.track[tr].recOpen || player.track[tr].noteOpen) &&
                                 player.track[tr].stepSent.note == note;

                if (shouldOff)
                {
                    bool wasRecOpen = player.track[tr].recOpen;
                    player.track[tr].recOpen = 0;

                    bool doPreview = true;

                    if (!isPlay() && !player.preRecMetronomeActive)
                    {
                        doPreview = false;
                    }
                    ffHookSeqLiveNoteOff(*this, tr);

                    if (doPreview)
                    {
                        int instrument = player.track[tr].stepSent.instrument;
                        bool isMidi = isMidiInstrument(instrument);
                        bool isSynth = isSynthInstrument(instrument);

                        if (isMidi || isSynth)
                        {
                            sendMidiNoteOff(player.track[tr].stepSent.note,
                                            0,
                                            instrumentIdxToMidiChannel(instrument),
                                            isSynth);
                        }
                        else if (isSampleTrack(tr))
                        {
                            instrumentPlayer[tr].noteOff();
                        }

                        player.track[tr].noteOpen = 0;
                    }

                    if (padInstrumentEdit)
                    {
                        // jezeli nagrywamy instrumenty padami to nie dajemy NOTE OFF
                        continue;
                    }

                    if (wasRecOpen && !player.preRecMetronomeActive)
                    {
                        strPattern::strTrack::strStep* step =
                          &currentPattern->track[tr].step[destinationStep];

                        if (recReplaceOn() && recReplaceTrack(uint8_t(tr)) && destinationStep != player.track[tr].actual_pos &&
                            !recReplaceKept(uint8_t(tr), destinationStep))
                        {
                            clearStep(step);
                            recReplaceKeep(uint8_t(tr), destinationStep);
                        }

                        if (step->isNoteEmpty())
                        {
                            wasChangeInPattern = true;

                            step->note = STEP_NOTE_OFF_DEFAULT;

                            if (recMicrotiming() && destinationStep == player.track[tr].actual_pos)
                            {
                                step->micromove =
                                  clamp<int>(mapClamped<int>(player.uStep, 1, 48, 0, 100),
                                             getFxMin(fx.FX_TYPE_MICROMOVE),
                                             getFxMax(fx.FX_TYPE_MICROMOVE));
                            }
                        }
                    }
                    break;
                }
            }
        }
    }
    else // czyli playMode
    {
        for (int tryIdx = 0; tryIdx < kAllTracks; tryIdx++)
        {
            int trackIdx = (sel->firstTrack + tryIdx) % kAllTracks;
            int instrument = player.track[trackIdx].stepSent.instrument;

            if (isSampleInstrument(instrument) && !isSampleTrack(trackIdx))
            {
                continue;
            }

            if (player.track[trackIdx].noteOpen && player.track[trackIdx].recOpen &&
                player.track[trackIdx].noteSource == source)
            {
                bool isMidi = isMidiInstrument(instrument);
                bool isSynth = isSynthInstrument(instrument);

                if (isMidi || isSynth)
                {
                    sendMidiNoteOff(note, 0, instrumentIdxToMidiChannel(instrument), isSynth);
                }
                else if (isSampleTrack(trackIdx))
                {
                    instrumentPlayer[trackIdx].noteOff();
                }
                player.track[trackIdx].noteOpen = 0;
                player.track[trackIdx].recOpen = 0;
                player.track[trackIdx].noteSource = -1;
                ffHookSeqLiveNoteOff(*this, trackIdx);
                break;
            }
        }
    }

    if (wasChangeInPattern)
    {
        newFileManager.setActualPatternStructChanged();
    }
}

void Sequencer::updateTrackLengths(strPattern* pattern)
{
    if (isPolymeter(pattern))
    {   // the tracks keep their own lengths, clamped to the (maybe new) pattern length
        normalizePolymeter(pattern);
        return;
    }

    for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
    {
        pattern->track[trackIdx].length = pattern->track[0].length;
    }
}

// 1 jesli jest najmniej jedna otwarta nuta recOpen
uint8_t Sequencer::noMoreRecOpen()
{
    uint8_t noMore = 1;
    for (uint8_t a = 0; a < 8; a++)
    {
        if (player.track[a].recOpen)
        {
            noMore = 0;
            break;
        }
    }
    return noMore;
}

AUDIO_CORE_RAM_COLD void Sequencer::cancelFxes()
{
    player.tempoFx.reset();
    ffHookSeqCancelFx(*this); // the tables of every track end

    for (uint8_t a = 0; a < kAllTracks; a++)
    {
        player.track[a].roll.reset();
        player.track[a].arp.reset();
    }
}
void Sequencer::cancelFxes(int8_t track)
{
    player.track[track].roll.reset();
}

AUDIO_CORE_RAM void Sequencer::killFxOnSlot(uint8_t row, uint8_t slot)
{

    if (player.track[row].roll.fxSlot == slot)
    {
        player.track[row].roll.reset();
        player.track[row].arp.reset();
    }
}

void Sequencer::enterPerformanceMode()
{
    player.performanceMode = 1;

    for (uint8_t a = 0; a < kAllTracks; a++)
    {
        player.performance.trackLength[a] = getTrackLastStep(getActualPattern(), a);
    }

    if (player.onPatternOrSelectionEnd == cbkTurnOffPerformanceMode)
    {
        player.onPatternOrSelectionEnd = nullCallback;
    }
}

void Sequencer::setPerformanceMidiTune(uint8_t tr, int8_t value)
{
    assert(tr < kAllTracks);

    if (abs(value) > 48)
        return;

    player.track[tr].tuneMidi.isActive = value != 0;
    player.track[tr].tuneMidi.tune = value;
}

void Sequencer::setPerformanceMidiVolume(int track, int value)
{
    assert(track <= kAllTracks);
    assert(value >= strPlayer::strPlayerTrack::strPerformanceMidiVolumeFx::minValue &&
           value <= strPlayer::strPlayerTrack::strPerformanceMidiVolumeFx::maxValue);

    player.track[track].performanceMidiVolumeFx.value = value;
}

void Sequencer::setPerformancePatternLength(int length)
{
    player.performance.patternLength = length - 1;
}
void Sequencer::setPerformancePatternLengthFromFxVal(int8_t val)
{
    int16_t performancePatternLengthValues[] = { -1, 1, 2, 4, 8, 16, 32, 64, 128 };
    const int lastValue =
      sizeof(performancePatternLengthValues) / sizeof(performancePatternLengthValues[0]) - 1;

    // Stored performance values are loaded without the range of their effect.
    setPerformancePatternLength(performancePatternLengthValues[clamp<int>(val, 0, lastValue)]);
}
// laduje track do bufora i czeka na switch
void Sequencer::setTrackToLoadOnSwitch(uint8_t track, uint8_t sourcePattern)
{
    if (!player.performanceMode)
    {
        enterPerformanceMode();
    }

    newFileManager.loadPerformanceTrackToBuffer(sourcePattern, track);

    player.track[track].performanceSourcePattern = sourcePattern;
}
// laduje track do bufora i przelacza od razu
void Sequencer::setTrackToLoadNow(uint8_t track, uint8_t sourcePattern)
{
    if (!player.performanceMode)
    {
        enterPerformanceMode();
    }

    newFileManager.loadPerformanceTrackToBuffer(sourcePattern, track);

    switchPerformanceTrackNow(track, sourcePattern);
}

void Sequencer::setPerformanceTrackLength(uint8_t track, uint8_t length)
{
    assert(track < kAllTracks);

    if (length > MAXSTEP)
        return;

    player.performance.trackLength[track] = length;
}

AUDIO_CORE_RAM uint8_t Sequencer::getRollType(uint8_t value)
{
    return (value / (fx.ROLL_PERIOD_MAX + 1));
}

AUDIO_CORE_RAM uint8_t Sequencer::rollValToVolumeOption(uint8_t value)
{
    switch (getRollType(value))
    {
        case fx.rollType_volUp: return rollVolumeOption_up;
        case fx.rollType_volDown: return rollVolumeOption_down;
        default: return rollVolumeOption_const;
    }
}
AUDIO_CORE_RAM uint8_t
Sequencer::getRollVelo(uint8_t row, const strPlayer::strPlayerTrack::strSendStep* const sendStep)
{
    strPlayer::strPlayerTrack& playerRow = player.track[row];
    int8_t volMax = 1;
    if (playerRow.roll.startingVolume < 0)
    {
        volMax = getInstrumentVolume(sendStep->instrument);
    }
    else
    {
        volMax = playerRow.roll.startingVolume;
    }

    float progress = ((float)playerRow.stepTimer / (playerRow.roll.length * 48));

    if (progress > 1.0)
        progress = 1.0;

    switch (playerRow.roll.volumeOption)
    {
        case rollVolumeOption_up: return volMax * progress;
        case rollVolumeOption_down: return volMax * (1.0f - progress);
        default: break;
    }

    return 127;
}

uint8_t Sequencer::getInstrumentVelo(uint8_t instrumentIdx)
{
    if (isMidiInstrument(instrumentIdx))
    {
        int midiInstrumentIdx = instrumentIdxToMidiChannel(instrumentIdx) - 1;
        return mtProject.values.midiInstrument[midiInstrumentIdx].velocity;
    }
    else if (isSynthInstrument(instrumentIdx))
    {
        // todo synth get volume
        return 100;
    }
    else if (isSampleInstrument(instrumentIdx))
    {
        return volumeToVelocity(mtProject.instrument[instrumentIdx].volume);
    }
    return 0;
}
// todo synth: reduce to one function
uint8_t Sequencer::getInstrumentVolume(uint8_t instrumentIdx)
{
    if (isMidiInstrument(instrumentIdx))
    {
        int midiInstrumentIdx = instrumentIdxToMidiChannel(instrumentIdx) - 1;
        return velocityToVolume(mtProject.values.midiInstrument[midiInstrumentIdx].velocity);
    }
    else if (isSynthInstrument(instrumentIdx))
    {
        // todo synth get volume
        return 100;
    }
    else if (isSampleInstrument(instrumentIdx))
    {
        return mtProject.instrument[instrumentIdx].volume;
    }
    return 0;
}

AUDIO_CORE_RAM uint8_t Sequencer::getInstrumentMidiOffset(uint8_t instrument)
{
    if (isMidiInstrument(instrument))
    {
        int midiInstrumentIdx = instrumentIdxToMidiChannel(instrument) - 1;
        assert(midiInstrumentIdx >= 0);
        return mtProject.values.midiInstrument[midiInstrumentIdx].offset;
    }

    return 0;
}

void Sequencer::switchRamPatternsNow()
{
    cancelFxes();
    std::swap(currentPattern, bufferPattern);
    player.perfMixedTracks = 0;   // a whole pattern from its file

    int bufferPatternIdx = newFileManager.getLoadedPatternIndex();
    assert(bufferPatternIdx >= 0);
    // The buffer pattern now holds what was playing.
    newFileManager.forgetPreloadedPattern();
    mtProject.values.actualPattern = bufferPatternIdx;

    if (bufferPatternIdx != player.activePatternIdx)
    {
        player.activePatternIdx = bufferPatternIdx;
        for (int row = 0; row < kAllTracks; row++)
        {
            player.track[row].passCount = 0;
            SNAP_FX_RESET(row);
        }
    }

    int16_t current_song_pos = (int16_t)mtProject.song.playlistPos;
    int16_t newSlotMaybe = findSlotWithPattern();
    if (newSlotMaybe != -1 && current_song_pos != newSlotMaybe)
    {
        mtProject.song.playlistPos = (uint8_t)newSlotMaybe;
    }
}

int16_t Sequencer::findSlotWithPattern()
{
    uint8_t slot_idx = 0;
    uint8_t slot_value = 0;
    uint8_t current_pattern = mtProject.values.actualPattern;
    uint8_t current_song_pos = mtProject.song.playlistPos;

    // try the last used playlist position first
    for (slot_idx = current_song_pos; slot_idx < SONG_MAX; slot_idx++)
    {
        slot_value = mtProject.song.playlist[slot_idx];
        if (slot_value == current_pattern)
        {
            return slot_idx;
        }
        else if (slot_value == 0)
        {
            break; // pattern 0 == end of song
        }
    }

    for (slot_idx = 0; slot_idx < SONG_MAX; slot_idx++)
    {
        slot_value = mtProject.song.playlist[slot_idx];
        if (slot_value == current_pattern)
        {
            return slot_idx;
        }
        else if (slot_idx >= current_song_pos || slot_value == 0) // pattern 0 == end of song
        {
            break;
        }
    }

    return -1;
}

extern Sequencer::strPattern fileManagerPerformancePatternBuffer;

// podmienia zaladowane w performance tracki
void Sequencer::switchPerformanceTrackNow(uint8_t trackToSwitch, int source)
{
    if (source < 0) source = player.track[trackToSwitch].performanceSourcePattern;
    if (source >= 0 && trackToSwitch < 16)
    {
        if (source != mtProject.values.actualPattern)
            player.perfMixedTracks |= uint16_t(1u << trackToSwitch);
        else
            player.perfMixedTracks &= uint16_t(~(1u << trackToSwitch));
    }

    Sequencer::strPattern* patternTo = currentPattern;
    Sequencer::strPattern* patternFrom = &fileManagerPerformancePatternBuffer;

    patternTo->track[trackToSwitch] = patternFrom->track[trackToSwitch];
    fx34::copyTrack(fx34::setOf(patternTo), trackToSwitch, fx34::setOf(patternFrom), trackToSwitch);
    uint8_t track_len = patternFrom->track[trackToSwitch].length;

    setPerformanceTrackLength(trackToSwitch, track_len);
    player.track[trackToSwitch].performanceSourcePattern = -1;
    player.track[trackToSwitch].passCount = 0;
    SNAP_FX_RESET(trackToSwitch);

    if (player.track[trackToSwitch].actual_pos_absolute > track_len)
    {
        uint8_t delta = player.globalPos % (track_len + 1);
        player.track[trackToSwitch].actual_pos_absolute = delta;
        reset_actual_pos(trackToSwitch, delta);
    }
}

AUDIO_CORE_RAM uint8_t Sequencer::isMetronomeActive()
{
    return mtConfig.metronome.state > 0;
}
uint8_t Sequencer::isPreRollConfigOn()
{
    return mtConfig.metronome.preRoll == 1;
}
AUDIO_CORE_RAM uint8_t Sequencer::getMetronomeNumerator()
{
    return mtConfig.metronome.timeSignatureNumerator + 1;
}
AUDIO_CORE_RAM uint8_t Sequencer::getMetronomeDenominator()
{
    return mtConfig.metronome.timeSignatureDenominator + 1;
}

void Sequencer::setMidiInVoiceMode(enMidiInVoiceMode mode)
{
    player.midiInVoiceMode = mode;
}

uint8_t Sequencer::getMidiInVoiceMode()
{
    return player.midiInVoiceMode;
}

// zmiania wartosc sequencialSwitch, potrzebuje uzbrojenia setReady()
void Sequencer::sequencialSwitch_changeNextPattern(int8_t delta)
{
    if (player.sequencialSwitch_pattern == 0)
    {
        player.sequencialSwitch_pattern = mtProject.values.actualPattern;
    }

    assert(player.sequencialSwitch_pattern > 0);
    player.sequencialSwitch_pattern =
      clamp<int>(player.sequencialSwitch_pattern + delta, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);
}

void Sequencer::sequencialSwitch_queuePattern(uint8_t patternNumber)
{
    uint16_t clampedPattern = clamp<int>(patternNumber, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);

    DISABLE_GLOBAL_INTERRUPTS();
    player.midiProgramChange_pendingStoppedPattern = 0;
    if (player.sequencialSwitch_loaded)
    {
        // A pattern is already preloading/preloaded for the imminent end-of-pattern switch.
        // Defer this new request until immediately after that switch completes.
        player.sequencialSwitch_pendingPattern = clampedPattern;
        ENABLE_GLOBAL_INTERRUPTS();
        return;
    }

    player.sequencialSwitch_pendingPattern = 0;
    player.sequencialSwitch_pattern = clampedPattern;

    if (!newFileManager.isPatternLoading() && !isLastPatternStep())
    {
        player.sequencialSwitch_isArmed = true;
        player.onGlobalStep = nullCallback;
    }
    else
    {
        player.sequencialSwitch_isArmed = false;
        player.onGlobalStep = cbkSequencialSwitch_SetReady;
    }
    ENABLE_GLOBAL_INTERRUPTS();
}

// uzbraja sequencialSwitch
void Sequencer::sequencialSwitch_SetReady()
{
    sequencer.setOnGlobalStep(cbkSequencialSwitch_SetReady);
}

void Sequencer::sequencialSwitch_SetReadyNow()
{
    player.sequencialSwitch_isArmed = true;
}

void cbkSequencialSwitch_SetReady()
{
    if (newFileManager.isPatternLoading() || sequencer.isLastPatternStep())
    {
        return; // retry in one step (because we're not unsetting)
    }

    sequencer.sequencialSwitch_SetReadyNow();
    sequencer.setOnGlobalStep(nullCallback);
}

// anuluje sequencialSwitch
AUDIO_CORE_RAM void Sequencer::sequencialSwitch_Reset()
{
    player.sequencialSwitch_pattern = 0;
    player.sequencialSwitch_pendingPattern = 0;
    player.sequencialSwitch_isArmed = 0;
    player.sequencialSwitch_loaded = 0;
}

// getuje nastepny pattern, jesli 0 to nie ma zmiany
uint16_t Sequencer::sequencialSwitch_GetNext()
{
    return player.sequencialSwitch_pattern;
}

void Sequencer::setExternalClockComp(uint8_t configValue)
{
    externalClockCompensation_clockSignals = mapClamped((int)configValue,
                                                        0,
                                                        kExternalClockCompMaxVal,
                                                        -kExternalClockCompMaxVal / 2,
                                                        kExternalClockCompMaxVal / 2);
}

uint8_t Sequencer::isRecArmedOnTrack(uint8_t track)
{
    assert(track < kAllTracks);
    return player.track[track].isRecordingArmed;
}
void Sequencer::toogleRecArmedOnTrack(uint8_t track)
{
    assert(track < kAllTracks);
    player.track[track].isRecordingArmed = !player.track[track].isRecordingArmed;
    liveRecHeldNotesCount = 0;
}

int8_t Sequencer::getSingleArmedTrack()
{
    int8_t armedTrack = -1;
    for (int tr = 0; tr < kAllTracks; tr++)
    {
        if (player.track[tr].isRecordingArmed)
        {
            if (armedTrack != -1)
            {
                return -1;
            }
            armedTrack = tr;
        }
    }
    return armedTrack;
}

bool Sequencer::isPlayingSelection(void)
{
    return player.isPlay && player.selectionMode;
}

AUDIO_CORE_RAM bool Sequencer::isPlayingSelectionLooped(void)
{
    return player.isPlay && player.selectionMode && player.selectionModeLooped;
}

bool Sequencer::isLoopSelectionSingleRow(void)
{
    return player.loopSelection.firstStep == player.loopSelection.lastStep;
}

uint8_t Sequencer::isRenderMode(void)
{
    return renderMode;
}
/*
 *
 *
 *
 *
 *
 */

void Sequencer::handleMidiInSongPosition(uint16_t beats)
{
    pendingSongPositionBeats = beats;
    hasPendingSongPosition = true;
}

void Sequencer::handleMidiInStart(bool continuePlay, bool songMode)
{
    // Clock 0 (the first 0xF8 right after Start/Continue) immediately plays step uStep 1..8
    externalClockPulses = 0;
    externalClocksToPlay = 0;
    externalClockEventTime = 0;
    externalClockIntervalValid = false;
    externalTempo = lastKnownExternalTempo;

    clockSignalsToCompensate = externalClockCompensation_clockSignals;

    uint8_t startStep = 0;
    if (continuePlay)
    {
        if (hasPendingSongPosition)
        {
            uint8_t patLen = currentPattern->track[0].length + 1;
            startStep = patLen > 0 ? static_cast<uint8_t>(pendingSongPositionBeats % patLen) : 0;
            hasPendingSongPosition = false;
        }
        else
        {
            startStep = lastStoppedStepPos;
        }
    }
    else
    {
        lastStoppedStepPos = 0;
        hasPendingSongPosition = false;
    }

    if (songMode)
    {
        uint8_t currentPattern = mtProject.values.actualPattern;

        auto songPosToStart = newFileManager.getPatternPosInSong(currentPattern);
        if (songPosToStart.has_value())
        {
            // Not playSongFromPosition(): it saves the pattern to the SD card first, which
            // the audio callback must not do. The slot holds the pattern that is loaded,
            // so nothing is replaced yet; the pattern is saved before the song moves on,
            // when the next one is loaded.
            newFileManager.setSongPos(songPosToStart.value());
            player.songMode = 1;
            play();
            if (startStep > 0)
            {
                player.globalPos = startStep;
                for (int trackIdx = 0; trackIdx < kAllTracks; trackIdx++)
                {
                    player.track[trackIdx].actual_pos =
                      isPolymeter(this->currentPattern)
                        ? startStep % (getTrackLastStep(this->currentPattern, trackIdx) + 1)
                        : startStep;
                    player.track[trackIdx].actual_pos_absolute = startStep;
                }
            }
        }
        else
        {
            mtPopups.show(0, "Load pattern from song first");
        }
    }
    else
    {
        playPattern(startStep);
    }
}

void Sequencer::handleMidiInStop()
{
    if (player.isPlay)
    {
        if (!isSetInternalClock() && !player.selectionMode)
        {
            midiSetClockSubBlockOffsetUs(0U);
            static const int nanoTicksInClockPulse =
              kStepsPerBeat * kuStepsInStep * kNanoStepsInUStep / kExternalClockPpqn;

            if (externalClockPulses > 0)
            {
                externalClocksToPlay += externalClockPulses + clockSignalsToCompensate;
                clockSignalsToCompensate = 0;
                externalClockPulses = 0;
            }

            // the pulses that arrived before the Stop are played within the same time budget as a block, what still waits after that
            // is dropped (a stopped transport has no use for late pulses, a flood would play its whole backlog in one block)
            playExternalClockPulses(nanoTicksInClockPulse);
        }
        lastStoppedStepPos = isPolymeter(currentPattern) ? player.track[0].actual_pos_absolute
                                                         : player.track[0].actual_pos;
    }
    externalClockPulses = 0;
    externalClocksToPlay = 0;
    stop(StopContext::audioCallback);
}

void Sequencer::handleMidiInClock()
{
    externalClockPulses++;
    timeWithoutClockPulse = 0;
}

AUDIO_CORE_RAM void Sequencer::updateExternalClockTempo(seqtimesec_t deltaTime)
{
    static constexpr seqtimesec_t kMaxTimeWithoutClockPulse = 1;

    externalClockEventTime += deltaTime;
    if (externalClockPulses > 0)
    {
        timeWithoutClockPulse = 0;

        int pulsesToRecord = externalClockPulses;
        if (!externalClockIntervalValid)
        {
            externalClockIntervalValid = true;
            pulsesToRecord = externalClockPulses - 1;
        }

        if (pulsesToRecord > 0)
        {
            seqtimesec_t intervalPerPulse =
              externalClockEventTime / static_cast<seqtimesec_t>(externalClockPulses);
            for (int p = 0; p < pulsesToRecord; p++)
            {
                std::copy(&externalClockEvents[1],
                          &externalClockEvents[kExternalTempoCounterSize],
                          &externalClockEvents[0]);
                externalClockEvents[kExternalTempoCounterSize - 1] = intervalPerPulse;
                if (externalClockEventsCount < kExternalTempoCounterSize)
                {
                    externalClockEventsCount++;
                }
            }
        }

        externalClockEventTime = 0;

        if (externalClockEventsCount > 0)
        {
            size_t startIdx = kExternalTempoCounterSize - externalClockEventsCount;
            seqtimesec_t totalTime = std::accumulate(
              &externalClockEvents[startIdx], &externalClockEvents[kExternalTempoCounterSize], 0.0f);
            if (totalTime > 0.0f)
            {
                externalTempo =
                  (kMinute * static_cast<float>(externalClockEventsCount) / kExternalClockPpqn) /
                  totalTime;
                externalTempo = clamp(externalTempo, kMinExternalBPM, kMaxExternalBPM);
                lastKnownExternalTempo = externalTempo;
            }
        }
    }
    else
    {
        timeWithoutClockPulse += deltaTime;
        if (timeWithoutClockPulse > kMaxTimeWithoutClockPulse)
        {
            externalTempo = kUnknownExternalTempo;
            externalClockIntervalValid = false;
            externalClockEventsCount = 0;
        }
    }
}

bool Sequencer::copyBufferToBufferPattern(uint8_t* srcBuff)
{
    uint8_t* destPattern = (uint8_t*)bufferPattern;

    memcpy(destPattern, srcBuff, sizeof(Sequencer::strPattern));
    fx34io::copyFromBytes(bufferPattern, srcBuff); // FX3 and FX4 follow the bytes (the 4 FX switch)
    newFileManager.checkVersionAndTranslate((Sequencer::strPattern*)destPattern);
    return true;
}

bool Sequencer::copyCurrentPatternToBuff(uint8_t* destBuff)
{
    uint8_t* srcPattern = (uint8_t*)currentPattern;

    memcpy(destBuff, srcPattern, sizeof(Sequencer::strPattern));
    fx34io::copyFromBytes((Sequencer::strPattern*)destBuff, currentPattern);

    sequencer.setPatternHeader((Sequencer::strPattern*)destBuff);

    ((Sequencer::strPattern*)destBuff)->crc =
      crcCalculator->calculate32bitCrc(destBuff, sizeof(Sequencer::strPattern) - sizeof(uint32_t));

    return true;
}

void Sequencer::setCrcCalculator(CrcCalculator* crcCalculator)
{
    this->crcCalculator = crcCalculator;
}

void Sequencer::setSynthMute(MuteState muteState)
{
    this->synthsMuteState = muteState;
}

AUDIO_CORE_RAM bool isPerformanceTrack(int track)
{
    return track < kPerformanceTracks;
}

AUDIO_CORE_RAM bool isSampleTrack(int track)
{
    POLY_REQUIRE(track >= 0, false); // a negative index would pass the < test below
    return (track < kSampleTracks);
}

AUDIO_CORE_RAM bool isSampleInstrument(int instrument)
{
    POLY_REQUIRE(instrument >= 0, false); // a negative index would pass the < test below
    assert(instrument < kTotalInstrumentsCount);
    return instrument < kSampleInstrumentsCount;
}

AUDIO_CORE_RAM bool isMidiInstrument(int instrument)
{
    assert(instrument >= 0);
    assert(instrument < kTotalInstrumentsCount);
    return instrument >= kSampleInstrumentsCount &&
           instrument < kSampleInstrumentsCount + kMidiInstrumentsCount;
}

AUDIO_CORE_RAM bool isSynthInstrument(int instrument)
{
    assert(instrument >= 0);
    assert(instrument < kTotalInstrumentsCount);
    return instrument >= kSampleInstrumentsCount + kMidiInstrumentsCount &&
           instrument < kSampleInstrumentsCount + kMidiInstrumentsCount + kSynthInstrumentsCount;
}

AUDIO_CORE_RAM int instrumentIdxToMidiChannel(int instrument)
{
    POLY_REQUIRE(instrument >= 0, kNoChannel);
    if (isSampleInstrument(instrument))
    {
        return kNoChannel;
    }
    else if (isMidiInstrument(instrument))
    {
        return instrument - kSampleInstrumentsCount + 1;
    }
    else if (isSynthInstrument(instrument))
    {
        return instrument - kSampleInstrumentsCount - kMidiInstrumentsCount + 1;
    }

    // instrument out of range
    assert(false);
    return kNoChannel;
}

// -1 when the instrument is not a synth one (the callers index synthPart[] with the result, test it)
int instrumentIdxToSynthIdx(int instrumentIdx)
{
    POLY_REQUIRE(isSynthInstrument(instrumentIdx), -1);
    return instrumentIdxToMidiChannel(instrumentIdx) - 1;
}

// Tables: the runner of each track (Sequencer::table*), part of this translation unit, nothing without the plugin host build
#include "tables_run.inc"
