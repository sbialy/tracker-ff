// PLUG_EXT_SAMPLE slot cache (MK66 plug_synth.cpp smpLoad, Tracker+ and Mini core/synth/engines/PlugSynthVoice.cpp smpLoad): what a load call
// does with the slice a part holds. A sample engine calls load from its service, about every 50 ms (OXIDE), so the same key comes back all the
// time and is answered from the cache. A load that found no file (PLUG_FILES_E_NONE) or met a card error (PLUG_FILES_E_CARD) is not final:
// the file can be copied onto the card later (USB drive mode) or the card can answer the next time. Such a key is read again every
// kSampleRetryCalls calls (about 2 s), quietly: the popup belongs to the pick, not to the retries. A key that loaded, or a file that is there
// but is not a WAV the reader takes (E_FORMAT, E_LONG), stays as it is until the key changes. A key past the list ("#<value>") or none ("")
// has no file to wait for. Header only, plain C, main thread (the service), tools/sample_slot_test.cpp runs it on the host.
#pragma once

#include "plug/plug_abi.h"

#include <stdint.h>
#include <string.h>

namespace plug
{
constexpr uint16_t kSampleRetryCalls = 40;

enum class SlotAct : uint8_t
{
    kKeep,    // the slice holds this key: answer `status`
    kLoad,    // a new key (a pick): read it, a failure tells the user
    kRetry,   // the same key failed with NONE or CARD a while ago: read it again, a failure stays quiet
};

// key: what the call asks for, held: what the slice holds (its key), status: the answer the slice got for it, calls: the retry counter of
// the part (reset on a new key)
inline SlotAct sampleSlotAct(const char* key, const char* held, int32_t status, uint16_t& calls)
{
    if (strcmp(key, held) != 0)
    {
        calls = 0;
        return SlotAct::kLoad;
    }
    if (!key[0] || key[0] == '#' || (status != PLUG_FILES_E_NONE && status != PLUG_FILES_E_CARD))
    {
        return SlotAct::kKeep;
    }
    if (++calls < kSampleRetryCalls)
    {
        return SlotAct::kKeep;
    }
    calls = 0;
    return SlotAct::kRetry;
}
}   // namespace plug
