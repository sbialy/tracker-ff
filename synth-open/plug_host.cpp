// Runtime plugin host, master insert host v1. See plug_host.h.
#ifdef FEATURE_PLUG_HOST

#include "plug_host.h"
#include "plug_desc_check.h"
#include "ff_seams.h"
#include "plug_defer.h"
#ifdef PLATFORM_IMX
#include "plug_imx.h"
#endif
#include "log.h"
#include "plug_sidecar_io.h"
#include "mtSequencer.h"
#include "stereoPairs.h"
#include "mtFollowChord.h"
#ifdef FEATURE_PARTS
#include "parts.h"
#endif
#include "projectSidecar.h"
#include "projectStoreIo.h"
#ifdef FEATURE_SYNTH_OPEN
#include "open_patch.h"
#endif
#include "fx34_io.h"
#include "strum_depth.h"
#include "note_vel.h"

#include "FileSystemAdapter.h"
#include "Platform.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "fileManager.h"
#include "fileManagerDefs.h"
#include "mtStructs.h"
#include "scales.h"
#include "cr_section_macros.h"
#include "interruptsControl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef PLATFORM_IMX
extern "C" void* _malloc_r(struct _reent* r, size_t sz);   // newlib: malloc without the image's null guard (PlatformTrackerIMX.cpp)
#endif

extern const char* const saturationListTexts[kSaturationTypeEnd];   // gMasterParams.cpp
static_assert(plug::kSatSoftClip == SaturationType::kSoftClip, "mixer stage values are saturationType values");
#ifdef FEATURE_SAT_SOFTKNEE
static_assert(plug::kSatSoftKnee == SaturationType::kSoftKnee, "mixer stage values are saturationType values");
#endif

namespace plug
{

namespace
{
// ------------------------------------------------------------------------------------------------ memory homes
// SRAM_L, NOLOAD: .dmabuffers is the first RAM output section of mk66fx1m0.ld after the USB descriptor table. Both inserts run
// from it, insert 1 from the bottom and insert 2 from the top (plug_index.h insertPlace): no flash command for either
#ifndef PLATFORM_IMX
__attribute__((section(".dmabuffers.plugslot"), aligned(16))) uint8_t s_slot[kSlotBytes];
#else
// Tracker+ and Mini (ref/ff-imx-port-plan.md R2.1b, D2): no ITCM or OCRAM room, so both inserts share plug::imx::insertSlot() in the
// SDRAM, cached, same size and the same pair rule. The run address is the slot's own one on the unit (the plus sim maps it for Unicorn).
// The MK66 lines stay as they were (an inline helper moved one stack slot in apply() and the OG image was no longer byte identical)
static_assert(kSlotBytes == kImxInsertSlotBytes, "the IMX insert slot is the MK66 SRAM_L slot");
#endif
static_assert(kSlotBytes == kInsertRoom, "the pair rule of plug_index.h is the slot");

constexpr uint32_t kArenaPerSlot = 32 * 1024;   // SDRAM for plugin delay lines and tables (alloc flag 1), per slot
// SDRAM globals are never constructed (no static constructor may touch the SDRAM, f563f27): plain arrays and PODs only,
// boot() clears what needs clearing
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(8))) uint8_t s_arena[kSlots][kArenaPerSlot];
__NOINIT(EXTERNAL_RAM) Sidecar s_side;                                            // the project's references and values
__NOINIT(EXTERNAL_RAM) char s_text[kSidecarMax];                                  // sidecar file text
// the sidecar paths and the card are shared with project.mtff (core/FileManager/projectStoreIo.h): main loop only, never nested
char (&s_pathA)[kPathMax] = projstore::g_pathA;
char (&s_pathB)[kPathMax] = projstore::g_pathB;
SidecarState s_sideState;   // what the project load found (plug_sidecar_io.h): a card error blocks every write of the file
__NOINIT(EXTERNAL_RAM) IndexEntry s_index[kIndexMax];
__NOINIT(EXTERNAL_RAM) char s_names[kScanMax * 40];
__NOINIT(EXTERNAL_RAM) char* s_nameList[kScanMax];
__NOINIT(EXTERNAL_RAM) ScanStats s_scan;
ScanCache s_scanCache;   // SRAM .bss, zero at boot: the first rescan() reads every file (plug_index.h)
bool s_staleRetry;       // one reload after a kStale install (the forced rescan made the index match the folder)

constexpr const char* kDir = "/Plugins/Master";
#ifndef PLATFORM_IMX
constexpr uint32_t kBudget = 60000;         // cycles per block and slot: 11.5 % of a 522,240 cycle block, then bypass
#else
constexpr uint32_t kBudget = 200000;        // the same 333 us at the IMX 600 MHz core clock (DWT counts core cycles, plug_imx.h kCoreHz)
#endif
constexpr uint32_t kKeyWindowMs = 4000;     // hold Shift this long after power on: no plugin loads this session
constexpr uint32_t kDebounceMs = 400;       // a UI pick loads once the selection rests this long
constexpr uint32_t kMarkerMs = 3000;        // clean running after a load before the crash marker goes (a power off
                                            // inside this window makes the next boot a safe one, harmless)

struct Slot
{
    const plug_desc* desc;
    const plug_ext_tempo* tempo;
    const plug_ext_tail* tail;
    void* inst;
    void* heap[4];
    uint8_t nHeap;
    uint32_t arenaUsed;
    SlotState state;
    Err err;
    bool pending, manual;
    float val[kMaxParams];
};
Slot s_slots[kSlots];
InsertPair s_pair;   // who holds which bytes of s_slot, and a refused insert's size (plug_index.h)
int s_allocSlot = -1;
int s_count;
FileSystem*& s_fs = projstore::g_fs;
bool s_safe, s_windowOpen, s_on;
char s_reason[48];
char s_note[96];   // what the last project load changed (a Dirt entry migrated), host.txt line 3
Timer* s_timer;
uint32_t s_bootMs, s_pickMs, s_markerMs;
OpenGate s_openGate;   // plug_defer.h: the loads that come from a project load wait their turn
bool s_markerSet;
uint32_t now()
{
    return s_timer ? s_timer->millis() : 0;
}

void* hostAlloc(uint32_t bytes, uint32_t flags)
{
    if (s_allocSlot < 0) return nullptr;   // init only
    Slot& s = s_slots[s_allocSlot];
    bytes = (bytes + 7u) & ~7u;
    if (flags & 1u)
    {
        if (bytes > kArenaPerSlot - s.arenaUsed) return nullptr;
        void* p = s_arena[s_allocSlot] + s.arenaUsed;
        s.arenaUsed += bytes;
        memset(p, 0, bytes);
        return p;
    }
    if (s.nHeap >= 4) return nullptr;
#ifdef PLATFORM_IMX
    // the IMX malloc spins for good on a null (enableMallocCheck), and a plugin may ask for more than is free (review 2.1 R2-1)
    void* p = _malloc_r(nullptr, bytes);
#else
    void* p = malloc(bytes);   // SRAM heap, may fail (never an exception on MK66)
#endif
    if (!p) return nullptr;
    memset(p, 0, bytes);
    s.heap[s.nHeap++] = p;
    return p;
}

