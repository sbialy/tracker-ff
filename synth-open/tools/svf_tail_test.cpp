// Host guard for the state variable filter stuck tail (OG idle CPU +300-500 us per block after a Song play, poly-og-cpu-stuck-1215, fixed by
// 6d3292afc, upstream CE 1.1 02387867). Built by svf_tail_test.sh with the real AudioStream.cpp and filter_variable.cpp, AUDIO_NULL_IS_SILENCE
// on (FEATURE_SYNTH_OPEN on the original, PLATFORM_IMX on Tracker+ and Mini).
//   a source plays a decaying saw burst into AudioFilterStateVariable, then sends no block (silence)
//   the filter must stop transmitting (sleep) within kMaxTailBlocks silent blocks for every type, resonance, cutoff and burst level
//   a filter that freezes at a small nonzero state keeps transmitting forever and keeps amp, sends, reverb and delay awake on the unit
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define private public
#define protected public
#include "AudioStream.h"
#include "filter_variable.h"
#undef private
#undef protected

#ifndef AUDIO_NULL_IS_SILENCE
#error "svf_tail_test needs AUDIO_NULL_IS_SILENCE (FEATURE_SYNTH_OPEN or PLATFORM_IMX)"
#endif

void disableAudioInterrupt() {}
void enableAudioInterrupt() {}

namespace
{
// 2 s of silence. The fixed filter sleeps within kWorstSeenBlocks (printed) on this grid, a stuck one never does
constexpr int kMaxTailBlocks = 690;
constexpr int kBurstSamples = 4000;

class Burst : public AudioStream
{
  public:
    Burst() : AudioStream(0, nullptr) {}
    int amp = 0;
    int pos = kBurstSamples;
    void update() override
    {
        if (pos >= kBurstSamples)
            return; // silence: no block
        audio_block_t* b = allocate();
        if (!b)
            return;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++, pos++)
        {
            const float env = pos < kBurstSamples ? 1.0f - float(pos) / kBurstSamples : 0.0f;
            b->data[i] = int16_t(float(amp) * (float(pos * 7 % 200) / 100.0f - 1.0f) * env);
        }
        transmit(b);
        release(b);
    }
};

class Probe : public AudioStream
{
  public:
    Probe() : AudioStream(1, q) {}
    void update() override
    {
        audio_block_t* b = receiveReadOnly(0);
        got = b != nullptr;
        if (b)
            release(b);
    }
    bool got = false;
    audio_block_t* q[1];
};
} // namespace

int main()
{
    audio_block_t* pool = new audio_block_t[16];
    AudioStream::initialize_memory(pool, 16);
    AudioFilterStateVariable::initCutoffLookup();
    // construction order = update order
    Burst* src = new Burst();
    AudioFilterStateVariable* f = new AudioFilterStateVariable();
    Probe* probe = new Probe();
    new AudioConnection(src, 0, f, 0);
    new AudioConnection(f, 0, probe, 0);
    f->connect();
    f->connect();

    const float qs[] = {0.7f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f};
    const int amps[] = {20000, 3000, 300};
    const char* names[] = {"low pass", "high pass", "band pass"};
    int total = 0, stuck = 0, worst = 0;
    for (int type = 0; type < 3; type++)
        for (float q : qs)
            for (int idx = 0; idx < AudioFilterStateVariable::kFrequencyLookupSize; idx += 4)
                for (int amp : amps)
                {
                    f->setType(uint8_t(type));
                    f->resonance(q);
                    f->setCutoff(float(idx) / (AudioFilterStateVariable::kFrequencyLookupSize - 1));
                    src->amp = amp;
                    src->pos = 0;
                    while (src->pos < kBurstSamples)
                        AudioStream::update_all();
                    int blk = 0;
                    for (; blk < kMaxTailBlocks; blk++)
                    {
                        AudioStream::update_all();
                        if (!probe->got)
                            break;
                    }
                    total++;
                    if (blk >= kMaxTailBlocks)
                    {
                        if (stuck < 12)
                            printf("STUCK %s q=%.1f cutoff idx %d amp %d: still rendering after %d silent blocks, lp=%d bp=%d\n", names[type], q,
                                   idx, amp, kMaxTailBlocks, int(f->state_lowpass), int(f->state_bandpass));
                        stuck++;
                        // clean start for the next setting
                        f->state_inputprev = f->state_lowpass = f->state_bandpass = 0;
                    }
                    else if (blk > worst)
                    {
                        worst = blk;
                    }
                }
    printf("svf_tail_test: %d settings, %d stuck, slowest tail %d blocks (limit %d)\n", total, stuck, worst, kMaxTailBlocks);
    if (stuck)
    {
        printf("svf_tail_test: FAIL\n");
        return 1;
    }
    printf("svf_tail_test: PASS\n");
    return 0;
}
