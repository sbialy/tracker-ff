// WTFM as a synth plugin under its own numbers (engine switch, group "ours"): engine_wtfm.cpp and ot/audio/engines/wtfm.cpp as they are.
#include "synth_plug.h"
#include "ours_mono.h"
namespace polysynth::open
{
extern const EngineDef kWtfmDef;
}
// The definition carries the stock type id (the closed library's own engine has it): a plugin answers under its own, or the guest's registry
// takes two engines for one id.
PLUG_SYNTH_PLUGIN_IMPL_("WTFM-FF", polysynth::open::kWtfmDef, 33, 0x23, 0, nullptr, nullptr, nullptr, plugsynth::query,
                        plugsynth::ext().render = plugsynth::renderMonoMirror;
                        plugsynth::ext().type_id = 0x23;)