uint32_t hostCycles()
{
    return *ffhw::reg(0xE0001004);   // DWT_CYCCNT
}

// host level 3 (2: PLUG_EXT_FILES, 3: 2.1.0 with the 35,840 B engine stage and PLUG_EXT_NOTE): PLUG_EXT_FILES and PLUG_EXT_SAMPLE (plug_synth.cpp, MK66), PLUG_EXT_STRUM (the project's Strum ramp depth, live), PLUG_EXT_NOTE (the note velocity, live, ABI 1.6), NULL for every other id
const void* hostQuery(uint32_t id)
{
#ifndef PLATFORM_IMX
    if (id == PLUG_EXT_FILES) return filesQuery();   // the wave list of plug_synth.cpp (MK66 engine host)
    if (id == PLUG_EXT_SAMPLE) return sampleQuery();   // a sample slot's sample per part (plug_synth.cpp, firmware 2.1.0)
#endif
    if (id == PLUG_EXT_NOTE) return &notevel::g_note;   // the real velocity of the note being started (ABI 1.6, note_vel.h)
    return id == PLUG_EXT_STRUM ? &strumramp::g_depth : nullptr;   // strum depth: plug_abi.h
}

float hSin(float x) { return sinf(x); }
float hCos(float x) { return cosf(x); }
float hTan(float x) { return tanf(x); }
float hTanh(float x) { return tanhf(x); }
float hExp(float x) { return expf(x); }
float hLog(float x) { return logf(x); }
float hPow(float x, float y) { return powf(x, y); }
float hExp2(float x) { return exp2f(x); }
float hLog2(float x) { return log2f(x); }

const plug_host s_host = {
#ifndef PLATFORM_IMX
    sizeof(plug_host), PLUG_HOST_LEVEL, 44117.64706f,
#else
    sizeof(plug_host), PLUG_HOST_LEVEL, imx::kSampleRate,   // the IMX codec rate, 44,100 Hz (plug_imx.h)
#endif
    hSin, hCos, hTan, hTanh, hExp, hLog, hPow, memcpy, memset,
    hostAlloc,         hostCycles,      hostQuery,    hExp2, hLog2,
};

bool readAll(FileSystem* fs, FileSystem::FileHandle f, uint8_t* dst, uint32_t n)
{
    while (n)
    {
        const uint32_t chunk = n > 256 ? 256 : n;   // through FatFs' own sector buffer, as PtfxLoader does
        if (fs->readFile(dst, chunk, f) != int32_t(chunk)) return false;
        dst += chunk;
        n -= chunk;
    }
    return true;
}

inline bool inImage(uintptr_t p, uintptr_t base, uint32_t size)
{
    return size == 0 || (p >= base && p < base + size);
}

void path(char* out, int cap, const char* dir, const char* name)
{
    snprintf(out, size_t(cap), "%s/%s", dir, name);
}

}   // namespace

#if defined(__arm__) && !defined(PLATFORM_IMX)
// LTO renames the file static s_host to "<mangled>.lto_priv.N", and the tools that read the host table from the image by symbol
// (tools/bridge_check through poly-engines image_libm.py, emu_parity/fx_ref.py) look for the plain mangled name. This exported copy of
// the table (68 B, same contents) carries exactly that name, so they find it with and without LTO.
extern const plug_host s_hostSym __asm__("_ZN4plug12_GLOBAL__N_1L6s_hostE");
__attribute__((used)) const plug_host s_hostSym = s_host;
#endif

void useFs(FileSystem* fs)
{
    s_fs = fs;
}


// <path>.tmp, read back, then replaceFileOps (open_fileops.h): the old file stays, as path or as <path>.bak, until the new one
// is in place. A power cut between the two renames leaves only <path>.bak: readText (and the sidecar load) moves it back.
bool writeText(const char* p, const char* text, int n)
{
    if (!s_fs) return false;
    return projstore::writeText(p, text, n);
}

int readText(const char* p, char* buf, int cap)
{
    if (!s_fs) return -1;
    return projstore::readText(p, buf, cap);
}

namespace
{

// /Plugins/host.txt: what each slot holds, after every load and on every Workspace save (the device test reads it back)
// host.txt text off the stack (a local gave writeStatus an 896 B frame on the project open and save paths, see
// mainLoopScratch.h for the main loop's room). Every caller (apply, rescan, projectLoaded, projectSave) is main loop only.
// Room for the head and slot lines (about 700 B) and a "plugin" line per index entry (at most 96 B: name 15, file 39)
constexpr int kStatusMax = 1024 + kIndexMax * 96;
__NOINIT(EXTERNAL_RAM) char s_statusText[kStatusMax];

void writeStatus()
{
    char (&t)[kStatusMax] = s_statusText;
    int n = snprintf(t, sizeof(t), "plugin host 1, index %d, inserts %s, safe %d %s, nvm commands %lu\r\n", s_count,
#ifndef PLATFORM_IMX
                     s_on ? "on" : "bypassed", int(s_safe), s_reason, (unsigned long)nvmCommands());
#else
                     s_on ? "on" : "bypassed", int(s_safe), s_reason, 0ul);   // no flash on IMX (plug_imx.h)
#endif
    n += snprintf(t + n, sizeof(t) - size_t(n), "scan %s: listed %d, rejected %d\r\n", kDir, s_scan.listed, s_scan.rejected);
    n += snprintf(t + n, sizeof(t) - size_t(n), "mixer %s%s%s\r\n", saturationListTexts[mixerStage()], s_note[0] ? ", " : "", s_note);
    n += snprintf(t + n, sizeof(t) - size_t(n), "project.mtff: strum ramp %d %%, state %d%s%s\r\n", strumramp::depthPct(), projstore::state(),
                  projstore::note()[0] ? ", " : "", projstore::note());
    for (int i = 0; i < s_scan.rejected && i < 3 && n < int(sizeof(t)); i++)
        n += snprintf(t + n, sizeof(t) - size_t(n), "rejected %s err %ld\r\n", s_scan.reject[i].file, long(s_scan.reject[i].err));
    for (int i = 0; i < s_count && n < int(sizeof(t)); i++)
        n += snprintf(t + n, sizeof(t) - size_t(n), "plugin %s uid %08lx v %lu file %s\r\n", s_index[i].name,
                      (unsigned long)s_index[i].uid, (unsigned long)s_index[i].version, s_index[i].file);
    for (int k = 0; k < kSlots && n < int(sizeof(t)); k++)
    {
        const Slot& s = s_slots[k];
        const SlotRef& r = s_side.slot[k];
        n += snprintf(t + n, sizeof(t) - size_t(n), "insert %d: %s uid %08lx state %d err %ld text 0x%08lx inst 0x%08lx cycles %lu max %lu\r\n",
                      k + 1, r.uid ? r.name : "-", (unsigned long)r.uid, int(slotState(k)), long(s.err),
                      (unsigned long)(s.desc ? uintptr_t(s.desc->process) & ~1u : 0), (unsigned long)uintptr_t(s.inst),
                      (unsigned long)slotCycles(k), (unsigned long)slotMaxCycles(k));
        if (s.state == SlotState::kNoRoom && n < int(sizeof(t)))
            n += snprintf(t + n, sizeof(t) - size_t(n),
                          "insert %d: %s needs %lu B, %lu B free beside insert %d %s (both inserts share the %lu B SRAM slot)\r\n",
                          k + 1, r.name, (unsigned long)s_pair.want[k],
                          (unsigned long)(kSlotBytes - s_pair.foot[1 - k]), 2 - k,
                          s_side.slot[1 - k].uid ? s_side.slot[1 - k].name : "-", (unsigned long)kSlotBytes);
    }
    if (n < int(sizeof(t)))
        n += snprintf(t + n, sizeof(t) - size_t(n), "slot %lu B: insert 1 %lu B, insert 2 %lu B, no flash\r\n", (unsigned long)kSlotBytes,
                      (unsigned long)s_pair.foot[0], (unsigned long)s_pair.foot[1]);
    if (n >= int(sizeof(t))) n = int(sizeof(t)) - 1;
    writeText("/Plugins/host.txt", t, n);
}

