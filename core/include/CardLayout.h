#pragma once
// The two SD card layouts of 2.1 (CE 1.1 plan, round R1). The firmware reads both:
//   system root   "/System" if it exists, else "/.system", else none (the order of tracker-ce 1.1 SdPaths.cpp:13-37). The folders of the
//                 root are Effects, Themes, Fonts, Envelopes, Snapshots, Images and Synths/{Patches,Samples,*.psyn}
//   old layout    the same folders at the card root (FF 2.0 and older, CE 1.0)
// Per category: the folder under the system root when it exists, else the old root folder when that exists, else (a new folder, a first
// write) the system root one when the root exists, else the old root one. Nothing here creates the system root (the migration round owns
// that) and nothing is cached, so a card the USB drive mode changed is read as it is.
#include <cstddef>
#include <cstdint>

class FileSystem;

namespace cardlayout
{
enum Cat : uint8_t
{
    kEffects,    // .ptfx effects, old /Effects
    kThemes,     // old /Themes
    kFonts,      // old /Fonts
    kEnvelopes,  // wavetable envelope wavs, old /Envelopes
    kSnapshots,  // screenshots, old /Snapshots
    kImages,     // FF image viewer, old /Images
    kPatches,    // synth patch library <root>/Synths/Patches, old /Patches
    kSynths,     // CE .psyn engines, psyn_ids.txt and Samples: <root>/Synths, no old place
    kCatCount
};

// "/System", "/.system" or nullptr when the card has neither
const char* root(FileSystem* fs);

// The absolute path of the folder of c (no trailing slash) in out. Always returns out
const char* dir(FileSystem* fs, Cat c, char* out, size_t n);

// The IMX settings file: <root>/FF/trackerConfig when it exists, else /trackerConfig when it exists, else (no file yet) the first one when the
// root exists, else the second. CE's own <root>/trackerConfig is never used, its struct differs from ours. Always returns out
const char* configPath(FileSystem* fs, char* out, size_t n);
}   // namespace cardlayout
