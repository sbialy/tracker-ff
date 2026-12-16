#include "Audio.h"
#include "play_memory.h"
#include "play_memory_read.h"
#include "utility/dspinst.h"
#include <cmath>

// The wrap of a loop read position past its end (review 2.1 finding 13): modulo the loop length, so a step longer than the loop (a very short loop
// played high) lands inside it too. For a step under one loop length it is the one subtraction of stock. Forward: pos >= le, the result is in
// [ls, le), out of line and in flash (a wrap is once per loop pass). Backward: pos <= ls, the result is in (ls, le - 1] like the one step landing.
// The reverse read takes the pair ipc and ipc - 1 and never reads Loop End, so its ring is the L - 1 positions (ls, le - 1] and the wrap is by L - 1
// whatever the landing (review 2.1 Neon finding 21: a landing on ls used to go to le - 1 and the others to le - d, a period of L - 1 or L by the
// step, +21 cents on a 84 frame Oscillator cycle at a step under one frame). An Oscillator note on this kernel plays its cycle scale times
// (L - 1) / L, so the L - 1 positions are one period of the pitch (playLoopForward)
// The backward wrap is inlined into the reverse loop (review 2.1 r9): the out of line call clobbered the loop's registers and cost the reverse
// loop about 4 % (r3 kernel bench). Room for it in SRAM_ITC came from cold code moved to flash (AUDIO_CORE_RAM_COLD)
AUDIO_CORE_FLASH __attribute__((noinline)) static int32_t wrapForward(int32_t pos, int32_t ls, int32_t le)
{
    const int32_t len = le - ls;
    return len > 0 ? ls + (pos - ls) % len : ls;
}
static inline __attribute__((always_inline)) int32_t wrapBackward(int32_t pos, int32_t ls, int32_t le)
{
    const int32_t len = le - ls;
    return len > 1 ? le - 1 - (ls - pos) % (len - 1) : le - 1;
}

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

    // Osc retrig Keep: the cycle phase of the voice's last Oscillator note, read before refreshStartParameters() zeroes the playhead. The phase is
    // the position in the cycle (0..1, the loop start of the window that was playing is 0), so it carries over a change of pitch, of cycle length
    // and of mode (forward, reverse, pingpong). -1 = start the cycle where its mode starts it (Restart, the default)
    float keepPhase = -1.0f;
    uint8_t keepBack = 0;
    if (oscLive && mtProject.instrument[instrIdx].oscKeep())
    {
        const int32_t base = oscScan ? scanWin.ls : (int32_t)constrainsInSamples.loopPoint1;
        const int32_t cyc = oscScan ? scanWin.le - scanWin.ls : (int32_t)constrainsInSamples.loopLength;
        if (cyc > 0)
        {
            // the fraction of the position in cycles, by truncation (floorf and ceilf would pull two libm objects into the image)
            float p = ((float)(iPitchCounter - base) + fPitchCounter) / (float)cyc;
            p -= (float)(int32_t)p;
            keepPhase = p < 0.0f ? p + 1.0f : p;
            keepBack = loopBackwardFlag;
        }
    }
    oscLive = 0; // set again below once the note has a cycle to play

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
    const uint8_t instrPlayMode = mtProject.instrument[instrIdx].playMode;
    const bool oscillator = isOscillatorMode(instrPlayMode);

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
    else if (mtProject.instrument[instrIdx].repitchBpmOn())
    {
        // Repitch BPM (G14): the whole part Start..End is the loop
        loopPoint1 = startPoint;
        loopPoint2 = endPoint;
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
        // Oscillator Pingpong plays the cycle out and back: the round trip is the period of the sound, so it runs at twice the speed and C5 is 523.25 Hz
        // The reverse kernel (Oscillator Rev, Reverse step FX) turns on the L - 1 positions of its ring (wrapBackward), so those are the cycle
        // The Pingpong kernels turn at Loop Start + 0.5 and Loop End - 0.5 (they never read Loop End either), so their round trip is 2 (L - 1) frames and the
        // cycle is the L - 1 positions of that ring in both directions: a note of 16 frames played 6.6 % sharp with the cycle counted as L
        oscRingScaled = (reverseDirectionFlag && currentPlayMode == playModeLoopForward && constrainsInSamples.loopLength > 1) ? 1 : 0;
        const bool ppRing = currentPlayMode == playModePingpong && constrainsInSamples.loopLength > 1;
        const uint32_t ringLength = (oscRingScaled || ppRing) ? constrainsInSamples.loopLength - 1 : std::max<uint32_t>(constrainsInSamples.loopLength, 1);
        const float cycleScale = (float)ringLength * (523.2511306f / 44100.0f) *
                                 (instrPlayMode == playModeOscillatorPingpong ? 2.0f : 1.0f);
        pitchControl *= cycleScale;
        pitchSmoothingControl *= cycleScale;
        finetunePitchControl *= cycleScale; // setFineTune takes it back out of pitchControl in these units
        pitchScale = cycleScale;
    }
    else
    {
        applyRepitch();
    }

    next = currentStartAddress + pointsInSamples.start;
    length = currentSampleLength - pointsInSamples.start;
    iPitchCounter = reverseDirectionFlag ? constrainsInSamples.endPoint - 1 : 0;
    if (oscillator && instrPlayMode != playModeOscillator && reverseDirectionFlag)
    {
        // Oscillator Rev (and Oscillator Pingpong under the Reverse step FX): the cycle is read from its end, not from the end of the sample.
        // The reverse kernels stop at 0 and wrap onto the last frame of the loop, so the first frame is 1 and the last frame of the cycle at most
        iPitchCounter = std::max<int32_t>((int32_t)constrainsInSamples.loopLength - 1, 1);
    }

    // Oscillator Scan: forward notes in RAM run their own kernel, which places the cycle by the Wavetable Position (a held or forced
    // position from the sequencer or the performance mode counts from the first frame, the envelope and LFO from the first wrap).
    // A streamed or reversed note plays the window at Loop Start with the loop kernels. A gliding note scans: the kernel runs the glide of
    // updateLoopForwardNormal (pitchControl moves to the new note while the window keeps sweeping)
    oscScan = (oscillator && currentPlayMode == playModeLoopForward && !currentIsStreamed && !reverseDirectionFlag) ? 1 : 0;
    if (oscScan)
    {
        currentWindow = wavetableWindowForceFlag ? forcedWavetableWindow : 0;
        scanOff = scanTarget();
        scanFade = 0;
        scanBounds(scanOff, scanWin);
        scanOld = {scanWin.ls, scanWin.le, scanWin.xfShift};
        iPitchCounter = scanWin.ls;
    }

    if (oscillator)
    {
        if (keepPhase >= 0.0f)
        {
            // Keep: resume the phase. The window start is the cycle start (the Scan window has the same length as the cycle)
            const int32_t base = oscScan ? scanWin.ls : (int32_t)constrainsInSamples.loopPoint1;
            const int32_t cyc = oscScan ? scanWin.le - scanWin.ls : (int32_t)constrainsInSamples.loopLength;
            if (cyc > 0)
            {
                const float p = keepPhase * (float)cyc;
                if (reverseDirectionFlag)
                {
                    // the reverse kernels read at iPitchCounter + a fraction of at most 0 (they stop at 0 and wrap onto the last frame)
                    int32_t up = (int32_t)p; // the next frame down the cycle: p rounded up
                    if ((float)up < p)
                        up++;
                    const int32_t k = std::min<int32_t>(std::max<int32_t>(up, 1), std::max<int32_t>(cyc - 1, 1));
                    iPitchCounter = base + k;
                    fPitchCounter = std::min(p - (float)k, 0.0f);
                }
                else
                {
                    int32_t k = std::min<int32_t>((int32_t)p, cyc - 1);
                    float frac = p - (float)k;
                    if (currentPlayMode == playModePingpong)
                    {
                        loopBackwardFlag = keepBack;
                        if (keepBack)
                        {
                            // the backward kernel reads at iPitchCounter + a fraction of at most 0: the position k + frac is (k + 1) + (frac - 1)
                            if (frac > 0.0f && k + 1 < cyc)
                            {
                                k++;
                                frac -= 1.0f;
                            }
                            frac = std::min(frac, 0.0f);
                        }
                    }
                    iPitchCounter = base + k;
                    fPitchCounter = frac;
                }
            }
        }
        oscLive = 1;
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

// The seam blend of scanRead: the read at back (one loop length before the frame being played) mixed into v with the weight a (Q12, 0 to 4096).
// In flash and out of line: on the Plus and the Mini SRAM_ITC has no room for it, and it runs only over the last 1 << xfShift frames of a loop
// that needs it (an eighth of the loop at most), so the kernel pays one call per blended sample and a loop that closes pays nothing
template<class Win>
AUDIO_CORE_FLASH __attribute__((noinline)) static int32_t scanBlend(const int16_t* in, int32_t idx, const Win& w, uint32_t interp, int32_t frac, int32_t v)
{
    int16_t c2;
    int32_t d2;
    pm_read::readForward(in, idx - (w.le - w.ls), interp, c2, d2);
    const int32_t v2 = c2 + (int32_t)(((frac >> 2) * d2) >> 14);
    const int32_t a = (idx - w.xfStart + 1) << (12 - w.xfShift);
    return v + (((v2 - v) * a) >> 12);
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
        v = scanBlend(in, idx, w, interp, frac, v);
    return v;
}

// The read of the window a move leaves, while the 64 sample crossfade runs, at the read position ip of the new window win. The windows have the same
// loop length, so the two wrap at the same sample and the position in the old window is ip moved by the distance of the two. A Loop Start or End
// change between two moves makes them differ: scanOld keeps its own loop end and the read wraps inside it (pm_read::scanOldIndex). Out of line and
// in flash: on the Plus and the Mini SRAM_ITC has no room for a second inlined copy, and the fade runs only for 64 samples after a window move
AUDIO_CORE_FLASH __attribute__((noinline)) int32_t AudioPlayMemory::scanReadOld(const int16_t* in, int32_t ip, const ScanWin& win, uint32_t interp, int32_t frac) const
{
    const ScanWin w = {scanOld.ls, scanOld.le, scanOld.xfShift ? scanOld.le - (1 << scanOld.xfShift) : 0x7fffffff, scanOld.xfShift};
    return scanRead(in, pm_read::scanOldIndex(ip, win.ls, scanOld.ls, scanOld.le), w, interp, frac);
}

// At a wrap of the window loop with no crossfade running: the window moves to the Wavetable Position. Returns the read position ip (wrapped, in win)
// moved into the new window and sets interpolationCondition for it, or -1 when the window stays. In flash: it runs once a cycle at most, and SRAM_ITC on the Plus and the Mini has no room
AUDIO_CORE_FLASH __attribute__((noinline)) int32_t AudioPlayMemory::scanMove(ScanWin& win, int32_t ip)
{
    const int32_t target = scanTarget();
    if (target == scanOff)
        return -1;
    scanOld = {win.ls, win.le, win.xfShift};
    scanOff = target;
    const int32_t over = ip - win.ls;
    scanBounds(target, win);
    const int32_t moved = win.ls + over;
    interpolationCondition = enableInterpolation ? ((moved + 128 * pitchControl) < length ? 0 : 1) : 1;
    return moved;
}

// Oscillator Scan kernel: the forward loop of updateLoopForwardNormal with the window placed by scanTarget(). The window changes only where the cycle wraps,
// then the old window fades into the new one over 64 samples. Every window has the same loop length, so the read position in the window being left is
// the one in the new window moved by the distance of the two (the two wrap at the same sample): no second read position is kept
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
        // the glide limits in the note's pitch units (the top and bottom key times its cycleScale)
        const float pitchMax = notes[keyLimit - 1] * pitchScale;
        const float pitchMin = notes[MIN_NOTE] * pitchScale;

        int32_t ip = iPitchCounter;
        uint32_t fade = scanFade;
        ScanWin win = scanWin;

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
                    if (pc > pitchMax)
                    {
                        pc = pitchMax;
                        smoothingCounter = smoothing;
                    }
                    else if (pc < pitchMin)
                    {
                        pc = pitchMin;
                        smoothingCounter = smoothing;
                    }
                    castPitchControl = (int32_t)pc;
                    currentFractionPitchControl = (pc - (int32_t)pc) * MAX_16BIT;
                    smoothingCounter++;
                }
                int32_t v = scanRead(in, ip, win, interp, currentFractionPitchCounter);
                if (fade)
                {
                    const int32_t vOld = scanReadOld(in, ip, win, interp, currentFractionPitchCounter);
                    v += ((vOld - v) * (int32_t)fade) >> kScanFadeShift;
                }
                *out++ = v;

                ip += castPitchControl;
                currentFractionPitchCounter += currentFractionPitchControl;
                if (currentFractionPitchCounter >= MAX_16BIT)
                {
                    currentFractionPitchCounter -= MAX_16BIT;
                    ip++;
                }
                if (fade)
                    fade--;
                if (ip >= win.le)
                {
                    ip = wrapForward(ip, win.ls, win.le);
                    if (!fade)
                    {
                        // the cycle wrapped: the place to move the window to the Wavetable Position
                        const int32_t moved = scanMove(win, ip);
                        if (moved >= 0)
                        {
                            ip = moved;
                            fade = 1u << kScanFadeShift;
                            interp = interpolationCondition;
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
        scanWin = win;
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
            // Loop Start in a local: with the wrap call in the loop the member is otherwise loaded on every sample
            const int32_t loopStart = (int32_t)constrainsInSamples.loopPoint1;

            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                if ((int32_t)length > iPitchCounter)
                {
                    pm_read::readLoopForward(in, iPitchCounter, loopStart, loopEndPoint, interpolationCondition, currentSampelValue, interpolationDif);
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
                        iPitchCounter = wrapForward(iPitchCounter, loopStart, loopEndPoint);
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
            // the glide limits in the note's pitch units (pitchScale: 1, or the cycleScale of an Oscillator note)
            const float pitchMax = notes[keyLimit - 1] * pitchScale;
            const float pitchMin = notes[MIN_NOTE] * pitchScale;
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
                            if (pitchControl > pitchMax)
                            {
                                pitchControl = pitchMax;
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            else if (pitchControl < pitchMin)
                            {
                                pitchControl = pitchMin;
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
                        iPitchCounter = wrapForward(iPitchCounter, constrainsInSamples.loopPoint1, loopEndPoint);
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
                        iPitchCounter = wrapBackward(iPitchCounter, loopStartPoint, constrainsInSamples.loopPoint2);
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
            // the glide limits in the note's pitch units (pitchScale: 1, or the cycleScale of an Oscillator note)
            const float pitchMax = notes[keyLimit - 1] * pitchScale;
            const float pitchMin = notes[MIN_NOTE] * pitchScale;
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
                            if (pitchControl > pitchMax)
                            {
                                pitchControl = pitchMax;
                                pitchSmoothingControlCounter = constrainsInSamples.pitchSmoothing;
                            }
                            else if (pitchControl < pitchMin)
                            {
                                pitchControl = pitchMin;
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
                        iPitchCounter = wrapBackward(iPitchCounter, loopStartPoint, constrainsInSamples.loopPoint2);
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
