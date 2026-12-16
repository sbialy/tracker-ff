// Polyend CE .psyn synth plugins on Tracker+ and Mini, see PsynSynthVoice.h. Our own adapter: the record table, the arena use, the host
// callbacks against our Patch and the voice. The loader core (arena allocator, MOVW/MOVT patch, cache sync, FNV-1a) is upstream's text,
// core/synth/psyn/psyn_loader_core.h. The load sequence of attachRecord follows upstream ensurePluginLoaded (PsynLoader.cpp:1185-1379):
// header skip, image read, zero bss, relocations (tag 00 ABS32, 01 MOVW, 10 MOVT with a symbol word), cache sync, entry, .init_array.
#include "PsynSynthVoice.h"
#include "PsynIds.h"

#if defined(FF_PSYN_HOST)

#include "PolySynth/sdk/InstrumentTypeRegistry.h"
#include "PolySynth/sdk/InstrumentVoice.h"
#include "../psyn/psyn_plugin.h"
#include "../psyn/psyn_loader_core.h"
#include "../synth_types.h"
#if !defined(PLUS_SYNTH_HARNESS)
#include "cr_section_macros.h"   // __NOINIT: arena and records in SDRAM
#define PSYN_RAM3 __attribute__((section(".bss.$RAM3")))
#else
#define __NOINIT(x)
#define PSYN_RAM3
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

void enableAudioInterrupt();    // core/source/interruptsControl.h (nests)
void disableAudioInterrupt();

#if defined(PSYN_UNIT_HOST)
// psyn_life_test.cpp (host only, never an image): the plugin api of a loaded image, in place of a jump into ARM code
const PsynPluginApi* psynUnitEntry(const uint8_t* image, uint32_t loaded, const PsynHostApi* host);
#endif

