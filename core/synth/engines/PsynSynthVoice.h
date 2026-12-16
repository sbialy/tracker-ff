// Polyend CE .psyn synth plugins as external synths on Tracker+ and Mini (tracker-ff 2.1.0, USER DECISION 2026-12-09).
//
// A .psyn (Polyend Tracker Community Edition synth plugin, core/synth/psyn/psyn_plugin.h, vendored verbatim) is a relocatable Cortex-M7
// image with one C entry point that hands back a C vtable (PsynPluginApi). Its C++ (InstrumentVoice, Patch) is compiled into the plugin,
// so this host never needs upstream's PolySynth classes: it answers the PsynHostApi callbacks against our closed lib's Patch and plays
// each plugin voice through one more InstrumentType of our lib (PsynVoice, the twin of PlugVoice in PlugSynthVoice.cpp).
// plug_synth (plug_abi.h) stays our own ABI and is not touched by any of this.
//
// Rules (hub defaults of round poly-psyn-host-210, the user can flip them):
// - Files: /System/Synths/*.psyn, the upstream path, so a CE card drops in unchanged. Factory .psyn (code names ACD DIRT FAT PERC VAP WTFM)
//   are not loaded: their ids are our built-ins (and JU6 for DIRT) and their licence forbids anything but running them unmodified.
// - Code and plugin memory: one 512 KiB SDRAM arena (cut from the IMX sample pool, mtStructs.h), loaded on demand when a part picks the
//   engine or a project uses it, no boot preload, the least recently used engine without a live voice is evicted when it is full.
// - Ids: a .psyn gets a stored number in kStoredFirst..kStoredLast from the FNV-1a hash of its code name (probing on a collision) and the
//   type id kTypeBase + stored, so it never collides with the built-ins (stored 0..6) or a .plg (stored 7.., types below 0x100). A project
//   stores that number, as for a .plg engine. The card keeps every number it gave in /System/Synths/psyn_ids.txt and a number never
//   goes to another code name (PsynIds.h), a second file with the same code name is refused.
// - Versions: PSYN_API_VERSION N and N-1 are accepted, anything else is refused and the Model list shows why (refusalText).
//
// The original Tracker (MK66) compiles none of this: a stock .psyn is FPv5 M7 code and cannot run on the K66.
#pragma once

#include "config.h"

// FF_PSYN_GUEST: the plus_synth harness build of psyn_guest_test.sh (the closed lib and this host under Unicorn), never an image
#if defined(FEATURE_SYNTH) && !defined(FEATURE_SYNTH_OPEN) && defined(PLATFORM_IMX) && (!defined(PLUS_SYNTH_HARNESS) || defined(FF_PSYN_GUEST)) && \
  !defined(UI_SHOT_HOST)
#define FF_PSYN_HOST 1

#include <cstdint>

namespace synthtypes
{
class List;
}

namespace polysynth
{
class InstrumentTypeRegistry;

namespace psynimx
{
constexpr const char* kDir = "/System/Synths";   // the default folder, Io::dir names the one of the card (/.system/Synths on a .system card)
constexpr int kStoredFirst = 224;   // stored numbers of .psyn engines: 224..255 (a project stores one byte)
constexpr int kStoredLast = 255;
constexpr int kTypeBase = 0x100;    // type id = kTypeBase + stored (upstream gives dynamic .psyn ids from 0x100 too)
constexpr int kEngines = kStoredLast - kStoredFirst + 1;
constexpr uint32_t kArenaBytes = 512u * 1024u;

// The card access of the host, filled by Synth.cpp over its FileSystem (main thread only)
struct Io
{
    // fills up to max names (each up to 47 chars + NUL, 48 B apart in names) of the files in dir, returns the count
    int (*list)(const char* dir, char* names, int max);
    // reads up to cap bytes at offset off of path, returns the bytes read or -1
    int32_t (*read)(const char* path, uint32_t off, void* buf, uint32_t cap);
    // writes a whole file, returns the bytes written or -1
    int32_t (*write)(const char* path, const void* buf, uint32_t len);
    // the folder of the .psyn files and psyn_ids.txt (CardLayout.h kSynths), nullptr: kDir. Must stay valid while the host runs
    const char* dir = nullptr;
};

bool isStored(int stored);
// registry.cpp hands the lib's registry over (the attached .psyn engines join it again)
void setRegistry(InstrumentTypeRegistry* registry);
// Lists the .psyn engines of the card in list (after the built-ins and the .plg engines). Returns how many joined. A refused file is
// counted in refusedCount and named by refusalText
int scan(const Io& io, synthtypes::List& list);
// Loads the engine of stored number `stored` into the arena (if it is not there) and registers its type. True when it can play
bool attach(int stored);
// The engine of stored number `stored` is loaded and registered
bool attached(int stored);
// Synth::attachCardEngine of a listed .psyn: attach, and the list's attached flag follows the answer. The flag is what the last scan saw,
// an idle engine may have been evicted since and fail to load again (arena full of engines with voices): such a part is Missing
bool attachListed(synthtypes::List& list, int stored);
// Files of the last scan that were refused (bad header, wrong PSYN_API_VERSION, too large, factory engine)
int refusedCount();
// The first refusal of the last scan not shown yet: two popup lines, false when there is none. Marks it shown
bool refusalText(char* line1, int cap1, char* line2, int cap2);
// refusalText into two buffers of the host that stay valid until the next call (the popup keeps the pointers while it shows)
bool refusalPopup(const char*& line1, const char*& line2);
// Bytes of the arena in use (engine images, their bss and the plugins' own allocations)
uint32_t arenaUsed();
}   // namespace psynimx
}   // namespace polysynth

#endif
