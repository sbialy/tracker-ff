#include "CardLayout.h"
#include "Platform.h"
#include <cstdio>

namespace cardlayout
{
namespace
{
struct Row
{
    const char* sub;      // under the system root
    const char* legacy;   // the old root folder, nullptr: none
};
constexpr Row kRows[kCatCount] = {
  { "Effects", "/Effects" },
  { "Themes", "/Themes" },
  { "Fonts", "/Fonts" },
  { "Envelopes", "/Envelopes" },
  { "Snapshots", "/Snapshots" },
  { "Images", "/Images" },
  { "Synths/Patches", "/Patches" },
  { "Synths", nullptr },
};
}   // namespace

const char* root(FileSystem* fs)
{
    if (!fs)
        return nullptr;
    if (fs->exists("/System"))
        return "/System";
    return fs->exists("/.system") ? "/.system" : nullptr;
}

const char* dir(FileSystem* fs, Cat c, char* out, size_t n)
{
    const Row& r = kRows[c];
    const char* rt = root(fs);
    snprintf(out, n, "%s/%s", rt ? rt : "/System", r.sub);
    if (rt && fs->exists(out))
        return out;
    if (r.legacy && (!rt || fs->exists(r.legacy)))
        snprintf(out, n, "%s", r.legacy);
    return out;
}

const char* configPath(FileSystem* fs, char* out, size_t n)
{
    const char* rt = root(fs);
    if (rt)
    {
        snprintf(out, n, "%s/FF/trackerConfig", rt);
        if (fs->exists(out))
            return out;
    }
    if (!rt || fs->exists("/trackerConfig"))
        snprintf(out, n, "/trackerConfig");
    return out;
}
}   // namespace cardlayout