namespace polysynth
{
namespace psynimx
{
namespace
{
static_assert(sizeof(PsynHeader) == 128, "upstream header");
constexpr uint32_t kApiNewest = PSYN_API_VERSION;
constexpr int kFiles = 32;          // .psyn files a scan looks at
constexpr int kNameBytes = kFileNameBytes;   // file name with .psyn, NUL included
static_assert(kStoredFirst == ids::kFirst && kEngines == ids::kCount && sizeof(PsynHeader::code_name) == size_t(ids::kCode), "PsynIds.h");

enum class Refusal : uint8_t
{
    kNone,
    kHeader,    // short file, no PSYN magic or an empty image
    kVersion,   // PSYN_API_VERSION not N or N-1
    kSize,      // image + bss larger than the arena
    kFactory,   // a Polyend factory engine: its ids are our built-ins
    kIds,       // no free stored number
    kDuplicate, // the code name of a file listed before it
    kIdsSave,   // its new stored number could not be written to ids::kMapFile
};

// One .psyn of the card. Plain data in SDRAM (no constructor runs for it, scan clears what it uses)
struct Record
{
    char file[kNameBytes];
    PsynHeader hdr;
    int16_t stored;            // -1: not listed
    uint8_t refusal;           // Refusal
    uint8_t shown;             // refusal popup shown since it was found
    uint8_t registered;        // its type is in the lib's registry
    uint8_t metaPrimed;        // create_metadata ran once for this header: load runs it again after an eviction
    uint8_t gen;               // bumped whenever the record goes to another engine: a type or voice of the earlier one plays nothing
    uint8_t* image;            // loaded image in the arena, nullptr: not loaded
    uint32_t imageSize;
    const PsynPluginApi* api;
    uint32_t lastUsed;
    int32_t activeVoices;
};
static_assert(std::is_trivially_default_constructible_v<Record>, "SDRAM: no static constructor");

struct State
{
    Record rec[kFiles];
    int count;
    int refused;
    uint32_t tick;
    char names[kFiles * kNameBytes];
    ids::Map ids;                    // stored number to code name, as on the card (PsynIds.h)
    char idsText[ids::kTextMax];
    // scan's work lists (main thread, off the stack): the files check() takes in file name order, their code names, hashes and numbers
    int8_t fileRec[kFiles];          // the record of each listed name, -1: none
    Record* cand[kFiles];
    char code[kFiles][ids::kCode];
    const char* codes[kFiles];
    uint32_t hash[kFiles];
    int16_t num[kFiles];
    volatile uint8_t audio;          // a voice call runs (AudioScope), see arenaContext
    char popup[2][48];               // refusalPopup's two lines: the popup keeps the pointers while it shows (SDRAM, the Mini's DTC is full)
    float right[kAudioBufferSize];   // R of the voice being rendered (audio interrupt only), folded into L
};
__NOINIT(EXTERNAL_RAM) State s;
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(32))) uint8_t s_arenaMem[kArenaBytes];
// SRAM_OC, CPU only (40 B): nothing new in the DTC, which has little room on the Mini (imx_sram_cliff.py prints the free figure)
PSYN_RAM3 bool s_up;                       // s and the arena are set up (SDRAM is not cleared at boot)
PSYN_RAM3 psynup::ArenaAllocator s_arena;  // head pointer and counters only
PSYN_RAM3 InstrumentTypeRegistry* g_registry;
PSYN_RAM3 Io s_io;
const char* synthsDir()
{
    return s_io.dir ? s_io.dir : kDir;
}
PSYN_RAM3 Record* s_current;               // the plugin whose code runs now: owner of its slot_alloc blocks

struct Scope   // upstream ScopedPluginContext
{
    Record* prev;
    explicit Scope(Record* r) : prev(s_current) { s_current = r; }
    ~Scope() { s_current = prev; }
};

int indexOf(const Record* r) { return int(r - s.rec); }

// Around every voice call but create and destroy: those run in the audio interrupt (engine.update, sequencer.tick, midiUpdate). Saved and
// restored, so a main thread call it preempts keeps its own state
struct AudioScope
{
    uint8_t prev;
    AudioScope() : prev(s.audio) { s.audio = 1; }
    ~AudioScope() { s.audio = prev; }
};
// The arena (free list, evictOne, unload) is not reentrant and a .psyn allocates through slot_alloc in any call (the CE SDK routes its
// malloc and new there). The main thread uses it with the audio interrupt masked (Masked), a voice call in the audio interrupt then
// allocates and frees without eviction (an eviction would unload an engine whose code the main thread may be running), any other
// interrupt gets nullptr
enum class ArenaCtx : uint8_t
{
    kMain,
    kAudio,
    kOther,
};
ArenaCtx arenaContext()
{
#if (defined(__arm__) || defined(__thumb__)) && !defined(PLUS_SYNTH_HARNESS)   // Unicorn's Thumb model of the harness has no IPSR
    uint32_t ipsr;
    __asm volatile("mrs %0, ipsr" : "=r"(ipsr));
    if (!(ipsr & 0x1FFu)) return ArenaCtx::kMain;   // thread mode: the main loop, a voice call from the UI included
    return s.audio ? ArenaCtx::kAudio : ArenaCtx::kOther;
#else
    return s.audio ? ArenaCtx::kAudio : ArenaCtx::kMain;
#endif
}
struct Masked   // nests (interruptsControl counts)
{
    Masked() { disableAudioInterrupt(); }
    ~Masked() { enableAudioInterrupt(); }
};

void setUp()
{
    if (s_up) return;
    std::memset(&s, 0, sizeof(s));
    for (Record& r : s.rec) r.stored = -1;
    Masked masked;
    s_arena.init(s_arenaMem, sizeof(s_arenaMem));
    s_up = true;
}

void unload(Record& r)   // upstream unloadPluginImage (main thread)
{
    Masked masked;
    if (r.image) s_arena.free(r.image);
    r.image = nullptr;
    r.imageSize = 0;
    r.api = nullptr;   // metaPrimed stays: the next load fills the plugin's create_metadata tables again (a new header clears it, scan)
    s_arena.freeAllOwnedBy(indexOf(&r));
}

bool evictOne(const Record* exclude)   // upstream evictOneIdlePlugin: the least recently used loaded engine with no live voice
{
    Record* victim = nullptr;
    for (int i = 0; i < s.count; i++)
    {
        Record& r = s.rec[i];
        if (!r.image || r.activeVoices > 0 || &r == exclude) continue;
        if (!victim || r.lastUsed < victim->lastUsed) victim = &r;
    }
    if (!victim) return false;
    unload(*victim);
    return true;
}

void* allocEvict(size_t size, size_t align, const Record* exclude, int32_t owner)   // main thread
{
    Masked masked;
    void* p = s_arena.alloc(size, align, owner);
    while (!p && evictOne(exclude)) p = s_arena.alloc(size, align, owner);
    return p;
}

// ---- PsynHostApi ----
void* hostSlotAlloc(size_t size, size_t align)
{
    const int32_t owner = s_current ? indexOf(s_current) : -1;
    switch (arenaContext())
    {
        case ArenaCtx::kMain: return allocEvict(size, align, s_current, owner);
        case ArenaCtx::kAudio: return s_arena.alloc(size, align, owner);   // the main thread's arena calls are masked: no eviction here
        default: return nullptr;   // the CE API's answer for a full arena
    }
}
void hostSlotFree(void* p)
{
    switch (arenaContext())
    {
        case ArenaCtx::kMain:
        {
            Masked masked;
            s_arena.free(p);
            break;
        }
        case ArenaCtx::kAudio: s_arena.free(p); break;
        default: break;   // the block stays the engine's until it unloads (freeAllOwnedBy)
    }
}

bool hostGet(const void* hp, int id, float* out)
{
    if (!hp || !out || id < 0) return false;
    const auto v = static_cast<const Patch*>(hp)->getParamValue(id);
    if (!v.has_value()) return false;
    *out = *v;
    return true;
}
bool hostGetFinal(const void* hp, int id, float* out)
{
    if (!hp || !out || id < 0) return false;
    const auto v = static_cast<const Patch*>(hp)->getParamFinalValue(id);
    if (!v.has_value()) return false;
    *out = *v;
    return true;
}
void hostSet(void* hp, int id, bool has, float v, int source)
{
    if (!hp || id < 0) return;
    static_cast<Patch*>(hp)->setParamValue(id, has ? Patch::optional_paramvalue_t(v) : Patch::optional_paramvalue_t(),
                                           static_cast<Patch::ParamChangeSource>(std::clamp(source, 0, 3)));
}
// Sample slots are not carried in 2.1 (the slot list is not given to the lib, see makeMetadata): an engine plays its fallback
bool hostGetSample(const void*, int, PsynSampleData*) { return false; }

struct MetaCtx
{
    Patch::Metadata* m;
    int idx;
    uint8_t gen;
    std::array<Patch::Metadata::Macro, kMacroCount> macros;
    bool hasMacros;
};
MetaCtx* ctxOf(void* b) { return static_cast<MetaCtx*>(b); }

void metaInfo(void* b, int ch, bool macrosCc, bool aux, int maxVoices)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m) return;
    // The stock part mixer takes a stereo patch only with aux sends (it asserts hasSends == isStereo, synth_PolySynth.cpp) and takes no aux
    // sends of a synth part: every .psyn part is mono, the voice folds the engine's L and R (renderVoiceAudio), as PlugVoice does
    (void)ch;
    (void)aux;
    c->m->outputChannels = Patch::Metadata::OutputChannels::kMono;
    c->m->macrosAffectParamCC = macrosCc;
    c->m->rendersAuxSends = false;
    if (maxVoices > 0) c->m->maxVoices = std::min(maxVoices, 8);
}
void metaParamCount(void* b, int n)
{
    MetaCtx* c = ctxOf(b);
    if (c && c->m && n >= 0 && n <= 255) c->m->params.resize(size_t(n));
}
std::string formatParam(int idx, uint8_t gen, int id, const Patch& patch, float value);
void metaParam(void* b, int id, const PsynParamDesc* d)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m || !d || id < 0 || id > 255) return;
    if (id >= int(c->m->params.size())) c->m->params.resize(size_t(id + 1));
    auto& p = c->m->params[size_t(id)];
    p.displayName = d->display_name ? d->display_name : "";
    p.defaultValue = d->has_default ? Patch::optional_paramvalue_t(d->default_value) : Patch::optional_paramvalue_t();
    p.minValue = Patch::paramvalue_short_t(d->min_value);
    p.maxValue = Patch::paramvalue_short_t(d->max_value);
    p.editCurve = d->curve <= 3 ? static_cast<Patch::Metadata::Param::Curve>(d->curve) : Patch::Metadata::Param::Curve::kLinear;
    p.macroOperation = d->macro_op <= 1 ? static_cast<Patch::Metadata::Param::MacroOperation>(d->macro_op)
                                        : Patch::Metadata::Param::MacroOperation::kAdd;
    p.isEnum = d->is_enum != 0;
    p.midiCC = d->midi_cc != 0xFFu ? tiny::optional<uint8_t, 0xff>(d->midi_cc) : tiny::optional<uint8_t, 0xff>();
    p.invalidatesOtherMetadata = d->invalidates_metadata != 0;
    const int idx = c->idx;
    const uint8_t gen = c->gen;
    p.valueFormatter = [idx, gen, id](const Patch& patch, Patch::paramvalue_t v) { return formatParam(idx, gen, id, patch, v); };
}
void metaSampleSlot(void*, const PsynSampleSlotDesc*) {}   // not carried in 2.1

