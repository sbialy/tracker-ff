// VAP as a synth plugin under its own numbers (engine switch, group "ours"): engine_vap.cpp and ot/audio/engines/vap.cpp as they are.
#include "synth_plug.h"
#include "ours_mono.h"
namespace polysynth::open
{
extern const EngineDef kVapDef;
}
// The definition carries the stock type id (the closed library's own engine has it): a plugin answers under its own, or the guest's registry
// takes two engines for one id.
PLUG_SYNTH_PLUGIN_IMPL_("VAP-FF", polysynth::open::kVapDef, 32, 0x22, 0, nullptr, nullptr, nullptr, plugsynth::query,
                        plugsynth::ext().render = plugsynth::renderMonoMirror;
                        plugsynth::ext().type_id = 0x22;)
