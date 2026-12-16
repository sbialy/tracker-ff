// Synth engine plugins (FEATURE_PLUG_HOST): the library, the FlexNVM cache and the ISynthEngine adapter. See plug_host.h,
// plug_bank.h (bank layout, installed.txt, power cut rules) and synth-open/plug/README.md.
//
// Library: every PLUG_KIND_SYNTH file in /Plugins/Synth whose manifest carries its numbers (build_plug.py --synth) is
// in the shim's engine list from boot, installed or not (synthBoot, before Synth::init): an EngineDef per library entry that
// never moves, with the name and type and, while the engine is not attached, no parameters and no engine (the shim's "missing"
// placeholder: a part on it is silent, its files are never rewritten). The FlexNVM bank is a cache of the library: synthEnsure
// installs an engine when a part needs it (Synth::setInstrumentType, the project load), evicting the least recently used ones
// no part needs. Attaching copies the rw segment's initial bytes from the flash to its place in the SRAM pool (the text was
// rebased for that fixed address at install), zeroes the bss, runs plug_entry and init, checks PLUG_EXT_SYNTH and fills the
// EngineDef. Evicting does the reverse with the audio interrupt off (open::engineGone cuts the parts that still point at it).
// The engine text runs from the flash. /Plugins/synth.txt says what happened.
//
// Logos (plug_logo.h, a cache): an engine's card logo (a .plgi sidecar, else a trailer in its .plg) goes into a
// RAM_G slot when it is wanted: the list images of the first 32 listed engines at the end of plug::boot, the ones around the picker's
// selection when it moves (synthLogoPrefetch), the editor image when the patch editor opens (synthLogoBitmap). Least recently used
// slots are reused, so the number of engines is not limited by RAM_G.
#if defined(FEATURE_PLUG_HOST) && defined(FEATURE_SYNTH_OPEN)   // the FlexNVM engine host, MK66 only (IMX: inserts alone, P6)

#include "plug_host.h"
#include "log.h"
#include "plug_bank.h"
#include "plug_files.h"
#include "sample_slot.h"
#include "plug_logo.h"
#include "plug_work.h"
#include "plug/plug_chord.h"
#include "plug_cpu_rules.h"
#include "SynthVaryRule.h" // synthvary::g_moduleCpuRule (ABI 1.5 cpu_rules)

#include "DisplayDriver.h"
#include "Platform.h"
#include "displayStructs.h"
#include "cr_section_macros.h"
#include "interruptsControl.h"
#include "open_engine.h"
#include "open_load.h"

#include <atomic>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <type_traits>

namespace plug
{

namespace
{
using namespace ot::audio;
using polysynth::open::EngineDef;

static_assert(sizeof(polysynth::open::ParamDef) == sizeof(plug_synth_param) &&
                offsetof(polysynth::open::ParamDef, enumNames) == offsetof(plug_synth_param, enum_names),
              "ParamDef is plug_synth_param");
static_assert(sizeof(polysynth::open::SectionDef) == sizeof(plug_synth_section), "SectionDef is plug_synth_section");
static_assert(sizeof(polysynth::open::MacroDef) == sizeof(plug_synth_macro) &&
                offsetof(polysynth::open::MacroDef, targets) == offsetof(plug_synth_macro, targets),
              "MacroDef is plug_synth_macro");
static_assert(int(polysynth::open::Fmt::kPan) == PLUG_FMT_PAN && int(polysynth::open::Fmt::kUnit) == PLUG_FMT_UNIT &&
                PLUG_FMT_COUNT == 16 && int(polysynth::open::CurveKind::kPower) == PLUG_CURVE_POWER,
              "the shim's formats and curves are PLUG_FMT_* and PLUG_CURVE_*");
// Sections of a plugin engine. Nothing is sized by it (the editor keeps them in a vector), it only bounds what the host walks.
// PHZ has 10, the most of any engine
constexpr uint32_t kSynthSectionMax = 10;
// sizeof(plug_ext_synth) of ABI 1.1: every field up to set_send_tap. 1.2 added service and view behind it
constexpr uint32_t kSynthExt11 = offsetof(plug_ext_synth, service);
static_assert(sizeof(void*) != 4 || kSynthExt11 == 25 * 4, "the ABI 1.1 plug_ext_synth is 100 bytes on the device");
constexpr uint32_t kLayout = PLUG_SYNTH_LAYOUT(sizeof(SynthVoice), sizeof(SynthParams), sizeof(SynthNote), sizeof(SynthSlotScratch));

constexpr const char* kSynthDir = "/Plugins/Synth";
constexpr const char* kIndexPath = "/Plugins/installed.txt";
constexpr const char* kStatusPath = "/Plugins/synth.txt";
// "<stored> <name>" of every plugin engine this firmware has listed on this card: a project whose engine's plugin is gone later
// shows "Missing: <name>" (open::missingName), not only the number. Written at boot when a new engine shows up.
constexpr const char* kNamesPath = "/Plugins/names.txt";
// rw + bss of the installed engines. CHIP 4,200 B (its 12 voice objects, 276 B each, in the bss: they are hot state, SDRAM would cost
// 20 to 30 cycles per access), JU6 1,648 B (its chorus lines), the other 11 112 to 168 B each: all 13 together 7,176 B
// in all, so every engine of the library keeps its own rw range and the pool never decides what is evicted (only the flash does). It was
// 3,072 B while CHIP was built in (the 12 shipped plugins needed 2,976 B). The worst 3 at once need 6,016 B (CHIP, JU6 and one of 168 B) and
// the 3 plus the one being picked 6,184 B, so a pool of 6,656 B would still do but then hold CHIP, JU6 and a few others only, and
// picking a 5th engine could rewrite the flash (plug_bank_test prints both). 7,680 B costs 4,608 B of SRAM heap over 3,072 B.
constexpr uint32_t kPoolBytes = 7680;
// one engine's image + bss while it is rebased for the flash (SDRAM, not flash: an engine of 8 sectors still fits the bank). 35,840 B (35 KiB)
// since 2.1.0, 3 KiB over the 8 sectors (it was 33,792 B up to 2.0.x and 1.4.x: ALCO 1.1.3 is 33,776 B, 16 B under that). The FlexNVM bank and so
// this buffer exist on the original Tracker only (plug_synth.cpp is not linked into Tracker+ and Mini, whose engines run from the 36,864 B SDRAM code
// slots, plug_load.h kImxSynthSlotBytes): an engine over that slot installs here but does not run on Tracker+ and Mini, so 36,864 B is the ceiling of
// a shared engine. An engine over 33,792 B fails install on 2.0.x and older (err 13 in synth.txt), see docs/plugin_sdk.md
constexpr uint32_t kStageBytes = 35840;

__attribute__((aligned(8))) uint8_t s_pool[kPoolBytes];
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(8))) uint8_t s_bstage[kStageBytes];
// The engines' work memory (PLUG_EXT_SYNTH work_bytes: PLK's 8,772 B delay line pool), SDRAM, so no engine takes internal
// heap. plug_work.h: a block per library entry, taken at its first attach (zeroed at every attach), parked across an eviction,
// given back only when another engine needs the room and no part plays this one (earlier hosts kept it until the next boot).
// 20 KB since ALCO 1.1.0 (wave mode and 16 extension blocks, 6,216 B): PLK (8,772), ALCO (6,216) and 8-Type (1,544) in the
// three parts at once need 16,536 B with the 8 B rounding, four engines at most 17,640 B (crosscheck.sh). It was 18 KB for ABI 1.4
constexpr uint32_t kWorkBytes = 20480;
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(8))) uint8_t s_work[kWorkBytes];
__NOINIT(EXTERNAL_RAM) WorkArena<kLibMax> s_arena;   // the table (reset at boot, synthBoot)
uint32_t s_workPacks, s_workRestarts, s_workReleases;
__NOINIT(EXTERNAL_RAM) uint8_t s_sec[kBankSector];
__NOINIT(EXTERNAL_RAM) char s_btext[32768];  // synth.txt (two lines per engine, about 130 B), also names.txt at boot
__NOINIT(EXTERNAL_RAM) char s_itext[2048];   // installed.txt
__NOINIT(EXTERNAL_RAM) Bank s_bank;
__NOINIT(EXTERNAL_RAM) Bank s_bankWork[2];   // bankInstall's plan and journal (main loop only, as every bankInstall call)
__NOINIT(EXTERNAL_RAM) IndexEntry s_sidx[kLibMax];
__NOINIT(EXTERNAL_RAM) BankWant s_bwant[kLibMax];   // synthBoot: what the library wants of the bank (bankOpen)
__NOINIT(EXTERNAL_RAM) ScanStats s_sscan;
FileSystem* s_sfs;
int s_sn;            // library entries (the scan of /Plugins/Synth)
bool s_safe;         // the crash marker was there at boot: no engine is attached this session
bool s_legacyOn;     // /Plugins/nvm-legacy was there at boot
bool s_uiUp;
DisplayDriver* s_dd;  // the FT812 (synthLogos), the logo cache writes RAM_G through it
LogoCache s_logo;     // the RAM_G logo slots (plug_logo.h)
BankOpenStatus s_open;
uint32_t s_tick;     // last use clock (LRU)
static_assert(kLibMax >= polysynth::open::kPlugStoredLast - polysynth::open::kPlugStoredFirst + 1,
              "the library can list an engine for every plugin stored number");
