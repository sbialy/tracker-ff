// The project base of the ModFX on the master bus: the type and the send that the Master FX page sets and project.mtff keeps (modfx.type,
// modfx.send). The step FX still win where they land: FX 61 sets the send of its note and the next note without it goes back to the base
// send here (before: to 0), FX 62 latches a type as it always did, the base type is what a project load and the Master page put in. At the
// defaults (Chorus, no send) the behaviour is the one before the base existed. Constant initialised: no static constructor (SDRAM rule).
#pragma once

#include <stdint.h>

namespace modfxbase
{
constexpr uint8_t kTypes = 4;     // Chorus, Phaser, Flanger, Comb (modfx_core.h)
constexpr uint8_t kSendMax = 100; // the unit of FX 61

inline uint8_t type = 0;
inline uint8_t send = 0;

// The base into the audio engine: the type of the ModFX stream and the send of the 8 sample tracks (post fader and mute, as FX 61).
// Defined in mtAudioSequencer.cpp. A non zero send puts the ModFX path into the graph (MixerAndFxs::enableModFx), a zero base touches nothing
// when the path never started
void apply();
}   // namespace modfxbase
