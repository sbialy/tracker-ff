#pragma once
// gapfill-g12: the send effect step FX (ids 64..71, M8 XDT XDF XRS XRD XRZ VMX VDE VRE). A step moves one parameter of the delay, the
// reverb or a return volume from that step on. The project's values (Delay and Reverb pages, Mixer) are never written: Stop (clearSeq)
// puts every moved parameter back to them, as the DJ filter FX gives the knob back. step() runs in the audio callback (the sequencer
// tick), it only stores floats and bytes and sets refresh bits. Out of line and not in the audio hot set (mtAudioEngine.cpp)
#include <stdint.h>
#include "mtStructs.h"

namespace sendfx
{
// the return volume a send gain multiplies by, 0..100 (the Mixer page scale): a VDE / VRE step wins over the project's until Stop
constexpr uint8_t kNone = 0xFF;
extern volatile uint8_t g_delayVol;
extern volatile uint8_t g_reverbVol;
inline uint8_t delayVol() { const uint8_t v = g_delayVol; return v != kNone ? v : mtProject.values.delayVolume; }
inline uint8_t reverbVol() { const uint8_t v = g_reverbVol; return v != kNone ? v : mtProject.values.reverbVolume; }

constexpr uint8_t kFirst = 64; // FX_TYPE_XDT
constexpr uint8_t kLast = 71;  // FX_TYPE_VRE
constexpr uint8_t kTicksPerStep = 6; // XDT unit: a sixth of a step (the M8 tick at its default groove of 6)

// fx: an id kFirst..kLast, v: the step's value (Sequencer::getFxMax bounds it)
void step(uint8_t fx, uint8_t v);
// Stop: every parameter a step moved goes back to the project's value. Nothing moved: nothing done (a project without these FX keeps its
// engine state untouched)
void clearSeq();
// test hook: bit i = FX kFirst + i holds a step value now
uint8_t activeMask();
} // namespace sendfx