// Logo bitmap ids (bitmapAt): kPlugLogoFirst is the editor image of the engine the patch editor shows (s_editorK, the label keeps a
// uint8_t bitmapIndex), kPlugLogoFirst + 1 + k the list image of entry k (the model list keeps int ids)
static_assert(kPlugLogoFirst <= 255, "the editor logo id fits the label's uint8_t bitmapIndex");
int s_editorK = -1;
extern "C" volatile uint32_t systick_millis_count;
extern "C" volatile uint32_t ff_audio_late;      // output_i2s.cpp: audio blocks held off or written too late
extern "C" volatile uint32_t ff_audio_gap_max;   // the longest gap between two audio blocks (DWT)
constexpr const char* kLegacyPath = "/Plugins/nvm-legacy";   // A/B tests: flash commands the 1.2.0 way (plug_nvm.cpp)

// The ISynthEngine of a library engine: every call goes to its PLUG_EXT_SYNTH function (audio context, as built in). x is null
// while the engine is not attached: the calls do nothing (render ends the voice), nothing runs from the flash.
class PlugSynth final : public ISynthEngine
{
  public:
    explicit PlugSynth(int32_t type, const char* n) : t(type), nm(n) {}
    const plug_ext_synth* volatile x = nullptr;
    const int32_t t;
    const char* const nm;
    int32_t id() const override { return t; }
    const char* name() const override { return nm; }
    void prepare(SynthSlotScratch& sc, const SynthParams& p) override
    {
        const plug_ext_synth* e = x;
        if (e && e->prepare) e->prepare(&sc, &p);
    }
    void slotReset(SynthSlotScratch& sc) override
    {
        const plug_ext_synth* e = x;
        if (e && e->slot_reset) e->slot_reset(&sc);
    }
    void setTempo(float bpm) override
    {
        const plug_ext_synth* e = x;
        if (e && e->set_tempo) e->set_tempo(bpm);
    }
    bool setSendTap(int slot, float* d, float* r, float gd, float gr) override
    {
        const plug_ext_synth* e = x;
        return e && e->set_send_tap && e->set_send_tap(slot, d, r, gd, gr);
    }
    void noteOn(SynthVoice& v, const SynthParams& p, const SynthNote& n) override
    {
        const plug_ext_synth* e = x;
        if (e) e->note_on(&v, &p, &n);
    }
    void noteOff(SynthVoice& v, const SynthParams& p) override
    {
        const plug_ext_synth* e = x;
        if (e) e->note_off(&v, &p);
    }
    bool render(SynthVoice& v, const SynthParams& p, float g0, float gInc, float* l, float* r) override
    {
        const plug_ext_synth* e = x;
        return e && e->render(&v, &p, g0, gInc, l, r) != 0;
    }
    bool slotPost(int slot, SynthSlotScratch& sc, const SynthParams& p, float* l, float* r) override
    {
        const plug_ext_synth* e = x;
        return e && e->slot_post && e->slot_post(slot, &sc, &p, l, r);
    }
};

// One library entry: its file (s_sidx), its definition (stable, the registry and the list point at it) and its state
struct Lib
{
    char name[9];
    int8_t listed;      // 1 in the engine list, 0 not (no numbers in the manifest, numbers taken, bad name)
    int8_t err;         // 0, else the last attach (1..8) or install (10 + BankErr) error, 9 no numbers, 11.. see synth.txt
    bool attached;
    LogoState logo;     // what the card holds for its logo (probed on the first load)
    int8_t chord, mode; // PLUG_EXT_CHORD of the attached engine: its Chord and Chord Mode parameters, -1 none (placeholder clears them)
    int8_t strum;       // its Strum parameter (the tail field), -1 none
    uint32_t used;      // last use (s_tick)
};
// The tables of the library entries are in the SDRAM (260 B per entry with s_sidx and s_bwant), so the internal RAM does not
// grow with the library. Raw storage, constructed at boot (synthBoot): no static constructor may touch the SDRAM (f563f27), and a
// global PlugSynth (virtual destructor) or EngineDef (member initialisers) would need one. The audio interrupt reaches an attached
// engine through its EngineDef and PlugSynth (a few reads per part and block).
static_assert(std::is_trivially_default_constructible_v<Lib>, "SDRAM: no static constructor");
__NOINIT(EXTERNAL_RAM) Lib s_lib[kLibMax];
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(alignof(EngineDef)))) uint8_t s_defRaw[kLibMax][sizeof(EngineDef)];
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(alignof(PlugSynth)))) uint8_t s_eng[kLibMax][sizeof(PlugSynth)];
__NOINIT(EXTERNAL_RAM) const plug_ext_synth* s_xs[kLibMax];   // restartMoved: the engines that start again
inline PlugSynth& eng(int k)
{
    return *reinterpret_cast<PlugSynth*>(s_eng[k]);
}
inline EngineDef& def(int k)
{
    return *reinterpret_cast<EngineDef*>(s_defRaw[k]);
}

// ABI 1.5 cpu_rules (plug_abi.h): the rules of an attached engine, copied out of its flash into this side table (not into EngineDef or
// ParamDef: their layout is the engines' and static_asserted above). A pool of a few slots, the parts that play an engine are 3 (4 during
// a switch). A full pool or a module without rules leaves the engine on the host table (SynthVaryRule.h cpuRule). Filled by start() with
// the rules that passed the checks, freed by placeholder (detach and a failed attach)
constexpr int kCpuSlots = 12;
using CpuSlot = CpuRuleTable;
static_assert(std::is_trivially_default_constructible_v<CpuSlot>, "SDRAM: no static constructor");
__NOINIT(EXTERNAL_RAM) CpuSlot s_cpu[kCpuSlots];

void cpuDrop(int k)
{
    for (CpuSlot& c : s_cpu)
        if (c.k == k) c.k = -1;
}

// The last installs, for synth.txt
struct Install
{
    char file[kBankFileLen];
    int err, evicted, commands, erases;
    uint32_t ms, cmdMs;
    uint32_t late, gapUs, maskUs, leadOk, leadShort, noAudio, leadMin, waitUs;   // install-crackle: what the audio saw during the install
};
Install s_log[8];
int s_logN;

// ------------------------------------------------------------------------------------------------ bank adapters
struct NvmFlash
{
    int commands = 0;
    const uint8_t* at(uint32_t off) { return reinterpret_cast<const uint8_t*>(kBankRun + off); }
    bool erase(uint32_t off)
    {
        commands++;
        return nvmErase(off);
    }
    bool program(uint32_t off, const uint8_t* d)
    {
        commands++;
        return nvmProgram(off, d);
    }
};

int libOf(const BankEntry& e);   // the library entry of the same file (uid and crc), -1 none

