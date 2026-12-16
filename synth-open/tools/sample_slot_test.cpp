// sample_slot_test: the PLUG_EXT_SAMPLE slot cache rule (synth-open/sample_slot.h) both hosts use (MK66 plug_synth.cpp, IMX PlugSynthVoice.cpp)
// c++ -std=c++20 -O1 -Wall -I synth-open synth-open/tools/sample_slot_test.cpp && ./a.out
#include "sample_slot.h"

#include <stdio.h>

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

using plug::SlotAct;

int main()
{
    uint16_t calls = 0;
    // a new key loads, the same key that loaded stays (no card access per service call)
    CHECK(plug::sampleSlotAct("OXIDE/Tape_C3.wav", "", 0, calls) == SlotAct::kLoad);
    for (int i = 0; i < 200; i++) CHECK(plug::sampleSlotAct("OXIDE/Tape_C3.wav", "OXIDE/Tape_C3.wav", 3000, calls) == SlotAct::kKeep);

    // finding 8: a file that was not on the card (NONE) is read again, quietly, every kSampleRetryCalls calls (about 2 s of service calls),
    // so a file copied onto the card later plays without a new pick
    calls = 0;
    int retries = 0;
    for (int i = 0; i < 4 * plug::kSampleRetryCalls; i++)
        retries += plug::sampleSlotAct("Tape.wav", "Tape.wav", PLUG_FILES_E_NONE, calls) == SlotAct::kRetry;
    CHECK(retries == 4);
    // a card error is retried the same way
    calls = 0;
    retries = 0;
    for (int i = 0; i < plug::kSampleRetryCalls; i++)
        retries += plug::sampleSlotAct("Tape.wav", "Tape.wav", PLUG_FILES_E_CARD, calls) == SlotAct::kRetry;
    CHECK(retries == 1);
    // a file that is there but is not a WAV the reader takes stays failed until the next pick: it does not change by itself
    calls = 0;
    retries = 0;
    for (int i = 0; i < 4 * plug::kSampleRetryCalls; i++)
    {
        retries += plug::sampleSlotAct("Tape.wav", "Tape.wav", PLUG_FILES_E_FORMAT, calls) == SlotAct::kRetry;
        retries += plug::sampleSlotAct("Tape.wav", "Tape.wav", PLUG_FILES_E_LONG, calls) == SlotAct::kRetry;
    }
    CHECK(retries == 0);
    // nothing to wait for: none ("") and an index past the list ("#<value>")
    calls = 0;
    retries = 0;
    for (int i = 0; i < 4 * plug::kSampleRetryCalls; i++)
    {
        retries += plug::sampleSlotAct("", "", 0, calls) == SlotAct::kRetry;
        retries += plug::sampleSlotAct("#2000", "#2000", PLUG_FILES_E_NONE, calls) == SlotAct::kRetry;
    }
    CHECK(retries == 0);
    // a new pick restarts the count: the first retry of the new key comes a full interval later
    calls = 0;
    for (int i = 0; i < plug::kSampleRetryCalls - 1; i++) (void)plug::sampleSlotAct("a.wav", "a.wav", PLUG_FILES_E_NONE, calls);
    CHECK(plug::sampleSlotAct("b.wav", "a.wav", PLUG_FILES_E_NONE, calls) == SlotAct::kLoad);
    CHECK(plug::sampleSlotAct("b.wav", "b.wav", PLUG_FILES_E_NONE, calls) == SlotAct::kKeep);
    printf("%s (%d failures)\n", g_fail ? "FAIL" : "ok", g_fail);
    return g_fail ? 1 : 0;
}