// ------------------------------------------------------------------------------------------------ slots
void unload(int k)
{
    Slot& s = s_slots[k];
    if (plugInsert()) plugInsert()->attach(k, nullptr, nullptr, 0);   // audio interrupt off inside: the node lets go first
    plugUiSlotGone(k);   // and the Inserts page: its lists hold the plugin's enum names, the next load overwrites them
    for (uint8_t i = 0; i < s.nHeap; i++) free(s.heap[i]);
    s.nHeap = 0;
    s.arenaUsed = 0;
    s_pair.freed(k);   // its part of the slot is free (detached above, the audio interrupt no longer runs it)
    s_pair.clearRefusal(k);
    s.desc = nullptr;
    s.tempo = nullptr;
    s.tail = nullptr;
    s.inst = nullptr;
    s.err = kOk;
}

// Slot k on the node when the inserts are on, off it when bypassed. A slot that goes on gets every value first: the plugin is
// not running here (detached), and values set while it was bypassed only reached the host's copy.
void connect(int k)
{
    Slot& s = s_slots[k];
    if (!plugInsert() || !s.desc) return;
    if (!s_on)
    {
        plugInsert()->attach(k, nullptr, nullptr, 0);
        return;
    }
    if (s.desc->set_param)
        for (uint32_t i = 0; i < s.desc->num_params; i++) s.desc->set_param(s.inst, i, s.val[i]);
    plugInsert()->attach(k, s.desc, s.inst, kBudget, s.tempo, s.tail);
}

// Loads what s_side.slot[k] names into slot k now. Main thread.
void apply(int k)
{
    Slot& s = s_slots[k];
    const SlotRef& ref = s_side.slot[k];
    s.pending = false;
    unload(k);
    if (!ref.uid)
    {
        s.state = SlotState::kEmpty;
        return;
    }
    const int ix = indexFind(ref.uid);
    if (ix < 0)
    {
        s.state = SlotState::kMissing;
        LOGEF("plg%d %s missing", k + 1, ref.name);
        return;
    }
    if (s_safe && !s.manual)
    {
        s.state = SlotState::kSafe;
        LOGEF("plg%d %s safe", k + 1, ref.name);
        return;
    }
    const IndexEntry& e = s_index[ix];
    // Both inserts share the SRAM_L slot (plug_index.h insertPlace): insert 1 from the bottom, insert 2 from the top, image and bss
    // in one piece. The other insert keeps playing from its own bytes, which this load never writes. A plugin that fits the slot
    // alone but not beside the other one is refused here, before any card read, and tick() loads it once the other one leaves room.
    // There is no other home: no insert ever writes the flash.
    const uint32_t foot = insertFoot(e.imageSize, e.bssSize);
    uint32_t at = 0, room = 0;
    Err err = kOk;
    if (foot > kSlotBytes)
        err = kTooBig;   // not even alone
    else if (!s_pair.place(k, foot, at, room))
    {
        s.err = kNoRoom;
        s.state = SlotState::kNoRoom;
        LOGEF("plg%d %s no room %lu", k + 1, ref.name, (unsigned long)foot);
        writeStatus();
        return;
    }
    char p[64];
    path(p, sizeof(p), kDir, e.file);
    Place pl;   // text, rw and bss from slot offset at, at most room bytes (load() checks the file's own sizes against room)
#ifndef PLATFORM_IMX
    pl.textDst = s_slot + at;
    pl.textLen = room;
    pl.textRun = uintptr_t(s_slot + at);
#else
    pl.textDst = imx::insertSlot() + at;
    pl.textLen = room;
    pl.textRun = imx::slotAddr(imx::insertSlot() + at);
#endif
    // crash marker first: a plugin that hangs init or its first block leaves it behind, the next boot runs in safe mode
    writeText(kMarker, ref.name, int(strlen(ref.name)));
    s_markerSet = true;
    s_markerMs = now();
    pl.wantUid = e.uid;   // only the file the index listed: a stale list never installs a changed or replaced file
    pl.wantCrc = e.crc;
    Loaded l;
    if (err == kOk) err = load(s_fs, p, pl, PLUG_KIND_MASTER_INSERT, l);
    if (err == kStale && !s_staleRetry)
    {   // the folder changed under the index: read it again and load once more from what it lists now (tick, no debounce)
        s_fs->remove(kMarker);
        s_markerSet = false;
        s_staleRetry = true;
        s_scanCache.invalidate();
        rescan();
        s.pending = true;   // manual stays: a pick in safe mode still loads
        LOGEF("plg%d %s stale, rescanned", k + 1, ref.name);
        return;
    }
    s_staleRetry = false;
    if (err == kOk)
    {
        s_allocSlot = k;
        s.inst = hostAlloc(l.desc->instance_size ? l.desc->instance_size : 8, 0);
        if (!s.inst || l.desc->init(s.inst, &s_host) != 0) err = kInit;
        s_allocSlot = -1;
    }
    if (err != kOk)
    {
        unload(k);
        s.err = err;
        s.state = SlotState::kFailed;
        LOGEF("plg%d %s err %d", k + 1, ref.name, int(err));
        writeStatus();
        return;
    }
    s.desc = l.desc;
    s.tempo = l.tempo;
    s.tail = l.tail;
    // insert 2 holds [at, end of slot), whatever the file's own size is (load() kept it inside room)
    s_pair.loaded(k, at, insertFoot(l.hdr));
    // the project's values by name, defaults for the rest; init left the plugin at its defaults
    for (uint32_t i = 0; i < l.desc->num_params; i++)
    {
        const plug_param& pp = l.desc->params[i];
        float v = pp.def;
        sidecarValue(ref, pp.name, v);
        v = v < pp.min ? pp.min : (v > pp.max ? pp.max : v);
        s.val[i] = v;
        if (v != pp.def && l.desc->set_param) l.desc->set_param(s.inst, i, v);
    }
    s.state = SlotState::kRunning;
    LOGEF("plg%d %s ok", k + 1, ref.name);
    if (s_on && plugInsert()) plugInsert()->attach(k, s.desc, s.inst, kBudget, s.tempo, s.tail);   // bypassed: loaded, off the node
    writeStatus();
}