// Our editor knows params and empty cells only: a sample slot cell becomes an empty one
void addElements(std::vector<Patch::Metadata::EditorLayout::EditorElement>& out, const PsynLayoutElement* e, int n, size_t params)
{
    using El = Patch::Metadata::EditorLayout::EditorElement;
    if (!e || n <= 0) return;
    out.reserve(size_t(n));
    for (int i = 0; i < n; i++)
    {
        const bool param = e[i].type == 1 && e[i].id >= 0 && size_t(e[i].id) < params;
        out.push_back(El{ param ? El::Type::kParam : El::Type::kEmpty, param ? int(e[i].id) : -1 });
    }
}
void metaFlat(void* b, const char* name, const char* shortName, const PsynLayoutElement* e, int n)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m) return;
    Patch::Metadata::EditorLayout::EditorSection sec;
    sec.name = name ? name : "";
    sec.shortName = shortName ? shortName : sec.name;
    addElements(sec.elements, e, n, c->m->params.size());
    c->m->layoutFlat.sections.push_back(std::move(sec));
}
// upstream's 3x3 layout is our lib's 2x3 layout23 (the same sections and subsections, the editor pages them)
int meta33(void* b, const char* name, const char* shortName, const PsynLayoutElement* e, int n)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m) return -1;
    Patch::Metadata::EditorLayout::EditorSection sec;
    sec.name = name ? name : "";
    sec.shortName = shortName ? shortName : sec.name;
    addElements(sec.elements, e, n, c->m->params.size());
    c->m->layout23.sections.push_back(std::move(sec));
    return int(c->m->layout23.sections.size()) - 1;
}
void meta33Sub(void* b, int si, const char* name, const PsynLayoutElement* e, int n)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m || si < 0 || si >= int(c->m->layout23.sections.size())) return;
    Patch::Metadata::EditorLayout::EditorSubsection sub;
    sub.name = name ? name : "";
    addElements(sub.elements, e, n, c->m->params.size());
    c->m->layout23.sections[size_t(si)].subsections.push_back(std::move(sub));
}
void metaMacro(void* b, int mi, const PsynMacroDesc* d)
{
    MetaCtx* c = ctxOf(b);
    if (!c || !c->m || !d || mi < 0 || mi >= int(kMacroCount)) return;
    c->hasMacros = true;
    auto& m = c->macros[size_t(mi)];
    m.displayName = d->display_name ? d->display_name : "";
    m.bipolar = d->bipolar != 0;
    m.modifiers.clear();
    for (int i = 0; i < std::min<int>(d->modifier_count, 8); i++)
        if (d->modifiers[i].param_id >= 0) m.modifiers.push_back({ int(d->modifiers[i].param_id), d->modifiers[i].amount });
}
int32_t hostRead(const char* path, void* buf, uint32_t max)
{
    return path && buf && max && s_io.read ? s_io.read(path, 0, buf, max) : -1;
}
int32_t hostWrite(const char* path, const void* buf, uint32_t len)
{
    return path && (buf || !len) && s_io.write ? s_io.write(path, buf, len) : -1;
}
// WAV loading into the arena is not carried in 2.1: the engine is told no file loaded (its fallback plays)
bool hostLoadWav(const char*, int16_t** pcm, uint32_t* n, uint8_t*, uint32_t*)
{
    if (pcm) *pcm = nullptr;
    if (n) *n = 0;
    return false;
}
void hostFreeWav(int16_t* p)
{
    if (p) hostSlotFree(p);
}

