// ACD as a synth plugin under its own numbers (engine switch, ref engines/engines.json group "ours"): the open engine behind the
// stock ACD's patches, picked per part next to the closed library's ACD on Tracker+ and Mini. engine_acd.cpp and ot/audio/engines/acd.cpp
// as they are. Paraphony (PLUG_EXT_CHORD) as the built-in ACD of the original has it.
#include "synth_plug.h"
#include "ours_mono.h"
#include "ot/audio/engines/acd.h"
namespace polysynth::open
{
extern const EngineDef kAcdDef;
}
// The definition carries the stock type id (the closed library's own ACD has it): the plugin answers under its own, or the guest's registry
// takes two engines for one id.
PLUG_SYNTH_PLUGIN_IMPL_("ACD-FF", polysynth::open::kAcdDef, 30, 0x20, 0, nullptr, nullptr, nullptr, plugsynth::queryChord,
                        plugsynth::fillChord(ot::audio::acd::kChord, ot::audio::acd::kChordMode, ot::audio::acd::kStrum);
                        plugsynth::ext().render = plugsynth::renderMonoMirror;
                        plugsynth::ext().type_id = 0x20;)