struct SdIo
{
    // after moving back an interrupted replace's installed.txt.bak (writeText). -1 for no file and for a card error alike: the
    // boot then writes nothing back, and the bank is a cache (an engine it forgets is installed again from its .plg)
    int readIndex(char* b, int cap) { return readText(kIndexPath, b, cap); }
    bool writeIndex(const char* t, int n) { return writeText(kIndexPath, t, n); }
    // the .plg of e, rebased for e's flash and pool addresses, in the stage: text, rw initial bytes, then zeros (bss, padding)
    const uint8_t* image(const BankEntry& e)
    {
        char p[64];
        const int k = libOf(e);
        snprintf(p, sizeof(p), "%s/%s", kSynthDir, bankFile(e, k >= 0 ? s_sidx[k].file : nullptr));
        Place pl;
        pl.textDst = s_bstage;
        pl.textLen = kStageBytes;
        pl.textRun = kBankRun + e.off;
        pl.rwRun = e.rwRun;
        pl.run = false;
        Loaded l;
        uint32_t pad = 0;
        if (load(s_sfs, p, pl, PLUG_KIND_SYNTH, l) != kOk || l.hdr.uid != e.uid || l.hdr.crc32 != e.fileCrc || !bankPad(e.len, l.hdr.image_size, pad))
            return nullptr;
        memset(s_bstage + l.hdr.image_size, 0, pad);   // padding: zeros, bss follows the rw bytes
        return s_bstage;
    }
};

int libOf(const BankEntry& e)
{
    for (int k = 0; k < s_sn; k++)
        if (s_sidx[k].uid == e.uid && s_sidx[k].crc == e.fileCrc) return k;
    return -1;
}

int bankOf(int k)
{
    for (int i = 0; i < s_bank.n; i++)
        if (s_bank.e[i].uid == s_sidx[k].uid && s_bank.e[i].fileCrc == s_sidx[k].crc) return i;
    return -1;
}

int libForType(int type)
{
    for (int k = 0; k < s_sn; k++)
        if (s_lib[k].listed && def(k).typeId == type) return k;
    return -1;
}

// ------------------------------------------------------------------------------------------------ attach
inline bool in(const void* p, uintptr_t lo, uint32_t n)
{
    return uintptr_t(p) - lo < n;
}

inline bool fn(const void* f, uintptr_t lo, uint32_t n, bool need)
{
    return f ? (uintptr_t(f) & 1u) && in(reinterpret_cast<const void*>(uintptr_t(f) & ~1u), lo, n) : !need;
}

// Everything the shim, the editor and the patch files will read from the extension: inside the engine's text (its rw for the
// extension struct itself), counts and indices in range, the shim's formats only
bool checkSynth(const plug_ext_synth* x, uintptr_t t, uint32_t tn, uintptr_t rw, uint32_t rwn)
{
    // an ABI 1.1 engine ends at set_send_tap: service and view are read only when struct_size covers them (plug_abi.h)
    if (!x || !(in(x, t, tn) || in(x, rw, rwn)) || x->struct_size < kSynthExt11 || x->layout != kLayout) return false;
    const uint32_t np = x->param_count;
    if (!in(x->name, t, tn) || !x->name[0] || strnlen(x->name, 9) > 8 || strchr(x->name, '/') || np > kSynthParamMax ||
        x->section_count > kSynthSectionMax || x->macro_count > 6 || x->max_voices - 1u > 3u || x->volume_param >= int32_t(np) ||
        x->volume_param < -1 || !fn(reinterpret_cast<const void*>(x->note_on), t, tn, true) ||
        !fn(reinterpret_cast<const void*>(x->note_off), t, tn, true) || !fn(reinterpret_cast<const void*>(x->render), t, tn, true))
        return false;
    const void* const opt[] = {reinterpret_cast<const void*>(x->prepare), reinterpret_cast<const void*>(x->slot_reset),
                               reinterpret_cast<const void*>(x->set_tempo), reinterpret_cast<const void*>(x->slot_post),
                               reinterpret_cast<const void*>(x->set_send_tap), reinterpret_cast<const void*>(x->set_work)};
    for (const void* f : opt)
        if (!fn(f, t, tn, false)) return false;
    if ((PLUG_HAS(x, plug_ext_synth, service) && !fn(reinterpret_cast<const void*>(x->service), t, tn, false)) ||
        (PLUG_HAS(x, plug_ext_synth, view) && !fn(reinterpret_cast<const void*>(x->view), t, tn, false)))
        return false;
    if (np && (!in(x->params, t, tn) || !in(x->params + np - 1, t, tn))) return false;
    for (uint32_t i = 0; i < np; i++)
    {
        const plug_synth_param& p = x->params[i];
        if (!in(p.name, t, tn) || p.fmt >= PLUG_FMT_COUNT || p.curve >= PLUG_CURVE_COUNT || !(p.max >= p.min)) return false;
        if (p.fmt == PLUG_FMT_ENUM)
        {
            const uint32_t ne = uint32_t(p.max) + 1u;
            // ABI 1.2: up to 128 names (the Chord parameter of a paraphonic engine has 68), ABI 1.1 hosts took 65
            if (p.min != 0.0f || p.max > 127.0f || !in(p.enum_names, t, tn) || !in(p.enum_names + ne - 1, t, tn)) return false;
            for (uint32_t k = 0; k < ne; k++)
                if (!in(p.enum_names[k], t, tn)) return false;
        }
        else if (p.enum_names && (!in(p.enum_names, t, tn) || !in(p.enum_names[0], t, tn)))
            return false;   // a wave file parameter's word for 0 (open_cold.cpp waveLabel), the only use of names on a number
    }
    if (x->section_count && (!in(x->sections, t, tn) || !in(x->sections + x->section_count - 1, t, tn))) return false;
    for (uint32_t s = 0; s < x->section_count; s++)
    {
        const plug_synth_section& c = x->sections[s];
        if (!in(c.name, t, tn) || !in(c.short_name, t, tn) || (c.count && (!in(c.ids, t, tn) || !in(c.ids + c.count - 1, t, tn))))
            return false;
        for (uint32_t k = 0; k < c.count; k++)
            if (c.ids[k] >= np) return false;
    }
    if (x->macro_count && (!in(x->macros, t, tn) || !in(x->macros + x->macro_count - 1, t, tn))) return false;
    for (uint32_t m = 0; m < x->macro_count; m++)
    {
        const plug_synth_macro& c = x->macros[m];
        if (!in(c.name, t, tn) || c.count > 2 || (c.count && c.targets[0].param >= np) || (c.count > 1 && c.targets[1].param >= np))
            return false;
    }
    return true;
}


// PLUG_EXT_CHORD (ABI 1.2): the answer of an engine that checkSynth passed. Inside its text or rw, both indices in range and
// different, the Chord parameter an enum or an integer of PLUG_CHORD_COUNT_V1 to PLUG_CHORD_COUNT values, Chord Mode an enum or integer from 0 with
// at least Poly and Para. An engine of an older table is accepted too, any Chord enum from PLUG_CHORD_COUNT_V1 (68) values up to PLUG_CHORD_COUNT: a chord value past its enum is then
// played by the host as plain notes (ChordParams::last). Anything else and the engine plays every chord the stock way (one note-on per chord note).
bool checkChord(const plug_ext_chord* c, const plug_ext_synth* x, uintptr_t t, uint32_t tn, uintptr_t rw, uint32_t rwn)
{
    // the strum tail is optional: an ABI 1.2 engine built before it answers 12 B
    if (!c || !(in(c, t, tn) || in(c, rw, rwn)) || c->struct_size < offsetof(plug_ext_chord, strum_param)) return false;
    const uint32_t np = x->param_count;
    if (c->param_index >= np || c->mode_param >= np || c->param_index == c->mode_param) return false;
    const plug_synth_param& ch = x->params[c->param_index];
    const plug_synth_param& md = x->params[c->mode_param];
    const bool chOk = (ch.fmt == PLUG_FMT_ENUM || ch.fmt == PLUG_FMT_INT) && ch.min == 0.0f &&
                      ch.max >= float(PLUG_CHORD_COUNT_V1 - 1) && ch.max <= float(PLUG_CHORD_COUNT - 1) && ch.max == float(int(ch.max));
    const bool mdOk = (md.fmt == PLUG_FMT_ENUM || md.fmt == PLUG_FMT_INT || md.fmt == PLUG_FMT_ON_OFF) && md.min == 0.0f && md.max >= 1.0f;
    return chOk && mdOk;
}

