// PERC as a synth plugin under its own numbers (engine switch, group "ours"): engine_perc.cpp and ot/audio/engines/perc.cpp as they are.
#include "synth_plug.h"
namespace polysynth::open
{
extern const EngineDef kPercDef;
}
// The definition carries the stock type id (the closed library's own engine has it): a plugin answers under its own, or the guest's registry
// takes two engines for one id.
PLUG_SYNTH_PLUGIN_IMPL_("PERC-FF", polysynth::open::kPercDef, 34, 0x24, 0, nullptr, nullptr, nullptr, plugsynth::query,
                        plugsynth::ext().type_id = 0x24;)
