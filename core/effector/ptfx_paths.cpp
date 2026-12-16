#include "ptfx_paths.h"

#include "CardLayout.h"

#include <cstdio>

namespace PtfxPaths
{
const char* effectsDir(FileSystem* fs)
{
    // the system root folder or the old /Effects, whichever the card has (CardLayout.h), one shared buffer as every caller uses it at once
    static char s_dir[32];
    return cardlayout::dir(fs, cardlayout::kEffects, s_dir, sizeof s_dir);
}

bool effectFile(FileSystem* fs, char* out, size_t cap, const char* name)
{
    int n = snprintf(out, cap, "%s/%s", effectsDir(fs), name ? name : "");
    return n > 0 && static_cast<size_t>(n) < cap;
}

bool presetsDir(FileSystem* fs, char* out, size_t cap, const char* pluginName)
{
    int n = snprintf(out, cap, "%s/Presets/%s", effectsDir(fs), pluginName ? pluginName : "");
    return n > 0 && static_cast<size_t>(n) < cap;
}
} // namespace PtfxPaths