// The Strum tail of an answer checkChord passed: an integer parameter from -63 to 63, else none (the chords sound unstrummed)
int8_t chordStrum(const plug_ext_chord* c, const plug_ext_synth* x)
{
    if (c->struct_size < sizeof(plug_ext_chord) || c->strum_param >= x->param_count || c->strum_param == c->param_index ||
        c->strum_param == c->mode_param)
        return -1;
    const plug_synth_param& st = x->params[c->strum_param];
    return st.fmt == PLUG_FMT_INT && st.min == -63.0f && st.max == 63.0f ? int8_t(c->strum_param) : int8_t(-1);
}

// Copy the rules of x (ABI 1.5, struct_size covers them, the table inside the engine's text): an entry whose param is not below
// param_count or whose kind is unknown is dropped, a table of more than PLUG_CPU_RULES_MAX or outside the text is ignored whole
void cpuStore(int k, const plug_ext_synth* x, uintptr_t t, uint32_t tn)
{
    cpuDrop(k);
    const bool inText = PLUG_HAS(x, plug_ext_synth, cpu_rule_count) && x->cpu_rules && x->cpu_rule_count <= PLUG_CPU_RULES_MAX &&
                        x->cpu_rule_count && in(x->cpu_rules, t, tn) && in(x->cpu_rules + x->cpu_rule_count - 1, t, tn);
    CpuSlot* c = nullptr;
    for (CpuSlot& s : s_cpu)
        if (s.k < 0)
        {
            c = &s;
            break;
        }
    if (!c || !cpuRulesCopy(*c, x, inText)) return;
    c->k = int16_t(k);
}

// synthvary::g_moduleCpuRule: the rules the attached engine of type typeId declares for the parameter `name` (a CAP and a MASK rule
// of the same param both count). False = the module has none for it, the host table answers
bool moduleCpuRule(int typeId, const char* name, float* cap, uint32_t* mask)
{
    for (const CpuSlot& c : s_cpu)
    {
        if (c.k < 0 || !s_lib[c.k].attached || s_sidx[c.k].synthType != typeId) continue;
        const EngineDef& d = def(c.k);
        return cpuRulesFind(c, reinterpret_cast<const plug_synth_param*>(d.params), d.paramCount, name, cap, mask);
    }
    return false;
}

// The definition of an engine that is not attached: its name and type only, as the shim's missing placeholder
void placeholder(int k)
{
    cpuDrop(k);
    s_lib[k].chord = s_lib[k].mode = s_lib[k].strum = -1;
    EngineDef& d = def(k);
    d.params = nullptr;
    d.paramCount = 0;
    d.sections = nullptr;
    d.sectionCount = 0;
    d.macros = nullptr;
    d.macroCount = 0;
    d.volumeParam = -1;
    d.maxVoices = polysynth::open::kMaxVoicesPerInstrument;
    d.slotFx = false;
    d.monoOut = false;
    d.inst = nullptr;
}

// Runs the installed engine k from its first byte: its rw initial bytes and zero bss, plug_entry, init, the extension and its numbers.
// Nothing is published. 0, else 1 entry refused the host, 2 descriptor, 3 init, 4 extension, 7 not installed, 8 the extension's
// numbers or name are not the manifest's
int start(int k, const plug_ext_synth** out)
{
    const int bi = bankOf(k);
    if (bi < 0) return 7;
    const BankEntry& e = s_bank.e[bi];
    const uintptr_t t = kBankRun + e.off;
    uint8_t* const rw = reinterpret_cast<uint8_t*>(e.rwRun);
    const uint32_t init = e.len - e.text;   // rw initial bytes and the zero padding
    memcpy(rw, reinterpret_cast<const void*>(t + e.text), init);
    memset(rw + init, 0, e.rwLen - init);
    *reinterpret_cast<volatile uint32_t*>(0x4000D000) = 0;   // the K66 system MPU lets the core fetch anywhere (as load())
    syncCode();
    const plug_desc* d = reinterpret_cast<plug_entry_fn>((t + e.entry) | 1u)(hostTable(), (PLUG_ABI_MAJOR << 16) | PLUG_ABI_MINOR);
    if (!d) return 1;
    if (checkDesc(d, t, e.text, PLUG_KIND_SYNTH) != kOk) return 2;
    static uint64_t inst;   // a synth engine has no instance: init gets 8 bytes it may ignore
    if (d->init(&inst, hostTable()) != 0) return 3;
    const plug_ext_synth* x =
      fn(reinterpret_cast<const void*>(d->query), t, e.text, true) ? static_cast<const plug_ext_synth*>(d->query(PLUG_EXT_SYNTH)) : nullptr;
    if (!checkSynth(x, t, e.text, e.rwRun, e.rwLen)) return 4;
    const plug_ext_chord* c = static_cast<const plug_ext_chord*>(d->query(PLUG_EXT_CHORD));   // an ABI 1.1 engine answers NULL
    const bool chordOk = checkChord(c, x, t, e.text, e.rwRun, e.rwLen);
    s_lib[k].chord = chordOk ? int8_t(c->param_index) : int8_t(-1);
    s_lib[k].mode = chordOk ? int8_t(c->mode_param) : int8_t(-1);
    s_lib[k].strum = chordOk ? chordStrum(c, x) : int8_t(-1);
    const IndexEntry& ix = s_sidx[k];
    if (x->stored != ix.synthStored || x->patch_engine != ix.synthPatch || x->type_id != ix.synthType ||
        strncmp(x->name, s_lib[k].name, sizeof(s_lib[k].name)) != 0)
        return 8;
    cpuStore(k, x, t, e.text);
    *out = x;
    return 0;
}

// The engine types synthEnsure was asked for (they must be there after it) and the part's old one (kept when possible)
struct Need
{
    const int* want;
    int nWant;
    const int* keep;
    int nKeep;
};

bool contains(const int* v, int n, int x)
{
    for (int i = 0; i < n; i++)
        if (v[i] == x) return true;
    return false;
}

void detach(int k);

// Hands the work block of entry j to its engine: zeroed, set_work (after init, before any audio call, as the ABI says)
inline void giveWork(int j, const plug_ext_synth* x)
{
    uint8_t* const w = s_work + s_arena.off[j];
    memset(w, 0, s_arena.len[j]);
    x->set_work(w, x->work_bytes);
}

// The arena was packed (plug_work.h workTake): the engines of the m moved blocks run again from their new place. All of them stop
// first (no part reaches them, their voices are cut), only then is any moved block zeroed, so no engine ever runs on a block that
// another one is given. One that does not start again is detached and loses its block (its parts are silent, as after an eviction).
void restartMoved(const int* moved, int m)
{
    s_workPacks++;
    DISABLE_AUDIO_INTERRUPTS();
    for (int i = 0; i < m; i++)
    {
        polysynth::open::engineRestartLocked(&def(moved[i]));
        eng(moved[i]).x = nullptr;
    }
    ENABLE_AUDIO_INTERRUPTS();
    const plug_ext_synth** const xs = s_xs;
    for (int i = 0; i < m; i++)
    {
        xs[i] = nullptr;
        const int j = moved[i];
        const plug_ext_synth* x = nullptr;
        if (start(j, &x) == 0 && x->set_work && workRound(x->work_bytes) <= s_arena.len[j])
        {
            giveWork(j, x);
            xs[i] = x;
            s_workRestarts++;
        }
        else
        {
            s_lib[j].err = 5;
            detach(j);
            s_arena.give(j);
        }
    }
    DISABLE_AUDIO_INTERRUPTS();
    for (int i = 0; i < m; i++)
        if (xs[i])
        {
            eng(moved[i]).x = xs[i];
            polysynth::open::engineRestartedLocked(&def(moved[i]));
        }
    ENABLE_AUDIO_INTERRUPTS();
}

// A block entry k may take: a parked one first (its engine is detached), then an attached engine no part needs, the part's old engine
// last, least recently used first in each group. -1: every block left belongs to an engine that must stay.
int workVictim(int k, const Need& n)
{
    int best = -1;
    long bestRank = 0;
    for (int j = 0; j < s_sn; j++)
    {
        if (j == k || !s_arena.len[j] || contains(n.want, n.nWant, def(j).typeId)) continue;
        const long r = long(s_lib[j].used) + (s_lib[j].attached ? (1L << 29) : 0L) + (contains(n.keep, n.nKeep, def(j).typeId) ? (1L << 30) : 0L);
        if (best < 0 || r < bestRank)
        {
            best = j;
            bestRank = r;
        }
    }
    return best;
}