const PsynHostApi kHost = {
    PSYN_API_VERSION, 44100.0f, uint32_t(kAudioBufferSize),
    hostSlotAlloc, hostSlotFree,
    hostGet, hostGetFinal, hostSet, hostGetSample,
    metaInfo, metaParamCount, metaParam, metaSampleSlot, metaFlat, meta33, meta33Sub, metaMacro,
    hostRead, hostWrite, hostLoadWav, hostFreeWav,
};

bool versionOk(uint32_t v) { return v == kApiNewest || (kApiNewest > 1 && v + 1 == kApiNewest); }

bool factory(const char* code)
{
    static const char* const kFactory[] = { "ACD", "DIRT", "FAT", "PERC", "VAP", "WTFM" };
    for (const char* f : kFactory)
        if (!std::strcmp(code, f)) return true;
    return false;
}

Refusal check(const PsynHeader& h, int32_t got)
{
    if (got != int32_t(sizeof(PsynHeader)) || h.magic != PSYN_MAGIC || h.code_size == 0) return Refusal::kHeader;
    if (!versionOk(h.api_version)) return Refusal::kVersion;
    const uint64_t total = uint64_t(h.code_size) + h.rodata_size + h.data_size + h.bss_size;
    if (total + 64 > kArenaBytes) return Refusal::kSize;
    if (h.entry_offset >= h.code_size + h.rodata_size + h.data_size) return Refusal::kHeader;
    if (!ids::validCode(h.code_name)) return Refusal::kHeader;
    if (factory(h.code_name)) return Refusal::kFactory;
    return Refusal::kNone;
}

// The 128 B header of a .psyn of kDir, its text fields cut to their size: the bytes read
int32_t readHeader(const char* file, PsynHeader& h)
{
    char path[96];
    snprintf(path, sizeof path, "%s/%s", synthsDir(), file);
    const int32_t got = s_io.read ? s_io.read(path, 0, &h, sizeof h) : -1;
    h.code_name[sizeof(h.code_name) - 1] = '\0';
    h.display_name[sizeof(h.display_name) - 1] = '\0';
    h.patch_folder[sizeof(h.patch_folder) - 1] = '\0';
    return got;
}

// Loads the image (upstream ensurePluginLoaded). Main thread, never while a voice of this engine lives
const PsynPluginApi* load(Record& r)
{
    r.lastUsed = ++s.tick;
    if (r.api) return r.api;
    if (r.refusal != uint8_t(Refusal::kNone) || !s_io.read) return nullptr;
    const PsynHeader& h = r.hdr;
    // The file may have changed since the scan took its header (a copy over it while a voice played, USB drive mode): its code would be
    // read with the old sizes and relocations. It loads again once a scan takes the new header
    PsynHeader now{};
    if (readHeader(r.file, now) != int32_t(sizeof now) || std::memcmp(&now, &h, sizeof now) != 0) return nullptr;
    const uint32_t loaded = h.code_size + h.rodata_size + h.data_size;
    const uint32_t total = loaded + h.bss_size;
    auto* base = static_cast<uint8_t*>(allocEvict(total, 32, &r, indexOf(&r)));
    if (!base) return nullptr;
    char path[96];
    snprintf(path, sizeof path, "%s/%s", synthsDir(), r.file);
    if (s_io.read(path, sizeof(PsynHeader), base, loaded) != int32_t(loaded))
    {
        Masked masked;
        s_arena.free(base);
        return nullptr;
    }
    if (h.bss_size) std::memset(base + loaded, 0, h.bss_size);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(base);
    uint32_t off = sizeof(PsynHeader) + loaded;
    uint32_t left = h.reloc_count;
    uint32_t buf[64];
    uint32_t pos = 0, have = 0;
    auto next = [&](uint32_t& w) -> bool
    {
        if (pos >= have)
        {
            if (!left) return false;
            const uint32_t n = std::min<uint32_t>(left, 64u);
            if (s_io.read(path, off, buf, n * 4u) != int32_t(n * 4u)) return false;
            off += n * 4u;
            left -= n;
            pos = 0;
            have = n;
        }
        w = buf[pos++];
        return true;
    };
    bool ok = true;
    while (ok && (left > 0 || pos < have))
    {
        uint32_t w = 0;
        if (!next(w))
        {
            ok = false;
            break;
        }
        const uint32_t tag = w & 0xC0000000u, at = w & 0x3FFFFFFFu;
        if (tag == 0)
        {
            if (at + 4u <= loaded)
            {
                uint32_t v;
                std::memcpy(&v, base + at, 4);
                v += uint32_t(addr);
                std::memcpy(base + at, &v, 4);
            }
        }
        else if (tag == 0x40000000u || tag == 0x80000000u)
        {
            uint32_t sym = 0;
            if (!next(sym))
            {
                ok = false;
                break;
            }
            if (at + 4u <= loaded)
            {
                const uint32_t target = sym + uint32_t(addr);
                psynup::patchThumbMovwMovt(base + at, uint16_t(tag == 0x40000000u ? target & 0xFFFFu : target >> 16));
            }
        }
        else
        {
            ok = false;   // tag 11 is not defined in API 1: a corrupt table, the image never runs
        }
    }
    if (!ok)
    {
        Masked masked;
        s_arena.free(base);
        return nullptr;
    }
    psynup::syncInstructionCache(base, total);
    Scope scope(&r);
#if defined(PSYN_UNIT_HOST)
    const PsynPluginApi* api = psynUnitEntry(base, loaded, &kHost);   // psyn_life_test: a host function stands in for the image's code
#else
    const auto entry = reinterpret_cast<PsynEntryFn>((addr + h.entry_offset) | 1u);
    const PsynPluginApi* api = entry(&kHost);
#endif
    if (!api)
    {
        Masked masked;
        s_arena.free(base);
        s_arena.freeAllOwnedBy(indexOf(&r));
        return nullptr;
    }
    if (h.init_array_count && uint64_t(h.init_array_offset) + uint64_t(h.init_array_count) * 4u <= loaded)
    {
        const auto* table = reinterpret_cast<const uint32_t*>(base + h.init_array_offset);
        for (uint32_t i = 0; i < h.init_array_count; i++)
            if (table[i]) reinterpret_cast<void (*)()>(table[i] | 1u)();
    }
    r.image = base;
    r.imageSize = total;
    r.api = api;
    // plugin-local tables filled inside create_metadata (upstream re-primes them after a reload)
    if (r.metaPrimed && api->create_metadata)
    {
        Patch::Metadata dummy{};
        MetaCtx c{ &dummy, indexOf(&r), r.gen, {}, false };
        api->create_metadata(nullptr, &c);
    }
    return api;
}

