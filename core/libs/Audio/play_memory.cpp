#include "play_memory.h"
#include "Audio.h"
#include "ampLogarythmicValues.h"
#include "dspinst.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "mtTuning.h"
#include "tapeFx.h"
#include "util_math.h"
#include <cr_section_macros.h>

float AudioPlayMemory::notes[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt32Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt64Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt128Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt256Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt512Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt1024Note[NOTE_LOOKUP_SIZE];
float AudioPlayMemory::wt2048Note[NOTE_LOOKUP_SIZE];

bool AudioPlayMemory::isHeadroomEnabled = false;
bool AudioPlayMemory::isSnapToZeroEnabled = false;

// Keep note + tune lookups inside the note table across note-on, glide, tune and fine tune
// paths, computing in int before clamping so sums >= 128 do not wrap in int8_t.
static int tunedNoteIdx(int note, int tune)
{
    return clamp<int>(note + tune, MIN_NOTE, AudioPlayMemory::keyLimit - 1);
}

void AudioPlayMemory::initNotesLookup(bool applyClockCorrection)
{
    constexpr int kMiddleNoteIdx = 60; // C5
    constexpr int kA4NoteIdx = 57;
    constexpr float kWtExpectedFreqA4 = 440.0f; // A4
    const float kWtExpectedFreqMiddleNote =
      kWtExpectedFreqA4 * powf(2.0f, (kMiddleNoteIdx - kA4NoteIdx) / 12.0f);

    constexpr int kWtSizesCount = 7;
    constexpr float kWtSizes[kWtSizesCount] = { 2048.0f, 1024.0f, 512.0f, 256.0f,
                                                128.0f,  64.0f,   32.0f };
    float* kWtTables[kWtSizesCount] = { wt2048Note, wt1024Note, wt512Note, wt256Note,
                                        wt128Note,  wt64Note,   wt32Note };
    float kWtNaturalFreq[kWtSizesCount];
    float kWtPitchMiddleNote[kWtSizesCount];

    for (int wtFreqIdx = 0; wtFreqIdx < kWtSizesCount; wtFreqIdx++)
    {
        kWtNaturalFreq[wtFreqIdx] = 44100.0f / kWtSizes[wtFreqIdx];
        kWtPitchMiddleNote[wtFreqIdx] = kWtExpectedFreqMiddleNote / kWtNaturalFreq[wtFreqIdx];
    }

    keyLimit = tuning::isDefault() ? 120 : NOTE_LOOKUP_SIZE;
    const float noteCorrection = applyClockCorrection ? NOTE_CORRECTION_COEFFICIENT : 1.0f;

    for (int noteIdx = 0; noteIdx < NOTE_LOOKUP_SIZE; noteIdx++)
    {
        // the project tuning (mtTuning.h): rel(k) is k - 60 for the default, so the table of a project without one is what it always was
        notes[noteIdx] = powf(2.0f, tuning::rel(noteIdx) / 12.0f) * noteCorrection;

        for (int wtFreqIdx = 0; wtFreqIdx < kWtSizesCount; wtFreqIdx++)
        {
            float* wtTable = kWtTables[wtFreqIdx];
            wtTable[noteIdx] = kWtPitchMiddleNote[wtFreqIdx] * notes[noteIdx];
        }
    }
}

AUDIO_CORE_FLASH void AudioPlayMemory::enableHeadroom(bool enabled)
{
    isHeadroomEnabled = enabled;
}

AUDIO_CORE_FLASH void AudioPlayMemory::enableSnapToZero(bool enabled)
{
    isSnapToZeroEnabled = enabled;
}

static uint32_t getMaxReadableFramesForAddress(const int16_t* sampleAddress, uint32_t sampleLength)
{
    if (sampleAddress == nullptr)
    {
        return 0;
    }
    for (size_t i = 0; i < kSampleInstrumentsCount; ++i)
    {
        if (mtProject.sampleMemory[i].isStreamed &&
            (mtProject.sampleMemory[i].address[0] == sampleAddress ||
             mtProject.sampleMemory[i].address[1] == sampleAddress))
        {
            return mtProject.sampleMemory[i].preCacheFrames;
        }
    }
    return sampleLength;
}

AUDIO_CORE_FLASH bool AudioPlayMemory::isZeroInPointZone(uint16_t position,
                                                         uint32_t sampleLength,
                                                         int16_t* sampleAddress)
{
    uint32_t maxReadable = getMaxReadableFramesForAddress(sampleAddress, sampleLength);
    if (maxReadable == 0)
    {
        return false;
    }

    if ((bool)isSnapToZeroEnabled == false)
    {
        uint32_t sampleIdx = (uint32_t)((float)position * ((float)sampleLength / MAX_16BIT));
        if (sampleIdx >= maxReadable)
        {
            return false;
        }

        return sampleAddress[sampleIdx] == 0;
    }

    auto [lowerAddress, initialAddress, upperAddress] =
      calculatePositionZoneAddresses(position, sampleLength, sampleAddress);

    (void)initialAddress;

    if ((uint32_t)(upperAddress - sampleAddress) >= maxReadable)
    {
        return false;
    }

    auto detectZeroCrossing = [sampleAddress, maxReadable](int16_t& value)
    { return isSampleInZeroCrossing(value, sampleAddress, sampleAddress + maxReadable); };

    int16_t* result = std::find_if(lowerAddress, upperAddress + 1, detectZeroCrossing);

    return result != upperAddress + 1;
}

//**************************************************************************************UPDATE START
AUDIO_CORE_RAM void AudioPlayMemory::update(void)
{
    if (isBlockedInstrument[currentInstrIdx])
        return;

    if (envelope.state == envelopePhaseIdle && !stackedPlay.enable)
    {
        if (playing)
        {
            stop();
        }
        envelopeUpdate(nullptr);
        return;
    }

    if (repitchTempo != 0.0f)
    {
        retuneRepitch();
    }

    audio_block_t* block = nullptr;
    switch (currentPlayMode)
    {
        case playModeSingleShot: block = updateSingleShot(); break;
        case playModeLoopForward: block = updateLoopForward(); break;
        case playModeLoopBackward: block = updateLoopBackward(); break;
        case playModePingpong: block = updateLoopPingpong(); break;
        case playModeSlice: block = updateSlice(); break;
        case playModeBeatSlice: block = updateBeatSlice(); break;
        case playModeGranular: block = updateGranular(); break;
        case playModeWavetable: block = updateWavetable(); break;
        default: break;
    }

    if (isHeadroomEnabled)
    {
        lowerVolume3dB(block);
    }

    if (tape.mode != tapefx::kOff)
    {
        tapeProcess(block);
    }

    envelopeUpdate(block);
}

AUDIO_CORE_RAM void AudioPlayMemory::lowerVolume3dB(audio_block_t* block)
{
    if (nullptr == block)
    {
        return;
    }

    int32_t* data = (int32_t*)block->data;
    for (int idx = 0; idx < AUDIO_BLOCK_SAMPLES / 2; idx++)
    {
        data[idx] = signed_halving_add_16_and_16(data[idx], 0);
    }
}

void AudioPlayMemory::init(Timer* timer, int channel, int voiceIdx)
{
    AudioPlayMemory::timer = timer;
    AudioPlayMemory::channel = channel;
    AudioPlayMemory::voiceIndex = (int8_t)voiceIdx;
}

//**************************************************************************************UPDATE END
//**************************************************************************************PLAY
AUDIO_CORE_FLASH uint8_t AudioPlayMemory::play(uint8_t instrIdx, int8_t note)
{
    // The play functions limit the note at the top only, and index the note table with it.
    if (note < MIN_NOTE)
        note = MIN_NOTE;
    tape.mode = tapefx::kOff; // a new note plays at normal speed, unless its step carries a Tape FX (stackedTape below)
    if (!isOscillatorMode(mtProject.instrument[instrIdx].playMode))
        oscLive = 0; // the playhead is now that of another mode: an Oscillator note with Osc retrig Keep has no cycle phase to resume
    // Repitch BPM (G14): every mode that takes it loops Start..End, the loop note sets it up (refreshStartParameters picks the direction)
    const uint8_t playMode = mtProject.instrument[instrIdx].repitchBpmOn() ? (uint8_t)playModeLoopForward : mtProject.instrument[instrIdx].playMode;
    switch (playMode)
    {
        case playModeSingleShot:
        case playModeSingleShotRev: playSingleShot(instrIdx, note); break;
        case playModeLoopForward:
        case playModeOscillator:
        case playModeOscillatorRev: playLoopForward(instrIdx, note); break;
        case playModeLoopBackward: playLoopBackward(instrIdx, note); break;
        case playModePingpong:
        case playModePingpongRev:
        case playModeOscillatorPingpong: playLoopPingpong(instrIdx, note); break;
        case playModeSlice: playSlice(instrIdx, note); break;
        case playModeBeatSlice: playBeatSlice(instrIdx, note); break;
        case playModeGranular: playGranular(instrIdx, note); break;
        case playModeWavetable: playWavetable(instrIdx, note); break;
        default: return 0;
    }

    if (stackedSlide.isSlideOnPlay)
    {
        setSlidePitch(stackedSlide.upOrDown, stackedSlide.dstValue, stackedSlide.time);
        stackedSlide.isSlideOnPlay = false;
    }

    if (stackedTape.mode != tapefx::kOff)
    {
        setTape(stackedTape.mode == tapefx::kStart, stackedTape.frames);
        stackedTape.mode = tapefx::kOff;
    }

    return 1;
}

AUDIO_CORE_FLASH void AudioPlayMemory::setTapeOnPlay(bool start, uint32_t frames)
{
    stackedTape.mode = start ? tapefx::kStart : tapefx::kStop;
    stackedTape.frames = frames;
}

// The pitch is the glide ramp of the slide FX, aimed at (Stop) or coming from (Start) the lowest note, so every play mode that glides
// follows it. The level is applied to the finished block in update().
AUDIO_CORE_FLASH void AudioPlayMemory::setTape(bool start, uint32_t frames)
{
    if (frames == 0)
    {
        frames = 1;
    }
    const float* table = (currentPlayMode == playModeWavetable) ? wt_notes : notes;
    const float lowest = table[MIN_NOTE] * pitchScale; // in the note's pitch units (an Oscillator note's cycleScale)

    AudioNoInterrupts();
    const float now = pitchControl < lowest ? lowest : pitchControl;
    const float from = start ? lowest : now;
    const float to = start ? now : lowest;
    pitchControl = from;
    constrainsInSamples.pitchSmoothing = frames;
    pitchSmoothingControl = (to - from) / (float)frames;
    pitchSmoothingControlCounter = 0;
    tape.mode = start ? tapefx::kStart : tapefx::kStop;
    tape.pos = 0;
    tape.total = frames;
    AudioInterrupts();
}

// After the block of a voice in a run: the level follows the tape speed (ramped across the block), then the run moves on one block.
// The end of a run-down releases the voice (its level is 0 by then).
AUDIO_CORE_RAM void AudioPlayMemory::tapeProcess(audio_block_t* block)
{
    const tapefx::Mode mode = static_cast<tapefx::Mode>(tape.mode);
    if (block)
    {
        float g = tapefx::gainFor(tapefx::ratio(mode, tape.pos, tape.total));
        const float gEnd = tapefx::gainFor(tapefx::ratio(mode, tape.pos + AUDIO_BLOCK_SAMPLES, tape.total));
        const float gInc = (gEnd - g) * (1.0f / (float)AUDIO_BLOCK_SAMPLES);
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
        {
            block->data[i] = (int16_t)((float)block->data[i] * g);
            g += gInc;
        }
    }
    tape.pos += AUDIO_BLOCK_SAMPLES;
    if (tape.pos >= tape.total)
    {
        tape.mode = tapefx::kOff;
        if (mode == tapefx::kStop)
        {
            envelopeRelease(5.0f);
            envelopeNoteOff();
        }
    }
}

AUDIO_CORE_FLASH void AudioPlayMemory::setSlideOnPlay(bool upOrDown, uint8_t dstValue, float time)
{
    stackedSlide.isSlideOnPlay = true;
    stackedSlide.upOrDown = upOrDown;
    stackedSlide.dstValue = dstValue;
    stackedSlide.time = time;
}

uint8_t AudioPlayMemory::playForPrev(uint8_t instr_idx, int8_t n)
{
    tuneForceFlag = 0;
    pointsForceFlag = 0;
    glideForceFlag = 0;
    fineTuneForceFlag = 0;
    wavetableWindowForceFlag = 0;
    sliceForcedFlag = 0;
    granularForcedFlag = 0;
    reverseDirectionFlag = 0;
    instrReverse = 0;
    repitchTempo = 0.0f;
    constrainsInSamples.pitchSmoothing = 0;

    play(instr_idx, n);

    lastNote = -1;
    return 1;
}

uint8_t AudioPlayMemory::playForPrev(int16_t* addr, uint32_t len, uint8_t /*type*/)
{
    uint32_t startPoint, endPoint;
    int8_t note = 60;
    playing = 0;
    loopBackwardFlag = 0;
    iPitchCounter = 0;
    fPitchCounter = 0;
    pitchSmoothingControlCounter = 0;

    currentGlide = 0;
    currentTune = 0;
    lastNote = -1;

    tuneForceFlag = 0;
    pointsForceFlag = 0;
    glideForceFlag = 0;
    fineTuneForceFlag = 0;
    wavetableWindowForceFlag = 0;
    sliceForcedFlag = 0;
    granularForcedFlag = 0;
    reverseDirectionFlag = 0;
    instrReverse = 0;
    repitchTempo = 0.0f;
    constrainsInSamples.pitchSmoothing = 0;

    currentPlayMode = playModeSingleShot;

    currentSampleLength = len;
    currentStartAddress = addr;
    currentIsStreamed = false;
    currentPreCacheFrames = 0;
    if (channel == 0 && voiceIndex >= 0)
    {
        voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
    }
    if ((note + currentTune) > (keyLimit - 1))
    {
        if (lastNote > note)
            currentTune = (keyLimit - 1) - lastNote;
        else
            currentTune = (keyLimit - 1) - note;
    }
    if ((note + currentTune) < MIN_NOTE)
    {
        if ((lastNote >= 0) && (lastNote < note))
            currentTune = MIN_NOTE - lastNote;
        else
            currentTune = MIN_NOTE - note;
    }

    if (currentPlayMode == playModeWavetable)
    {
        switch (mtProject.instrument[currentInstrIdx].sample.wavetable_window_size)
        {
            case 32: wt_notes = wt32Note; break;
            case 64: wt_notes = wt64Note; break;
            case 128: wt_notes = wt128Note; break;
            case 256: wt_notes = wt256Note; break;
            case 512: wt_notes = wt512Note; break;
            case 1024: wt_notes = wt1024Note; break;
            case 2048: wt_notes = wt2048Note; break;
            default: break;
        }
    }
    if (lastNote >= 0)
        pitchControl = (currentPlayMode != playModeWavetable)
                         ? (float)notes[tunedNoteIdx(lastNote, currentTune)]
                         : (float)wt_notes[tunedNoteIdx(lastNote, currentTune)];
    else
        pitchControl = (currentPlayMode != playModeWavetable) ? (float)notes[note + currentTune]
                                                              : (float)wt_notes[note + currentTune];

    int16_t* data = addr;

    if (currentPlayMode == playModeWavetable)
    {
        wavetableWindowSize = SERUM_WAVETABLE_WINDOW_LEN;
        if (wavetableWindowForceFlag)
            currentWindow = forcedWavetableWindow;
        else
            currentWindow = 0;
        constrainsInSamples.endPoint = wavetableWindowSize * 256; // nie ma znaczenia
        constrainsInSamples.loopPoint1 = 0; // currentWindow*wavetableWindowSize;
        constrainsInSamples.loopPoint2 =
          wavetableWindowSize; // (currentWindow+1)*wavetableWindowSize;
        constrainsInSamples.loopLength = wavetableWindowSize;
        pointsInSamples.start = 0;
    }

    startPoint = 0;
    endPoint = MAX_16BIT;
    currentFineTune = 0;
    finetunePitchControl = 0;

    pointsInSamples.start =
      (uint32_t)((float)startPoint * ((float)currentSampleLength / MAX_16BIT));
    pointsInSamples.end = (uint32_t)((float)endPoint * ((float)currentSampleLength / MAX_16BIT));
    constrainsInSamples.endPoint = pointsInSamples.end - pointsInSamples.start;

    if (currentPlayMode != playModeWavetable)
    {
        next = data + pointsInSamples.start;
        length = currentSampleLength - pointsInSamples.start;
    }
    else
    {
        next = data;
        length = currentSampleLength;
    }

    playing = 1;

    return successInit;
}

uint8_t AudioPlayMemory::playForPrev(int16_t* addr, uint32_t len, uint8_t n, uint8_t type)
{
    uint32_t startPoint, endPoint;
    int8_t note = n;
    playing = 0;
    loopBackwardFlag = 0;
    iPitchCounter = 0;
    fPitchCounter = 0;
    pitchSmoothingControlCounter = 0;

    currentGlide = 0;
    currentTune = 0;
    lastNote = -1;
    currentStartAddress = addr;
    currentPlayMode = playModeSingleShot;
    currentSampleLength = len;
    currentIsStreamed = false;
    currentPreCacheFrames = 0;
    if (channel == 0 && voiceIndex >= 0)
    {
        voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
    }

    tuneForceFlag = 0;
    pointsForceFlag = 0;
    glideForceFlag = 0;
    fineTuneForceFlag = 0;
    wavetableWindowForceFlag = 0;
    sliceForcedFlag = 0;
    granularForcedFlag = 0;
    reverseDirectionFlag = 0;
    instrReverse = 0;
    repitchTempo = 0.0f;

    constrainsInSamples.pitchSmoothing = 0;

    if ((note + currentTune) > (keyLimit - 1))
    {
        if (lastNote > note)
            currentTune = (keyLimit - 1) - lastNote;
        else
            currentTune = (keyLimit - 1) - note;
    }
    if ((note + currentTune) < MIN_NOTE)
    {
        if ((lastNote >= 0) && (lastNote < note))
            currentTune = MIN_NOTE - lastNote;
        else
            currentTune = MIN_NOTE - note;
    }

    if (type == mtSampleTypeWavetable)
    {
        switch (mtProject.instrument[currentInstrIdx].sample.wavetable_window_size)
        {
            case 32: wt_notes = wt32Note; break;
            case 64: wt_notes = wt64Note; break;
            case 128: wt_notes = wt128Note; break;
            case 256: wt_notes = wt256Note; break;
            case 512: wt_notes = wt512Note; break;
            case 1024: wt_notes = wt1024Note; break;
            case 2048: wt_notes = wt2048Note; break;
            default: break;
        }
    }

    if (lastNote >= 0)
        pitchControl = (currentPlayMode != playModeWavetable)
                         ? (float)notes[tunedNoteIdx(lastNote, currentTune)]
                         : (float)wt_notes[tunedNoteIdx(lastNote, currentTune)];
    else
        pitchControl = (currentPlayMode != playModeWavetable) ? (float)notes[note + currentTune]
                                                              : (float)wt_notes[note + currentTune];

    int16_t* data = addr;

    startPoint = 0;
    endPoint = MAX_16BIT;
    currentFineTune = 0;
    finetunePitchControl = 0;
    if (currentPlayMode == playModeWavetable)
    {
        wavetableWindowSize = SERUM_WAVETABLE_WINDOW_LEN;
        if (wavetableWindowForceFlag)
            currentWindow = forcedWavetableWindow;
        else
            currentWindow = 0;
        constrainsInSamples.endPoint = wavetableWindowSize * 256; // nie ma znaczenia
        constrainsInSamples.loopPoint1 = 0; // currentWindow*wavetableWindowSize;
        constrainsInSamples.loopPoint2 =
          wavetableWindowSize; // (currentWindow+1)*wavetableWindowSize;
        constrainsInSamples.loopLength = wavetableWindowSize;
        pointsInSamples.start = 0;
    }

    pointsInSamples.start =
      (uint32_t)((float)startPoint * ((float)currentSampleLength / MAX_16BIT));
    pointsInSamples.end = (uint32_t)((float)endPoint * ((float)currentSampleLength / MAX_16BIT));
    constrainsInSamples.endPoint = pointsInSamples.end - pointsInSamples.start;

    if (currentPlayMode != playModeWavetable)
    {
        next = data + pointsInSamples.start;
        length = currentSampleLength - pointsInSamples.start;
    }
    else
    {
        next = data;
        length = currentSampleLength;
    }

    playing = 1;

    return successInit;
}

//*******************************************************************************************************************

void AudioPlayMemory::stop(void)
{
    //	__disable_irq();
    AudioNoInterrupts();
    playing = 0;
    tape.mode = tapefx::kOff;
    if (channel == 0 && voiceIndex >= 0)
    {
        voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
    }
    AudioInterrupts();
    //	__enable_irq();
}

void AudioPlayMemory::setWavetableWindow(int16_t value)
{
    if ((mtProject.instrument[currentInstrIdx].playMode != playModeWavetable) &&
        !mtProject.instrument[currentInstrIdx].isScan())
        return;

    if ((uint32_t)value >= mtProject.instrument[currentInstrIdx].wtWindowCount())
        currentWindow = mtProject.instrument[currentInstrIdx].wtWindowCount() - 1;
    else if (value < 0)
        currentWindow = 0;
    else
        currentWindow = value;
}

void AudioPlayMemory::setLP1(
  uint16_t value) // w audio engine zadba zeby zapodac odpowiednia wartosc gdy force
{
    if (!((currentPlayMode == playModeLoopForward) || (currentPlayMode == playModeLoopBackward) ||
          (currentPlayMode == playModePingpong)))
        return;

    uint32_t lastSamplePointsLoop1 = pointsInSamples.loop1;

    if (samplePointsSource != nullptr)
    {
        pointsInSamples.loop1 = samplePointsSource->pointsInSamples.loop1;
    }
    else
    {
        pointsInSamples.loop1 = calculatePointPositionAndSnapToZero(
          value, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
    }

    if ((pointsInSamples.loop1 < pointsInSamples.start) ||
        (pointsInSamples.loop1 > pointsInSamples.loop2) ||
        (pointsInSamples.loop1 > pointsInSamples.end))
    {
        pointsInSamples.loop1 = lastSamplePointsLoop1;
        return;
    }

    constrainsInSamples.loopPoint1 = pointsInSamples.loop1 - pointsInSamples.start;
    constrainsInSamples.loopLength = pointsInSamples.loop2 - pointsInSamples.loop1;

    //	next = mtProject.instrument[currentInstr_idx].sample.address + samplePoints.start;
}
void AudioPlayMemory::setLP2(
  uint16_t value) // w audio engine zadba zeby zapodac odpowiednia wartosc gdy force
{
    if (!((currentPlayMode == playModeLoopForward) || (currentPlayMode == playModeLoopBackward) ||
          (currentPlayMode == playModePingpong)))
        return;

    uint32_t lastSamplePointsLoop2 = pointsInSamples.loop2;

    if (samplePointsSource != nullptr)
    {
        pointsInSamples.loop2 = samplePointsSource->pointsInSamples.loop2;
    }
    else
    {
        pointsInSamples.loop2 = calculatePointPositionAndSnapToZero(
          value, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
    }

    if (pointsInSamples.loop2 >= pointsInSamples.end)
    {
        assert(pointsInSamples.end != 0);
        pointsInSamples.loop2 = pointsInSamples.end - 1;
    }

    if ((pointsInSamples.loop2 < pointsInSamples.start) ||
        (pointsInSamples.loop2 < pointsInSamples.loop1) ||
        (pointsInSamples.loop1 > pointsInSamples.end))
    {
        pointsInSamples.loop2 = lastSamplePointsLoop2;
        return;
    }

    constrainsInSamples.loopPoint2 = pointsInSamples.loop2 - pointsInSamples.start;
    constrainsInSamples.loopLength = pointsInSamples.loop2 - pointsInSamples.loop1;

    //	int16_t * lastNext = next;
    //	next = mtProject.instrument[currentInstr_idx].sample.address + samplePoints.start;
    //	int32_t localShift = (int32_t)(lastNext - next);
    //	iPitchCounter += localShift;
}

void AudioPlayMemory::setGlide(uint16_t value, int8_t currentNote, uint8_t instr_idx)
{
    uint32_t localSampleConstrainsGlide = (uint32_t)(value * 44.1);
    // the table is read only for a previous note (lastNote -1 is no index), in the note's pitch units (an Oscillator note's cycleScale)
    const bool glides = (lastNote >= 0) && (lastNote != currentNote);
    const float localGlideControl =
      glides ? ((float)notes[tunedNoteIdx(currentNote, mtProject.instrument[instr_idx].tune)] -
                (float)notes[tunedNoteIdx(lastNote, mtProject.instrument[instr_idx].tune)]) *
                 pitchScale / localSampleConstrainsGlide
             : 0.0f;
    AudioNoInterrupts();
    constrainsInSamples.pitchSmoothing = localSampleConstrainsGlide;
    if (glides)
        pitchSmoothingControl = localGlideControl;
    else
        pitchSmoothingControl = 0;
    AudioInterrupts();
}

// The pitch control Finetune adds to key idx of table t. Without a tuning (and in 12 notes of 1200 cents) a hundredth of the way to the next key (value > 0) or
// the one below (value < 0), as it always was. In a tuning whose keys are not 100 cents apart (microtuning phase 3, mtTuning.h fineCents) the value is cents
static float fineShift(int8_t value, const float* t, int idx)
{
    if (tuning::fineCents())
        return t[idx] * (powf(2.0f, float(value) / 1200.0f) - 1.0f);
    if (value >= 0)
        return (idx + 1 < AudioPlayMemory::keyLimit) ? value * ((t[idx + 1] - t[idx]) / MAX_INSTRUMENT_FINETUNE) : 0.0f;
    return (idx - 1 >= MIN_NOTE) ? (-value) * ((t[idx - 1] - t[idx]) / MAX_INSTRUMENT_FINETUNE) : 0.0f;
}

void AudioPlayMemory::setFineTune(int8_t value, int8_t currentNote)
{
    if (currentPlayMode == playModeBeatSlice)
        currentNote = 60;

    float localPitchControl = pitchControl;
    float localFinetunePitchControl = finetunePitchControl;
    const float* localNoteTable =
      (mtProject.instrument[currentInstrIdx].playMode == playModeWavetable) ? wt_notes : notes;
    int noteAndTuneIdx = tunedNoteIdx(currentNote, currentTune);

    localPitchControl -= localFinetunePitchControl;
    localFinetunePitchControl = fineShift(value, localNoteTable, noteAndTuneIdx) * pitchScale;
    localPitchControl += localFinetunePitchControl;

    AudioNoInterrupts();
    pitchControl = localPitchControl;
    finetunePitchControl = localFinetunePitchControl;
    currentFineTune = value;
    AudioInterrupts();
}

void AudioPlayMemory::refreshGranularPosition()
{

    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
    {
        granularPositionRefreshFlag = 0;
        return;
    }

    uint16_t grainLengthToUse =
      (currentGranularLength >= MIN_GRANULAR_LENGTH)
        ? currentGranularLength
        : (granularLengthForcedFlag ? forcedGranularLength
                                    : mtProject.instrument[currentInstrIdx].granular.grainLength);

    auto [startGranular, loopPoint1Granular, loopPoint2Granular, endGranular] =
      calculateGranularPoints(currentGranularPosition,
                              grainLengthToUse,
                              mtProject.instrument[currentInstrIdx].sample.length);

    pointsInSamples.start =
      (uint32_t)((float)startGranular * ((float)currentSampleLength / MAX_16BIT));
    pointsInSamples.end = (uint32_t)((float)endGranular * ((float)currentSampleLength / MAX_16BIT));

    pointsInSamples.loop1 =
      (uint32_t)((float)loopPoint1Granular * ((float)currentSampleLength / MAX_16BIT));
    pointsInSamples.loop2 =
      (uint32_t)((float)loopPoint2Granular * ((float)currentSampleLength / MAX_16BIT));

    length = currentSampleLength - pointsInSamples.start;

    constrainsInSamples.loopPoint1 = pointsInSamples.loop1 - pointsInSamples.start;
    constrainsInSamples.loopPoint2 = pointsInSamples.loop2 - pointsInSamples.start;
    constrainsInSamples.loopLength = pointsInSamples.loop2 - pointsInSamples.loop1;
    constrainsInSamples.endPoint = pointsInSamples.end - pointsInSamples.start;

    granularPositionRefreshFlag = 0;
}

std::tuple<uint16_t, uint16_t, uint16_t, uint16_t> AudioPlayMemory::calculateGranularPoints(
  uint16_t granularPosition,
  uint16_t grainLength,
  uint32_t sampleLength)
{
    // An empty instrument has no sample to measure the grain against.
    // Keep the quotient in uint32_t before clamping so grainLength > sampleLength (e.g. a sample
    // shorter than MIN_GRANULAR_LENGTH) saturates at uint16_t::max() instead of wrapping.
    // The loop points lie one unit inside the zone on either side. A zone of fewer than four
    // units, which is all that a short grain of a long sample comes to, leaves a loop without
    // length or with its points swapped.
    constexpr uint32_t kMinGranularLength = 4;
    constexpr uint32_t kMaxGranularLength = std::numeric_limits<uint16_t>::max();
    const uint32_t rawGranularLength =
      sampleLength > 0 ? ((uint32_t)grainLength * kMaxGranularLength) / sampleLength : 0;
    const uint16_t granularLength =
      (uint16_t)clamp<uint32_t>(rawGranularLength, kMinGranularLength, kMaxGranularLength);

    int upperZoneLength = granularLength / 2 + (granularLength / 2 - std::min((int)granularPosition,
                                                                              granularLength / 2));
    int lowerZoneLength =
      granularLength / 2 +
      (granularLength / 2 -
       std::min((int)(std::numeric_limits<uint16_t>::max() - (int)granularPosition),
                granularLength / 2));

    int32_t granularDownConstrain = granularPosition - lowerZoneLength;
    int32_t granularUpConstrain = granularPosition + upperZoneLength;

    uint16_t startGranular = (granularDownConstrain > 0) ? (uint16_t)granularDownConstrain : 0;
    uint16_t loopPoint1Granular = startGranular + 1;
    uint16_t endGranular =
      (granularUpConstrain < MAX_16BIT) ? (uint16_t)granularUpConstrain : MAX_16BIT;
    uint16_t loopPoint2Granular = endGranular - 1;

    return std::make_tuple(startGranular, loopPoint1Granular, loopPoint2Granular, endGranular);
}

uint32_t AudioPlayMemory::calculatePointPositionAndSnapToZero(uint16_t position,
                                                              uint32_t sampleLength,
                                                              int16_t* sampleAddress)
{
    uint32_t maxReadable = getMaxReadableFramesForAddress(sampleAddress, sampleLength);
    if ((bool)isSnapToZeroEnabled == false || maxReadable == 0)
    {
        return (uint32_t)((float)position * ((float)sampleLength / MAX_16BIT));
    }

    auto [lowerBoundaryAddress, initialAddress, upperBoundaryAddress] =
      calculatePositionZoneAddresses(position, sampleLength, sampleAddress);

    if ((uint32_t)(upperBoundaryAddress - sampleAddress) >= maxReadable)
    {
        return (uint32_t)((float)position * ((float)sampleLength / MAX_16BIT));
    }

    auto detectZeroCrossing = [sampleAddress, maxReadable](int16_t& value)
    { return isSampleInZeroCrossing(value, sampleAddress, sampleAddress + maxReadable); };

    int16_t* lowerBoundaryResult =
      std::find_if(lowerBoundaryAddress, initialAddress + 1, detectZeroCrossing);

    static constexpr int kNotFound = std::numeric_limits<int>::min();
    int lowerBoundaryShift = (lowerBoundaryResult == initialAddress + 1)
                               ? kNotFound
                               : initialAddress - lowerBoundaryResult;
    int16_t* upperBoundaryResult =
      std::find_if(initialAddress, upperBoundaryAddress + 1, detectZeroCrossing);
    int upperBoundaryShift = (upperBoundaryResult == upperBoundaryAddress + 1)
                               ? kNotFound
                               : upperBoundaryResult - initialAddress;

    int shift = 0;
    if (lowerBoundaryShift != kNotFound && upperBoundaryShift != kNotFound)
    {
        if (upperBoundaryShift <= lowerBoundaryShift)
        {
            shift = upperBoundaryShift;
        }
        else
        {
            shift = -lowerBoundaryShift;
        }
    }
    else if (lowerBoundaryShift == kNotFound && upperBoundaryShift != kNotFound)
    {
        shift = upperBoundaryShift;
    }
    else if (lowerBoundaryShift != kNotFound && upperBoundaryShift == kNotFound)
    {
        shift -= lowerBoundaryShift;
    }

    uint32_t initialPosition =
      (uint32_t)((float)position * ((float)sampleLength / (float)MAX_16BIT));

    return (uint32_t)((int)initialPosition + shift);
}

std::tuple<int16_t*, int16_t*, int16_t*> AudioPlayMemory::calculatePositionZoneAddresses(
  uint16_t position,
  uint32_t sampleLength,
  int16_t* sampleAddress)
{
    int kSnapZoneLength = 128;
    int upperZoneLength =
      std::min(kSnapZoneLength / 2, std::numeric_limits<uint16_t>::max() - position);

    int lowerZoneLength = std::min(kSnapZoneLength / 2, (int)position);

    if (upperZoneLength < kSnapZoneLength / 2)
    {
        int dif = kSnapZoneLength / 2 - upperZoneLength;
        lowerZoneLength += dif;
    }
    else if (lowerZoneLength < kSnapZoneLength / 2)
    {
        int dif = kSnapZoneLength / 2 - lowerZoneLength;
        upperZoneLength += dif;
    }

    assert(kSnapZoneLength == (lowerZoneLength + upperZoneLength));
    int upperBoundary =
      clamp((int)position + upperZoneLength, 0, (int)std::numeric_limits<uint16_t>::max());
    int lowerBoundary =
      clamp((int)position - lowerZoneLength, 0, (int)std::numeric_limits<uint16_t>::max());

    uint32_t upperBoundaryPosition =
      (uint32_t)((float)upperBoundary * ((float)sampleLength / (float)MAX_16BIT));

    uint32_t lowerBoundaryPosition =
      (uint32_t)((float)lowerBoundary * ((float)sampleLength / (float)MAX_16BIT));

    uint32_t initialPosition =
      (uint32_t)((float)position * ((float)sampleLength / (float)MAX_16BIT));

    return std::make_tuple(sampleAddress + lowerBoundaryPosition,
                           sampleAddress + initialPosition,
                           sampleAddress + upperBoundaryPosition);
}

bool AudioPlayMemory::isSampleInZeroCrossing(int16_t& value,
                                             const int16_t* sampleBeginAddress,
                                             const int16_t* sampleEndAddress)
{
    if (value == 0)
    {
        return true;
    }

    if (value <= kSnapToZeroThreshold && value >= -kSnapToZeroThreshold)
    {
        const int16_t* address = &value;
        const int16_t* previousAddress = clamp(address - 1, sampleBeginAddress, sampleEndAddress);
        const int16_t* nextAddress = clamp(address + 1, sampleBeginAddress, sampleEndAddress);

        // if product of two values is less than 0 it means that the values have opposite sign
        int multWithPrevious = (int)value * (int)(*previousAddress);
        int multWithNext = (int)value * (int)(*nextAddress);

        return multWithPrevious < 0 || multWithNext < 0;
    }

    return false;
}

void AudioPlayMemory::setGranularPosition(uint16_t val)
{
    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
        return;

    currentGranularPosition = val;

    granularPositionRefreshFlag = 1;
}
void AudioPlayMemory::setGranularGrainLength()
{
    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
        return;

    currentGranularLength = granularLengthForcedFlag
                              ? forcedGranularLength
                              : mtProject.instrument[currentInstrIdx].granular.grainLength;
    granularPositionRefreshFlag = 1;
}
void AudioPlayMemory::setGranularGrainLength(uint16_t val)
{
    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
        return;

    currentGranularLength = val;
    granularPositionRefreshFlag = 1;
}
void AudioPlayMemory::setGranularWave(uint8_t type)
{
    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
        return;
    switch (type)
    {
        case granularShapeSquare: granularEnvelopeTab = squareTab; break;
        case granularShapeGauss: granularEnvelopeTab = gaussTab; break;
        case granularShapeTriangle: granularEnvelopeTab = triangleTab; break;
        default: break;
    }
}
void AudioPlayMemory::setGranularLoopMode(uint8_t type)
{
    if (mtProject.instrument[currentInstrIdx].playMode != playModeGranular)
        return;
    granularLoopType = type;
}

void AudioPlayMemory::setTune(int8_t tune, int8_t currentNote)
{
    // in int: the tune plus the resample tune, and the note plus either, can pass 127
    int value = tune + mtProject.instrument[currentInstrIdx].tuneResample;

    if ((currentNote + value) > (keyLimit - 1))
        value = (keyLimit - 1) - currentNote;
    if ((currentNote + value) < MIN_NOTE)
        value = MIN_NOTE - currentNote;

    uint8_t localPlaymode = mtProject.instrument[currentInstrIdx].playMode;

    float localPitchControl = pitchControl;

    int lastNoteAndTuneIdx = currentNote + currentTune;
    if (lastNoteAndTuneIdx < 0)
        lastNoteAndTuneIdx = 0;
    else if (lastNoteAndTuneIdx > keyLimit - 1)
        lastNoteAndTuneIdx = keyLimit - 1;

    const float* local_notes = (localPlaymode != playModeWavetable) ? notes : wt_notes;
    // the note table steps and limits in the note's pitch units (an Oscillator note's cycleScale)
    const float scale = pitchScale;

    localPitchControl -= local_notes[lastNoteAndTuneIdx] * scale;
    localPitchControl += local_notes[currentNote + value] * scale;
    const float pitchMax = local_notes[keyLimit - 1] * scale;
    const float pitchMin = local_notes[MIN_NOTE] * scale;
    AudioNoInterrupts();
    pitchControl = localPitchControl;
    currentTune = value;

    if (pitchControl > pitchMax)
    {
        pitchControl = pitchMax;
    }
    else if (pitchControl < pitchMin)
    {
        pitchControl = pitchMin;
    }
    AudioInterrupts();
    setFineTune(currentFineTune, currentNote);
}

void AudioPlayMemory::setTuneForceFlag()
{
    tuneForceFlag = 1;
}
void AudioPlayMemory::clearTuneForceFlag()
{
    tuneForceFlag = 0;
}
void AudioPlayMemory::setForcedTune(int8_t value)
{
    forcedTune = value;
}

void AudioPlayMemory::setPointsForceFlag()
{
    pointsForceFlag = 1;
}
void AudioPlayMemory::clearPointsForceFlag()
{
    pointsForceFlag = 0;
}
void AudioPlayMemory::setGlideForceFlag()
{
    glideForceFlag = 1;
}
void AudioPlayMemory::clearGlideForceFlag()
{
    glideForceFlag = 0;
}

void AudioPlayMemory::setForcedGlide(uint16_t value)
{
    forcedGlide = value;
}

void AudioPlayMemory::setFineTuneForceFlag()
{
    fineTuneForceFlag = 1;
}
void AudioPlayMemory::clearFineTuneForceFlag()
{
    fineTuneForceFlag = 0;
}
void AudioPlayMemory::setForcedFineTune(int8_t value)
{
    forcedFineTune = value;
}

void AudioPlayMemory::setForcedPoints(int32_t sp, int32_t lp1, int32_t lp2, int32_t ep)
{
    if (sp != -1)
        forcedStartPoint = sp;
    else
        forcedStartPoint = mtProject.instrument[currentInstrIdx].startPoint;
    if (lp1 != -1)
        forcedLoopPoint1 = lp1;
    else
        forcedLoopPoint1 = mtProject.instrument[currentInstrIdx].loopPoint1;
    if (lp2 != -1)
        forcedLoopPoint2 = lp2;
    else
        forcedLoopPoint2 = mtProject.instrument[currentInstrIdx].loopPoint2;
    if (ep != -1)
        forcedEndPoint = ep;
    else
        forcedEndPoint = mtProject.instrument[currentInstrIdx].endPoint;
}

void AudioPlayMemory::setWavetableWindowForceFlag()
{
    wavetableWindowForceFlag = 1;
}
void AudioPlayMemory::clearWavetableWindowForceFlag()
{
    wavetableWindowForceFlag = 0;
}
void AudioPlayMemory::setForcedWavetableWindow(uint32_t val)
{
    if (val >= mtProject.instrument[currentInstrIdx].wtWindowCount())
        forcedWavetableWindow =
          mtProject.instrument[currentInstrIdx].wtWindowCount() - 1;
    else
        forcedWavetableWindow = val;
}

void AudioPlayMemory::setGranularPosForceFlag()
{
    granularForcedFlag = 1;
}
void AudioPlayMemory::clearGranularPosForceFlag()
{
    granularForcedFlag = 0;
}
void AudioPlayMemory::setForcedGranularPos(uint16_t value)
{
    forcedGranularPosition = value;
}

void AudioPlayMemory::setGranularLenForceFlag()
{
    granularLengthForcedFlag = 1;
}
void AudioPlayMemory::clearGranularLenForceFlag()
{
    granularLengthForcedFlag = 0;
}
void AudioPlayMemory::setForcedGranularLen(uint16_t value)
{
    forcedGranularLength = value;
}

void AudioPlayMemory::setReverse()
{
    reverseDirectionFlag = 1 ^ instrReverse;
    syncOscRing();
}
void AudioPlayMemory::clearReverse()
{
    reverseDirectionFlag = instrReverse;
    syncOscRing();
}

// An Oscillator note on the reverse kernel plays the L - 1 positions of its ring as the cycle (the cycleScale of playLoopForward). A Reverse step FX
// turns the note over after the note-on, so the pitch units follow the direction: (L - 1) / L when it runs backwards, back when it runs forwards
void AudioPlayMemory::syncOscRing()
{
    const uint32_t len = constrainsInSamples.loopLength;
    const uint8_t want = (oscLive && len > 1 && reverseDirectionFlag && currentPlayMode == playModeLoopForward) ? 1 : 0;
    if (!oscLive)
    {
        oscRingScaled = 0; // not an Oscillator note: no units to move
        return;
    }
    if (want == oscRingScaled || len < 2)
    {
        return;
    }
    const float ratio = want ? (float)(len - 1) / (float)len : (float)len / (float)(len - 1);
    AudioNoInterrupts();
    pitchControl *= ratio;
    pitchSmoothingControl *= ratio;
    finetunePitchControl *= ratio;
    pitchScale *= ratio;
    oscRingScaled = want;
    AudioInterrupts();
}
void AudioPlayMemory::setInterpolationEnable(bool value)
{
    enableInterpolation = value;
}
uint16_t AudioPlayMemory::getPosition()
{
    return (uint16_t)(65535 *
                      ((pointsInSamples.start + iPitchCounter) / (float)currentSampleLength));
}
int16_t* AudioPlayMemory::getStartAddresIfPlaying()
{
    return playing ? (int16_t*)currentStartAddress : nullptr;
}
uint32_t AudioPlayMemory::getLengthIfPlaying()
{
    return playing ? length : 0;
}

void AudioPlayMemory::setForcedSlice(uint8_t value)
{
    if (mtProject.instrument[currentInstrIdx].sliceNumber == 0)
        forcedSlice = 0;
    else if (value > mtProject.instrument[currentInstrIdx].sliceNumber - 1)
        forcedSlice = mtProject.instrument[currentInstrIdx].sliceNumber - 1;
    else
        forcedSlice = value;
}
void AudioPlayMemory::setSliceForcedFlag()
{
    sliceForcedFlag = 1;
}
void AudioPlayMemory::clearSliceForcedFlag()
{
    sliceForcedFlag = 0;
}
void AudioPlayMemory::setCurrentInstrIdx(uint8_t n)
{
    currentInstrIdx = n;
}

void AudioPlayMemory::clean(void)
{
    if (!playing)
    {
        next = NULL;
        length = 0;
        pitchControl = 1;
        iPitchCounter = 0;
        fPitchCounter = 0;
        currentPlayMode = 0;
        playing = 0;
        loopBackwardFlag = 0;
        lastNote = -1;
        currentGlide = 0;
        pitchSmoothingControlCounter = 0;
        pitchSmoothingControl = 0;
        finetunePitchControl = 0;
        currentTune = 0;
        wavetableWindowSize = 0;
        currentWindow = 0;
        waveTablePosition = 0;
        //	    wavetableSync=0;
        //	    wavetablePWM=0;
        //	    wavetableFlip=0;
        //	    wavetableQuantize=0;
        currentInstrIdx = 0;
        currentFineTune = 0;

        pointsInSamples.start = 0;
        pointsInSamples.end = 0;
        pointsInSamples.loop1 = 0;
        pointsInSamples.loop2 = 0;

        constrainsInSamples.loopLength = 0;
        constrainsInSamples.loopPoint1 = 0;
        constrainsInSamples.loopPoint2 = 0;
        constrainsInSamples.endPoint = 0;

        constrainsInSamples.pitchSmoothing = 0;

        currentSampleLength = 0;
        currentIsStreamed = false;
        currentPreCacheFrames = 0;
        currentSliceCacheAddress = nullptr;
        currentSliceCacheFrames = 0;
        if (channel == 0 && voiceIndex >= 0)
        {
            voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
        }
    }
}
// PLAY OBSÓGA OGÓLNA
void AudioPlayMemory::refreshStartParameters()
{
    if (playing == 1)
        needSmoothingFlag = 1;
    playing = 0;
    loopBackwardFlag = 0;
    iPitchCounter = 0;
    fPitchCounter = 0;
    pitchSmoothingControlCounter = 0;
    pitchScale = 1.0f; // playLoopForward sets an Oscillator note's cycleScale

    currentGlide = glideForceFlag ? forcedGlide : mtProject.instrument[currentInstrIdx].glide;

    currentTune = (tuneForceFlag ? forcedTune : mtProject.instrument[currentInstrIdx].tune) +
                  mtProject.instrument[currentInstrIdx].tuneResample;

    currentFineTune =
      fineTuneForceFlag ? forcedFineTune : mtProject.instrument[currentInstrIdx].fineTune;

    currentStartAddress = mtProject.sampleMemory[currentInstrIdx].address[channel];

    // The reverse modes run as their base mode with the direction flag set at note-on (the streamer, the loop point setters
    // and the update dispatch only ever see the base mode)
    uint8_t instrMode = mtProject.instrument[currentInstrIdx].playMode;
    uint8_t modeReverse = 0;
    if (instrMode == playModeSingleShotRev)
    {
        instrMode = playModeSingleShot;
        modeReverse = 1;
    }
    else if (instrMode == playModePingpongRev)
    {
        instrMode = playModePingpong;
        modeReverse = 1;
    }
    else if (instrMode == playModeOscillator)
    {
        instrMode = playModeLoopForward;
    }
    else if (instrMode == playModeOscillatorRev)
    {
        // the Oscillator read backwards over its cycle: the loop forward note with the direction flag set (the start is the cycle end)
        instrMode = playModeLoopForward;
        modeReverse = 1;
    }
    else if (instrMode == playModeOscillatorPingpong)
    {
        instrMode = playModePingpong;
    }
    if (mtProject.instrument[currentInstrIdx].repitchBpmOn())
    {
        // Repitch BPM: a loop over Start..End, backwards for 1-Shot Rev and Loop Backward, out and back for the two Pingpong modes
        modeReverse = (modeReverse || instrMode == playModeLoopBackward) ? 1 : 0;
        instrMode = (instrMode == playModePingpong) ? playModePingpong : playModeLoopForward;
    }
    oscScan = 0; // playLoopForward sets it for an Oscillator note
    reverseDirectionFlag ^= (modeReverse ^ instrReverse);
    instrReverse = modeReverse;
    repitchTempo = 0.0f;
    currentPlayMode = instrMode;

    currentSampleLength = mtProject.instrument[currentInstrIdx].sample.length;

    currentIsStreamed = (currentPlayMode != playModeWavetable &&
                         currentPlayMode != playModeGranular) &&
                        mtProject.sampleMemory[currentInstrIdx].isStreamed;
    currentPreCacheFrames = mtProject.sampleMemory[currentInstrIdx].preCacheFrames;
    currentSliceCacheAddress = nullptr;
    currentSliceCacheFrames = 0;
    if (!currentIsStreamed && channel == 0 && voiceIndex >= 0)
    {
        voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
    }
}

// Tempo repitch (Steps on the instrument): the part Start..End of the sample (constrainsInSamples.endPoint frames, read at pitch 1.0 per
// frame) lasts Steps steps of 15 / tempo seconds each at C5, so the pitch is endPoint * tempo / (Steps * 15 * 44100) times the note pitch.
// Called by the play functions of the modes that take it once the points are known, 0 steps or a streamed sample leaves the pitch alone
// Repitch BPM (G14): the speed is tempo / BPM at most 8x (the M8 REP.BPM cap, BPM 0 plays at 8x), the note and Tune are ignored (Finetune
// stays, scaled like the Oscillator cycleScale) and there is no glide. The tempo the note follows is capped at 8 x BPM (repitchCapTempo), so a
// note at the cap does not move until the tempo comes back under it. BPM 0 never follows (repitchTempo stays 0)
static float repitchCapTempo(const strInstrument& instrument, float tempo)
{
    return instrument.repitchBpmOn() ? std::min(tempo, 8.0f * (float)(instrument.wavetableCurrentWindow >> 24)) : tempo;
}

void AudioPlayMemory::applyRepitch()
{
    const strInstrument& instrument = mtProject.instrument[currentInstrIdx];
    const uint8_t steps = instrument.repitchSteps();
    const bool bpm = instrument.repitchBpmOn();
    const float tempo = sequencer.getCurrentTempo();
    if ((steps == 0 && !bpm) || currentIsStreamed || tempo < 1.0f)
    {
        return;
    }
    if (bpm)
    {
        const float capTempo = repitchCapTempo(instrument, tempo);
        const float bpmValue = (float)(instrument.wavetableCurrentWindow >> 24);
        const float speed = capTempo > 0.0f ? capTempo / bpmValue : 8.0f;
        // the pitch of this note, not the pitch of the Glide's start (setStartPitch left the previous note's there): no glide in this mode
        pitchControl = (float)notes[lastNote + currentTune] + finetunePitchControl;
        const float k = speed / (pitchControl - finetunePitchControl); // the note pitch out, the speed in
        pitchControl *= k;
        finetunePitchControl *= k;
        pitchScale *= k;
        pitchSmoothingControl = 0.0f;
        constrainsInSamples.pitchSmoothing = 0;
        repitchTempo = capTempo; // 0 for BPM 0: the speed does not follow the tempo
        return;
    }
    const float ratio = (float)constrainsInSamples.endPoint * tempo / ((float)steps * 15.0f * 44100.0f);
    pitchControl *= ratio;
    pitchSmoothingControl *= ratio;
    // the Finetune part of the pitch and the pitch scale of the note move with it, so the Finetune FX, the slide and the Tape limits work in the units of the
    // note (review 2.1 Neon 28 for Repitch BPM, the same for Steps: the FX took the Finetune out of a pitch of another scale)
    finetunePitchControl *= ratio;
    pitchScale *= ratio;
    pitchControl = clamp(pitchControl, notes[MIN_NOTE], notes[keyLimit - 1]);
    repitchTempo = tempo;
}

// A tempo change while a Repitch note sounds: the pitch follows it (one compare per block)
void AudioPlayMemory::retuneRepitch()
{
    const float tempo = repitchCapTempo(mtProject.instrument[currentInstrIdx], sequencer.getCurrentTempo());
    if (tempo == repitchTempo || tempo < 1.0f)
    {
        return;
    }
    const float ratio = tempo / repitchTempo;
    pitchControl *= ratio;
    pitchSmoothingControl *= ratio;
    // the pitch units of the note moved with the tempo (BPM: the speed, Steps: the part over its steps): the Finetune part of the pitch and the scale the
    // Finetune FX and the glide limits work in
    finetunePitchControl *= ratio;
    pitchScale *= ratio;
    pitchControl = clamp(pitchControl, notes[MIN_NOTE], notes[keyLimit - 1]);
    repitchTempo = tempo;
}

void AudioPlayMemory::constrainCurrentTune(uint8_t note)
{
    if ((note + currentTune) > (keyLimit - 1))
    {
        if (lastNote > note)
            currentTune = (keyLimit - 1) - lastNote;
        else
            currentTune = (keyLimit - 1) - note;
    }
    else if ((note + currentTune) < MIN_NOTE)
    {
        if ((lastNote >= 0) && (lastNote < note))
            currentTune = MIN_NOTE - lastNote;
        else
            currentTune = MIN_NOTE - note;
    }
}

// note + tune
void AudioPlayMemory::setStartPitch(uint8_t note)
{
    if (currentPlayMode == playModeWavetable)
    {
        if ((lastNote >= 0) && (currentGlide != 0))
            pitchControl = (float)wt_notes[tunedNoteIdx(lastNote, currentTune)];
        else
            pitchControl = (float)wt_notes[tunedNoteIdx(note, currentTune)];
    }
    else
    {
        if ((lastNote >= 0) && (currentGlide != 0))
            pitchControl = (float)notes[tunedNoteIdx(lastNote, currentTune)];
        else
            pitchControl = (float)notes[tunedNoteIdx(note, currentTune)];
    }
}
void AudioPlayMemory::applyFinetuneOnPitch(uint8_t note)
{
    finetunePitchControl =
      fineShift(currentFineTune, currentPlayMode == playModeWavetable ? wt_notes : notes, note + currentTune);
    pitchControl += finetunePitchControl;
}
void AudioPlayMemory::calculateGlidePitch(uint8_t note)
{
    if (currentPlayMode == playModeWavetable)
    {
        if (currentGlide)
        {
            constrainsInSamples.pitchSmoothing = (uint32_t)((float)currentGlide * 44.1);

            // the table is read only for a previous note (lastNote -1 is no index)
            if ((lastNote >= 0) && (lastNote != note))
                pitchSmoothingControl = ((float)wt_notes[tunedNoteIdx(note, currentTune)] - (float)wt_notes[tunedNoteIdx(lastNote, currentTune)]) /
                                        constrainsInSamples.pitchSmoothing;
            else
                pitchSmoothingControl = 0;
        }
        else
        {
            constrainsInSamples.pitchSmoothing = 0;
            pitchSmoothingControl = 0;
        }
    }
    else
    {
        if (currentGlide)
        {
            constrainsInSamples.pitchSmoothing = (uint32_t)((float)currentGlide * 44.1);

            // the table is read only for a previous note (lastNote -1 is no index)
            if ((lastNote >= 0) && (lastNote != note))
                pitchSmoothingControl = ((float)notes[tunedNoteIdx(note, currentTune)] - (float)notes[tunedNoteIdx(lastNote, currentTune)]) /
                                        constrainsInSamples.pitchSmoothing;
            else
                pitchSmoothingControl = 0;
        }
        else
        {
            constrainsInSamples.pitchSmoothing = 0;
            pitchSmoothingControl = 0;
        }
    }
}

// up true, down false
AUDIO_CORE_FLASH void AudioPlayMemory::setSlidePitch(bool upOrDown, uint8_t dstValue, float time_ms)
{
    if (dstValue)
    {
        float octaveChangeValue = upOrDown ? 192.0f : -192.0f;
        float inToOutPitchRatio =
          powf(2.0f, (float)dstValue / octaveChangeValue); // todo: czy wplynie na wydajnosc?
        float localPitch1 = pitchControl * inToOutPitchRatio;
        float localPitch2 = pitchControl;

        // the target stays between the bottom and the top key, in the note's pitch units (an Oscillator note's cycleScale)
        const float* table = (currentPlayMode == playModeWavetable) ? wt_notes : notes;
        localPitch1 = clamp(localPitch1, table[MIN_NOTE] * pitchScale, table[keyLimit - 1] * pitchScale);

        AudioNoInterrupts();
        constrainsInSamples.pitchSmoothing = (uint32_t)((float)time_ms * 44.117f);
        pitchSmoothingControl = (localPitch1 - localPitch2) / constrainsInSamples.pitchSmoothing;
        pitchSmoothingControlCounter = 0;
        AudioInterrupts();
    }
    else
    {
        AudioNoInterrupts();
        constrainsInSamples.pitchSmoothing = 0;
        pitchSmoothingControl = 0;
        pitchSmoothingControlCounter = 0;
        AudioInterrupts();
    }
}

void AudioPlayMemory::setSamplePointsSource(AudioPlayMemory* sourceObject)
{
    samplePointsSource = sourceObject;
}

float AudioPlayMemory::getChangeVolumeCoef()
{
    if (lastInstrIdxInPlay == -1)
        return 1.0f;

    float currentVol = ampLogValues[mtProject.instrument[currentInstrIdxInPlay].volume];
    float lastVol = ampLogValues[mtProject.instrument[lastInstrIdxInPlay].volume];
    float volCoef = lastVol / currentVol;

    return volCoef;
}

// Slice and Beat Slice note-on, after the note's points are set (interrupts masked). With Play
// Thru set to Loop, a note that plays to the sample's end gets a Forward Loop over the whole
// sample: the loop starts at the sample's first frame, which is minus the slice's start in the
// render's positions (they count from the slice's start), and ends at the note's end, the sample's
// end. Unsigned, as the loop points are kept: the render's sum wraps back to the right signed
// position. Reverse plays once.
AUDIO_CORE_FLASH void AudioPlayMemory::setSliceLoop(uint8_t instrIdx, uint16_t endSlice)
{
    sliceLoop = mtProject.instrument[instrIdx].slicePlayThru == slicePlayThruLoop &&
                endSlice == MAX_16BIT && !reverseDirectionFlag &&
                pointsInSamples.end > pointsInSamples.start;
    if (!sliceLoop)
    {
        return;
    }
    constrainsInSamples.loopPoint1 = 0u - pointsInSamples.start;
    constrainsInSamples.loopPoint2 = constrainsInSamples.endPoint;
    constrainsInSamples.loopLength = pointsInSamples.end;
}

// A Reverse step FX on a looping slice note that wrapped (review 2.1 finding 15): the position counts from the slice's start and is at or below 0, in
// the sample's head, where the 1-Shot reverse render ends the note at once. The note's positions move to count from the sample's first frame, which
// keeps every frame where it is: the reverse plays on down to the first frame, and the loop it goes back to without the FX is the same loop (from the
// first frame to the note's end). A streamed note keeps its positions (its stream window counts from the slice), it ends as before
AUDIO_CORE_FLASH __attribute__((noinline)) void AudioPlayMemory::rebaseSliceLoop()
{
    const uint32_t start = pointsInSamples.start;
    iPitchCounter += (int32_t)start;
    pointsInSamples.start = 0;
    constrainsInSamples.endPoint += start;
    constrainsInSamples.loopPoint1 = 0;
    constrainsInSamples.loopPoint2 = constrainsInSamples.endPoint;
    length = length + start;   // length is volatile: no compound assignment (gcc -Werror=volatile in imx_check)
    next = currentStartAddress;
}

// A looping slice note's block. While Play Thru stays on Loop and the note isn't reversed, the
// Forward Loop render plays it. Otherwise the 1-Shot render: Loop switched off lets the pass end at
// the sample's end, and reverse plays once. A streamed sample's stream starts again from the
// sample's first frame after each jump back: the note-on's stream kept the slice's own pre-cache,
// and would never fetch the frames between the sample's RAM head and the slice. Channel 0 tells the
// stream at the start of the block after the jump (sliceLoop 2), once the other channel has read
// the sample's last frames from the stream too; the frames after the jump are in the RAM head.
AUDIO_CORE_RAM_COLD audio_block_t* AudioPlayMemory::updateSliceLoop()
{
    if (reverseDirectionFlag ||
        mtProject.instrument[currentInstrIdx].slicePlayThru != slicePlayThruLoop)
    {
        if (reverseDirectionFlag && iPitchCounter <= 0 && pointsInSamples.start != 0 && !currentIsStreamed)
        {
            rebaseSliceLoop();
        }
        return updateSingleShot();
    }

    if (sliceLoop == 2)
    {
        sliceLoop = 1;
        if (currentIsStreamed && playing && channel == 0 && voiceIndex >= 0)
        {
            voiceStreamManager.notifyNoteOn((uint8_t)voiceIndex,
                                            currentInstrIdx,
                                            0,
                                            0,
                                            pointsInSamples.end,
                                            pointsInSamples.end,
                                            playModeLoopForward,
                                            false,
                                            pitchControl);
        }
    }

    const int32_t before = iPitchCounter;
    audio_block_t* block = updateLoopForwardNormal();
    if (currentIsStreamed && playing && iPitchCounter < before && channel == 0)
    {
        sliceLoop = 2;
    }
    return block;
}
