#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)

#include "programIn.h"

#include "Synth.h"
#include "TrackerImpl.h"
#include "interruptsControl.h"
#include "mtConfig.h"
#include "mtSequencer.h"
#include "mtStructs.h"
#include "synthPlayRouter.h"

namespace programin
{
// Pattern mode (Config > MIDI > Program in = Pattern): program 0..127 is Pattern 1..128. Playing: queued for the next pattern boundary,
// stopped: switched at once by the main loop (the pattern screen through its own setter)
static void patternChange(uint8_t program)
{
    const uint8_t targetPattern = (program & 0x7F) + 1;

    if (sequencer.isPlay())
    {
        sequencer.sequencialSwitch_queuePattern(targetPattern);
    }
    else
    {
        sequencer.requestStoppedPatternSwitch(targetPattern); // the main loop loads it (Sequencer::update): this runs in the audio interrupt
    }
}

void received(bool usb, uint8_t channel, uint8_t program)
{
    if (mtConfig.midi.programIn == 0)
    {
        return;
    }
    if (mtConfig.midi.programIn == kProgramInPattern)
    {
        patternChange(program); // every channel, both ports, the Synth play page included
        return;
    }
    if (sequencer.getMidiInVoiceMode() == Sequencer::midiInVoiceMode_SynthPlay)
    {
        // the page owns the MIDI in while it is open: its Input and Channel filters, the channel of a side is its part's number
        synthplay::programChange(usb ? synthplay::kUsb : synthplay::kDin, channel, program);
        return;
    }
    if (channel < 1 || channel > kSynthInstrumentsCount || program >= Synth::kPatchSlots)
    {
        return;
    }
    DISABLE_AUDIO_INTERRUPTS();
    TrackerImpl::getInstance()->getSynth().applyPatchBankSlot(channel - 1, program);
    ENABLE_AUDIO_INTERRUPTS();
}
}   // namespace programin

#endif