Record* recOf(int idx) { return idx >= 0 && idx < s.count ? &s.rec[idx] : nullptr; }
// the record of a registered type or a format callback, nullptr once it went to another engine (gen)
Record* recOf(int idx, uint8_t gen)
{
    Record* r = recOf(idx);
    return r && r->gen == gen ? r : nullptr;
}

std::string formatParam(int idx, uint8_t gen, int id, const Patch& patch, float value)
{
    Record* r = recOf(idx, gen);
    const PsynPluginApi* api = r ? load(*r) : nullptr;
    if (!api || !api->format_param) return {};
    Scope scope(r);
    char buf[32] = {};
    const int n = api->format_param(&patch, id, value, buf, int(sizeof buf));
    return n > 0 ? std::string(buf, size_t(std::min<int>(n, int(sizeof buf) - 1))) : std::string();
}

void makeMetadata(int idx, Patch& patch, Patch::Metadata& m)
{
    Record* r = recOf(idx);
    const PsynPluginApi* api = r ? load(*r) : nullptr;
    m.instrumentTypeId = r ? kTypeBase + r->stored : -1;
    m.outputChannels = Patch::Metadata::OutputChannels::kMono;
    if (!api || !api->create_metadata) return;
    Scope scope(r);
    auto c = std::make_unique<MetaCtx>();
    c->m = &m;
    c->idx = idx;
    c->gen = r->gen;
    api->create_metadata(&patch, c.get());
    r->metaPrimed = 1;
    if (m.maxVoices > 8) m.maxVoices = r->hdr.max_voices ? std::min<int>(r->hdr.max_voices, 8) : 8;
    m.sampleSlots.clear();
    if (c->hasMacros)
    {
        auto macros = std::make_shared<std::array<Patch::Metadata::Macro, kMacroCount>>(c->macros);
        m.initDefaultMacros = [macros](std::vector<Patch::Metadata::Macro>& out)
        {
            for (size_t i = 0; i < out.size() && i < macros->size(); i++)
                if (!(*macros)[i].displayName.empty() || !(*macros)[i].modifiers.empty()) out[i] = (*macros)[i];
        };
    }
}

// One plugin voice behind one lib voice (upstream PsynVoiceWrapper)
// PsynMidiEvent.type is the lib's MidiEvent::Type cast as is (upstream PsynLoader.cpp does the same): the two enums must keep one order
static_assert(uint8_t(MidiEvent::Type::kNoteOn) == PSYN_MIDI_NOTE_ON && uint8_t(MidiEvent::Type::kControlChange) == PSYN_MIDI_CONTROL_CHANGE &&
              uint8_t(MidiEvent::Type::kPitchBendChange) == PSYN_MIDI_PITCH_BEND &&
              uint8_t(MidiEvent::Type::kChannelAftertouch) == PSYN_MIDI_CHANNEL_AFTERTOUCH);

