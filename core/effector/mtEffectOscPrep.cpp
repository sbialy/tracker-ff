#include "mtEffectOscPrep.h"

mtEffectOscPrep sampleEditorOscPrep;

void mtEffectOscPrep::setParameter(float& value, int /*idx*/)
{
    amount = value / 100.0f;
}

float mtEffectOscPrep::period()
{
    // the detector runs once per selection (getExpectedProcessLength asks before startProcess)
    const int16_t* a = confirmed[0].selection.addr;
    uint32_t n = confirmed[0].selection.length;
    if (a != cachedAddr || n != cachedLen || cachedPeriod <= 0.0f)
    {
        // a miss is never kept
        cachedPeriod = (a && n) ? oscprep::detect(a, n) : 0.0f;
        cachedAddr = cachedPeriod > 0.0f ? a : nullptr;
        cachedLen = n;
    }
    return cachedPeriod;
}

uint32_t mtEffectOscPrep::getExpectedProcessLength()
{
    uint32_t n = confirmed[0].selection.length;
    // the Apply and Preview keys ask before the editor has copied the sample in: the longest the resample can make (P >= 49 frames,
    // so at most 1 frame in 98 more) answers the too long check, the real length comes once the data is loaded (processSelection)
    if (!isDataLoaded())
        return n ? n + n / 97 + 2 : 0;
    float p = period();
    return p > 0.0f ? oscprep::resampledLength(confirmed[0].selection.addr, confirmed[0].selection.length, p) : 0;
}

bool mtEffectOscPrep::startProcess()
{
    state = period() > 0.0f;
    haveLoop = false;
    return state;
}

int32_t mtEffectOscPrep::processBlock()
{
    if (!state)
        return -1;
    // one block: the whole selection (a one shot editor action, about 4.5 M multiply adds for the detector plus three passes)
    float p = period();
    uint32_t P = (uint32_t)(p + 0.5f);
    uint32_t n = confirmed[0].selection.length;
    uint32_t m = oscprep::resampledLength(confirmed[0].selection.addr, n, p);
    int16_t* xs[2];
    uint32_t nch = nChannels() > 1 ? 2 : 1;
    for (uint32_t ch = 0; ch < nch; ch++)
    {
        oscprep::resample(confirmed[ch].selection.addr, n, p, processed[ch].selection.addr, confirmed[0].selection.addr);
        xs[ch] = processed[ch].selection.addr;
    }
    uint32_t keep = oscprep::level(xs, nch, m, P, amount);
    uint32_t off = (uint32_t)(processed[0].selection.addr - processed[0].area.addr);
    uint32_t len = processed[0].area.length;
    haveLoop = oscprep::loop(processed[0].selection.addr, off, keep, P, len, loop);
    if (haveLoop)
    {
        // Snap to zero keeps a point on a frame of value 0 (play_memory.cpp calculatePointPositionAndSnapToZero)
        for (int ch = 0; ch < nChannels(); ch++)
        {
            processed[ch].area.addr[loop.start] = 0;
            processed[ch].area.addr[loop.start + P] = 0;
        }
    }
    endPoint = oscprep::pointAtOrBelow(off + keep, len);
    state = false;
    cachedAddr = nullptr;   // the next run detects again (Undo swaps the buffers back, the same address can hold other frames)
    return (int32_t)m;
}

bool mtEffectOscPrep::getProcessState()
{
    return state;
}

void mtEffectOscPrep::onApplyCommitted(int instrumentIdx)
{
    if (instrumentIdx < 0 || instrumentIdx >= kSampleInstrumentsCount || !haveLoop)
        return;
    strInstrument& in = mtProject.instrument[instrumentIdx];
    savedMode = in.playMode;
    savedPoints[0] = in.startPoint;
    savedPoints[1] = in.loopPoint1;
    savedPoints[2] = in.loopPoint2;
    savedPoints[3] = in.endPoint;
    haveSaved = true;
    in.playMode = playModeOscillator;
    in.startPoint = 0;
    in.loopPoint1 = loop.p1;
    in.loopPoint2 = loop.p2;
    in.endPoint = endPoint;
}

void mtEffectOscPrep::onUndo(int instrumentIdx)
{
    if (instrumentIdx < 0 || instrumentIdx >= kSampleInstrumentsCount || !haveSaved)
        return;
    strInstrument& in = mtProject.instrument[instrumentIdx];
    in.playMode = savedMode;
    in.startPoint = savedPoints[0];
    in.loopPoint1 = savedPoints[1];
    in.loopPoint2 = savedPoints[2];
    in.endPoint = savedPoints[3];
    haveSaved = false;
}
