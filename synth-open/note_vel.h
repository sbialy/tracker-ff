// The velocity of the note the host is starting (firmware and host tools, NOT for plugins: a plugin asks the host through PLUG_EXT_NOTE,
// plug_abi.h, ABI 1.6). The object is what the PLUG_EXT_NOTE host query hands to plugin engines. Plain constant initialisation: no static
// constructor. The host sets it right before every engine note_on (open_synth.cpp noteOnNow, PlugSynthVoice.cpp), the velocity byte
// of the note event 1..127 as 0..1. SynthNote.velocity is not touched: it keeps 1.0 for an engine with a Volume parameter.
#pragma once

#include "plug/plug_abi.h"

#include <stdint.h>

namespace notevel
{
inline plug_ext_note g_note = {sizeof(plug_ext_note), 1.0f};

inline void set(uint32_t velocity127)
{
    g_note.velocity = float(velocity127 > 127u ? 127u : velocity127) * (1.0f / 127.0f);
}
}   // namespace notevel