// 0 attached, else: start()'s errors, 5 no working RAM (no set_work, or the engines that must stay and this one do not fit the
// arena together)
int attach(int k, const Need& n)
{
    const plug_ext_synth* x = nullptr;
    const int r = start(k, &x);
    if (r) return r;
    if (x->work_bytes)
    {   // the engine's working RAM (pools, delay lines), SDRAM arena (plug_work.h), zeroed at every attach
        const uint32_t need = workRound(x->work_bytes);
        if (!x->set_work) return 5;
        if (s_arena.len[k] && s_arena.len[k] < need) s_arena.give(k);   // a parked block too small for this version
        if (!s_arena.len[k])
        {
            auto pick = [&]() { return workVictim(k, n); };
            auto release = [&](int j) {
                detach(j);   // no-op for a parked block, its engine is not attached
                s_arena.give(j);
                s_workReleases++;
            };
            if (!workTake(s_arena, k, need, pick, release, restartMoved)) return 5;
        }
        giveWork(k, x);
    }
    EngineDef& dd = def(k);
    dd.params = reinterpret_cast<const polysynth::open::ParamDef*>(x->params);
    dd.paramCount = int(x->param_count);
    dd.sections = reinterpret_cast<const polysynth::open::SectionDef*>(x->sections);
    dd.sectionCount = int(x->section_count);
    dd.macros = reinterpret_cast<const polysynth::open::MacroDef*>(x->macros);
    dd.macroCount = int(x->macro_count);
    dd.volumeParam = x->volume_param;
    dd.maxVoices = int(x->max_voices);
    dd.slotFx = (x->flags & PLUG_SYNTH_SLOT_FX) && x->slot_post;
    dd.monoOut = false; // the plugin ABI has no mono flag: every module engine is stereo (writes L and R), old modules must keep working
    DISABLE_AUDIO_INTERRUPTS();
    eng(k).x = x;
    dd.inst = &eng(k);
    ENABLE_AUDIO_INTERRUPTS();
    return 0;
}

// Before the engine's flash or rw bytes may change: no part may reach it any more, nothing runs from it. Its work block stays parked
// (s_arena), attach gives it back to the engine, workTake to another one when the room is needed.
void detach(int k)
{
    if (!s_lib[k].attached) return;
    DISABLE_AUDIO_INTERRUPTS();
    polysynth::open::engineGone(&def(k));   // the parts on it: voices cut, no engine (silent until they get a new patch)
    eng(k).x = nullptr;
    placeholder(k);
    ENABLE_AUDIO_INTERRUPTS();
    s_lib[k].attached = false;
}

// Attach with the crash marker around it (plug_host.cpp boot() reads it): a crash in an engine's entry or init means safe mode
// at the next boot
int attachMarked(int k, const Need& n)
{
    const bool had = s_sfs->exists(kMarker);   // an insert's own marker (plug_host.cpp) stays as it is
    if (!had) writeText(kMarker, "synth engines", 13);
    const int r = attach(k, n);
    if (!had) s_sfs->remove(kMarker);
    if (r) placeholder(k);
    s_lib[k].attached = r == 0;
    return r;
}

// ------------------------------------------------------------------------------------------------ status
void status()
{
    char* t = s_btext;
    const int cap = int(sizeof(s_btext));
    uint32_t sectors = 0, rw = 0, wearMax = 0, wearSum = 0;
    for (int i = 0; i < s_bank.n; i++)
    {
        sectors += uint32_t(sectorEnd(s_bank.e[i]) - sectorFirst(s_bank.e[i]));
        rw += s_bank.e[i].rwLen;
    }
    for (int s = 0; s < kBankSectors; s++)
    {
        wearMax = s_bank.wear[s] > wearMax ? s_bank.wear[s] : wearMax;
        wearSum += s_bank.wear[s];
    }
    int listed = 0, attached = 0;
    for (int k = 0; k < s_sn; k++)
    {
        listed += s_lib[k].listed;
        attached += s_lib[k].attached;
    }
    int len = snprintf(t, size_t(cap),
                       "synth library: files %d listed %d installed %d attached %d%s, boot dropped %d stale %d\r\n"
                       "synth bank: sectors %lu of %d, rw pool %lu of %lu B, flash commands since boot %lu\r\n",
                       s_sscan.listed, listed, s_bank.n, attached, s_safe ? " (safe mode: crash marker)" : "", s_open.dropped,
                       s_open.stale, (unsigned long)sectors, kBankSectors, (unsigned long)rw, (unsigned long)kPoolBytes,
                       (unsigned long)nvmCommands());
    for (int k = 0; k < s_sn && len < cap; k++)
    {
        const int bi = bankOf(k);
        len += snprintf(t + len, size_t(cap - len), "%s %s stored %ld %s", s_sidx[k].file, s_lib[k].name, (long)s_sidx[k].synthStored,
                        !s_lib[k].listed ? "not listed" : (s_lib[k].attached ? "attached" : (bi >= 0 ? "installed" : "on card")));
        if (bi >= 0 && len < cap)
            len += snprintf(t + len, size_t(cap - len), " at %lx", (unsigned long)(kBankRun + s_bank.e[bi].off));
        if (len < cap) len += snprintf(t + len, size_t(cap - len), " err %d\r\n", int(s_lib[k].err));
    }
    if (len < cap)
    {
        int parked = 0;
        for (int k = 0; k < s_sn; k++) parked += s_arena.len[k] && !s_lib[k].attached;
        len += snprintf(t + len, size_t(cap - len),
                        "work arena: %lu of %lu B in %d blocks (%d parked), largest gap %lu, high water %lu, most at once %lu, "
                        "released %lu, packed %lu (engines restarted %lu)\r\n",
                        (unsigned long)s_arena.used(), (unsigned long)kWorkBytes, s_arena.blocks(), parked, (unsigned long)s_arena.largestGap(),
                        (unsigned long)s_arena.peak, (unsigned long)s_arena.peakUsed, (unsigned long)s_workReleases, (unsigned long)s_workPacks,
                        (unsigned long)s_workRestarts);
    }
    if (len < cap) len += snprintf(t + len, size_t(cap - len), "wear (erases per sector, max %lu, total %lu):", (unsigned long)wearMax,
                                   (unsigned long)wearSum);
    for (int s = 0; s < kBankSectors && len < cap; s++) len += snprintf(t + len, size_t(cap - len), " %lu", (unsigned long)s_bank.wear[s]);
    if (len < cap) len += snprintf(t + len, size_t(cap - len), "\r\n");
    for (int i = 0; i < s_logN && i < 8 && len < cap; i++)
    {
        const Install& x = s_log[(s_logN - 1 - i) % 8];
        len += snprintf(t + len, size_t(cap - len),
                        "install %s err %d ms %lu (in flash commands %lu) commands %d erases %d evicted %d"
                        " audio late %lu gap max %lu us masked max %lu us erase lead ok %lu short %lu no audio %lu min %lu wait max %lu us%s\r\n",
                        x.file, x.err, (unsigned long)x.ms, (unsigned long)x.cmdMs, x.commands, x.erases, x.evicted,
                        (unsigned long)x.late, (unsigned long)x.gapUs, (unsigned long)x.maskUs, (unsigned long)x.leadOk,
                        (unsigned long)x.leadShort, (unsigned long)x.noAudio, (unsigned long)x.leadMin, (unsigned long)x.waitUs,
                        s_legacyOn ? " legacy" : "");
    }
    static const char* const kSrc[3] = {"text", "sidecar", "trailer"};
    for (int k = 0; k < s_sn && s_uiUp && len < cap; k++)
        if (s_lib[k].listed)
            len += snprintf(t + len, size_t(cap - len), "logo %s %s err %d\r\n", s_sidx[k].file,
                            s_lib[k].logo.probed ? kSrc[s_lib[k].logo.src] : "not read yet", int(s_lib[k].logo.err));
    if (s_uiUp && len < cap)
        len += snprintf(t + len, size_t(cap - len),
                        "logo slots: list %d of %d, editor %d of %d, RAM_G %lu of %lu B, card loads %lu (%lu ms, max %lu ms)\r\n",
                        s_logo.resident(false), kLogoMiniSlots, s_logo.resident(true), kLogoMedSlots,
                        (unsigned long)(kLogoMedRamG + kLogoMedSlots * kLogoMedBytes - kLogoRamG), (unsigned long)(kLogoRamGEnd - kLogoRamG),
                        (unsigned long)s_logo.loads, (unsigned long)s_logo.loadMs, (unsigned long)s_logo.loadMsMax);
    writeText(kStatusPath, t, len < cap ? len : cap - 1);
}