// The sidecar entry of slot k from the running plugin's values (a missing or failed plugin keeps what was read)
void syncRef(int k)
{
    const Slot& s = s_slots[k];
    SlotRef& r = s_side.slot[k];
    if (!s.desc || !r.uid) return;
    r.count = uint8_t(s.desc->num_params);
    for (uint32_t i = 0; i < s.desc->num_params; i++)
    {
        copyName(r.pname[i], s.desc->params[i].name, kNameLen);
        r.pval[i] = s.val[i];
    }
}

void enterSafe(const char* why)
{
    s_safe = true;
    snprintf(s_reason, sizeof(s_reason), "%s", why);
    LOGE(s_reason);
    for (int k = 0; k < kSlots; k++)
        if (s_slots[k].state == SlotState::kRunning || s_slots[k].pending)
        {
            unload(k);
            s_slots[k].pending = false;
            s_slots[k].state = SlotState::kSafe;
        }
}
}   // namespace

// ------------------------------------------------------------------------------------------------ loader
uint8_t* sramSlot()
{
#ifndef PLATFORM_IMX
    return s_slot;
#else
    return imx::insertSlot();
#endif
}

const plug_host* hostTable()
{
    return &s_host;
}

#ifndef PLATFORM_IMX
void syncCode()
{
    ffhw::dsb();
    // LMEM_PCCCR: GO | INVW1 | INVW0 | ENWRBUF | ENCACHE, as the Teensy startup writes it
    volatile uint32_t* pcccr = ffhw::reg(0xE0082000);
    *pcccr = 0x85000003u;
    while (*pcccr & 0x80000000u) {}
    ffhw::dsb();
    ffhw::isb();
}
#endif

// Out of line under its own name: the Unicorn bridge tests (tools/ui_shot/host_ucbridge.cpp) call plug::checkDesc in the image by symbol,
// a one line wrapper would be folded into its callers by the link time optimiser
__attribute__((noinline)) Err checkDesc(const plug_desc* d, uintptr_t base, uint32_t size, uint32_t wantKind)
{
    return descOk(d, base, size, wantKind, uint32_t(kMaxParams)) ? kOk : kDesc;   // plug_desc_check.h (review 2.1 finding 24)
}

const plug_ext_tempo* tempoExt(const plug_desc* d, uintptr_t base, uint32_t size)
{
    if (!d || d->kind != PLUG_KIND_MASTER_INSERT || !PLUG_HAS(d, plug_desc, query) || !d->query) return nullptr;
    if (!inImage(uintptr_t(d->query) & ~1u, base, size)) return nullptr;
    const plug_ext_tempo* t = static_cast<const plug_ext_tempo*>(d->query(PLUG_EXT_TEMPO));
    if (!t || !inImage(uintptr_t(t), base, size) || t->struct_size < offsetof(plug_ext_tempo, set_transport)) return nullptr;
    if (t->set_tempo && (!(uintptr_t(t->set_tempo) & 1u) || !inImage(uintptr_t(t->set_tempo) & ~1u, base, size))) return nullptr;
    if (PLUG_HAS(t, plug_ext_tempo, set_transport) && t->set_transport &&
        (!(uintptr_t(t->set_transport) & 1u) || !inImage(uintptr_t(t->set_transport) & ~1u, base, size)))
        return nullptr;
    return t;
}

const plug_ext_tail* tailExt(const plug_desc* d, uintptr_t base, uint32_t size)
{
    if (!d || d->kind != PLUG_KIND_MASTER_INSERT || !PLUG_HAS(d, plug_desc, query) || !d->query) return nullptr;
    if (!inImage(uintptr_t(d->query) & ~1u, base, size)) return nullptr;
    const plug_ext_tail* t = static_cast<const plug_ext_tail*>(d->query(PLUG_EXT_TAIL));
    if (!t || !inImage(uintptr_t(t), base, size) || !PLUG_HAS(t, plug_ext_tail, quiet) || !t->quiet) return nullptr;
    if (!(uintptr_t(t->quiet) & 1u) || !inImage(uintptr_t(t->quiet) & ~1u, base, size)) return nullptr;
    return t;
}

Err load(FileSystem* fs, const char* path, const Place& pl, uint32_t wantKind, Loaded& out)
{
    out.desc = nullptr;
    out.tempo = nullptr;
    out.tail = nullptr;
    auto [isOpen, f] = fs->openFile(path, FileSystem::FileOpenMode::kRead);
    if (!isOpen) return kNoFile;
    plug_file_header& h = out.hdr;
    Err e = readAll(fs, f, reinterpret_cast<uint8_t*>(&h), sizeof(h)) ? checkHeader(h, wantKind) : kHeader;
    if (e == kOk && pl.wantUid && (h.uid != pl.wantUid || h.crc32 != pl.wantCrc)) e = kStale;   // not the file the index listed
    // text = [0, rw_offset) (code, constants: may run from flash), rw = [rw_offset, image_size) + bss (always RAM)
    const uint32_t rwOff = h.rw_offset ? h.rw_offset : h.image_size;
    uint8_t* const rwDst = pl.rwDst ? pl.rwDst : pl.textDst + rwOff;
    const uintptr_t rwRun = pl.rwRun ? pl.rwRun : pl.textRun + rwOff;
    if (e == kOk) e = checkLayout(h, pl.textLen, pl.rwDst ? pl.rwLen : 0);
    // the CRC covers everything after the 64 byte header: the manifest first
    uint32_t crc = 0;
    for (uint32_t done = sizeof(h); e == kOk && done < h.header_size;)
    {
        uint8_t m[32];
        const uint32_t n = h.header_size - done > sizeof(m) ? sizeof(m) : h.header_size - done;
        if (!readAll(fs, f, m, n)) e = kRead;
        crc = crc32(crc, m, n);
        done += n;
    }
    if (e == kOk && (!readAll(fs, f, pl.textDst, rwOff) || !readAll(fs, f, rwDst, h.image_size - rwOff))) e = kRead;
    if (e != kOk)
    {
        fs->closeFile(f);
        return e;
    }
    crc = crc32(crc32(crc, pl.textDst, rwOff), rwDst, h.image_size - rwOff);
    uint32_t words[32];
    for (uint32_t done = 0; done < h.rebase_count && e == kOk;)
    {
        const uint32_t n = h.rebase_count - done > 32 ? 32 : h.rebase_count - done;
        if (!readAll(fs, f, reinterpret_cast<uint8_t*>(words), n * 4))
        {
            e = kRead;
            break;
        }
        crc = crc32(crc, reinterpret_cast<uint8_t*>(words), n * 4);
        for (uint32_t i = 0; i < n; i++)
        {
            const uint32_t off = words[i];
            if (!rebaseOffsetOk(off, h.image_size))
            {
                e = kRebase;
                break;
            }
            uint32_t* w = reinterpret_cast<uint32_t*>(off < rwOff ? pl.textDst + off : rwDst + (off - rwOff));
            const uint32_t v = *w;
            if (v >= h.image_size + h.bss_size)
            {
                e = kRebase;
                break;
            }
            *w = v < rwOff ? uint32_t(pl.textRun + v) : uint32_t(rwRun + (v - rwOff));
        }
        done += n;
    }
    fs->closeFile(f);
    if (e == kOk && crc != h.crc32) e = kCrc;
    if (e != kOk) return e;
    memset(rwDst + (h.image_size - rwOff), 0, h.bss_size);
    if (!pl.run) return kOk;
    if (pl.commit && !pl.commit(pl.textDst, pl.textRun, rwOff)) return kCommit;   // e.g. program the text into flash
#ifndef PLATFORM_IMX
    // the K66 system MPU must let the core fetch from RAM (PtfxLoader does the same)
    *ffhw::reg(0x4000D000) = 0;
    syncCode();
#else
    // R2.1b: the MPU already runs code from the SDRAM, the slot is cached: clean the D-cache over image and bss, invalidate the
    // I-cache, DSB and ISB (plug_imx.h, the cache steps of plug_load.h)
    imx::syncCode(pl.textDst, h.image_size + h.bss_size);
#endif
    out.base = pl.textRun;
    const plug_entry_fn entry = reinterpret_cast<plug_entry_fn>((pl.textRun + h.entry_offset) | 1u);
    const plug_desc* d = entry(&s_host, (PLUG_ABI_MAJOR << 16) | PLUG_ABI_MINOR);
    if (!d) return kEntry;
    // the descriptor, the parameter table and the functions are constants and code: in the text segment
    e = checkDesc(d, pl.textRun, rwOff, wantKind);
    if (e == kOk)
    {
        out.desc = d;
        out.tempo = tempoExt(d, pl.textRun, rwOff);
        out.tail = tailExt(d, pl.textRun, rwOff);
    }
    return e;
}

