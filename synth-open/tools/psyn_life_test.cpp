// Record lifetime of the CE .psyn host (core/synth/engines/PsynSynthVoice.cpp, Tracker+ and Mini) on the host: the host's real scan,
// load, arena, registry types and voices, with fake plugins (psynUnitEntry hands back host functions instead of jumping into the image)
// and a card double. 2.1 delta review round 1:
//   finding 3: a renamed or re-copied .psyn kept the stale record of its old name first, attach and the registered type loaded a path that
//     is gone (silent until reboot), and a scan stopped at the 32nd record of a session, so the files after it opened Missing
//   finding 4: a file changed while a voice played kept the old header, and a reload after eviction read the new file with the old sizes
//   finding 14: unload cleared metaPrimed, so the re-prime of the plugin's create_metadata tables after a reload never ran
//   finding 15: Synth::attachCardEngine trusted the list's attached flag, an evicted engine that cannot load again was not Missing
//   finding 11: slot_alloc in a voice call (audio interrupt) could evict an engine and ran the arena while the main thread used it unmasked
// Each row runs in its own process (the host's state is static).
#include "PsynSynthVoice.h"
#include "PsynIds.h"
#include "PolySynth/sdk/InstrumentTypeRegistry.h"
#include "PolySynth/sdk/InstrumentVoice.h"
#include "../psyn/psyn_plugin.h"
#include "synth_types.h"

#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>