// Installs (when needed) and attaches library entry k. want / keep: as synthEnsure
bool loadEngine(int k, const int* want, int nWant, const int* keep, int nKeep)
{
    if (s_safe || safeStart())   // the crash marker, or Shift held at power on (review 2.1 R2-4: the inserts stopped, the engines did not)
    {
        s_lib[k].err = 7;
        LOGEF("syn%d safe", k);
        return false;
    }
    if (bankOf(k) < 0)
    {
        const IndexEntry& x = s_sidx[k];
        BankWant w = {};
        w.uid = x.uid;
        w.version = x.version;
        w.fileCrc = x.crc;
        w.text = x.rwOffset ? x.rwOffset : x.imageSize;
        w.len = x.imageSize;
        w.rwLen = x.imageSize - w.text + x.bssSize;
        w.entry = x.entry;
        snprintf(w.file, sizeof(w.file), "%s", x.file);
        plugUiSynthLoading(s_lib[k].name);
        auto rank = [&](const BankEntry& e) -> long {
            const int j = libOf(e);
            if (j < 0) return 0;   // not in the library any more: first to go
            const int ty = def(j).typeId;
            if (contains(want, nWant, ty)) return -1;
            return long(s_lib[j].used) + (contains(keep, nKeep, ty) ? (1L << 30) : 0L);
        };
        auto onEvict = [&](const BankEntry& e) {
            const int j = libOf(e);
            if (j >= 0) detach(j);
        };
        NvmFlash f;
        SdIo io;
        const uint32_t ms0 = systick_millis_count;
        const uint64_t cy0 = nvmCommandCycles();
        nvmStatsReset();
        const uint32_t late0 = ff_audio_late;
        ff_audio_gap_max = 0;
        const BankInstallStatus st = bankInstall(f, io, w, rank, onEvict, uintptr_t(s_pool), kPoolBytes, s_bank, s_sec, s_itext,
                                                 int(sizeof(s_itext)), s_bankWork);
        // systick stops inside a flash command (interrupts off): the command time is counted from the DWT (90 MHz there)
        const uint32_t cmdMs = uint32_t((nvmCommandCycles() - cy0) / 90000u);
        Install& l = s_log[s_logN++ % 8];
        snprintf(l.file, sizeof(l.file), "%s", x.file);
        l.err = st.err;
        l.evicted = st.evicted;
        l.commands = st.commands;
        l.erases = st.erases;
        l.cmdMs = cmdMs;
        l.ms = (systick_millis_count - ms0) + cmdMs;
        l.late = ff_audio_late - late0;
        l.gapUs = ff_audio_gap_max / 180u;
        l.maskUs = nvmStats().maskMaxCyc / 90u;
        l.leadOk = nvmStats().leadOk;
        l.leadShort = nvmStats().leadShort;
        l.noAudio = nvmStats().noAudio;
        l.waitUs = nvmStats().waitMaxUs;
        l.leadMin = nvmStats().erases ? nvmStats().leadMin : 0;
        if (st.err)
        {
            s_lib[k].err = int8_t(10 + st.err);
            LOGEF("syn%d inst %d", k, int(st.err));
            status();
            return false;
        }
    }
    const int r = attachMarked(k, Need{want, nWant, keep, nKeep});
    s_lib[k].err = int8_t(r);
    LOGEF("syn%d att %d", k, r);
    status();
    return r == 0;
}

}   // namespace

namespace
{
// The names file into the shim's name memory (also on a card without plugins: the projects there may name some)
void namesRead()
{
    char* const t = s_btext;   // free until status() at the end of synthBoot
    const int cap = int(sizeof(s_btext));
    const int len = readText(kNamesPath, t, cap - 1);
    for (int i = 0; i < len;)
    {   // one line: digits, spaces, name
        char* p = t + i;
        int e = i;
        while (e < len && t[e] != '\n' && t[e] != '\r') e++;
        t[e] = 0;
        char* q = p;
        const long st = strtol(p, &q, 10);
        while (*q == ' ') q++;
        if (q != p && *q) polysynth::open::engineNameRemember(int(st), q);
        i = e + 1;
    }
}

// The listed engines into the name memory, the file written back when it learned something
void namesLearn()
{
    char* const t = s_btext;   // free until status() at the end of synthBoot
    const int cap = int(sizeof(s_btext));
    bool learned = false;
    for (int k = 0; k < s_sn; k++)
        if (s_lib[k].listed) learned = polysynth::open::engineNameRemember(s_sidx[k].synthStored, s_lib[k].name) || learned;
    if (learned) writeText(kNamesPath, t, polysynth::open::engineNamesText(t, cap));
}
}   // namespace

// ------------------------------------------------------------------------------------------------ PLUG_EXT_FILES and service (ABI 1.2)
namespace
{
// The /Waves list (plug_files.h): 49 KB of paths plus the folder table, SDRAM, filled at the first files call of a session
static_assert(std::is_trivially_default_constructible_v<WaveList>, "SDRAM: no static constructor");
__NOINIT(EXTERNAL_RAM) WaveList s_waves;
bool s_inService;          // a plug_ext_synth.service call is running: the only time the files functions work
uint32_t s_serviceMs;      // last service round (systick)
constexpr uint32_t kServiceMs = 50;

// plug_files.h's card access on the platform's FileSystem: the single directory walker and one file at a time
struct WaveFs
{
    FileSystem::FileHandle f{};
    bool dirOpen(const char* p) { return s_sfs->nesDir_open(p); }
    bool dirNext(char* name, bool& isDir, bool& hidden)
    {
        uint8_t d = 0, h = 0;
        uint32_t size = 0;
        if (!s_sfs->nesDir_readItem(name, &d, &h, &size)) return false;
        isDir = d != 0;
        hidden = h != 0;
        return true;
    }
    void dirClose() { s_sfs->nesDir_close(); }
    bool open(const char* p)
    {
        auto [ok, h] = s_sfs->openFile(p, FileSystem::FileOpenMode::kRead);
        f = h;
        return ok;
    }
    int read(void* dst, int n) { return int(s_sfs->readFile(dst, size_t(n), f)); }
    bool seek(uint32_t pos) { return s_sfs->seekFile(pos, f); }
    void close() { s_sfs->closeFile(f); }
};

const WaveList* waves()
{
    if (!s_waves.built)
    {
        WaveFs fs;
        waveBuild(fs, s_waves);
    }
    return &s_waves;
}

int32_t filesCount()
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    return waves()->n;
}

int32_t filesName(uint32_t index, char* name, uint32_t cap)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    const WaveList* w = waves();
    if (index >= uint32_t(w->n)) return PLUG_FILES_E_NONE;
    if (name && cap) snprintf(name, cap, "%s", w->at(int(index)));
    return int32_t(strlen(w->at(int(index))));
}

int32_t filesRead(uint32_t index, uint32_t first, int16_t* dst, uint32_t max)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    WaveFs fs;
    return waveRead(fs, *waves(), index, first, dst, max);
}

// By path (the tail of plug_ext_files). Nothing here builds or reads the list: a path is opened as it is, the walker of waveNext uses the
// list's name scratch (the list is never built or read between two steps of one call: service is one thread)
int32_t filesWaveRef(uint32_t part, uint32_t param, char* path, uint32_t cap)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    if (!path || !cap || part >= uint32_t(polysynth::open::kPatchBankParts) || param > 0xFFFFu) return PLUG_FILES_E_NONE;
    const int n = polysynth::open::partWaveRef(int(part), int(param), path, cap);
    return n < 0 ? PLUG_FILES_E_NONE : n;
}

int32_t filesReadPath(const char* path, uint32_t first, int16_t* dst, uint32_t max)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    WaveFs fs;
    return waveReadPath(fs, path, first, dst, max);
}