// ------------------------------------------------------------------------------------------------ index
int indexCount()
{
    return s_count;
}

const IndexEntry* indexAt(int i)
{
    return i >= 0 && i < s_count ? &s_index[i] : nullptr;
}

int indexFind(uint32_t uid)
{
    for (int i = 0; i < s_count; i++)
        if (s_index[i].uid == uid) return i;
    return -1;
}

namespace
{
// FileSystem for scanIndex (plug_index.h)
struct ScanFs
{
    void list(const char* dir, bool (*filter)(const char*), char* names, int namesSize, int maxNameLen, int& count,
              char** list)
    {
        s_fs->listDirContents(dir, FileSystem::kFiles, filter, names, namesSize, maxNameLen, count, list);
    }
    int read(const char* p, void* buf, int cap)
    {
        auto [ok, f] = s_fs->openFile(p, FileSystem::FileOpenMode::kRead);
        if (!ok) return -1;
        const int n = int(s_fs->readFile(buf, size_t(cap), f));
        s_fs->closeFile(f);
        return n;
    }
    // dirSignature (plug_index.h): the platform's single directory walker (nesDir_*, no other user in this firmware), entries
    // with their sizes from the directory itself
    bool dirOpen(const char* dir) { return s_fs->nesDir_open(dir); }
    bool dirNext(char* name, uint32_t& size, bool& skip)
    {
        uint8_t isDir = 0, isHid = 0;
        if (!s_fs->nesDir_readItem(name, &isDir, &isHid, &size)) return false;
        skip = isDir || isHid;
        return true;
    }
    void dirClose() { s_fs->nesDir_close(); }
};
}   // namespace

int scanDir(const char* dir, IndexEntry* index, int cap, ScanStats& st, uint32_t kind)
{
    ScanFs fs;
    return scanIndex(fs, dir, index, cap, s_names, s_nameList, st, kind);
}

// Main loop only (card reads). The signature walk reads the directory entries alone, a scan opens every plugin file: the
// Inserts page opens without a scan when nothing in /Plugins/Master changed
void rescan()
{
    if (!s_fs)
    {
        s_count = 0;
        return;
    }
    ScanFs fs;   // unchanged folder: the index still lists what it holds, no file is opened
    if (refreshIndex(fs, s_scanCache, kDir, s_index, kIndexMax, s_names, s_nameList, s_scan, s_count) && s_scan.listed)
        writeStatus();   // what the scan kept and refused, also when nothing loads
}

void cardChanged()
{
    s_scanCache.invalidate();
}

// ------------------------------------------------------------------------------------------------ slots API
SlotState slotState(int k)
{
    const Slot& s = s_slots[k];
    if (s.pending) return SlotState::kPending;
    if (s.state == SlotState::kRunning && !s_on) return SlotState::kBypassed;
    if (s.state == SlotState::kRunning && plugInsert() && plugInsert()->tripped(k)) return SlotState::kTripped;
    return s.state;
}

Err slotError(int k)
{
    return s_slots[k].err;
}

const char* slotName(int k)
{
    return s_side.slot[k].uid ? s_side.slot[k].name : "";
}

int slotIndex(int k)
{
    return s_side.slot[k].uid ? indexFind(s_side.slot[k].uid) : -1;
}

void assign(int k, int ix)
{
    SlotRef& r = s_side.slot[k];
    const IndexEntry* e = indexAt(ix);
    const SlotState st = slotState(k);
    if (!e && !r.uid && st != SlotState::kPending) return;   // None again (the encoder at the end of the list): no reload
    if (e && r.uid == e->uid && (st == SlotState::kRunning || st == SlotState::kPending)) return;   // a missing, failed,
                                                                                                    // safe or tripped one reloads
    const bool keep = e && r.uid == e->uid;   // the same plugin again: keep its values
    if (keep) syncRef(k);   // a tripped plugin's last values
    if (!keep) memset(&r, 0, sizeof(r));   // a new pick starts at the plugin's defaults
    if (e && !keep)
    {
        r.uid = e->uid;
        r.version = e->version;
        memcpy(r.name, e->name, kNameLen);
    }
    unload(k);   // stop the old one at once, the new one loads when the selection rests (tick)
    s_slots[k].state = SlotState::kEmpty;
    s_slots[k].pending = true;
    s_slots[k].manual = true;
    s_pickMs = now();
}

uint32_t paramCount(int k)
{
    return s_slots[k].desc ? s_slots[k].desc->num_params : 0;
}

const plug_param* param(int k, uint32_t i)
{
    return i < paramCount(k) ? &s_slots[k].desc->params[i] : nullptr;
}

float paramValue(int k, uint32_t i)
{
    return i < paramCount(k) ? s_slots[k].val[i] : 0.0f;
}

void setParam(int k, uint32_t i, float v)
{
    const plug_param* pp = param(k, i);
    if (!pp) return;
    if (pp->step > 0.0f) v = pp->min + pp->step * floorf((v - pp->min) / pp->step + 0.5f);
    v = v < pp->min ? pp->min : (v > pp->max ? pp->max : v);
    s_slots[k].val[i] = v;
    if (plugInsert()) plugInsert()->queue(k, i, v);
}

uint32_t slotCycles(int k)
{
    return s_slots[k].desc && plugInsert() ? plugInsert()->lastCycles(k) : 0;
}

uint32_t slotMaxCycles(int k)
{
    return s_slots[k].desc && plugInsert() ? plugInsert()->maxCycles(k) : 0;
}

