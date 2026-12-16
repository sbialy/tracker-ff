// The engines that add into L only (EngineDef::monoOut: ACD VAP WTFM) as plugins on Tracker+ and Mini. The plugin ABI has no mono flag: the host
// of a plugin renders the voice into L and a scratch R and plays 0.5 (L + R), so an L only engine would come out 6 dB down against the built in
// engine of the original (which skips the fold, open_synth.cpp renderAudioBuffer). The engine's own sums are copied into R after each voice, the
// fold gives L back and the level is the original's.
#pragma once
#include "synth_plug.h"

namespace plugsynth
{
inline uint32_t renderMonoMirror(void* v, const void* p, float g0, float gInc, float* l, float* r)
{
    const uint32_t on = render(v, p, g0, gInc, l, r);
    for (int i = 0; i < int(ot::audio::kBlock); i++) r[i] = l[i];
    return on;
}
}   // namespace plugsynth