int32_t filesNextPath(const char* path, char* out, uint32_t cap)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    WaveFs fs;
    return waveNext(fs, s_waves.name, path, out, cap);
}

const plug_ext_files kFiles = {sizeof(plug_ext_files), filesCount, filesName, filesRead, filesWaveRef, filesReadPath, filesNextPath};

// The attached library engine whose definition is d, with its extension, -1 for a built-in or a detached one
int attachedOf(const EngineDef* d, const plug_ext_synth** x)
{
    for (int k = 0; k < s_sn; k++)
        if (&def(k) == d)
        {
            *x = s_lib[k].attached ? static_cast<const plug_ext_synth*>(eng(k).x) : nullptr;
            return *x ? k : -1;
        }
    return -1;
}
}   // namespace

const void* filesQuery()
{
    return &kFiles;
}

// ------------------------------------------------------------------------------------------------ PLUG_EXT_SAMPLE (firmware 2.1.0)
namespace
{
constexpr int kSmpParts = polysynth::open::kPatchBankParts;
// The sample memory: one slice per part, PLUG_SAMPLE_FRAMES int16 (64 KB), SDRAM, 192 KB in all. No internal RAM.
__NOINIT(EXTERNAL_RAM) __attribute__((aligned(8))) int16_t s_smpData[kSmpParts][PLUG_SAMPLE_FRAMES];
// What the audio code reads (get), and what each part has in place: the key (the stored path, or "#<value>" for a list entry with
// no path) and the answer load gave for it. SDRAM, set up at the first load (s_smpUp in the bss).
struct SmpPart
{
    char key[PLUG_FILES_PATH + 8];
    int32_t status;
    uint16_t calls;   // sample_slot.h: the cache hits since a NONE or CARD answer, a retry at kSampleRetryCalls
};
__NOINIT(EXTERNAL_RAM) plug_sample s_smp[kSmpParts];
__NOINIT(EXTERNAL_RAM) SmpPart s_smpPart[kSmpParts];
bool s_smpUp;
uint32_t s_smpSerial;
const plug_sample kNoSample = {nullptr, 0, 0, 60, 0};

void smpUp()
{
    if (s_smpUp) return;
    memset(s_smp, 0, sizeof(s_smp));
    memset(s_smpPart, 0, sizeof(s_smpPart));
    s_smpUp = true;
}

int32_t smpLoad(uint32_t part, uint32_t param)
{
    if (!s_inService || !s_sfs) return PLUG_FILES_E_CONTEXT;
    if (part >= uint32_t(kSmpParts) || param > 0xFFFFu) return PLUG_FILES_E_NONE;
    smpUp();
    // path is also the key of what the part has in place: the stored path, a list entry, "#<value>" past the end of the list, "" for none
    char path[sizeof(SmpPart::key)];
    path[0] = 0;
    int listIdx = -1;   // the list entry the value names when the patch stores no path: read by index, in the root it was listed from
    if (polysynth::open::partWaveRef(int(part), int(param), path, PLUG_FILES_PATH) < 0)
    {   // no stored path (a patch of the list index only, or the value was edited since): the list entry of the value
        path[0] = 0;
        const float* values = nullptr;
        int count = 0;
        const EngineDef* d = polysynth::open::partPatch(int(part), &values, &count);
        const int idx = (d && values && int(param) < count) ? int(values[param] + 0.5f) : 0;
        if (idx > 0)
        {
            const WaveList* w = waves();
            if (idx - 1 < w->n)
            {
                listIdx = idx - 1;
                strcpy(path, w->at(listIdx));   // a list path is shorter than PLUG_FILES_PATH (waveInsert)
            }
            else snprintf(path, sizeof(path), "#%d", idx);   // past the end of the list: missing
        }
    }
    SmpPart& sp = s_smpPart[part];
    const SlotAct act = sampleSlotAct(path, sp.key, sp.status, sp.calls);
    if (act == SlotAct::kKeep)
    {   // a patch loaded since with the same file and no stored path gets it too (the key alone would skip it, finding 8)
        if (listIdx >= 0 && sp.status > 0) polysynth::open::partSetWaveRef(int(part), int(param), path);
        return sp.status;
    }
    // a new pick: the audio code stops reading the slice first (one aligned store, the interrupt never sees it half way)
    plug_sample& out = s_smp[part];
    *static_cast<volatile uint32_t*>(&out.frames) = 0;
    uint32_t rate = 0;
    int32_t r = 0;
    if (path[0] == '#') r = PLUG_FILES_E_NONE;
    else if (listIdx >= 0)
    {   // a list entry keeps its own root: a CE root file is never swapped for a /Waves file of the same name (finding 5)
        WaveFs fs;
        r = waveRead(fs, *waves(), uint32_t(listIdx), 0, s_smpData[part], PLUG_SAMPLE_FRAMES, PLUG_SAMPLE_FRAMES, &rate);
    }
    else if (path[0])
    {
        WaveFs fs;
        r = waveReadPath(fs, path, 0, s_smpData[part], PLUG_SAMPLE_FRAMES, kWavesDir, PLUG_SAMPLE_FRAMES, &rate);
    }
    if (act == SlotAct::kLoad || r > 0) out.serial = ++s_smpSerial;   // a retry that fails again changes nothing the engine sees
    if (r > 0)
    {
        out.data = s_smpData[part];
        out.rate = rate ? rate : 44100u;
        out.base_note = sampleBaseNote(path);
        std::atomic_signal_fence(std::memory_order_release);   // data, rate and base note are in place before frames says so (finding 9)
        *static_cast<volatile uint32_t*>(&out.frames) = uint32_t(r);
        // the patch keeps the file itself: saved as field 101, it plays the same WAV on a card whose /Waves list differs
        if (listIdx >= 0) polysynth::open::partSetWaveRef(int(part), int(param), path);
    }
    else if (r < 0 && act == SlotAct::kLoad)
    {
        sampleTell(r, path[0] == '#' ? "Tape file" : path);
    }
    strcpy(sp.key, path);
    sp.status = r;
    return r;
}

const plug_sample* smpGet(uint32_t part)
{
    return s_smpUp && part < uint32_t(kSmpParts) ? &s_smp[part] : &kNoSample;
}

const plug_ext_sample kSample = {sizeof(plug_ext_sample), smpLoad, smpGet};
}   // namespace

const void* sampleQuery()
{
    return &kSample;
}

void synthService()
{
    if (!s_sfs || s_safe || systick_millis_count - s_serviceMs < kServiceMs) return;
    s_serviceMs = systick_millis_count;
    for (int part = 0; part < polysynth::open::kPatchBankParts; part++)
    {
        const float* values = nullptr;
        int count = 0;
        const plug_ext_synth* x = nullptr;
        const EngineDef* d = polysynth::open::partPatch(part, &values, &count);
        if (!d || attachedOf(d, &x) < 0 || !PLUG_HAS(x, plug_ext_synth, service) || !x->service) continue;
        s_inService = true;   // the return value (the sound changed) is not needed: the patch editor polls view every 50 ms
        x->service(uint32_t(part), values, uint32_t(count));
        s_inService = false;
    }
}

bool synthView(const EngineDef* d, const float* values, int count, int8_t* out, int n)
{
    const plug_ext_synth* x = nullptr;
    if (!d || !values || n <= 0 || n > int(PLUG_VIEW_MAX) || attachedOf(d, &x) < 0 || !PLUG_HAS(x, plug_ext_synth, view) || !x->view)
        return false;
    x->view(values, uint32_t(count), out, uint32_t(n));
    return true;
}

