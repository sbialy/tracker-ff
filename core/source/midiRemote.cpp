#include "feature_flags.h"
#ifdef FEATURE_FEATURES

#include "midiRemote.h"

#include "Platform.h"
#include "core/interface.h"
#include "interruptsControl.h"
#include <cr_section_macros.h>

namespace midi_remote
{
namespace
{
bool s_on;
uint8_t s_channel = 16;
uint8_t s_base = 36;
// Which source holds which key and pad (bit n = key or pad n), so a lost cable lets go of what came over it and nothing else. Both
// sources of one key or pad make it one remote hold that ends with the last release.
uint64_t s_heldKeys[kSources];
uint64_t s_heldPads[kSources];

// The MIDI handlers run in the audio interrupt (midiUpdate). Page code must not run there: it draws, opens popups, reads the card and
// allocates, and it would cut into the main loop doing the same (R2-5). The interrupt queues what the remote played, the main loop plays it
// (drain, from midiUiUpdate). In SDRAM: the Mini has no DTC to spare. set() clears it before the remote is on, and nothing is queued while off
constexpr uint8_t kQueue = 32;   // a power of two, more than one audio block of USB events (kUsbEventsPerBlock)
constexpr uint8_t kEvEncUp = 0xFF;
constexpr uint8_t kEvEncDown = 0xFE;
constexpr uint8_t kEvRelease = 0xFD;   // a source let go of everything (the USB cable was pulled)
struct Ev
{
    uint8_t index;   // a key or a pad (0 .. kKeys + kPads - 1) or one of kEv*
    uint8_t down;
    uint8_t velocity;
    uint8_t source;
};
struct Queue
{
    Ev ev[kQueue];
    volatile uint8_t head;   // written by the interrupt only
    volatile uint8_t tail;   // written by the main loop only
    volatile uint8_t lost;   // the queue was full: an event is missing
};
__NOINIT(EXTERNAL_RAM) Queue s_q;

void push(uint8_t index, bool down, uint8_t velocity, Source source)
{
    const uint8_t h = s_q.head;
    if (uint8_t(h - s_q.tail) >= kQueue)
    {
        s_q.lost = 1;
        return;
    }
    s_q.ev[h & (kQueue - 1)] = Ev{ index, uint8_t(down), velocity, uint8_t(source) };
    __atomic_signal_fence(__ATOMIC_SEQ_CST);   // the entry before the head that publishes it
    s_q.head = uint8_t(h + 1);
}

// One key or pad of the remote goes down or up. The switch group keeps the held state next to the finger's (isButtonPressed, the hold
// repeat) and says whether the combined state changed, so a note on over a finger that holds the same key or pad sends no second press.
void send(uint8_t index, bool down, uint8_t velocity)
{
    Platform* platform = mtInterface.getPlatform();
    if (platform == nullptr)
    {
        return;
    }
    if (index < kKeys)
    {
        if (platform->getButtons()->setRemoteHeld(index, down))   // held before the press and until the release, as a finger is
        {
            mtInterface.buttonChange(index, down ? buttonPress : buttonRelease);
        }
    }
    else if (platform->getPads()->setRemoteHeld(index - kKeys, down))
    {
        if (down)
        {
            mtInterface.padPressed(uint8_t(index - kKeys), 0, 0, velocity);
        }
        else
        {
            mtInterface.padReleased(uint8_t(index - kKeys));
        }
    }
}

// A source presses or releases one key or pad: its own bit follows, the switch group hears about the change only when no other
// source holds the same key or pad.
void apply(Source source, uint8_t index, bool down, uint8_t velocity)
{
    const bool isKey = index < kKeys;
    const uint8_t bit = isKey ? index : uint8_t(index - kKeys);
    uint64_t* held = isKey ? s_heldKeys : s_heldPads;
    const uint64_t mask = uint64_t(1) << bit;
    if (down)
    {
        held[source] |= mask;
    }
    else
    {
        held[source] &= ~mask;
        if (held[source ^ 1] & mask)
        {
            return;   // the other source still holds it
        }
    }
    send(index, down, velocity);
}

// main loop: what one source holds goes up
void releaseHeld(Source source)
{
    for (uint8_t i = 0; i < kKeys + kPads; i++)
    {
        const bool isKey = i < kKeys;
        const uint8_t bit = isKey ? i : uint8_t(i - kKeys);
        if ((isKey ? s_heldKeys : s_heldPads)[source] & (uint64_t(1) << bit))
        {
            apply(source, i, false, 0);
        }
    }
}

}   // namespace

void releaseSource(Source source)
{
    if (s_on)
    {
        push(kEvRelease, false, 0, source);
    }
}

void drain()
{
    if (!s_on)
    {
        return;
    }
    while (s_q.tail != s_q.head)
    {
        __atomic_signal_fence(__ATOMIC_SEQ_CST);   // the head before the entry it published
        const Ev e = s_q.ev[s_q.tail & (kQueue - 1)];
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        s_q.tail = uint8_t(s_q.tail + 1);
        if (e.index == kEvEncUp || e.index == kEvEncDown)
        {
            mtInterface.potChange(interfacePot0, e.index == kEvEncUp ? 1 : -1);
        }
        else if (e.index == kEvRelease)
        {
            releaseHeld(Source(e.source));
        }
        else
        {
            apply(Source(e.source), e.index, e.down != 0, e.velocity);
        }
    }
    if (s_q.lost)
    {   // a release may be among the lost events: nothing the remote held stays held
        s_q.lost = 0;
        releaseHeld(kSourceUsb);
        releaseHeld(kSourceDin);
    }
}

void releaseAll()
{
    for (uint8_t s = 0; s < kSources; s++)
    {
        s_heldKeys[s] = 0;
        s_heldPads[s] = 0;
    }
    for (uint8_t i = 0; i < kKeys + kPads; i++)
    {
        send(i, false, 0);   // a release for a key the remote does not hold changes nothing
    }
}

void set(bool on, uint8_t channel, uint8_t baseNote)
{
    drain();      // what the old setting queued plays first
    releaseAll(); // a note off for the old channel or base note never comes, a key held by it would stay held and repeat
    DISABLE_AUDIO_INTERRUPTS();   // note() and cc() read the setting in the audio interrupt
    s_q.head = 0;
    s_q.tail = 0;
    s_q.lost = 0;
    s_on = on;
    s_channel = channel;
    s_base = baseNote;
    ENABLE_AUDIO_INTERRUPTS();
}

bool note(uint8_t channel, uint8_t pitch, uint8_t velocity, bool down, Source source)
{
    if (!s_on || channel != s_channel || pitch < s_base)
    {
        return false;
    }
    const int index = pitch - s_base;
    if (index < kKeys + kPads)
    {
        push(uint8_t(index), down, velocity, source);
    }
    return true;   // the channel is the remote's, a note outside the range is dropped, not played
}

bool cc(uint8_t channel, uint8_t number, uint8_t value)
{
    if (!s_on || channel != s_channel)
    {
        return false;
    }
    if ((number == kCcUp || number == kCcDown) && value >= 64)
    {
        push(number == kCcUp ? kEvEncUp : kEvEncDown, true, 0, kSourceUsb);
    }
    return true;
}
}   // namespace midi_remote

#endif