#define CHECK(c)                                                          \
    do                                                                    \
    {                                                                     \
        if (!(c))                                                         \
        {                                                                 \
            std::printf("  FAIL line %d: %s\n", __LINE__, #c);            \
            std::fflush(stdout);                                          \
            std::_Exit(1);                                                \
        }                                                                 \
    } while (0)

using namespace polysynth;
namespace px = polysynth::psynimx;

// ---- core/source/interruptsControl.h: counted, nests ----
int g_maskCalls = 0, g_maskDepth = 0;
void disableAudioInterrupt()
{
    g_maskCalls++;
    g_maskDepth++;
}
void enableAudioInterrupt()
{
    if (g_maskDepth > 0) g_maskDepth--;
}

// ---- the closed lib's registry: replace on a second add (open_cold.cpp, the upstream behaviour) ----
std::map<int, std::shared_ptr<InstrumentType>> g_types;
void InstrumentTypeRegistry::addInstrumentType(int typeId, std::unique_ptr<InstrumentType> t) { g_types[typeId] = std::move(t); }

namespace
{
// ---- card double: /System/Synths/<name> -> bytes ----
std::map<std::string, std::string> g_card;
std::string path(const char* name) { return std::string(px::kDir) + "/" + name; }
int cardList(const char* dir, char* names, int max)
{
    int n = 0;
    const std::string prefix = std::string(dir) + "/";
    for (auto& [p, body] : g_card)   // std::map: name order, as listDirContents sorts
    {
        if (p.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string name = p.substr(prefix.size());
        if (n >= max || !px::isPsynFile(name.c_str())) continue;
        snprintf(names + n * px::kFileNameBytes, px::kFileNameBytes, "%s", name.c_str());
        n++;
    }
    return n;
}
int32_t cardRead(const char* p, uint32_t off, void* buf, uint32_t cap)
{
    auto it = g_card.find(p);
    if (it == g_card.end() || off > it->second.size()) return -1;
    const size_t n = std::min<size_t>(cap, it->second.size() - off);
    std::memcpy(buf, it->second.data() + off, n);
    return int32_t(n);
}
int32_t cardWrite(const char* p, const void* buf, uint32_t len)
{
    g_card[p].assign(static_cast<const char*>(buf), len);
    return int32_t(len);
}
const px::Io kIo{ cardList, cardRead, cardWrite };
const px::Io kIoHidden{ cardList, cardRead, cardWrite, "/.system/Synths" };   // a card whose system root is /.system (Io::dir, CardLayout.h)

// ---- fake plugins: kind K, the image's first two words are 'FAKE' and K ----
constexpr uint32_t kFake = 0x454B4146u;
constexpr int kKinds = 4;
struct Kind
{
    int entries, metas, voices, renders;
    uint8_t* bssAtLoad;     // the image's bss in the arena (the plugin's create_metadata table lives there)
    uint32_t renderAlloc;   // render asks slot_alloc for this many bytes (0: nothing) and frees the block create_voice took
    void* renderGot;        // what slot_alloc answered in render
};
Kind g_kind[kKinds];
const PsynHostApi* g_host;
struct FakeVoice
{
    int kind;
    void* block;   // slot_alloc'd in create_voice (main thread)
};

template <int K> void fMeta(const void*, void*)
{
    g_kind[K].metas++;
    if (g_kind[K].bssAtLoad) std::memcpy(g_kind[K].bssAtLoad, "TBL!", 4);   // a table create_metadata fills (upstream re-primes it)
}
template <int K> void* fCreate(int)
{
    g_kind[K].voices++;
    return new FakeVoice{ K, g_host->slot_alloc(256, 32) };
}
void fDestroy(void* v)
{
    auto* fv = static_cast<FakeVoice*>(v);
    if (fv->block) g_host->slot_free(fv->block);
    delete fv;
}
void fRender(void* v, const PsynVoiceContext*, float*, float*, float* const*, int)
{
    auto* fv = static_cast<FakeVoice*>(v);
    Kind& k = g_kind[fv->kind];
    k.renders++;
    if (!k.renderAlloc) return;
    k.renderGot = g_host->slot_alloc(k.renderAlloc, 32);
    g_host->slot_free(fv->block);
    fv->block = nullptr;
}
bool fActive(void*) { return true; }
template <int K> PsynPluginApi makeApi()
{
    PsynPluginApi a{};
    a.create_metadata = fMeta<K>;
    a.create_voice = fCreate<K>;
    a.destroy_voice = fDestroy;
    a.voice_render_audio = fRender;
    a.voice_is_active = fActive;
    return a;
}
const PsynPluginApi g_api[kKinds] = { makeApi<0>(), makeApi<1>(), makeApi<2>(), makeApi<3>() };

// a .psyn of kind K: code name, display name, bss bytes, code bytes
std::string psyn(int kind, const char* code, const char* disp, uint32_t bss, uint32_t codeSize = 64)
{
    PsynHeader h{};
    h.magic = PSYN_MAGIC;
    h.api_version = PSYN_API_VERSION;
    snprintf(h.code_name, sizeof h.code_name, "%s", code);
    snprintf(h.display_name, sizeof h.display_name, "%s", disp);
    h.max_voices = 8;
    h.code_size = codeSize;
    h.bss_size = bss;
    std::string f(reinterpret_cast<const char*>(&h), sizeof h);
    std::string img(codeSize, '\0');
    const uint32_t w[2] = { kFake, uint32_t(kind) };
    std::memcpy(img.data(), w, sizeof w);
    return f + img;
}

InstrumentTypeRegistry g_reg;
synthtypes::List g_list;
int scan()
{
    static const int32_t kTypes[synthtypes::kBuiltins] = { 1, 2, 4, 5, 6, 7, 8 };
    static const char* const kNames[synthtypes::kBuiltins] = { "ACD", "FAT", "VAP", "WTFM", "PERC", "DIRT", "CHIP" };
    g_list.reset(kTypes, kNames);
    return px::scan(kIo, g_list);
}
int storedOf(const char* disp)   // the list's stored number of a display name, -1: not listed
{
    for (int i = 0; i < g_list.count(); i++)
        if (g_list.at(i).builtin < 0 && !std::strcmp(g_list.at(i).name, disp)) return g_list.at(i).stored;
    return -1;
}
int psynListed()
{
    int n = 0;
    for (int i = 0; i < g_list.count(); i++) n += px::isStored(g_list.at(i).stored) ? 1 : 0;
    return n;
}
std::unique_ptr<InstrumentVoice> voiceOf(int stored)   // the lib's createVoice of the registered type
{
    auto it = g_types.find(px::kTypeBase + stored);
    return it == g_types.end() ? nullptr : it->second->createVoice(0);
}
void metadataOf(int stored)   // the lib's createMetadata of the registered type (the fakes never read the patch)
{
    auto it = g_types.find(px::kTypeBase + stored);
    CHECK(it != g_types.end());
    alignas(Patch) static unsigned char patchMem[sizeof(Patch)];
    Patch::Metadata m;
    it->second->createMetadata(*reinterpret_cast<Patch*>(patchMem), m);
}
void render(InstrumentVoice& v)
{
    float l[kAudioBufferSize] = {}, r[kAudioBufferSize] = {};
    AudioBufferStereoRef out{ AudioBufferRef(l), AudioBufferRef(r) };
    v.renderVoiceAudio(InstrumentVoice::InstrumentVoiceContext{}, std::nullopt, out, {});
}

// ---- rows ----
// finding 3: A.psyn renamed to B.psyn (same engine) in one session: the number, attach and the registered type follow the file
void rowRename()
{
    g_card[path("A.psyn")] = psyn(1, "XEN", "Xen", 16 * 1024);
    CHECK(scan() == 1);
    const int st = storedOf("Xen");
    CHECK(px::isStored(st));
    CHECK(px::attach(st));
    voiceOf(st).reset();
    g_card.erase(path("A.psyn"));
    g_card[path("B.psyn")] = psyn(1, "XEN", "Xen", 16 * 1024);
    CHECK(scan() == 1);
    CHECK(storedOf("Xen") == st);
    // the engine unloads (as after an eviction) and must load again from B.psyn
    g_card[path("Big.psyn")] = psyn(2, "BIG", "Big", 510 * 1024);
    CHECK(scan() == 2);
    CHECK(px::attach(storedOf("Big")));
    CHECK(!px::attached(st));
    CHECK(px::attach(st));   // stale record first: it loaded /System/Synths/A.psyn, which is gone
    const int before = g_kind[1].voices;
    auto v = voiceOf(st);
    CHECK(v && g_kind[1].voices == before + 1);   // the type of `st` plays the engine, not a SilentPsynVoice
    CHECK(v->isActive());
}
// finding 3: 32 engines listed in a session, then one renamed so it sorts first: every engine is still listed (the scan used to stop at
// the first new name once the record table was full)
void rowFullTable()
{
    for (int i = 0; i < 32; i++)
    {
        char name[32], code[8];
        snprintf(name, sizeof name, "F%02d.psyn", i);
        snprintf(code, sizeof code, "K%02d", i);
        g_card[path(name)] = psyn(0, code, code, 0);
    }
    CHECK(scan() == 32);
    const std::string body = g_card[path("F31.psyn")];
    g_card.erase(path("F31.psyn"));
    g_card[path("A31.psyn")] = body;
    CHECK(scan() == 32);
    CHECK(psynListed() == 32);
    CHECK(px::refusedCount() == 0);
}
// finding 3 (the record reuse): with the table full, a new engine takes the record of a gone file. The gone engine's registered type
// plays nothing from then on (gen), never the new engine
void rowReuseGen()
{
    for (int i = 0; i < 32; i++)   // 32 records, 31 code names (F31 repeats K30 and is refused), so the map has one number free
    {
        char name[32], code[8];
        snprintf(name, sizeof name, "F%02d.psyn", i);
        snprintf(code, sizeof code, "K%02d", i < 31 ? i : 30);
        g_card[path(name)] = psyn(i == 0 ? 1 : 0, code, code, 0);
    }
    CHECK(scan() == 31);
    CHECK(px::refusedCount() == 1);
    const int k00 = storedOf("K00");
    CHECK(px::attach(k00));
    g_card.erase(path("F00.psyn"));
    CHECK(scan() == 30);
    CHECK(!px::attach(k00));
    g_card[path("G.psyn")] = psyn(2, "NEW", "New", 0);
    CHECK(scan() == 31);
    const int neu = storedOf("New");
    CHECK(px::isStored(neu) && neu != k00);
    CHECK(px::attach(neu));
    const int before = g_kind[2].voices;
    auto v = voiceOf(k00);
    CHECK(v && !v->isActive());   // K00's type: a SilentPsynVoice, never the new file's engine
    CHECK(g_kind[2].voices == before);
    auto w = voiceOf(neu);
    CHECK(w && w->isActive() && g_kind[2].voices == before + 1);
}
// finding 4: the file changes under a live voice: the record stays the old engine, and after the voice and an eviction the old type does
// not load the new file with the old header's sizes. The next scan takes the new header
void rowChangedUnderVoice()
{
    g_card[path("A.psyn")] = psyn(1, "XEN", "Xen", 200 * 1024);
    g_card[path("Big.psyn")] = psyn(3, "BIG", "Big", 400 * 1024);
    CHECK(scan() == 2);
    const int st = storedOf("Xen");
    CHECK(px::attach(st));
    auto v = voiceOf(st);
    CHECK(v && g_kind[1].voices == 1);
    g_card[path("A.psyn")] = psyn(2, "ZED", "Zed", 100 * 1024, 96);   // another engine copied over it
    CHECK(scan() == 2);
    CHECK(storedOf("Xen") == st);   // still the engine that plays
    v.reset();
    CHECK(px::attach(storedOf("Big")));   // evicts A, no scan in between
    CHECK(!px::attached(st));
    auto w = voiceOf(st);   // the old type loads A again: it must not run the new file with the old header
    CHECK(g_kind[2].entries == 0 && g_kind[2].voices == 0);
    CHECK(w && !w->isActive());
    w.reset();
    CHECK(scan() == 2);   // takes the new header
    const int zed = storedOf("Zed");
    CHECK(px::isStored(zed) && zed != st && storedOf("Xen") < 0);
    CHECK(px::attach(zed));
    CHECK(g_kind[2].entries == 1);
}
// finding 14: an engine evicted after its metadata ran has its create_metadata tables filled again when it loads again
void rowReprime()
{
    g_card[path("A.psyn")] = psyn(1, "XEN", "Xen", 200 * 1024);
    g_card[path("Big.psyn")] = psyn(2, "BIG", "Big", 400 * 1024);
    CHECK(scan() == 2);
    const int st = storedOf("Xen");
    CHECK(px::attach(st));
    metadataOf(st);
    CHECK(g_kind[1].metas == 1);
    CHECK(px::attach(storedOf("Big")));   // evicts A
    CHECK(!px::attached(st));
    auto v = voiceOf(st);   // loads A again
    CHECK(v && px::attached(st));
    CHECK(g_kind[1].metas == 2);   // re-primed in load
    CHECK(g_kind[1].bssAtLoad && !std::memcmp(g_kind[1].bssAtLoad, "TBL!", 4));
}
// finding 15: a listed engine with the attached flag of the scan, evicted, cannot load again (the arena is full of engines with voices):
// the attach answers false and the part is Missing
void rowAttachStale()
{
    g_card[path("A.psyn")] = psyn(1, "XEN", "Xen", 250 * 1024);
    g_card[path("Big.psyn")] = psyn(2, "BIG", "Big", 300 * 1024);
    CHECK(scan() == 2);
    const int st = storedOf("Xen");
    CHECK(px::attach(st));
    CHECK(scan() == 2);
    CHECK(!g_list.missing(st));   // the scan saw it attached
    CHECK(px::attach(storedOf("Big")));   // evicts A
    auto v = voiceOf(storedOf("Big"));    // Big plays: it cannot be evicted
    CHECK(v && v->isActive());
    CHECK(!px::attached(st));
    CHECK(!px::attachListed(g_list, st));
    CHECK(g_list.missing(st));
    v.reset();
    CHECK(px::attachListed(g_list, st));   // Big is idle now: A loads again
    CHECK(!g_list.missing(st));
}
// finding 11: the main thread's arena calls run with the audio interrupt masked, and a voice call (the audio interrupt) still allocates
// and frees (the CE SDK routes malloc and new there, a nullptr would fault the plugin) but never evicts an engine
void rowAudioAlloc()
{
    g_card[path("A.psyn")] = psyn(1, "XEN", "Xen", 1024);
    g_card[path("Big.psyn")] = psyn(2, "BIG", "Big", 300 * 1024);
    CHECK(scan() == 2);
    const int st = storedOf("Xen"), big = storedOf("Big");
    CHECK(px::attach(st) && px::attach(big));
    const int masks = g_maskCalls;
    auto v = voiceOf(st);   // create_voice takes 256 B on the main thread
    CHECK(v && g_kind[1].voices == 1);
    CHECK(g_maskCalls > masks && g_maskDepth == 0);
    const uint32_t used = px::arenaUsed();
    g_kind[1].renderAlloc = 64;
    render(*v);   // allocates 64 B and frees the 256 B block in the voice call
    CHECK(g_kind[1].renders == 1 && g_kind[1].renderGot != nullptr);
    CHECK(px::arenaUsed() == used - 256 + 64);
    g_kind[1].renderAlloc = 300 * 1024;   // only fits if Big goes
    g_kind[1].renderGot = reinterpret_cast<void*>(1);
    render(*v);
    CHECK(g_kind[1].renderGot == nullptr);
    CHECK(px::attached(big));   // no eviction from the audio interrupt
    CHECK(g_maskDepth == 0);
}

struct Row
{
    const char* name;
    void (*fn)();
};
// R1 CE 1.1 card layout: the folder of the .psyn files and of psyn_ids.txt follows Io::dir, the default stays /System/Synths
void rowSystemDir()
{
    g_card["/.system/Synths/Z.psyn"] = psyn(0, "ZZ", "Zed", 16);
    g_card[path("Y.psyn")] = psyn(1, "YY", "Why", 16);   // the default folder is not listed for a .system card
    synthtypes::List l;
    static const int32_t kTypes[synthtypes::kBuiltins] = { 1, 2, 4, 5, 6, 7, 8 };
    static const char* const kNames[synthtypes::kBuiltins] = { "ACD", "FAT", "VAP", "WTFM", "PERC", "DIRT", "CHIP" };
    l.reset(kTypes, kNames);
    CHECK(px::scan(kIoHidden, l) == 1);
    CHECK(g_card.count("/.system/Synths/psyn_ids.txt") == 1 && g_card.count(path("psyn_ids.txt")) == 0);
    g_card.erase("/.system/Synths/Z.psyn");
    l.reset(kTypes, kNames);
    CHECK(px::scan(kIo, l) == 1);   // no Io::dir: the default folder, as before
    CHECK(g_card.count(path("psyn_ids.txt")) == 1);
}
const Row kRows[] = {
    { "R1 .system card folder", rowSystemDir },
    { "F3 rename keeps the engine", rowRename },        { "F3 full table lists every engine", rowFullTable },
    { "F3 reused record, old type silent", rowReuseGen }, { "F4 file changed under a voice", rowChangedUnderVoice },
    { "F14 re-prime after reload", rowReprime },         { "F15 attach of an evicted engine", rowAttachStale },
    { "F11 voice call allocates, never evicts, main masked", rowAudioAlloc },
};
}   // namespace

// psynUnitEntry (PsynSynthVoice.cpp, PSYN_UNIT_HOST): the api of the fake kind the image names
const PsynPluginApi* psynUnitEntry(const uint8_t* image, uint32_t loaded, const PsynHostApi* host)
{
    uint32_t w[2];
    std::memcpy(w, image, sizeof w);
    if (w[0] != kFake || w[1] >= uint32_t(kKinds)) return nullptr;
    g_host = host;
    Kind& k = g_kind[w[1]];
    k.entries++;
    k.bssAtLoad = const_cast<uint8_t*>(image) + loaded;
    return &g_api[w[1]];
}

int main(int argc, char** argv)
{
    int bad = 0;
    for (const Row& r : kRows)
    {
        if (argc > 1 && !std::strstr(r.name, argv[1])) continue;
        std::fflush(stdout);
        const pid_t pid = fork();
        if (pid == 0)
        {
            px::setRegistry(&g_reg);
            r.fn();
            std::_Exit(0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        const bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", r.name);
        bad += ok ? 0 : 1;
    }
    std::printf("%s\n", bad ? "psyn_life_test: RED" : "psyn_life_test: GREEN");
    return bad ? 1 : 0;
}