uint8_t mixerStage()
{   // validated: the audio engine may ask before boot() cleared s_side (SDRAM, no static init)
    const uint8_t m = mixerStageOf(s_side.mixer);
#ifdef FEATURE_SAT_SOFTKNEE
    return m;
#else
    return m == kSatSoftKnee ? kSatHardClip : m;
#endif
}

void setMixerStage(uint8_t sat)
{
    s_side.mixer = mixerStageOf(sat);
    engine.setSaturationType(SaturationType(mtProject.values.saturationType));   // Inserts: the new stage at once
}

void setInsertsOn(bool on)
{
    if (on == s_on) return;
    s_on = on;
    for (int k = 0; k < kSlots; k++)
        if (s_slots[k].state == SlotState::kRunning && !s_slots[k].pending) connect(k);
}

bool insertsOn()
{
    return s_on;
}

bool safeMode()
{
    return s_safe;
}

// The IMX core asks (core/synth/Synth.cpp), and the original's synth engine host (plug_synth.cpp loadEngine, review 2.1 R2-4: Shift at power
// on stopped the inserts but the synth plugins still installed and ran)
bool safeStart()
{
    if (!s_safe && s_windowOpen && plugUiShiftHeld()) enterSafe("Safe mode: Shift at power on");
    return s_safe;
}

#ifdef PLATFORM_IMX
bool loadingMark(const char* what)
{
    if (!s_fs) return true;   // no card: nothing to write, nothing to remove
    const bool had = s_fs->exists(kMarker);
    if (!had) writeText(kMarker, what, int(strlen(what)));
    return had;
}

void loadingUnmark(bool had)
{
    if (!had && s_fs) s_fs->remove(kMarker);
}
#endif

const char* safeReason()
{
    return s_reason;
}

// ------------------------------------------------------------------------------------------------ send ducking
#ifdef FEATURE_SEND_DUCK   // the settings live in project.mtff (core/FileManager/projectSidecar.cpp)
const DuckParams& duck()
{
    return projstore::duck();
}

void duckSet(const DuckParams& p)
{
    projstore::duckStore(duckClamp(p));
#ifdef FEATURE_SEND_DUCK
    engine.setSendDuck(projstore::duck());
#endif
    newFileManager.setProjectStructChanged();
}
#endif

// ------------------------------------------------------------------------------------------------ project sidecar
namespace
{
bool s_openStale;   // the last project open could not copy the project's sidecar to the Workspace (sidecarOpen)
}

void projectLoaded(const char* dir, bool newProject)
{
    if (!s_fs) return;
    LOGEF("loaded %s %d", dir, int(newProject));
    if (newProject) s_openStale = false;
    // no sidecar: no plugin, as stock. After a failed open copy nothing of the Workspace file is used (kStale)
    if (sidecarPath(s_pathA, kPathMax, dir, kSidecarName))
        s_sideState = projstore::pluginsLoadStep(s_pathA, s_text, sizeof(s_text), s_side, s_openStale);
    else
    {   // a path that does not fit: not read, the file (if any) is neither used nor written over
        LOGEF("sidecar path too long: %s", dir);
        memset(&s_side, 0, sizeof(s_side));
        s_sideState = SidecarState::kUnreadable;
        s_openStale = false;
    }
    s_on = insertsOnAfterLoad(mtProject.values.saturationType, s_side);
    s_note[0] = 0;
    if (sidecarBlocked(s_sideState))
        snprintf(s_note, sizeof(s_note), "%s not read (card error): inserts empty, the file is kept", kSidecarName);
    {   // a project saved with a built-in Dirt entry of an FF build: Inserts with Insert 1 = Dirt, or Hard Clip without dirt.plg
        uint8_t& sat = mtProject.values.saturationType;
        const int was = sat - kSatDirtFirst;
        const int ix = indexFind(kDirtUid);
        const int r = dirtMigrate(sat, s_side, ix >= 0, ix >= 0 ? indexAt(ix)->version : 0);
        if (r)
        {
            snprintf(s_note, sizeof(s_note), r == 1 ? "project had %s: now Inserts, insert 1 Dirt" :
                                                      "project had %s: now Hard Clip, no dirt.plg in /Plugins/Master",
                     kDirtEntryNames[was]);
            s_on = r == 1;   // in memory now, the project file and its sidecar change at the next save
        }
    }
    // the mixer stage under Inserts comes from the sidecar (loadProjectValues set the type before it was read)
    engine.setSaturationType(SaturationType(mtProject.values.saturationType));
    for (int k = 0; k < kSlots; k++)
    {
        unload(k);
        s_slots[k].state = SlotState::kEmpty;
        s_slots[k].pending = s_side.slot[k].uid != 0;   // loads in tick(), after the boot key window and the rest of plug_defer.h
        s_slots[k].manual = false;
    }
    s_openGate.arm(now());
    if (s_note[0] || projstore::note()[0]) writeStatus();
}

bool projectSave(const char* dir)
{
    if (!s_fs) return true;
    for (int k = 0; k < kSlots; k++) syncRef(k);
    if (s_count || s_side.slot[0].uid || s_side.slot[1].uid || sidecarBlocked(s_sideState)) writeStatus();
    bool ok;
    if (!sidecarPath(s_pathA, kPathMax, dir, kSidecarName))
    {   // no write to a cut name: true only when there is nothing to store
        LOGEF("sidecar path too long: %s", dir);
        ok = sidecarWrite(s_side, s_text, sizeof(s_text)) == 0;
    }
    else
    {
        ok = projstore::pluginsSave(s_pathA, s_side, s_sideState, s_text, sizeof(s_text));
    }
    return ok;   // project.mtff is saved by the project store (ff_hooks.h), whatever this said
}

bool sidecarOpen(const char* projectDir, const char* workspaceDir)
{
    if (!s_fs) return true;
    const bool wsOk = sidecarPath(s_pathB, kPathMax, workspaceDir, kSidecarName);
    if (!sidecarPath(s_pathA, kPathMax, projectDir, kSidecarName) || !wsOk)
    {   // the project's file cannot be named: as a failed copy (the Workspace file is not the project's, the project's is kept)
        LOGEF("sidecar path too long: %s", projectDir);
        s_openStale = true;
        if (wsOk) projstore::removeFile(s_pathB);
        return false;
    }
    return projstore::pluginsOpenStep(s_pathA, s_pathB, s_text, sizeof(s_text), s_openStale);   // the open's retry calls it again: the last counts
}

bool sidecarToProject(const char* workspaceDir, const char* projectDir)
{
    if (!s_fs) return true;
    if (!sidecarPath(s_pathA, kPathMax, workspaceDir, kSidecarName) || !sidecarPath(s_pathB, kPathMax, projectDir, kSidecarName))
    {   // nothing is written to a cut name. True when the Workspace has no settings to carry over
        LOGEF("sidecar path too long: %s", projectDir);
        return sidecarWrite(s_side, s_text, sizeof(s_text)) == 0;
    }
    return projstore::pluginsProjectStep(s_pathA, s_pathB, s_side, s_sideState, s_text, sizeof(s_text));
}

uint32_t mtffWriterVersion()
{
    return projstore::writerVersion();
}

