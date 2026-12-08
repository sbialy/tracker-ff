#include "Audio.h"
#include "play_memory.h"
#include "play_memory_read.h"
#include "utility/dspinst.h"
#include <cmath>

// Play dla wszystkich trybow loop jest wspolny stad tylko tu pelna implementacja a w innych
// wywolanie
AUDIO_CORE_FLASH void AudioPlayMemory::playLoopForward(uint8_t instrIdx, int8_t note)
{
    //	__disable_irq();
    AudioNoInterrupts();

    if (instrIdx > kSampleInstrumentsCount - 1)
        instrIdx = kSampleInstrumentsCount - 1;
    if (note > keyLimit)
        note = keyLimit;

    lastInstrIdxInPlay = currentInstrIdxInPlay;
    currentInstrIdxInPlay = instrIdx;
    currentInstrIdx = instrIdx;

    refreshStartParameters();

    constrainCurrentTune(note);

    setStartPitch(note);

    applyFinetuneOnPitch(note);

    calculateGlidePitch(note);

    lastNote = note;

    uint16_t startPoint, endPoint, loopPoint1, loopPoint2;
    const bool oscillator = mtProject.instrument[instrIdx].playMode == playModeOscillator;

    if (pointsForceFlag)
    {
        startPoint = forcedStartPoint;
        endPoint = forcedEndPoint;
        loopPoint1 = forcedLoopPoint1;
        loopPoint2 = forcedLoopPoint2;
    }
    else
    {
        startPoint = mtProject.instrument[instrIdx].startPoint;
        endPoint = mtProject.instrument[instrIdx].endPoint;
        loopPoint1 = mtProject.instrument[instrIdx].loopPoint1;
        loopPoint2 = mtProject.instrument[instrIdx].loopPoint2;
    }
    if (oscillator)
    {
        startPoint = loopPoint1; // the Start point is ignored, the cycle starts at its loop start
    }

    if ((startPoint >= endPoint) || (startPoint > loopPoint1) || (startPoint > loopPoint2) ||
        (loopPoint1 > loopPoint2) || (loopPoint1 > endPoint) || (loopPoint2 > endPoint))
    {
        //		__enable_irq();
        AudioInterrupts();
        return;
    }

    if (samplePointsSource != nullptr)
    {
        pointsInSamples.start = samplePointsSource->pointsInSamples.start;
        pointsInSamples.end = samplePointsSource->pointsInSamples.end;
        pointsInSamples.loop1 = samplePointsSource->pointsInSamples.loop1;
        pointsInSamples.loop2 = samplePointsSource->pointsInSamples.loop2;
    }
    else
    {
        pointsInSamples.start = calculatePointPositionAndSnapToZero(
          startPoint, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
        pointsInSamples.end = calculatePointPositionAndSnapToZero(
          endPoint, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
        pointsInSamples.loop1 = calculatePointPositionAndSnapToZero(
          loopPoint1, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
        pointsInSamples.loop2 = calculatePointPositionAndSnapToZero(
          loopPoint2, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
    }

    if ((pointsInSamples.start >= currentSampleLength) ||
        (pointsInSamples.loop1 > currentSampleLength) ||
        (pointsInSamples.loop2 > currentSampleLength) ||
        (pointsInSamples.end > currentSampleLength))
    {
        //		__enable_irq();
        AudioInterrupts();
        return;
    }

    if (pointsInSamples.loop2 >= pointsInSamples.end)
    {
        assert(pointsInSamples.end != 0);
        pointsInSamples.loop2 = pointsInSamples.end - 1;
    }

    constrainsInSamples.loopPoint1 = pointsInSamples.loop1 - pointsInSamples.start;
    constrainsInSamples.loopPoint2 = pointsInSamples.loop2 - pointsInSamples.start;
    constrainsInSamples.loopLength = pointsInSamples.loop2 - pointsInSamples.loop1;
    constrainsInSamples.endPoint = pointsInSamples.end - pointsInSamples.start;

    if (oscillator)
    {
        // C5 plays the cycle at the C5 of the wavetable tables (523.25 Hz at 44.1 kHz): one multiply per note-on, nothing per block
        const float cycleScale = (float)std::max<uint32_t>(constrainsInSamples.loopLength, 1) * (523.2511306f / 44100.0f);
        pitchControl *= cycleScale;
        pitchSmoothingControl *= cycleScale;
    }
    else
    {
        applyRepitch();
    }

    next = currentStartAddress + pointsInSamples.start;
    length = currentSampleLength - pointsInSamples.start;
    iPitchCounter = reverseDirectionFlag ? constrainsInSamples.endPoint - 1 : 0;

    // Oscillator Scan: forward notes in RAM run their own kernel, which places the cycle by the Wavetable Position (a held or forced
    // position from the sequencer or the performance mode counts from the first frame, the envelope and LFO from the first wrap).
    // A streamed or reversed note plays the window at Loop Start with the loop kernels. A gliding note scans: the kernel runs the glide of
    // updateLoopForwardNormal (pitchControl moves to the new note while the window keeps sweeping)
    oscScan = (oscillator && !currentIsStreamed && !reverseDirectionFlag) ? 1 : 0;
    if (oscScan)
    {
        currentWindow = wavetableWindowForceFlag ? forcedWavetableWindow : 0;
        scanOff = scanTarget();
        scanFade = 0;
        scanBounds(scanOff, scanWin);
        scanOldWin = scanWin;
        iPitchCounter = scanWin.ls;
    }

    if (currentIsStreamed && channel == 0 && voiceIndex >= 0)
    {
        voiceStreamManager.notifyNoteOn((uint8_t)voiceIndex,
                                        instrIdx,
                                        pointsInSamples.start,
                                        pointsInSamples.loop1,
                                        pointsInSamples.loop2,
                                        pointsInSamples.end,
                                        currentPlayMode,
                                        reverseDirectionFlag != 0,
                                        pitchControl);
    }

    playing = 1;
    //	__enable_irq();
    AudioInterrupts();
}

AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateLoopForward()
{
    if (reverseDirectionFlag)
        return updateLoopForwardReverse();
    else if (oscScan)
        return updateOscillator();
    else
        return updateLoopForwardNormal();
}

// The frames the Oscillator window sits right of its loop start for the Wavetable Position in currentWindow. The window moves in whole
// cycles: position 0 is Loop Start, the last step the last whole cycle that ends at or before End (and the sample), the steps between
// are spread evenly over those cycles. A move by a whole number of cycles leaves the phase of a periodic source untouched, so the
// pitch of the note stays the loop length scale at any sweep speed (a move by a part of a cycle shifts the source phase on every wrap, a
// sweep of 64 frames per cycle over a 655 frame cycle is 10 % sharp)
int32_t AudioPlayMemory::scanTarget() const
{
    const int32_t cycle = (int32_t)constrainsInSamples.loopPoint2 - (int32_t)constrainsInSamples.loopPoint1;
    const int32_t room = std::min<int32_t>((int32_t)constrainsInSamples.endPoint, (int32_t)length - 1) -
                         (int32_t)constrainsInSamples.loopPoint2;
    if (currentWindow == 0 || cycle <= 0 || room < cycle)
        return 0;
    const int32_t cycles = room / cycle;
    const uint32_t w = std::min<uint32_t>(currentWindow, strInstrument::kScanSteps - 1);
    const int32_t k = (int32_t)((float)cycles * (float)w * (1.0f / (float)(strInstrument::kScanSteps - 1)) + 0.5f);
    return std::min<int32_t>(k, cycles) * cycle;
}

// The loop [ls, le) of the window at off (frames from next, le the first frame after it) and its seam crossfade. The window is Loop Start + off ..
// Loop End + off, as before. On a raw recording a cycle does not close on itself (the end of a cycle and the start of the next one differ in value
// and in slope, a jump of 30 times the median step in the demo source), so the loop ends in a blend (scanRead) over the last 1 << xfShift frames of it
AUDIO_CORE_FLASH __attribute__((noinline)) void AudioPlayMemory::scanBounds(int32_t off, ScanWin& w) const
{
    const int32_t loopEnd = std::min((int32_t)constrainsInSamples.loopPoint2,
                                     (int32_t)std::min<int>(length, constrainsInSamples.endPoint));
    const int32_t ls = (int32_t)constrainsInSamples.loopPoint1 + off;
    const int32_t le = loopEnd + off;
    w.ls = ls;
    w.le = le;
    w.xfStart = 0x7fffffff;
    w.xfShift = 0;
    // an eighth of the loop, 16 to 128 frames (a power of two), at most half of the loop and of the frames before it (the blend reads one loop
    // length back): a loop at the very start of the sample, or a very short one, plays as before
    const int32_t want = std::max<int32_t>(16, std::min<int32_t>(128, (le - ls) >> 3));
    const int32_t room = std::min<int32_t>(le - ls, (int32_t)pointsInSamples.start + ls) >> 1;
    int32_t sh = 0;
    while ((2 << sh) <= want && (2 << sh) <= room)
        sh++;
    // only where it helps: the kink (second difference) the loop makes at its seam against the one the sample has at Loop Start. A loop that closes on
    // itself, or a sample that is not continuous across Loop Start (cycles that are each a closed loop of their own), keeps the plain loop
    if (sh >= 4)
    {
        const int16_t* in = (const int16_t*)next;
        const int32_t kinkSeam = std::abs(2 * (int32_t)in[le - 1] - (int32_t)in[le - 2] - (int32_t)in[ls]);
        const int32_t kinkOpen = std::abs(2 * (int32_t)in[ls - 1] - (int32_t)in[ls - 2] - (int32_t)in[ls]);
        if (kinkSeam <= 2 * kinkOpen + 128)
            sh = 0;
    }
    if (sh >= 4)
    {
        w.xfShift = sh;
        w.xfStart = le - (1 << sh);
    }
}

// One read of the window loop at idx (frac the Q16 fraction of the pitch counter): the loop reads of stock, and over the last 1 << xfShift frames of the loop the
// blend into the same frames one loop length earlier, which end in the frame before Loop Start. The seam then has no step and no kink
template<class Win>
static inline __attribute__((always_inline)) int32_t scanRead(const int16_t* in,
                                                              int32_t idx,
                                                              const Win& w,
                                                              uint32_t interp,
                                                              int32_t frac)
{
    int16_t cur;
    int32_t dif;
    pm_read::readLoopForward(in, idx, w.ls, w.le, interp, cur, dif);
    int32_t v = cur + (int32_t)(((frac >> 2) * dif) >> 14);
    if (idx >= w.xfStart)
    {
        int16_t c2;
        int32_t d2;
        pm_read::readForward(in, idx - (w.le - w.ls), interp, c2, d2);
        const int32_t v2 = c2 + (int32_t)(((frac >> 2) * d2) >> 14);
        const int32_t a = (idx - w.xfStart + 1) << (12 - w.xfShift);
        v += ((v2 - v) * a) >> 12;
    }
    return v;
}

// Oscillator Scan kernel: the forward loop of updateLoopForwardNormal with the window placed by scanTarget(). The window changes only where the cycle wraps,
// then the old window fades into the new one over 64 samples
AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateOscillator()
{
    audio_block_t* block = allocate();
    if (!block)
        return nullptr;

    if (!playing)
    {
        release(block);
        return nullptr;
    }
    else if (playing == 1)
    {
        int16_t* out = block->data;
        const int16_t* in = (const int16_t*)next;
        const int32_t len = (int32_t)length;

        int32_t castPitchControl = pitchControl;
        float pitchFraction = pitchControl - (int32_t)pitchControl;
        int32_t currentFractionPitchCounter = fPitchCounter * MAX_16BIT;
        int32_t currentFractionPitchControl = pitchFraction * MAX_16BIT;

        const uint32_t smoothing = constrainsInSamples.pitchSmoothing;
        uint32_t smoothingCounter = pitchSmoothingControlCounter;
        float pc = pitchControl;

        int32_t ip = iPitchCounter;
        int32_t oip = scanOldIp;
        int32_t off = scanOff;
        uint32_t fade = scanFade;
        ScanWin win = scanWin;
        ScanWin oldWin = scanOldWin;

        uint32_t interp = enableInterpolation ? ((ip + 128 * pitchControl) < length ? 0 : 1) : 1;
        uint8_t stillPlaying = 1;

        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
        {
            if (len > ip)
            {
                if (smoothing && smoothingCounter <= smoothing)
                {
                    // the glide of updateLoopForwardNormal
                    pc += pitchSmoothingControl;
                    if (pc > notes[keyLimit - 1])
                    {
                        pc = notes[keyLimit - 1];
                        smoothingCounter = smoothing;
                    }
                    else if (pc < notes[MIN_NOTE])
                    {
                        pc = notes[MIN_NOTE];
                        smoothingCounter = smoothing;
                    }
                    castPitchControl = (int32_t)pc;
                    currentFractionPitchControl = (pc - (int32_t)pc) * MAX_16BIT;
                    smoothingCounter++;
                }
                int32_t v = scanRead(in, ip, win, interp, currentFractionPitchCounter);
                if (fade)
                {
                    const int32_t vOld = scanRead(in, oip, oldWin, interp, currentFractionPitchCounter);
                    v += ((vOld - v) * (int32_t)fade) >> kScanFadeShift;
                }
                *out++ = v;

                ip += castPitchControl;
                if (fade)
                    oip += castPitchControl;
                currentFractionPitchCounter += currentFractionPitchControl;
                if (currentFractionPitchCounter >= MAX_16BIT)
                {
                    currentFractionPitchCounter -= MAX_16BIT;
                    ip++;
                    if (fade)
                        oip++;
                }
                if (fade)
                {
                    fade--;
                    if (oip >= oldWin.le)
                        oip = oldWin.ls + (oip - oldWin.le);
                }
                if (ip >= win.le)
                {
                    const int32_t over = ip - win.le;
                    ip = win.ls + over;
                    if (!fade)
                    {
                        // the cycle wrapped: the place to move the window to the Wavetable Position
                        const int32_t target = scanTarget();
                        if (target != off)
                        {
                            oldWin = win;
                            oip = oldWin.ls + over;
                            off = target;
                            scanBounds(off, win);
                            ip = win.ls + over;
                            fade = 1u << kScanFadeShift;
                            interp = enableInterpolation ? ((ip + 128 * pitchControl) < length ? 0 : 1) : 1;
                        }
                    }
                }
            }
            else
            {
                *out++ = 0;
                stillPlaying = 0;
            }
        }

        pitchControl = pc;
        pitchSmoothingControlCounter = smoothingCounter;
        iPitchCounter = ip;
        scanOldIp = oip;
        scanOff = off;
        scanWin = win;
        scanOldWin = oldWin;
        scanFade = (uint8_t)fade;
        interpolationCondition = interp;
        if (!stillPlaying)
            playing = 0;
        next = currentStartAddress + pointsInSamples.start;
        fPitchCounter = (float)currentFractionPitchCounter / MAX_16BIT;
        return block;
    }

    return nullptr;
}

AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateLoopForwardNormal()
{
    audio_block_t* block = nullptr;
    int16_t* in = nullptr;
    int16_t* out = nullptr;
    int32_t castPitchControl;
    float pitchFraction;
    int32_t loopEndPoint = std::min((int32_t)constrainsInSamples.loopPoint2,
                                    (int32_t)std::min<int>(length, constrainsInSamples.endPoint));

    block = allocate();
    if (!block)
        return nullptr;

    if (!playing)
    {
        release(block);
        return nullptr;
    }
    else if (playing == 1)
    {
        out = block->data;
        in = (int16_t*)next;

        castPitchControl = pitchControl;
        pitchFraction = pitchControl - (int32_t)pitchControl;

        int32_t currentFractionPitchCounter = fPitchCounter * MAX_16BIT;
        int32_t currentFractionPitchControl = pitchFraction * MAX_16BIT;

        if (enableInterpolation)
            interpolationCondition = (((iPitchCounter + 128 * pitchControl) < length)) ? 0 : 1;
        else
            interpolationCondition = 1;

        // Fast path (not streamed, no glide): the playhead state lives in locals for the whole block and the
        // members are written back once, so the int16 stores through out cannot alias it. Same arithmetic as below.
        if (!currentIsStreamed && !constrainsInSamples.pitchSmoothing)
        {
            const uint32_t length = this->length;
            int32_t iPitchCounter = this->iPitchCounter;
            int32_t interpolationDif = this->interpolationDif;
            int16_t currentSampelValue = this->currentSampelValue;
            const uint32_t interpolationCondition = this->interpolationCondition;
            uint8_t playing = this->playing;

            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                if ((int32_t)length > iPitchCounter)
                {
                    pm_read::readLoopForward(in, iPitchCounter, constrainsInSamples.loopPoint1, loopEndPoint, interpolationCondition, currentSampelValue, interpolationDif);
                    *out++ = currentSampelValue +
                             (int32_t)(((currentFractionPitchCounter >> 2) * interpolationDif) >> 14);
                    iPitchCounter += castPitchControl;
                    currentFractionPitchCounter += currentFractionPitchControl;
                    if (currentFractionPitchCounter >= MAX_16BIT)
                    {
                        currentFractionPitchCounter -= MAX_16BIT;
                        iPitchCounter++;
                    }
                    if (iPitchCounter >= loopEndPoint)
                    {
                        iPitchCounter = constrainsInSamples.loopPoint1 + (iPitchCounter - loopEndPoint);
                    }
                }
                else
                {
                    *out++ = 0;
                    playing = 0;
                }
            }

            this->iPitchCounter = iPitchCounter;
            this->interpolationDif = interpolationDif;
            this->currentSampelValue = currentSampelValue;
            if (!playing)
                this->playing = 0;
        }
        else
        {
            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                if ((int32_t)length > iPitchCounter)
                {
                    //*********************************** GLIDE HANDLE
                    if (constrainsInSamples.pitchSmoothing)
                    {
                        if (pitchSmoothingControlCounter <= constrainsInSamples.pitchSmoothing)
                        {
                            pitchControl += pitchSmoothingControl;
                            if (pitchControl > notes[keyLimit - 1])
                            {
                                pitchControl = notes[keyLimit - 1];
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            else if (pitchControl < notes[MIN_NOTE])
                            {
                                pitchControl = notes[MIN_NOTE];
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            castPitchControl = (int32_t)pitchControl;
                            pitchFraction = pitchControl - (int32_t)pitchControl;

                            currentFractionPitchControl = pitchFraction * MAX_16BIT;

                            pitchSmoothingControlCounter++;
                        }
                    }
                    //***********************************************
                    //***************************************************************************************
                    // poczatek przetwarzania pitchCountera
                    currentSampelValue = readSampleAtRel(in, iPitchCounter);

                    if (interpolationCondition)
                        interpolationDif = 0;
                    else
                        interpolationDif = (readSampleAtRel(in, iPitchCounter + 1 == loopEndPoint ? (int32_t)constrainsInSamples.loopPoint1 : iPitchCounter + 1) -
                                           currentSampelValue);

                    *out++ = currentSampelValue +
                             (int32_t)(((currentFractionPitchCounter >> 2) * interpolationDif) >> 14);
                    iPitchCounter += castPitchControl;
                    currentFractionPitchCounter += currentFractionPitchControl;
                    if (currentFractionPitchCounter >= MAX_16BIT)
                    {
                        currentFractionPitchCounter -= MAX_16BIT;
                        iPitchCounter++;
                    }
                    //***************************************************************************************
                    // koniec przetwarzania pitchCountera
                    //***************************************************************************************
                    // warunki pointow
                    if (iPitchCounter >= loopEndPoint)
                    {
                        iPitchCounter = constrainsInSamples.loopPoint1 + (iPitchCounter - loopEndPoint);
                    }
                    //***************************************************************************************
                    // warunki pętli
                }
                else
                {
                    *out++ = 0;
                    playing = 0;
                }
            }
        }
        next = currentStartAddress + pointsInSamples.start;
        fPitchCounter = (float)currentFractionPitchCounter / MAX_16BIT;
        if (playing)
            updateStreamPlayhead(iPitchCounter, 1);
        else if (currentIsStreamed && channel == 0 && voiceIndex >= 0)
            voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);

        return block;
    }

    return nullptr;
}
AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateLoopForwardReverse()
{
    audio_block_t* block = nullptr;
    int16_t* in = nullptr;
    int16_t* out = nullptr;
    int32_t castPitchControl;
    float pitchFraction;
    int32_t loopStartPoint = std::max<int>((int32_t)constrainsInSamples.loopPoint1, 0);

    block = allocate();
    if (!block)
        return nullptr;

    if (!playing)
    {
        release(block);
        return nullptr;
    }
    else if (playing == 1)
    {
        out = block->data;
        in = (int16_t*)next;

        castPitchControl = (int32_t)-pitchControl;
        pitchFraction = -(pitchControl - (int32_t)pitchControl);

        if (enableInterpolation)
            interpolationCondition = ((int)(iPitchCounter - 128 * pitchControl) > 0) ? 0 : 1;
        else
            interpolationCondition = 1;

        int32_t currentFractionPitchCounter = fPitchCounter * MAX_16BIT;
        int32_t currentFractionPitchControl = pitchFraction * MAX_16BIT;

        // Fast path (not streamed, no glide): the playhead state lives in locals for the whole block and the
        // members are written back once, so the int16 stores through out cannot alias it. Same arithmetic as below.
        if (!currentIsStreamed && !constrainsInSamples.pitchSmoothing)
        {
            int32_t iPitchCounter = this->iPitchCounter;
            int32_t interpolationDif = this->interpolationDif;
            int16_t currentSampelValue = this->currentSampelValue;
            const uint32_t interpolationCondition = this->interpolationCondition;
            uint8_t playing = this->playing;

            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                if (iPitchCounter > 0)
                {
                    currentSampelValue = readRaw(in, iPitchCounter);
                    if (interpolationCondition)
                        interpolationDif = 0;
                    else
                        interpolationDif = (readRaw(in, iPitchCounter - 1) - currentSampelValue);
                    *out++ =
                      (int32_t)currentSampelValue +
                      (int32_t)((((-currentFractionPitchCounter) >> 2) * interpolationDif) >> 14);
                    iPitchCounter += castPitchControl;
                    currentFractionPitchCounter += currentFractionPitchControl;
                    if (currentFractionPitchCounter <= -MAX_16BIT)
                    {
                        currentFractionPitchCounter += MAX_16BIT;
                        iPitchCounter--;
                    }
                    if (iPitchCounter <= loopStartPoint)
                    {
                        // the landing is at most the last frame of the loop (a landing on Loop End would read the frame after the loop)
                        iPitchCounter = std::min<int32_t>(
                          constrainsInSamples.loopPoint2 - (loopStartPoint - iPitchCounter),
                          (int32_t)constrainsInSamples.loopPoint2 - 1);
                    }
                }
                else
                {
                    *out++ = 0;
                    playing = 0;
                }
            }

            this->iPitchCounter = iPitchCounter;
            this->interpolationDif = interpolationDif;
            this->currentSampelValue = currentSampelValue;
            if (!playing)
                this->playing = 0;
        }
        else
        {
            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                if (iPitchCounter > 0)
                {
                    //*********************************** GLIDE HANDLE
                    if (constrainsInSamples.pitchSmoothing)
                    {
                        if (pitchSmoothingControlCounter <= constrainsInSamples.pitchSmoothing)
                        {
                            pitchControl += pitchSmoothingControl;
                            if (pitchControl > notes[keyLimit - 1])
                            {
                                pitchControl = notes[keyLimit - 1];
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            else if (pitchControl < notes[MIN_NOTE])
                            {
                                pitchControl = notes[MIN_NOTE];
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            castPitchControl = (int32_t)-pitchControl;
                            pitchFraction = -(pitchControl - (int32_t)pitchControl);
                            currentFractionPitchControl = pitchFraction * MAX_16BIT;

                            pitchSmoothingControlCounter++;
                        }
                    }
                    //***********************************************
                    //***************************************************************************************
                    // poczatek przetwarzania pitchCountera
                    currentSampelValue = readSampleAtRel(in, iPitchCounter);

                    if (interpolationCondition)
                        interpolationDif = 0;
                    else
                        interpolationDif = (readSampleAtRel(in, iPitchCounter - 1) - currentSampelValue);

                    *out++ =
                      (int32_t)currentSampelValue +
                      (int32_t)((((-currentFractionPitchCounter) >> 2) * interpolationDif) >> 14);
                    iPitchCounter += castPitchControl;
                    currentFractionPitchCounter += currentFractionPitchControl;

                    if (currentFractionPitchCounter <= -MAX_16BIT)
                    {
                        currentFractionPitchCounter += MAX_16BIT;
                        iPitchCounter--;
                    }

                    //***************************************************************************************
                    // koniec przetwarzania pitchCountera
                    if (iPitchCounter <= loopStartPoint)
                    {
                        // the landing is at most the last frame of the loop (a landing on Loop End would read the frame after the loop)
                        iPitchCounter = std::min<int32_t>(
                          constrainsInSamples.loopPoint2 - (loopStartPoint - iPitchCounter),
                          (int32_t)constrainsInSamples.loopPoint2 - 1);
                    }
                    //***************************************************************************************
                    // warunki pętli
                }
                else
                {
                    *out++ = 0;
                    playing = 0;
                }
            }
        }
        next = currentStartAddress + pointsInSamples.start;
        fPitchCounter = (float)currentFractionPitchCounter / MAX_16BIT;
        if (playing)
            updateStreamPlayhead(iPitchCounter, -1);
        else if (currentIsStreamed && channel == 0 && voiceIndex >= 0)
            voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);

        return block;
    }

    return nullptr;
}