class PsynVoice final : public InstrumentVoice
{
  public:
    PsynVoice(int idx, int voiceIdx) : idx(idx)
    {
        Record* r = recOf(idx);
        const PsynPluginApi* api = r ? load(*r) : nullptr;
        if (!api || !api->create_voice) return;
        Scope scope(r);
        r->activeVoices++;
        pv = api->create_voice(voiceIdx);
        if (!pv) r->activeVoices--;
    }
    ~PsynVoice() override
    {
        Record* r = recOf(idx);
        if (!pv || !r) return;
        if (r->api && r->api->destroy_voice)
        {
            Scope scope(r);
            r->api->destroy_voice(pv);
        }
        if (r->activeVoices > 0) r->activeVoices--;
    }
    void onMidiEvent(const InstrumentVoiceContext& ctx, const MidiEvent& e) override
    {
        const PsynPluginApi* a = live();
        if (!a || !a->voice_on_midi_event) return;
        AudioScope audio;
        Scope scope(recOf(idx));
        sync(a);
        const PsynVoiceContext pc = context(ctx);
        PsynMidiEvent pe{};
        pe.type = uint8_t(e.type);
        pe.channel = e.channel;
        switch (e.type)
        {
            case MidiEvent::Type::kPitchBendChange: pe.pitch_bend = e.data.pitchBendChange.value; break;
            case MidiEvent::Type::kControlChange:
                pe.data1 = e.data.controlChange.id;
                pe.data2 = e.data.controlChange.value;
                break;
            case MidiEvent::Type::kProgramChange: pe.data1 = e.data.programChange.value; break;
            default:
                pe.data1 = e.data.note.note;
                pe.data2 = e.data.note.velocity;
                break;
        }
        a->voice_on_midi_event(pv, &pc, &pe);
    }
    void onParamChange(int id, Patch::optional_paramvalue_t v) override
    {
        const PsynPluginApi* a = live();
        if (!a || !a->voice_on_param_change) return;
        AudioScope audio;
        Scope scope(recOf(idx));
        sync(a);
        a->voice_on_param_change(pv, id, v.has_value(), v.value_or(0.0f));
    }
    void renderVoiceAudio(const InstrumentVoiceContext& ctx, std::optional<AudioBufferStereoRef>, AudioBufferStereoRef out,
                          std::span<AudioBufferRef>) override
    {
        // The aux span is a dynamic span of the GCC 10.3 lib (lib_span_abi.h: its fields arrive swapped) and our stock part mixer takes no
        // aux sends of a synth part, so a .psyn gets none (count 0), as every voice of ours (PlugSynthVoice.cpp never reads it)
        const PsynPluginApi* a = live();
        if (!a || !a->voice_render_audio)
        {
            std::fill(out[0].begin(), out[0].end(), 0.0f);
            std::fill(out[1].begin(), out[1].end(), 0.0f);
            return;
        }
        AudioScope audio;
        Scope scope(recOf(idx));
        sync(a);
        const PsynVoiceContext pc = context(ctx);
        float* l = out[0].data();
        std::fill(l, l + kAudioBufferSize, 0.0f);
        std::fill(s.right, s.right + kAudioBufferSize, 0.0f);
        a->voice_render_audio(pv, &pc, l, s.right, nullptr, 0);
        for (int i = 0; i < kAudioBufferSize; i++) l[i] = 0.5f * (l[i] + s.right[i]);   // the fold of PlugVoice and the MK66 shim
    }
    void renderPostProcessAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef out) override
    {
        const PsynPluginApi* a = live();
        if (!a || !a->voice_render_post_process) return;
        AudioScope audio;
        Scope scope(recOf(idx));
        sync(a);
        const PsynVoiceContext pc = context(ctx);
        float* l = out[0].data();   // the post FX runs on the folded mix in both channels and is folded again (PlugVoice slot_post)
        std::memcpy(s.right, l, sizeof(float) * kAudioBufferSize);
        a->voice_render_post_process(pv, &pc, l, s.right);
        for (int i = 0; i < kAudioBufferSize; i++) l[i] = 0.5f * (l[i] + s.right[i]);
    }
    bool isActive() override
    {
        const PsynPluginApi* a = live();
        AudioScope audio;
        return a && (!a->voice_is_active || a->voice_is_active(pv));
    }
    bool handlesNote(note_t n) override
    {
        const PsynPluginApi* a = live();
        AudioScope audio;
        return a && a->voice_handles_note && a->voice_handles_note(pv, uint8_t(n));
    }
    bool handlesAnyNote() override
    {
        const PsynPluginApi* a = live();
        AudioScope audio;
        return a && a->voice_handles_any_note && a->voice_handles_any_note(pv);
    }
    tiny_optional<note_t> getLastNote() override
    {
        const PsynPluginApi* a = live();
        if (!a || !a->voice_get_last_note) return {};
        AudioScope audio;
        const int n = a->voice_get_last_note(pv);
        return n >= 0 && n <= 127 ? tiny_optional<note_t>(note_t(n)) : tiny_optional<note_t>();
    }
    tiny_optional<float> getCurrentNoteVelocity() override
    {
        const PsynPluginApi* a = live();
        float v = 0.0f;
        AudioScope audio;
        return a && a->voice_get_current_velocity && a->voice_get_current_velocity(pv, &v) ? tiny_optional<float>(v)
                                                                                           : tiny_optional<float>();
    }
    void clearPreviousNotes() override
    {
        const PsynPluginApi* a = live();
        AudioScope audio;
        if (a && a->voice_clear_previous_notes) a->voice_clear_previous_notes(pv);
    }

  private:
    // the plugin voice exists and its engine is loaded (an engine with a live voice is never evicted)
    const PsynPluginApi* live() const
    {
        const Record* r = idx >= 0 && idx < s.count ? &s.rec[idx] : nullptr;
        return pv && r ? r->api : nullptr;
    }
    // our lib's setPatch is not virtual: the plugin learns the patch at its next call
    void sync(const PsynPluginApi* a)
    {
        Patch* p = getPatch();
        if (p == patch) return;
        patch = p;
        if (a->voice_set_patch) a->voice_set_patch(pv, p);
    }
    static PsynVoiceContext context(const InstrumentVoiceContext& ctx)
    {
        PsynVoiceContext c{};
        c.tempo = ctx.tempo;
        c.pitchbend_range_semitones = 2.0f;   // the lib's own bend range (PlugSynthVoice.cpp kLibBendSemis)
        return c;
    }

    int idx;
    void* pv = nullptr;
    Patch* patch = nullptr;
};