int mtffFormatVersion()
{
    return projstore::formatVersion();
}

int strumRampDepth()
{
    return projstore::strumRampDepth();
}

void setStrumRampDepth(int pct)
{
    projstore::setStrumRampDepth(pct);
}

int macroMode()
{
    return projstore::macroMode();
}

void setMacroMode(int mode)
{
    projstore::setMacroMode(mode);
}

// ------------------------------------------------------------------------------------------------ boot and tick
void boot(Platform* platform)
{
    FileSystem* fs = platform->getFileSystem();
    s_fs = fs;   // synthBoot set it already (before the synth started)
    projstore::setStatusWriter(writeStatus);   // host.txt names the project.mtff state too
    s_timer = platform->getTimer();
    memset(&s_side, 0, sizeof(s_side));
    memset(s_slots, 0, sizeof(s_slots));
    memset(&s_pair, 0, sizeof(s_pair));
    memset(&s_scan, 0, sizeof(s_scan));
    if (fs->exists(kMarker))
    {   // the last session died with a plugin starting: this one loads none on its own and says which
        char name[kNameLen] = {};
        auto [ok, f] = fs->openFile(kMarker, FileSystem::FileOpenMode::kRead);
        if (ok)
        {
            fs->readFile(name, kNameLen - 1, f);
            fs->closeFile(f);
        }
        fs->remove(kMarker);
        char why[48];
        snprintf(why, sizeof(why), "Safe mode: %s crashed", name);
        enterSafe(why);
    }
    rescan();
#ifdef FEATURE_SYNTH_OPEN   // the synth engine plugins' card logos (plug_synth.cpp, MK66)
    synthLogos(platform->getDisplayDriver());
#endif
    s_bootMs = now();
    s_windowOpen = true;
}

void tick()
{
    if (!s_fs) return;
    // any path that changes saturationType (the master screen, a new project, Delete on the Saturation column)
    setInsertsOn(mtProject.values.saturationType == kSatInserts);
    if (s_windowOpen)
    {
        if (plugUiShiftHeld()) enterSafe("Safe mode: Shift at power on");
        if (now() - s_bootMs < kKeyWindowMs) return;   // nothing loads before the key window closed
        s_windowOpen = false;
    }
    for (int k = 0; k < kSlots; k++)
    {   // a plugin refused for room loads once the other insert leaves it room (another pick, None, a missing or failed one)
        Slot& s = s_slots[k];
        if (s.state == SlotState::kNoRoom && !s.pending && s_pair.retry(k)) s.pending = true;
    }
    bool openLoaded = false;   // one load that comes from a project load per pass (plug_defer.h)
    for (int k = 0; k < kSlots; k++)
    {
        Slot& s = s_slots[k];
        if (!s.pending) continue;
        if (s.manual)
        {   // a pick on the Inserts page: its own short debounce
            if (now() - s_pickMs >= kDebounceMs) apply(k);
        }
        else if (!openLoaded && s_openGate.ready(now()))
        {
            apply(k);
            s_openGate.took(now());
            openLoaded = true;
        }
    }
    if (s_markerSet && now() - s_markerMs >= kMarkerMs)
    {
        s_fs->remove(kMarker);
        s_markerSet = false;
    }
#ifdef FEATURE_SYNTH_OPEN
    synthService();   // ABI 1.2: the synth engines' main thread work (card waves), rate limited inside
#endif
}

// A clean reboot (the console's reboot, resetMCU) or the power off: the marker of a staggered insert start that this session still
// holds (kMarkerMs = 3 s after the start, and the starts are spread over seconds after a project load) is not a crash, the next
// boot would read it as one and enter safe mode. A fault or an emergency restart never gets here, its marker stays.
void cleanShutdown()
{
    if (!s_fs || !s_markerSet) return;
    s_fs->remove(kMarker);
    s_markerSet = false;
}

}   // namespace plug

#ifndef FEATURE_SYNTH_OPEN
// Tracker+ and Mini (P6): the insert host without the synth engine plugins (plug_synth.cpp and the FlexNVM bank are MK66 only, the IMX
// engine plugins are P7). The core calls of the engine side see an empty library: no engine to install, no card logo, no cycle view.
#include "displayStructs.h"

namespace plug
{
#ifdef PLATFORM_IMX
void imxWavesBoot();
void sampleStateReset();   // below: the sample engine types and the quiet flag (SDRAM, so never constructed)
#endif
void synthBoot(FileSystem* fs)
{
    useFs(fs);
#ifdef PLATFORM_IMX
    imxWavesBoot();   // review 2.1 R2-2: the wave list is SDRAM noinit, its `built` was garbage after a cold boot and stale after a warm one
    sampleStateReset();
#endif
}

bool synthView(const polysynth::open::EngineDef*, const float*, int, int8_t*, int)
{
    return false;
}
}   // namespace plug

#ifdef PLATFORM_IMX
const strBitmap* synthCardLogoAt(int id);   // core/synth/Synth.cpp: the card logos of the stock IMX list (P7)

// PLUG_EXT_FILES of the IMX synth engine plugins (parity R4 row 7, plug_files_imx.h): the /Waves list of plug_files.h, the platform's single
// directory walker and one file at a time over the plugin host's card (s_fs). The list is 57 KB of SDRAM, built by the first files call
// of a session (the same rule as the MK66, plug_synth.cpp)
#include "plug_files.h"
#include "open_load.h"
#include "plug_files_imx.h"