void synthBoot(FileSystem* fs)
{
    s_sfs = fs;
    useFs(fs);
    s_waves.clear();
    memset(&s_bank, 0, sizeof(s_bank));
    memset(s_lib, 0, sizeof(s_lib));
    s_editorK = -1;
    for (CpuSlot& c : s_cpu) c.k = -1;
    synthvary::g_moduleCpuRule = moduleCpuRule;
    s_arena.reset(kWorkBytes);
    s_logo.reset();   // every slot free (a zero table would say entry 0 owns them all)
    const int n = scanDir(kSynthDir, s_sidx, kLibMax, s_sscan, PLUG_KIND_SYNTH);
    s_sn = n;
    const bool hadIndex = fs->exists(kIndexPath);
    namesRead();
    if (!n && !hadIndex) return;   // no synth plugin was ever installed: nothing to do, nothing written
    s_legacyOn = fs->exists(kLegacyPath);
    nvmLegacy(s_legacyOn);
    s_safe = fs->exists(kMarker);  // a marker left by the last session (plug_host.cpp boot() reads it too): no engine runs
    BankWant* const w = s_bwant;
    for (int k = 0; k < n; k++)
    {
        const IndexEntry& x = s_sidx[k];
        Lib& l = s_lib[k];
        w[k] = BankWant{};
        w[k].uid = x.uid;
        w[k].fileCrc = x.crc;
        snprintf(l.name, sizeof(l.name), "%s", x.name);
        new (s_eng[k]) PlugSynth(x.synthType, l.name);
        EngineDef& d = *new (s_defRaw[k]) EngineDef{};
        d.name = l.name;
        d.typeId = x.synthType;
        d.engine = nullptr;
        placeholder(k);
        if (x.synthStored < 0)
            l.err = 9;   // built for an older host: no numbers, rebuild with build_plug.py --synth
        else if (!l.name[0] || strnlen(x.name, 9) > 8 || strchr(l.name, '/') ||
                 !polysynth::open::engineListAdd(&d, x.synthStored, x.synthPatch))
            l.err = 6;   // a name the shim cannot show or keep a folder of, or numbers a built-in or earlier entry has
        else
            l.listed = 1;
    }
    namesLearn();
    NvmFlash f;
    SdIo io;
    s_open = bankOpen(f, io, w, n, uintptr_t(s_pool), kPoolBytes, s_bank, s_itext, int(sizeof(s_itext)));
    status();
}

bool synthEnsure(const int* want, int nWant, const int* keep, int nKeep)
{
    bool ok = true;
    for (int i = 0; i < nWant; i++)
    {
        const int k = libForType(want[i]);
        if (k < 0) continue;   // built in, or not a library engine
        s_lib[k].used = ++s_tick;
        if (!s_lib[k].attached && !loadEngine(k, want, nWant, keep, nKeep)) ok = false;
    }
    return ok;
}

bool synthLoaded(int typeId)
{
    const int k = libForType(typeId);
    return k >= 0 && s_lib[k].attached;
}

bool synthIsPlugin(int typeId)
{
    return libForType(typeId) >= 0;
}

bool synthUiUp()
{
    return s_uiUp;
}

namespace
{
// FileSystem for logoFind (plug_logo.h)
struct LogoFs
{
    int readAt(const char* p, uint32_t off, void* b, int cap)
    {
        auto [ok, f] = s_sfs->openFile(p, FileSystem::FileOpenMode::kRead);
        if (!ok) return -1;
        const int n = !off || s_sfs->seekFile(off, f) ? int(s_sfs->readFile(b, size_t(cap), f)) : -1;
        s_sfs->closeFile(f);
        return n;
    }
};
}   // namespace

namespace
{
struct LogoRam
{
    void write(const uint8_t* p, uint32_t n, uint32_t at) { s_dd->writeDataRAMG(const_cast<uint8_t*>(p), n, at); }
};

uint32_t nowMs()
{
    return systick_millis_count;
}

int libOfDef(const polysynth::open::EngineDef* d)
{
    const uintptr_t at = uintptr_t(d) - uintptr_t(s_defRaw);
    const uintptr_t k = at / sizeof(EngineDef);
    return at < sizeof(s_defRaw) && at % sizeof(EngineDef) == 0 && int(k) < s_sn ? int(k) : -1;
}

// An attached engine's PLUG_EXT_CHORD answer (start() checked it), none for anything else
polysynth::open::ChordParams chordOfDef(const EngineDef* d)
{
    const int k = libOfDef(d);
    if (k < 0 || !def(k).inst) return polysynth::open::ChordParams{};
    // the last value of its Chord enum (67 for an engine of the 68 entry table), read off the parameter table start() checked: start()
    // itself stays as it was (host_synthcheck_test.cc finds its query calls by their instructions)
    const int ci = s_lib[k].chord;
    const uint8_t last = ci >= 0 && ci < def(k).paramCount ? uint8_t(def(k).params[ci].max) : uint8_t(255);
    return polysynth::open::ChordParams{s_lib[k].chord, s_lib[k].mode, s_lib[k].strum, last};
}

// The slot of k's image (main loop, may read the card), -1 none
int logoSlot(int k, bool med)
{
    if (!s_dd || !s_uiUp || k < 0 || !s_lib[k].listed) return -1;
    LogoFs fs;
    LogoRam ram;
    return logoLoad(s_logo, k, med, fs, ram, nowMs, kSynthDir, s_sidx[k].file, s_sidx[k].logoOff, s_sec, s_lib[k].logo);
}
}   // namespace

void synthLogos(DisplayDriver* dd)
{
    s_logo.reset();
    if (!s_sfs || !dd) return;
    s_dd = dd;
    s_uiUp = true;
    if (!s_sn) return;
    // the list images of the first engines, as many as there are slots: with up to 32 engines the picker never reads the card
    for (int k = 0, n = 0; k < s_sn && n < kLogoMiniSlots; k++)
        if (s_lib[k].listed)
        {
            n++;
            logoSlot(k, false);
        }
    status();
}

int synthLogoBitmap(const polysynth::open::EngineDef* d, bool editor)
{
    const int k = libOfDef(d);
    if (k < 0 || !s_lib[k].listed || !s_uiUp) return -1;
    if (editor ? logoSlot(k, true) < 0 : (s_lib[k].logo.probed && s_lib[k].logo.src == kLogoNone)) return -1;
    if (editor) s_editorK = k;   // one editor image on screen: its id names whatever entry the patch editor opened last
    return editor ? kPlugLogoFirst : logoListId(kPlugLogoFirst, k);   // a list image not loaded yet comes with synthLogoPrefetch
}

void synthLogoPrefetch(const polysynth::open::EngineDef* const* defs, int n)
{
    int ks[kLogoMiniSlots / 2];
    int m = 0;
    for (int i = 0; i < n && m < kLogoMiniSlots / 2; i++)
    {
        const int k = libOfDef(defs[i]);
        if (k >= 0) ks[m++] = k;
    }
    logoPrefetch(s_logo, ks, m, [](int k) { logoSlot(k, false); });   // (synth.txt counts the loads at its next write, no card write here)
}

}   // namespace plug

const strBitmap* bitmapAt(int id)
{
    using namespace plug;
    if (id >= 0 && id < displayBitmapsCount) return &bitmaps[id];
    bool med = false;
    const int k = logoIdEntry(kPlugLogoFirst, id, s_sn, s_editorK, med);
    if (k < 0) return nullptr;
    const int slot = s_logo.find(k, med);
    if (slot < 0) return nullptr;   // not in RAM_G (the list draws the name)
    s_logo.touch(slot, med);        // on screen: never the next slot to be reused
    // the list image or the editor image (L2 = 17, FT81x.h)
    static const strBitmap kTpl[2] = {{nullptr, 0, kLogoMiniBytes, kLogoMiniW, kLogoMiniH, 17, kLogoMiniStride},
                                      {nullptr, 0, kLogoMedBytes, kLogoMedW, kLogoMedH, 17, kLogoMedStride}};
    static strBitmap b;
    b = kTpl[med ? 1 : 0];
    b.address = LogoCache::address(slot, med);
    return &b;
}

bool polysynth::open::waveListName(int index, char* out, size_t cap)
{
    if (!plug::s_sfs || index < 0 || !out || !cap) return false;
    const plug::WaveList* w = plug::waves();
    if (index >= w->n) return false;
    snprintf(out, cap, "%s", w->at(index));
    return true;
}

bool polysynth::open::waveFilesAbsent()
{
    return !plug::s_sfs || plug::waves()->n == 0;
}

bool polysynth::open::waveListHas(const char* path)
{
    return plug::s_sfs && path && plug::waveListHas(*plug::waves(), path);
}

polysynth::open::ChordParams polysynth::open::plugChordParams(const polysynth::open::EngineDef* d)
{
    return plug::chordOfDef(d);
}

#endif   // FEATURE_PLUG_HOST && FEATURE_SYNTH_OPEN