class SilentPsynVoice final : public InstrumentVoice
{
  public:
    void onMidiEvent(const InstrumentVoiceContext&, const MidiEvent&) override {}
    void onParamChange(int, Patch::optional_paramvalue_t) override {}
    void renderVoiceAudio(const InstrumentVoiceContext&, std::optional<AudioBufferStereoRef>, AudioBufferStereoRef out,
                          std::span<AudioBufferRef>) override
    {
        std::fill(out[0].begin(), out[0].end(), 0.0f);
        std::fill(out[1].begin(), out[1].end(), 0.0f);
    }
    bool isActive() override { return false; }
    bool handlesNote(note_t) override { return false; }
    bool handlesAnyNote() override { return false; }
    tiny_optional<note_t> getLastNote() override { return {}; }
    tiny_optional<float> getCurrentNoteVelocity() override { return {}; }
};

void registerRecord(Record& r)
{
    if (!g_registry || r.registered || r.stored < 0) return;   // a refused file has no stored number, so no type
    const int idx = indexOf(&r);
    const uint8_t gen = r.gen;
    const int typeId = kTypeBase + r.stored;
    auto type = std::make_unique<InstrumentType>();
    type->name = r.hdr.display_name;
    type->createMetadata = [idx, gen, typeId](Patch& p, Patch::Metadata& m)
    {
        if (recOf(idx, gen)) return makeMetadata(idx, p, m);
        m.instrumentTypeId = typeId;   // the record went to another engine: no parameters, as a refused file
        m.outputChannels = Patch::Metadata::OutputChannels::kMono;
    };
    type->createVoice = [idx, gen](int voiceIdx) -> std::unique_ptr<InstrumentVoice>
    {
        Record* rr = recOf(idx, gen);
        if (rr && load(*rr)) return std::make_unique<PsynVoice>(idx, voiceIdx);
        return std::make_unique<SilentPsynVoice>();
    };
    g_registry->addInstrumentType(kTypeBase + r.stored, std::move(type));
    r.registered = 1;
}

Record* recForStored(int stored)
{
    for (int i = 0; i < s.count; i++)
        if (s.rec[i].stored == stored) return &s.rec[i];
    return nullptr;
}

// A record of a gone file no voice plays goes to another file: cleared, its old type and formatters play nothing (gen)
void retire(Record& r)
{
    unload(r);
    const uint8_t gen = uint8_t(r.gen + 1);
    std::memset(&r, 0, sizeof r);
    r.gen = gen;
    r.stored = -1;
}

void refuse(Record& r, Refusal why)
{
    if (r.refusal != uint8_t(why)) r.shown = 0;
    r.refusal = uint8_t(why);
    r.stored = -1;   // recForStored never finds a refused file, the number stays with its code name for another file of it
    s.refused++;
}
}   // namespace

bool isStored(int stored) { return stored >= kStoredFirst && stored <= kStoredLast; }

void setRegistry(InstrumentTypeRegistry* registry)
{
    g_registry = registry;
    if (!s_up) return;
    for (int i = 0; i < s.count; i++)
    {
        s.rec[i].registered = 0;
        if (s.rec[i].api) registerRecord(s.rec[i]);
    }
}