namespace plug
{
namespace
{
static_assert(std::is_trivially_default_constructible_v<WaveList>, "SDRAM: no static constructor");
__NOINIT(EXTERNAL_RAM) WaveList s_imxWaves;

struct ImxWaveFs
{
    FileSystem::FileHandle f{};
    bool dirOpen(const char* p) { return s_fs->nesDir_open(p); }
    bool dirNext(char* name, bool& isDir, bool& hidden)
    {
        uint8_t d = 0, h = 0;
        uint32_t size = 0;
        if (!s_fs->nesDir_readItem(name, &d, &h, &size)) return false;
        isDir = d != 0;
        hidden = h != 0;
        return true;
    }
    void dirClose() { s_fs->nesDir_close(); }
    bool open(const char* p)
    {
        auto [ok, h] = s_fs->openFile(p, FileSystem::FileOpenMode::kRead);
        f = h;
        return ok;
    }
    int read(void* dst, int n) { return int(s_fs->readFile(dst, size_t(n), f)); }
    bool seek(uint32_t pos) { return s_fs->seekFile(pos, f); }
    void close() { s_fs->closeFile(f); }
};

#if defined(UI_SHOT_HOST)
WavePin s_pin[3];
#else
__attribute__((section(".data.$RAM3"))) WavePin s_pin[3] = {};   // 156 B, out of the DTC (Mini has 48 B left there)
#endif

}   // namespace

// synthBoot: the list is built again at its first use this session (the MK66 clears its own in plug_synth.cpp synthBoot)
void imxWavesBoot()
{
    s_imxWaves.clear();
}

namespace
{
const WaveList* imxWaves()
{
    if (!s_imxWaves.built)
    {
        ImxWaveFs fs;
        waveBuild(fs, s_imxWaves);
    }
    return &s_imxWaves;
}
}   // namespace

WavePin* imxWavePin(int part) { return part >= 0 && part < 3 ? &s_pin[part] : nullptr; }

namespace
{
// SDRAM (the Mini has a few bytes of SRAM_DTC left), never constructed: synthBoot clears them before the synth starts
__NOINIT(EXTERNAL_RAM) int16_t s_sampleTypes[8];   // kSampleEngine: the engine types that load samples this session, 0 = free (no type id 0)
__NOINIT(EXTERNAL_RAM) bool s_sampleQuiet;         // kSampleQuiet: the next failing kSampleLoad stays quiet
}   // namespace

void sampleStateReset()
{
    for (int16_t& t : s_sampleTypes)
    {
        t = 0;
    }
    s_sampleQuiet = false;
}

// Synth_auto_imx.inc has the real one (the Patch FX bank), a build without it never holds a pin
__attribute__((weak)) bool imxPinHeld(int)
{
    return false;
}

bool imxSampleType(int typeId)
{
    for (int16_t t : s_sampleTypes)
        if (t && t == typeId) return true;
    return false;
}

int32_t imxFiles(uint32_t op, uint32_t a, uint32_t b, void* buf, uint32_t n, const char* path)
{
    if (op == kSampleEngine)
    {
        for (int16_t& t : s_sampleTypes)
        {
            if (t == int16_t(a)) return 0;
            if (!t)
            {
                t = int16_t(a);
                return 0;
            }
        }
        return 0;
    }
    if (op == kSampleQuiet)
    {
        s_sampleQuiet = true;
        return 0;
    }
    if (op == kSamplePin)
    {   // no card access: the pin is the patch's (field 101), the read is kSampleLoad's
        const int param = int((a >> 8) & 0xFFFu), value = int(a >> 20);
        if (b == kSampleLabel)
        {
            // the part on screen first (the patch editor formats the values of mtProject's last used instrument): two parts with the same
            // value pinned to two files each name their own file. Then any part, for a page that formats another part's patch
            const int shown = int(mtProject.values.lastUsedInstrument) - int(SYNTH_INSTRUMENTS_START_IDX);
            for (int k = -1; k < 3; k++)
            {
                const int part = k < 0 ? shown : k;
                const WavePin* p = imxWavePin(part);
                if (!p) continue;
                if (value > 0 && p->path[0] && p->param == param && p->index == value && buf && n > strlen(p->path))
                {
                    strcpy(static_cast<char*>(buf), p->path);
                    return int32_t(strlen(p->path));
                }
            }
            return PLUG_FILES_E_NONE;
        }
        WavePin* p = imxWavePin(int(a & 0xFFu));
        if (!p) return PLUG_FILES_E_NONE;
        const bool held = imxPinHeld(int(a & 0xFFu));
        if (b == 1)
        {
            if (held || !path || !path[0] || strlen(path) >= sizeof p->path) return PLUG_FILES_E_NONE;
            p->param = int16_t(param);
            p->index = int16_t(value);
            strcpy(p->path, path);
            return 0;
        }
        if (value > 0 && p->path[0] && p->param == param && p->index == value && buf && n > strlen(p->path))
        {
            strcpy(static_cast<char*>(buf), p->path);
            return int32_t(strlen(p->path));
        }
        if (p->param == param && !held) p->path[0] = 0;   // the value moved on: the stored path is out of date (MK66 open_cold.cpp)
        return PLUG_FILES_E_NONE;
    }
    if (op == kSampleLoad && b == 0 && !s_fs) s_sampleQuiet = false;
    if (!s_fs) return op == kFilesAbsent ? 1 : PLUG_FILES_E_CARD;
    switch (op)
    {
        case kFilesCount: return imxWaves()->n;
        case kFilesName:
        {
            const WaveList* w = imxWaves();
            if (a >= uint32_t(w->n)) return PLUG_FILES_E_NONE;
            if (buf && n) snprintf(static_cast<char*>(buf), n, "%s", w->at(int(a)));
            return int32_t(strlen(w->at(int(a))));
        }
        case kFilesRead:
        {
            ImxWaveFs fs;
            return waveRead(fs, *imxWaves(), a, b, static_cast<int16_t*>(buf), n);
        }
        case kFilesReadPath:
        {
            ImxWaveFs fs;
            return waveReadPath(fs, path, b, static_cast<int16_t*>(buf), n);
        }
        case kFilesNext:
        {
            ImxWaveFs fs;
            return waveNext(fs, s_imxWaves.name, path, static_cast<char*>(buf), n);
        }
        case kFilesAbsent: return imxWaves()->n == 0 ? 1 : 0;
        case kFilesHas: return path && waveListHas(*imxWaves(), path) ? 1 : 0;
        case kSampleLoad:
        case kSampleInfo:
        {   // PLUG_EXT_SAMPLE on IMX (PlugSynthVoice.cpp holds the slices): the stored path `path` (field 101, /Waves then the CE root) or else the
            // list entry `a`, with the sample cap, the rate and base note kept for kSampleInfo (the MK66 does the same in plug_synth.cpp smpLoad)
            static uint32_t info;
            const WaveList* w = imxWaves();
            if (op == kSampleInfo) return int32_t(info);
            const char* src = path && path[0] ? path : a < uint32_t(w->n) ? w->at(int(a)) : nullptr;
            int32_t r = PLUG_FILES_E_NONE;
            uint32_t rate = 0;
            ImxWaveFs fs;
            if (src == path) r = waveReadPath(fs, path, b, static_cast<int16_t*>(buf), n, kWavesDir, PLUG_SAMPLE_FRAMES, &rate);
            else if (src) r = waveRead(fs, *w, a, b, static_cast<int16_t*>(buf), n, PLUG_SAMPLE_FRAMES, &rate);
            if (r > 0) info = (rate ? rate : 44100u) | sampleBaseNote(src) << 24;
            else if (b == 0 && !s_sampleQuiet) sampleTell(r, src ? src : "Tape file");
            if (b == 0) s_sampleQuiet = false;
            return r;
        }
        default: return PLUG_FILES_E_NONE;
    }
}
}   // namespace plug

// The editor's wave file rows and value text (SynthPatchEditor.cpp waveFileRowHidden, PlugSynthVoice.cpp): the same three answers the MK66 gives
bool polysynth::open::waveFilesAbsent()
{
    return plug::imxFiles(plug::kFilesAbsent, 0, 0, nullptr, 0, nullptr) != 0;
}

bool polysynth::open::waveListName(int index, char* out, size_t cap)
{
    return index >= 0 && out && cap && plug::imxFiles(plug::kFilesName, uint32_t(index), 0, out, uint32_t(cap), nullptr) >= 0;
}
#endif

const strBitmap* bitmapAt(int id)
{
#ifdef PLATFORM_IMX
    return id >= 0 && id < displayBitmapsCount ? &bitmaps[id] : synthCardLogoAt(id);
#else
    return id >= 0 && id < displayBitmapsCount ? &bitmaps[id] : nullptr;
#endif
}

void synthModelTick()
{
}
#endif

#endif   // FEATURE_PLUG_HOST
