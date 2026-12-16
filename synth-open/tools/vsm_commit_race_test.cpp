// Host test of the stream commit race (review 2.1 R2-9, core/AudioEngine/VoiceStreamManager.cpp): the main loop completes a ring read
// (completeChannelTransfer: generation check, ring copy, valid window commit) while the audio interrupt may start a new note on the same
// voice (notifyNoteOn, from the sequencer tick in the audio DMA interrupt). A note on between the check and the commit must not get the old
// note's frames marked valid.
//
// The real VoiceStreamManager.cpp is compiled into this file. The audio interrupt is modelled: the test arms a note on that "fires" during
// the ring copy (memcpy is routed through a hook), or when the audio interrupt is unmasked again if the copy ran with it masked
// (disableAudioInterrupt / enableAudioInterrupt are defined here with a nesting count, as on the units).
//
// Build: run_tests.sh (ucc vsm_commit_race_test), with the ui_shot host include set.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <tuple>

namespace vsmtest
{
int maskDepth = 0;
std::function<void()> pendingIsr;
bool isrFired = false;
void fireIfUnmasked()
{
    if (pendingIsr && maskDepth == 0)
    {
        auto f = pendingIsr;
        pendingIsr = nullptr;
        isrFired = true;
        f();
    }
}
void* hookMemcpy(void* d, const void* s, size_t n)
{
    void* r = std::memcpy(d, s, n);
    fireIfUnmasked(); // the audio interrupt arrives during the ring copy
    return r;
}
} // namespace vsmtest

void disableAudioInterrupt()
{
    vsmtest::maskDepth++;
}
void enableAudioInterrupt()
{
    if (vsmtest::maskDepth > 0)
        vsmtest::maskDepth--;
    vsmtest::fireIfUnmasked(); // a request held off by the mask runs as soon as it is lifted
}

#define memcpy vsmtest::hookMemcpy
#define private public
#include "VoiceStreamManager.cpp"
#undef private
#undef memcpy

strMtProject mtProject;
VoiceStreamManager vsm;
void _debuglogf(const char*, ...) {}

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail++;
}

constexpr uint32_t kPre = 4096; // the RAM pre-cache of both samples
constexpr uint32_t kCount = 4096;

void setupSamples()
{
    for (int i = 0; i < 2; i++)
    {
        mtProject.sampleMemory[i].isStreamed = true;
        mtProject.sampleMemory[i].isStereo = false;
        mtProject.sampleMemory[i].preCacheFrames = kPre;
        mtProject.instrument[i].sample.length = 200000;
    }
    mtProject.sampleMemory[0].sampleHash = 0x1111;
    mtProject.sampleMemory[1].sampleHash = 0x2222;
}

void noteOn(int instr)
{
    vsm.notifyNoteOn(0, instr, 0, 0, 0, 0, 0, false, 1.0f);
}

// voice 0 plays instrument 0, the ring read of its frames kPre .. kPre + kCount has arrived in the staging buffer
void armRead()
{
    vsm.voices[0] = {};
    vsm.voices[0].ringSampleHash = 0;
    noteOn(0);
    auto& j = vsm.currentJob;
    j = {};
    j.inProgress = true;
    j.transferLaunched = true;
    j.voiceIdx = 0;
    j.instrIdx = 0;
    j.channel = 0;
    j.totalChannels = 1;
    j.targetType = VoiceStreamManager::AsyncTargetType::kRingForward;
    j.fetchStartFrame = kPre;
    j.fetchFrameCount = kCount;
    j.expectedGeneration = vsm.voices[0].generation;
    j.intraSectorByteOffset = 0;
    vsmtest::isrFired = false;
    vsmtest::pendingIsr = nullptr;
    vsmtest::maskDepth = 0;
}

uint32_t validFrames()
{
    return vsm.voices[0].validEndFrame - vsm.voices[0].validStartFrame;
}
} // namespace

int main()
{
    setupSamples();

    // control: no note on during the read, the window takes the read frames (a check that can fail)
    armRead();
    vsm.completeChannelTransfer();
    check(validFrames() == kCount && !vsm.currentJob.inProgress, "no note on: the read commits its 4096 frames");

    // the race: a note on of ANOTHER sample on the same voice during the ring copy
    armRead();
    vsmtest::pendingIsr = [] { noteOn(1); };
    vsm.completeChannelTransfer();
    check(vsmtest::isrFired, "the modelled audio interrupt ran (the test is not vacuous)");
    check(vsm.voices[0].instrIdx == 1 && vsm.voices[0].ringSampleHash == 0x2222, "the voice plays the new sample");
    {
        char m[160];
        snprintf(m, sizeof m, "new sample: no frame of the old sample is valid for it (valid %u .. %u, want an empty window)",
                 unsigned(vsm.voices[0].validStartFrame), unsigned(vsm.voices[0].validEndFrame));
        check(validFrames() == 0, m);
    }
    check(!vsm.currentJob.inProgress, "the job is finished either way");

    // the same sample started again at the same place: notifyNoteOn hands the read on to the new note (expectedGeneration), it commits
    armRead();
    vsmtest::pendingIsr = [] { noteOn(0); };
    vsm.completeChannelTransfer();
    check(vsmtest::isrFired, "retrigger: the modelled audio interrupt ran");
    check(validFrames() == kCount, "retrigger of the same sample: the read it was handed commits its 4096 frames");

    printf("%s\n", g_fail ? "RESULT FAIL" : "RESULT PASS");
    return g_fail ? 1 : 0;
}