int scan(const Io& io, synthtypes::List& list)
{
    setUp();
    s_io = io;
    if (!io.list || !io.read) return 0;
    const int n = std::min(io.list(synthsDir(), s.names, kFiles), kFiles);
    // A record whose file is still there keeps its slot (an engine with live voices must keep its index), the others go when unused
    bool seen[kFiles] = {};
    s.refused = 0;
    int added = 0;
    int nc = 0;
    // 1: a file listed before keeps its record (matched by file name)
    for (int f = 0; f < n; f++)
    {
        const char* name = s.names + f * kNameBytes;
        s.fileRec[f] = -1;
        if (!isPsynFile(name)) continue;
        for (int i = 0; i < s.count; i++)
            if (!seen[i] && !std::strcmp(s.rec[i].file, name))
            {
                s.fileRec[f] = int8_t(i);
                seen[i] = true;
                break;
            }
    }
    // 2: a new file name. A record of a gone file with the same code name first (a rename or a copy under another name: the same engine,
    // its stored number and registered type stay bound to this index), then (2b) a new record, else (the table is full) the record of a
    // gone file no voice plays (it goes to another engine: gen). A full table skips this file only, the files after it are still listed
    for (int pass = 0; pass < 2; pass++)
        for (int f = 0; f < n; f++)
        {
            const char* name = s.names + f * kNameBytes;
            if (s.fileRec[f] >= 0 || !isPsynFile(name)) continue;
            Record* r = nullptr;
            if (pass == 0)
            {
                PsynHeader h{};
                readHeader(name, h);
                for (int i = 0; i < s.count && !r && h.code_name[0]; i++)
                    if (!seen[i] && s.rec[i].file[0] && !std::strcmp(s.rec[i].hdr.code_name, h.code_name)) r = &s.rec[i];
                if (!r) continue;
            }
            if (!r && s.count < kFiles)
            {
                r = &s.rec[s.count++];
                std::memset(r, 0, sizeof *r);
                r->stored = -1;
            }
            for (int i = 0; i < s.count && !r; i++)   // the table is full: a gone file's record no voice plays
                if (!seen[i] && s.rec[i].activeVoices == 0)
                {
                    r = &s.rec[i];
                    retire(*r);
                }
            if (!r) continue;
            snprintf(r->file, sizeof r->file, "%s", name);
            s.fileRec[f] = int8_t(indexOf(r));
            seen[indexOf(r)] = true;
        }
    // 3: every listed file in file name order (the first file of a code name plays): header check and the candidates for a number
    for (int f = 0; f < n; f++)
    {
        if (s.fileRec[f] < 0) continue;
        Record* r = &s.rec[s.fileRec[f]];
        PsynHeader h{};
        int32_t got = readHeader(r->file, h);
        if (std::memcmp(&r->hdr, &h, sizeof h) != 0)
        {
            if (r->activeVoices > 0)
            {
                h = r->hdr;   // a voice plays the loaded image: the record stays that engine until a scan with no voice (load refuses the file)
                got = int32_t(sizeof h);
            }
            else
            {
                unload(*r);   // the file changed under the same name: read it again at the next load
                if (std::strcmp(r->hdr.code_name, h.code_name) != 0)
                {
                    r->gen++;   // another engine now: the type and the formatters of the old code name play nothing
                    r->registered = 0;
                }
                r->hdr = h;
                r->shown = 0;
                r->metaPrimed = 0;
            }
        }
        const Refusal why = check(h, got);
        if (why != Refusal::kNone)
        {
            refuse(*r, why);
            continue;
        }
        r->refusal = uint8_t(Refusal::kNone);
        s.cand[nc] = r;
        std::memcpy(s.code[nc], h.code_name, sizeof s.code[nc]);
        s.codes[nc] = s.code[nc];
        s.hash[nc] = psynup::fnv1aUpdate(psynup::kFnv1aOffsetBasis, reinterpret_cast<const uint8_t*>(h.code_name), std::strlen(h.code_name));
        nc++;
    }
    // The stored numbers (PsynIds.h): one per code name for good, kept on the card, so a project never opens another engine on its part
    char mapFile[64];
    snprintf(mapFile, sizeof mapFile, "%s/psyn_ids.txt", synthsDir());
    ids::number(io.read, io.write, s.ids, s.idsText, int(sizeof s.idsText), s.codes, s.hash, nc, s.num, mapFile);
    for (int c = 0; c < nc; c++)
    {
        Record* r = s.cand[c];
        const int stored = s.num[c];
        if (stored < 0)
        {
            refuse(*r, stored == ids::kDuplicate ? Refusal::kDuplicate : stored == ids::kUnsaved ? Refusal::kIdsSave : Refusal::kIds);
            continue;
        }
        const bool attachedNow = r->api != nullptr && r->registered && r->stored == stored;
        if (!list.add(stored, kTypeBase + stored, r->hdr.display_name[0] ? r->hdr.display_name : r->hdr.code_name, attachedNow))
        {
            refuse(*r, Refusal::kIds);
            continue;
        }
        if (r->stored != stored) r->registered = 0;
        r->stored = int16_t(stored);
        added++;
    }
    // 4: files gone from the card: no stored number (recForStored never finds them, no popup), unloaded once no voice plays them. The
    // record keeps its file name and code name for step 2 of a later scan
    for (int i = 0; i < s.count; i++)
    {
        Record& r = s.rec[i];
        if (seen[i]) continue;
        r.stored = -1;
        r.refusal = uint8_t(Refusal::kNone);
        if (r.activeVoices == 0 && r.image) unload(r);
    }
    return added;
}

bool attach(int stored)
{
    if (!s_up) return false;
    Record* r = recForStored(stored);
    if (!r || r->refusal != uint8_t(Refusal::kNone)) return false;
    if (!load(*r)) return false;
    registerRecord(*r);
    return r->registered != 0;
}

bool attachListed(synthtypes::List& list, int stored)
{
    if (list.uiForStored(stored) < 0) return false;
    const bool ok = attach(stored);
    list.setAttached(stored, ok);
    return ok;
}

bool attached(int stored)
{
    const Record* r = s_up ? recForStored(stored) : nullptr;
    return r && r->api && r->registered;
}

int refusedCount() { return s_up ? s.refused : 0; }

bool refusalText(char* l1, int c1, char* l2, int c2)
{
    if (!s_up) return false;
    for (int i = 0; i < s.count; i++)
    {
        Record& r = s.rec[i];
        if (r.refusal == uint8_t(Refusal::kNone) || r.shown) continue;
        r.shown = 1;
        snprintf(l1, size_t(c1), "%.40s not loaded", r.file);
        switch (Refusal(r.refusal))
        {
            case Refusal::kVersion:
                snprintf(l2, size_t(c2), "psyn API %u, this firmware takes %u", unsigned(r.hdr.api_version), unsigned(kApiNewest));
                break;
            case Refusal::kSize: snprintf(l2, size_t(c2), "engine larger than %u KB", unsigned(kArenaBytes / 1024)); break;
            case Refusal::kFactory: snprintf(l2, size_t(c2), "factory engine, built in already"); break;
            case Refusal::kIds: snprintf(l2, size_t(c2), "no free engine number"); break;
            case Refusal::kDuplicate: snprintf(l2, size_t(c2), "same code name as another .psyn"); break;
            case Refusal::kIdsSave: snprintf(l2, size_t(c2), "cannot write psyn_ids.txt"); break;
            default: snprintf(l2, size_t(c2), "not a valid .psyn file"); break;
        }
        return true;
    }
    return false;
}

bool refusalPopup(const char*& line1, const char*& line2)
{
    if (!refusalText(s.popup[0], int(sizeof s.popup[0]), s.popup[1], int(sizeof s.popup[1]))) return false;
    line1 = s.popup[0];
    line2 = s.popup[1];
    return true;
}

uint32_t arenaUsed() { return s_up ? uint32_t(s_arena.usedBytes()) : 0; }
}   // namespace psynimx
}   // namespace polysynth

#endif
