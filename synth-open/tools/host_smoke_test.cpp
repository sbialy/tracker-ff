// Host smoke test of the open shim (NOT firmware, not built by make). Build and run on the Mac (x86_64 via Rosetta):
//   clang++ -arch x86_64 -std=c++20 -O1 "-D_GLIBCXX_THROW_OR_ABORT(x)=__builtin_abort()" -I synth/include -I util/include \
//     -I util/3rdparty -I synth-open -I synth-open/ot -DFEATURE_SYNTH_OPEN -DOPEN_HOST_TEST synth-open/tools/host_smoke_test.cpp \
//     synth-open/open_synth.cpp synth-open/open_cold.cpp synth-open/open_patchio.cpp synth-open/engine_{acd,fat,vap,wtfm}.cpp synth-open/ot/audio/engines/{acd,fat,vap,wtfm}.cpp \
//     synth-open/ot/audio/{governor,cpu_meter}.cpp \
//     -o /tmp/smoke && /tmp/smoke
// Optional OpenTracker oracle (an OpenTracker checkout OT, not in the repository): add -DOT_ORACLE -I $OT/src/core
// $OT/src/core/formats/patch_pb.cpp to the line above.
// Checks: ACD metadata (29 params, 6 sections), note on -> pitch/amplitude, 2 voices, steal, release to silence, macro CC,
// then one note per engine of the picked set (engine_list.h, e.g. ACD FAT VAP WTFM PERC CHIP JU6): metadata counts, output finite and non-silent, fails with exit 1 otherwise.
// PERC also gets one hit per drum (kick, tom, snare, hats, cymbal, perc) and the checks of its one voice kit.
// Then the voice pool and the governor: 6 notes over 3 slots sound at most 4 voices (the oldest are stolen), budget 8 and the
// per-instrument cap, a simulated overload (block cycles) makes the governor cut with hold-off, calm blocks restore one voice
// at a time, Stop and offline render reset it (they use the first engine of the set and 2 voices per instrument, so a set that starts with PERC, 1 voice, fails them: the canonical order puts PERC after WTFM, only PERC alone starts with it). Then .patch save/load on an in-memory file system (all picked engines, then references to an engine this build lacks fall back safely).
#include "open_load.h"
#ifdef SYNTH_ENGINE_ACD
#include "audio/engines/acd.h"
#endif
#include "open_bankcopy.h"
#include "open_patchdata.h"
#include "open_patch.h"
#include "SynthVaryRule.h"   // the IMX Vary rule (core/synth), checked against open::patchVary
#include "plug_cpu_rules.h"   // ABI 1.5 cpu_rules of a plugin engine (the host copy and lookup)
#include "PolySynth/FileSystem.h"
#include <map>
#include <set>
#ifdef OT_ORACLE
#include "formats/patch_pb.h"
#endif
#include "PolySynth/Instrument.h"
#include "PolySynth/MidiSource.h"
#include "PolySynth/PatchStore.h"
#include "PolySynth/Synth.h"
#include "PolySynth/sdk/InstrumentTypeRegistry.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
namespace polysynth {
std::unique_ptr<InstrumentType> createMidiOut();
// The run time engine list (the engines picked with -DSYNTH_ENGINE_<NAME>, no plugins here) and the missing placeholders,
// as core/synth/registry.cpp
void InstrumentTypeRegistry::registerInstrumentTypes(InstrumentTypeRegistry& r, const Synth::Allocator&) {
    r.addInstrumentType(int(InstrumentTypeId::kMidiOut), createMidiOut());
    open::registerEngines(r);
}
}
using namespace polysynth;
#if defined(SMOKE_CHIP_PLUGIN)
namespace polysynth::open { void chipTestForgetVoices(); }   // host-only hook of the plugin source (OPEN_HOST_TEST)
#endif
struct Src : MidiSource { Src():MidiSource(Type::kInternalKeyboard){} std::weak_ptr<MidiEventCallback> cb;
  void subscribeMidiEvents(int, std::weak_ptr<MidiEventCallback> c) override { cb = c; }
  void send(MidiEvent::Type t, int ch, int a, int b) { MidiEvent e{}; e.type=t; e.channel=ch; e.data.rawData.value1=a; e.data.rawData.value2=b; (*cb.lock())(e,0);} };
static float peakOf(std::array<float,128>& l){ float p=0; for(float v:l){ if(!std::isfinite(v)) return INFINITY; p=std::max(p,std::fabs(v)); } return p; }
// In-memory FileSystem for the patch store tests: "dir/name" keys, one level of folders.
struct MemFS : FileSystem {
  struct H { std::string path; size_t pos; bool w; };
  std::map<std::string, std::vector<uint8_t>> files; std::vector<std::string> listed; std::vector<H*> hs;
  std::vector<std::string_view> listFiles(const std::string& dir, std::function<bool(const std::string&)> m, tiny_optional<int>) override {
    listed.clear(); const std::string pre = dir.empty() ? "" : dir + "/";
    for (auto& [k, v] : files) if (k.compare(0, pre.size(), pre) == 0 && k.find('/', pre.size()) == std::string::npos && m(k.substr(pre.size()))) listed.push_back(k.substr(pre.size()));
    return std::vector<std::string_view>(listed.begin(), listed.end()); }
  std::optional<FileHandle> open(const std::string& path, OpenOptions o) override {
    const bool w = o == OpenOptions::kWrite; if (!w && onRead) onRead(path);   // the audio callback runs while the card is read
    if (!w && (!files.count(path) || failOpenRead.count(path))) return std::nullopt; if (w && failOpenWrite) return std::nullopt;
    if (w) files[path].clear();
    hs.push_back(new H{path, 0, w}); openNow++; return hs.back(); }
  int openNow = 0; // open handles (FatFs on the device has a fixed table, a leak ends in failed opens)
  void close(FileHandle) override { openNow--; }
  bool write(FileHandle h, std::span<const uint8_t> d) override {
    auto* x = (H*)h; if (onWrite) onWrite(x->path);                  // the audio callback runs while the card is written
    if (failWrite) { files[x->path].insert(files[x->path].end(), d.begin(), d.begin() + d.size() / 2); return false; }   // a full card: half of it
    files[x->path].insert(files[x->path].end(), d.begin(), d.end()); return true; }
  int32_t read(FileHandle h, std::span<uint8_t> b) override { auto* x = (H*)h; auto& f = files[x->path];
    if (readFailAt >= 0 && x->pos >= size_t(readFailAt)) return -1;   // the card fails after readFailAt bytes
    size_t n = std::min(b.size(), f.size() - x->pos); if (readFailAt >= 0) n = std::min(n, size_t(readFailAt) - x->pos);
    std::copy_n(f.begin() + x->pos, n, b.begin()); x->pos += n; return (int32_t)n; }
  bool seek(FileHandle, int) override { return true; }
  void createFolder(const std::string&) override {}
  bool replace(const std::string& from, const std::string& to) override {
    if (failReplace || !files.count(from)) return false; files[to] = std::move(files[from]); files.erase(from); return true; }
  bool remove(const std::string& path) override { return files.erase(path) > 0; }
  Presence presence(const std::string& path) override { return statError.count(path) ? Presence::kUnknown : files.count(path) ? Presence::kPresent : Presence::kAbsent; }
  // failure injection and hooks of the save, load and copy tests
  bool failOpenWrite = false, failWrite = false, failReplace = false; int readFailAt = -1;
  std::set<std::string> statError, failOpenRead;   // paths the card cannot stat (kUnknown), existing files that do not open
  std::function<void(const std::string&)> onRead, onWrite;
  void healthy() { failOpenWrite = failWrite = failReplace = false; readFailAt = -1; onRead = nullptr; onWrite = nullptr; statError.clear(); failOpenRead.clear(); }
};
// The card operations of the bank copy (Synth::copyWorkspacePatches) over two in-memory folders: paths "S\\name" are the source folder, "D\\name" the destination.
struct MemBankOps {
  using Files = std::map<std::string, std::vector<uint8_t>>;
  Files* src; Files* dst; std::string failCopy;       // failCopy: the copy to this file fails (the destination keeps what it had)
  std::set<std::string> statErr;                      // paths the card cannot stat ("S\\0-2.patch"): kUnknown
  bool failRemove = false; int removed = 0;
  Files& mapOf(const std::string& p) { return p[0] == 'S' ? *src : *dst; }
  static std::string base(const std::string& p) { return p.substr(2); }
  open::Presence stat(const std::string& p) { return statErr.count(p) ? open::Presence::kUnknown : mapOf(p).count(base(p)) ? open::Presence::kPresent : open::Presence::kAbsent; }
  bool copyFile(const std::string& a, const std::string& b) {
    auto it = mapOf(a).find(base(a)); if (it == mapOf(a).end() || base(b) == failCopy) return false;
    mapOf(b)[base(b)] = it->second; return true; }
  bool remove(const std::string& p) { if (failRemove) return false; removed++; return mapOf(p).erase(base(p)) > 0; }
};
// A FatFs-like card for open_fileops.h: rename fails when the target exists, a rename can be made to fail (bit k of failMask: the k-th rename),
// and the power can go after the n-th change (every later call does nothing and says unknown / false).
struct RenameOps {
  std::map<std::string, std::string> f; int renames = 0, changes = 0, failMask = 0, powerAfter = -1; bool dead = false;
  void step() { if (powerAfter >= 0 && changes >= powerAfter) dead = true; }
  open::Presence stat(const char* p) { step(); if (dead) return open::Presence::kUnknown; return f.count(p) ? open::Presence::kPresent : open::Presence::kAbsent; }
  bool remove(const char* p) { step(); if (dead) return false; changes++; return f.erase(p) > 0; }
  bool rename(const char* a, const char* b) { step(); if (dead) return false; const int k = renames++; if (failMask >> k & 1) return false;
    if (!f.count(a) || f.count(b)) return false; changes++; f[b] = f[a]; f.erase(a); return true; }
};
// A short heap, as on the device after a while: nothrow new (what the patch store and bank use) fails above gShortHeap bytes (0: off)
static size_t gShortHeap = 0;
void* operator new(size_t n, const std::nothrow_t&) noexcept { return gShortHeap && n > gShortHeap ? nullptr : std::malloc(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return gShortHeap && n > gShortHeap ? nullptr : std::malloc(n); }
#ifdef SMOKE_CHIP_PLUGIN
namespace polysynth::open { extern const EngineDef kChipDef; }
#define CHIP_PLUG 1   // CHIP is one more engine of the list (a plugin at stored 6)
#else
#define CHIP_PLUG 0
#endif
int main() {
#ifdef SMOKE_CHIP_PLUGIN
  // CHIP as a plugin engine (chip.plg of tracker-engines-os): its engine_chip.cpp and the Polyend voice linked natively, added to the engine
  // list by its manifest numbers (stored 6, .patch engine 8) the way plug_synth.cpp adds an installed plugin engine
  const bool chipAdded = open::engineListAdd(&open::kChipDef, 6, 8);
#endif
#ifdef SMOKE_PLUGIN_ENGINE
  // A plugin engine as plug_synth.cpp adds it before the synth starts: ACD's definition and engine under JU6's numbers (stored 7,
  // type and .patch engine 0x81), shown by its name (builtin -1)
  static open::EngineDef plugDef = open::kAcdDef;
  plugDef.name = "JU6";
  plugDef.typeId = 0x81;
  plugDef.inst = open::kAcdDef.engine();
  static open::EngineDef dupDef = plugDef;
  const bool addOk = open::engineListAdd(&plugDef, 7, 0x81);
  const bool dupStored = open::engineListAdd(&dupDef, 0, 0x90);    // ACD's stored number
  dupDef.typeId = 0x91;
  const bool dupPatch = open::engineListAdd(&dupDef, 30, 0x81);    // JU6's .patch id
  // A library engine that is not installed yet: listed by its manifest numbers (PHZ's, stored 8, 0x82) with a placeholder
  // definition, no parameters and no engine, attached later
  static open::EngineDef libDef = {};
  libDef.name = "PHZ";
  libDef.typeId = 0x82;
  libDef.volumeParam = -1;
  libDef.maxVoices = open::kMaxVoicesPerInstrument;
  const bool libOk = open::engineListAdd(&libDef, 8, 0x82);
  // A library of 100 engines that are not installed (no fixed library size): stored 140..239, type 0x1000 + i, .patch
  // id 0x200 + i, added in reverse (the list sorts by number), placeholder definitions as plug_synth.cpp synthBoot makes them
  constexpr int kBig = 100;
  static open::EngineDef bigDef[kBig] = {};
  static char bigName[kBig][9];
  int bigAdded = 0;
  for (int i = kBig - 1; i >= 0; i--) {
    snprintf(bigName[i], sizeof(bigName[i]), "BIG%03d", i);
    bigDef[i].name = bigName[i]; bigDef[i].typeId = 0x1000 + i; bigDef[i].volumeParam = -1; bigDef[i].maxVoices = open::kMaxVoicesPerInstrument;
    bigAdded += open::engineListAdd(&bigDef[i], 140 + i, 0x200 + i);
  }
  static open::EngineDef oddDef = libDef;
  oddDef.typeId = 0x1F00;
  const bool oddRefused = !open::engineListAdd(&oddDef, 256, 0x1F00) && !open::engineListAdd(&oddDef, 5, 0x1F00);   // not plugin numbers
#endif
  auto synth = Synth::createSynth([](size_t){return nullptr;});
  auto store = synth->createPatchStore(Synth::FileSystemId::kPatches, true);
  const int kLead = open::firstEngineTypeId();   // the first engine of this build (ACD unless left out)
  auto patch = std::shared_ptr<Patch>(store->createPatch(kLead));
  const auto& md = patch->getMetadata();
  printf("params=%zu sections=%zu macros=%zu maxVoices=%d\n", md.params.size(), md.layoutFlat.sections.size(), md.macros.size(), md.maxVoices);
#ifdef SYNTH_ENGINE_ACD
  for (int i : {5, 9, 15, 23, 28}) printf("  [%d] %s = %s (editmapped %.3f)\n", i, md.params[i].displayName.c_str(), md.params[i].valueFormatter(*patch, *patch->getParamValue(i)).c_str(), *patch->getParamValueEditMapped(i));
  patch->setParamValueEditMapped(9, 0.5f, Patch::ParamChangeSource::kKnob);
  printf("  cutoff at knob 0.5 = %s\n", md.params[9].valueFormatter(*patch,*patch->getParamValue(9)).c_str());
  patch->setParamValueEditMapped(9, 0.7f, Patch::ParamChangeSource::kKnob);
#endif
  Src src;
  auto inst = synth->createInstrument(0);
  inst->assignPatch(patch); inst->connect(src); inst->setVoiceCount(2); inst->setMidiChannel(0);
  std::shared_ptr<Instrument> arr[1] = { inst };
  synth->setup(std::span<std::shared_ptr<Instrument>>(arr,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
  std::array<float,128> L, R, A1, A2; std::array<AudioBufferRef,2> aux{AudioBufferRef(A1),AudioBufferRef(A2)};
  auto blk=[&](){ synth->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); return peakOf(L); };
  printf("silent peak=%.4f\n", blk());
  src.send(MidiEvent::Type::kNoteOn, 0, 57, 100);   // A3
  float pk=0; int zc=0; float prev=0; double e=0;
  for (int b=0;b<40;b++){ float p=blk(); pk=std::max(pk,p); for(float v:L){ if((v>0)!=(prev>0)) zc++; prev=v; e+=v*v; } }
  printf("noteOn A3: peak=%.4f rms=%.4f zero-cross/5120 smp=%d (A3=220Hz -> ~%d)\n", pk, std::sqrt(e/5120), zc, int(2*220*5120/44117.6));
  src.send(MidiEvent::Type::kNoteOn, 0, 64, 127);   // second voice
  pk=0; for (int b=0;b<20;b++) pk=std::max(pk,blk()); printf("2 voices peak=%.4f\n", pk);
  src.send(MidiEvent::Type::kNoteOn, 0, 72, 127);   // third: steal
  pk=0; for (int b=0;b<20;b++) pk=std::max(pk,blk()); printf("3rd note (steal) peak=%.4f finite=%d\n", pk, std::isfinite(pk));
  src.send(MidiEvent::Type::kNoteOff, 0, 64, 0); src.send(MidiEvent::Type::kNoteOff, 0, 72, 0);
  float last=0; for (int b=0;b<600;b++) last=blk(); printf("after release+1.7s peak=%.6f (expect ~0)\n", last);
  // macro CC 102 (cutoff)
  src.send(MidiEvent::Type::kNoteOn, 0, 57, 100); src.send(MidiEvent::Type::kControlChange, 0, 102, 127);
#ifdef SYNTH_ENGINE_ACD
  printf("final cutoff incl macro=%s\n", md.params[9].valueFormatter(*patch,*patch->getParamFinalValue(9)).c_str());
#endif
  pk=0; for (int b=0;b<20;b++) pk=std::max(pk,blk()); printf("with macro peak=%.4f\n", pk);
  // One note per engine: default patch, 40 blocks, output must be finite and non-silent
  struct E { const char* name; InstrumentTypeId id; size_t params; int note; } engines[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, FACTORY, DEF, ...) {#NAME, TYPE_ID, size_t(open::DEF.paramCount), TYPE_ID == InstrumentTypeId::kDrumSynth || int(TYPE_ID) == 0x85 ? 60 : 57},
#include "engine_list.h"
#undef SYNTH_ENGINE
  };
  int bad = 0;
  for (const auto& e : engines) {
    auto ep = std::shared_ptr<Patch>(store->createPatch(int(e.id)));
    if (ep->getMetadata().instrumentTypeId != int(e.id)) { printf("%s: patch has the wrong type id\n", e.name); bad++; }
    const auto& emd = ep->getMetadata();
    auto ei = synth->createInstrument(0);
    Src es; ei->assignPatch(ep); ei->connect(es); ei->setVoiceCount(2); ei->setMidiChannel(0);
    std::shared_ptr<Instrument> earr[1] = { ei };
    synth->setup(std::span<std::shared_ptr<Instrument>>(earr,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    es.send(MidiEvent::Type::kNoteOn, 0, e.note, 100);
    float epk = 0; double en = 0;
    for (int b = 0; b < 40; b++) { float p = blk(); epk = std::max(epk, p); for (float v : L) en += v * v; }
    bool ok = std::isfinite(epk) && epk > 1e-4f && emd.params.size() == e.params && !emd.layoutFlat.sections.empty();
    printf("%-5s params=%zu sections=%zu peak=%.4f rms=%.4f %s\n", e.name, emd.params.size(), emd.layoutFlat.sections.size(), epk, std::sqrt(en / 5120), ok ? "OK" : "FAIL");
    bad += !ok;
  }
  printf(bad ? "ENGINE CHECK FAILED\n" : "all engines OK\n");

  // ---- Patch Vary / Randomize (open::patchVary, the patch editor's button 3): one loop over the parameter array, every engine
  {
    auto varyCheck = [&](int typeId, const char* name) {
      auto vp = std::shared_ptr<Patch>(store->createPatch(typeId));
      const open::EngineDef* vd = static_cast<open::OpenPatch*>(vp.get())->getDef();
      const int n = open::patchParamCount(*vp);
      bool ok = vd && n > 0 && n == int(vp->getMetadata().params.size());
      float v0[open::kMaxParams], prev[open::kMaxParams], a[open::kMaxParams], b[open::kMaxParams];
      for (int i = 0; i < n; i++) v0[i] = *vp->getParamValue(i);
      // 10 %: every continuous parameter within +-10 % of its knob range, the volume and every enum untouched, undo restores exactly
      uint32_t rng = 12345;
      const int ch10 = open::patchVary(*vp, 10, rng, prev);
      int moved10 = 0;
      for (int i = 0; ok && i < n; i++) {
        const auto& d = vd->params[i];
        const float v = *vp->getParamValue(i);
        ok = ok && prev[i] == v0[i] && std::isfinite(v) && v >= d.min && v <= d.max;
        const bool discrete = d.fmt == open::Fmt::kEnum || d.fmt == open::Fmt::kOnOff;
        if (i == vd->volumeParam || discrete) ok = ok && v == v0[i];
        else if (d.fmt != open::Fmt::kInt && d.fmt != open::Fmt::kSemi && d.fmt != open::Fmt::kRatio)
          ok = ok && std::fabs(open::valueToCurve(d, v) - open::valueToCurve(d, v0[i])) <= 0.1f + 1e-4f;
        moved10 += v != v0[i];
      }
      ok = ok && ch10 == moved10 && ch10 > 0;
      for (int i = 0; i < n; i++) a[i] = *vp->getParamValue(i);
      open::patchSetValues(*vp, prev, n);
      for (int i = 0; ok && i < n; i++) ok = ok && *vp->getParamValue(i) == v0[i];
      // the same seed draws the same patch
      uint32_t rng2 = 12345; float prev2[open::kMaxParams];
      open::patchVary(*vp, 10, rng2, prev2);
      for (int i = 0; ok && i < n; i++) ok = ok && *vp->getParamValue(i) == a[i];
      open::patchSetValues(*vp, v0, n);
      // 100 %: every parameter drawn in its range, the volume stays, most continuous parameters move
      uint32_t rng3 = 777;
      const int ch100 = open::patchVary(*vp, 100, rng3, prev);
      int cont = 0, contMoved = 0, enumMoved = 0;
      for (int i = 0; ok && i < n; i++) {
        const auto& d = vd->params[i];
        const float v = *vp->getParamValue(i);
        b[i] = v;
        ok = ok && std::isfinite(v) && v >= d.min && v <= d.max;
        if (i == vd->volumeParam) { ok = ok && v == v0[i]; continue; }
        if (d.fmt == open::Fmt::kEnum || d.fmt == open::Fmt::kOnOff) { enumMoved += v != v0[i]; continue; }
        if (d.max > d.min) { cont++; contMoved += v != v0[i]; }
      }
      ok = ok && ch100 > 0 && contMoved * 2 >= cont;
      // a second draw differs from the first (the state moved on)
      open::patchSetValues(*vp, v0, n);
      open::patchVary(*vp, 100, rng3, prev);
      int differs = 0;
      for (int i = 0; i < n; i++) differs += *vp->getParamValue(i) != b[i];
      ok = ok && differs > 0;
      // the varied patch still plays: finite and not silent
      open::patchSetValues(*vp, b, n);
      auto vi = synth->createInstrument(0);
      Src vs; vi->assignPatch(vp); vi->connect(vs); vi->setVoiceCount(2); vi->setMidiChannel(0);
      std::shared_ptr<Instrument> varr[1] = { vi };
      synth->setup(std::span<std::shared_ptr<Instrument>>(varr,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
      vs.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
      float vpk = 0; bool fin = true;
      for (int k = 0; k < 40; k++) { float p = blk(); vpk = std::max(vpk, p); fin = fin && std::isfinite(p); }
      ok = ok && fin;   // random patches can be quiet or loud, only a finite output is required
      printf("  vary %-6s params=%d 10%% moved=%d 100%% moved=%d (continuous %d/%d, enums %d) peak=%.3f %s\n", name, n, ch10, ch100, contMoved, cont, enumMoved, vpk, ok ? "OK" : "FAIL");
      bad += !ok;
    };
    for (const auto& e : engines) varyCheck(int(e.id), e.name);
#ifdef SMOKE_PLUGIN_ENGINE
    varyCheck(0x81, "plugin");
#endif
    // Tracker+ / Mini (P12): the IMX Synth::varyPatch runs core/synth/SynthVaryRule.h per param. Over the same parameter list it draws the
    // same values as the MK66 open::patchVary for the same seed: per engine two fresh patches, a chain of Vary rounds with the patch
    // editor's seed step (s_varyRng), every value bit for bit and the generator state equal after every round
    auto varyParity = [&](int typeId, const char* name) {
      auto pa = std::shared_ptr<Patch>(store->createPatch(typeId));
      auto pb = std::shared_ptr<Patch>(store->createPatch(typeId));
      const open::EngineDef* vd = static_cast<open::OpenPatch*>(pa.get())->getDef();
      const int n = open::patchParamCount(*pa);
      bool ok = vd && n > 0;
      float prev[open::kMaxParams];
      uint32_t sa = 0, sb = 0;
      int rounds = 0, sets = 0;
      const int pcts[] = { 10, 60, 5, 100, 50, 35, 100, 80 };
      const uint32_t ents[] = { 12345u, 777u, 0xDEADBEEFu, 1u, 4093u, 0x80000000u, 99u, 31337u };
      for (int r = 0; ok && r < 8; r++) {
        // MK66 (SynthPatchEditor.cpp, FEATURE_SYNTH_OPEN): the seed step, patchVary, the state takes the loop's generator in
        sa = sa * 1664525u + 1013904223u + ents[r];
        if (sa == 0) sa = 1;
        uint32_t ra = sa;
        open::patchVary(*pa, pcts[r], ra, prev);
        sa ^= ra;
        // IMX (Synth::varyPatch): the same steps over the rule header, the param kinds from the same list
        sb = synthvary::seed(sb, ents[r]);
        uint32_t rb = sb;
        if (rb == 0) rb = 0x9E3779B9u;
        for (int i = 0; i < n; i++) {
          const auto& d = vd->params[i];
          synthvary::Param q;
          q.lo = d.min; q.hi = d.max;
          q.before = pb->getParamValue(i).value_or(d.def);
          q.curve = d.curve == open::CurveKind::kExp ? synthvary::Curve::kExp : d.curve == open::CurveKind::kSteep ? synthvary::Curve::kSteep
                  : d.curve == open::CurveKind::kPower ? synthvary::Curve::kPower : synthvary::Curve::kLinear;
          q.discrete = d.fmt == open::Fmt::kEnum || d.fmt == open::Fmt::kOnOff;
          q.whole = d.fmt == open::Fmt::kInt || d.fmt == open::Fmt::kSemi || d.fmt == open::Fmt::kRatio;
          q.skip = i == vd->volumeParam;
          { const synthvary::CpuLimit lim = synthvary::cpuLimit(typeId, d.name); q.cap = lim.cap; q.mask = lim.mask; }
          float v = q.before;
          if (synthvary::draw(q, std::clamp(pcts[r], 1, 100), rb, v)) { pb->setParamValue(i, v, Patch::ParamChangeSource::kKnob); sets++; }
        }
        sb ^= rb;
        ok = ok && sa == sb;
        for (int i = 0; ok && i < n; i++) {
          const float x = pa->getParamValue(i).value_or(-1e30f), y = pb->getParamValue(i).value_or(-1e30f);
          ok = std::memcmp(&x, &y, sizeof x) == 0;
        }
        rounds += ok;
      }
      printf("  vary parity %-6s params=%d rounds=%d sets=%d %s\n", name, n, rounds, sets, ok && rounds == 8 && sets > 0 ? "OK" : "FAIL");
      bad += !(ok && rounds == 8 && sets > 0);
    };
    for (const auto& e : engines) varyParity(int(e.id), e.name);

    // USER DECISION 2026-12-01: Randomize / Vary never switch ON a CPU-heavy option (SynthVaryRule.h cpuCap). Vary at 100 % many times:
    // the heavy options that are off stay off, the ones that are on keep their value. (a) the real MK66 patchVary on the built-in ACD, whose
    // Chord Mode (Para) is in the table, (b) the rule header over the ALCO parameter ranges (ALCO is a private plugin, not in this build):
    // Antialias, Chord Mode, Chord Osc, A Wave, B Wave, Amp Release, Algorithm, with a control that the other params still move.
#ifdef SYNTH_ENGINE_ACD
    {
      auto cp = std::shared_ptr<Patch>(store->createPatch(int(InstrumentTypeId::kSimpleAnalogSynth)));
      const open::EngineDef* cd = static_cast<open::OpenPatch*>(cp.get())->getDef();
      int cm = -1;
      for (int i = 0; cd && i < cd->paramCount; i++) if (std::strcmp(cd->params[i].name, "Chord Mode") == 0) cm = i;
      bool ok = cm >= 0;
      for (int mode = 0; ok && mode < 2; mode++) {          // 0: Poly (off), 1: Para (on)
        int moved = 0;
        uint32_t rng = 4242u + uint32_t(mode);
        float prev[open::kMaxParams];
        cp->setParamValue(cm, float(mode), Patch::ParamChangeSource::kKnob);
        for (int r = 0; ok && r < 400; r++) {
          moved += open::patchVary(*cp, 100, rng, prev) > 0;
          ok = *cp->getParamValue(cm) == float(mode);
        }
        ok = ok && moved > 300;   // the other params did move
      }
      printf("  vary cpu skip ACD Chord Mode stays %s\n", ok ? "OK" : "FAIL");
      bad += !ok;
    }
#endif
    {
      struct P { const char* name; float lo, hi, def; bool discrete; synthvary::Curve c; };
      const P ps[] = {
        { "Antialias", 0, 3, 2, true, synthvary::Curve::kLinear }, { "Chord Mode", 0, 1, 0, true, synthvary::Curve::kLinear },
        { "Chord Osc", 0, 1, 0, true, synthvary::Curve::kLinear }, { "A Wave", 0, 10, 2, true, synthvary::Curve::kLinear },
        { "B Wave", 0, 9, 2, true, synthvary::Curve::kLinear },    { "Amp Release", 0, 10, 0.25f, false, synthvary::Curve::kSteep },
        { "Cutoff", 20, 20000, 2400, false, synthvary::Curve::kExp }, { "Algorithm", 0, 19, 0, true, synthvary::Curve::kLinear },
      };
      // heavy "on" values the user may have set: kept. Light values: never above the cap.
      const float heavy[] = { 3, 1, 1, 9, 7, 6.0f };
      bool ok = true;
      int moved[8] = {};
      for (int heavyOn = 0; ok && heavyOn < 2; heavyOn++) {
        uint32_t rng = 99u + uint32_t(heavyOn);
        float cur[8];
        for (int i = 0; i < 8; i++) cur[i] = (heavyOn && i < 6) ? heavy[i] : ps[i].def;
        if (!heavyOn) cur[3] = 2;   // A Wave 2
        for (int r = 0; ok && r < 3000; r++) {
          const int pct = r % 3 == 0 ? 100 : (r % 3 == 1 ? 60 : 100);
          for (int i = 0; i < 8; i++) {
            synthvary::Param q;
            q.lo = ps[i].lo; q.hi = ps[i].hi; q.before = cur[i]; q.curve = ps[i].c; q.discrete = ps[i].discrete; q.whole = false;
            { const synthvary::CpuLimit lim = synthvary::cpuLimit(0x8E, ps[i].name); q.cap = lim.cap; q.mask = lim.mask; }
            float v = q.before;
            if (synthvary::draw(q, pct, rng, v)) { cur[i] = v; moved[i]++; }
          }
          for (int i = 0; i < 6; i++) {
            const synthvary::CpuLimit lim = synthvary::cpuLimit(0x8E, ps[i].name);
            ok = ok && (heavyOn ? cur[i] == heavy[i] : (cur[i] <= lim.cap && !synthvary::heavyValue(cur[i], lim.mask)));
          }
          if (!heavyOn) ok = ok && cur[0] <= 2 && cur[1] == 0 && cur[2] == 0 && !synthvary::heavyValue(cur[3], 0x2F0u) && !synthvary::heavyValue(cur[4], 0xF0u) && cur[5] <= 1.0f && !synthvary::heavyValue(cur[7], 0x5F2D4u);
        }
      }
      ok = ok && moved[6] > 1000 && moved[7] > 500 && moved[5] > 500;   // Cutoff, Algorithm and the lighter Amp Release range still move
      // an engine without an entry is unchanged (same draw, no cap)
      ok = ok && synthvary::cpuCap(0x8F, "Antialias") == std::numeric_limits<float>::max() && synthvary::cpuCap(0x8E, "Cutoff") == std::numeric_limits<float>::max()
               && synthvary::cpuCap(0x88, "Hi-Pass") == 0.0f && synthvary::cpuCap(0x86, "Sync") == 0.0f && synthvary::cpuCap(0x8E, "Amp Release") == 1.0f;
      printf("  vary cpu skip ALCO ranges: heavy off stays off, heavy on stays on %s\n", ok ? "OK" : "FAIL");
      bad += !ok;
    }
  }

  // ---- ABI 1.5 cpu_rules (plug_ext_synth.cpu_rules, plug_cpu_rules.h): a module declares its CPU heavy options, Vary asks it first
  {
    auto chk = [&](bool ok, const char* what) { printf("  %-62s %s\n", what, ok ? "OK" : "FAIL"); bad += !ok; };
    static const plug_synth_param kPs[4] = { {"Alpha", 0, 0, 1, PLUG_FMT_ON_OFF, PLUG_CURVE_LINEAR, nullptr}, {"Beta", 0, 0, 10, PLUG_FMT_ENUM, PLUG_CURVE_LINEAR, nullptr},
                                             {"Gamma", 0, 0, 1, PLUG_FMT_PCT, PLUG_CURVE_LINEAR, nullptr}, {"Antialias", 0, 0, 3, PLUG_FMT_INT, PLUG_CURVE_LINEAR, nullptr} };
    static const plug_cpu_rule kRules[] = { {0, PLUG_CPU_CAP, {0, 0}, 0.0f, 0}, {1, PLUG_CPU_MASK, {0, 0}, 0.0f, 0x0A0u}, {1, PLUG_CPU_CAP, {0, 0}, 8.0f, 0},
                                            {9, PLUG_CPU_CAP, {0, 0}, 0.0f, 0}, {2, 7, {0, 0}, 0.0f, 0}, {3, PLUG_CPU_CAP, {0, 0}, 1.0f, 0} };
    chk(sizeof(plug_cpu_rule) == 12 && PLUG_ABI_MINOR >= 5 && offsetof(plug_ext_synth, cpu_rules) == offsetof(plug_ext_synth, view) + sizeof(void*) &&
        offsetof(plug_ext_synth, cpu_rule_count) == offsetof(plug_ext_synth, cpu_rules) + sizeof(void*), "abi 1.5: plug_cpu_rule 12 B, the tail follows view");
    alignas(plug_ext_synth) static plug_ext_synth x;   // a fake descriptor, the host's reader and copy
    memset(&x, 0, sizeof(x));
    x.struct_size = sizeof(plug_ext_synth);
    x.params = kPs;
    x.param_count = 4;
    x.cpu_rules = kRules;
    x.cpu_rule_count = sizeof(kRules) / sizeof(kRules[0]);
    plug::CpuRuleTable t;
    t.k = 3;
    const uint8_t kept = plug::cpuRulesCopy(t, &x, true);
    chk(kept == 4, "cpu_rules: out of range index and unknown kind dropped, 4 of 6 kept");
    float cap = 99.0f; uint32_t mask = 0;
    bool a = plug::cpuRulesFind(t, kPs, 4, "Alpha", &cap, &mask);
    chk(a && cap == 0.0f && mask == 0, "cpu_rules: a cap rule (Alpha cap 0)");
    cap = 99.0f; mask = 0;
    a = plug::cpuRulesFind(t, kPs, 4, "Beta", &cap, &mask);
    chk(a && cap == 8.0f && mask == 0x0A0u, "cpu_rules: a mask rule and a cap rule of one param");
    cap = 99.0f; mask = 0;
    chk(!plug::cpuRulesFind(t, kPs, 4, "Gamma", &cap, &mask) && cap == 99.0f && mask == 0 && !plug::cpuRulesFind(t, kPs, 4, "Nothing", &cap, &mask),
        "cpu_rules: no rule for a param (unknown kind) and an unknown name");
    {   // 8-Type has three parameters named Sync: the rules of every one of them count for the name
      static const plug_synth_param kDup[3] = { {"Sync", 0, 0, 1, PLUG_FMT_ON_OFF, PLUG_CURVE_LINEAR, nullptr}, {"Other", 0, 0, 1, PLUG_FMT_ON_OFF, PLUG_CURVE_LINEAR, nullptr},
                                                {"Sync", 0, 0, 1, PLUG_FMT_ON_OFF, PLUG_CURVE_LINEAR, nullptr} };
      static const plug_cpu_rule kDr[2] = { {0, PLUG_CPU_CAP, {0, 0}, 0.0f, 0}, {2, PLUG_CPU_CAP, {0, 0}, 0.0f, 0} };
      plug_ext_synth y; memset(&y, 0, sizeof(y)); y.struct_size = sizeof(y); y.params = kDup; y.param_count = 3; y.cpu_rules = kDr; y.cpu_rule_count = 2;
      plug::CpuRuleTable d; float c = 9.0f; uint32_t m = 0;
      chk(plug::cpuRulesCopy(d, &y, true) == 2 && plug::cpuRulesFind(d, kDup, 3, "Sync", &c, &m) && c == 0.0f && !plug::cpuRulesFind(d, kDup, 3, "Other", &c, &m),
          "cpu_rules: three parameters of one name (8-Type Sync) share the rule");
    }
    // an old struct_size (ABI 1.4 ends at view, 1.1 at set_send_tap): nothing is read past it, even when the bytes there say something
    plug::CpuRuleTable o;
    x.struct_size = offsetof(plug_ext_synth, cpu_rules);
    chk(plug::cpuRulesCopy(o, &x, true) == 0, "cpu_rules: struct_size of ABI 1.4 (ends at view): not read");
    x.struct_size = offsetof(plug_ext_synth, service);
    chk(plug::cpuRulesCopy(o, &x, true) == 0, "cpu_rules: struct_size of ABI 1.1: not read");
    x.struct_size = offsetof(plug_ext_synth, cpu_rule_count);   // covers cpu_rules but not the count
    chk(plug::cpuRulesCopy(o, &x, true) == 0, "cpu_rules: struct_size that cuts the count: not read");
    x.struct_size = sizeof(plug_ext_synth);
    chk(plug::cpuRulesCopy(o, &x, false) == 0, "cpu_rules: table outside the engine's text: ignored");
    x.cpu_rule_count = PLUG_CPU_RULES_MAX + 1;
    chk(plug::cpuRulesCopy(o, &x, true) == 0, "cpu_rules: more than PLUG_CPU_RULES_MAX: ignored whole");
    x.cpu_rule_count = 0;
    chk(plug::cpuRulesCopy(o, &x, true) == 0, "cpu_rules: count 0: none");
    // Vary: the module's rules first, the host table for the rest. The fake module says type 0x8E (ALCO's id), Antialias cap 1, Alpha cap 0
    static plug::CpuRuleTable g;
    static const plug_synth_param* gp = kPs;
    g = t;
    synthvary::g_moduleCpuRule = [](int typeId, const char* name, float* c, uint32_t* m) { return typeId == 0x8E && plug::cpuRulesFind(g, gp, 4, name, c, m); };
    const synthvary::CpuLimit la = synthvary::cpuLimit(0x8E, "Antialias");      // module: cap 1 (host table says 2)
    const synthvary::CpuLimit lb = synthvary::cpuLimit(0x8E, "Beta");          // module: mask and cap
    const synthvary::CpuLimit lh = synthvary::cpuLimit(0x8E, "Chord Mode");    // not a param of the fake module: the host table, cap 0
    const synthvary::CpuLimit lo = synthvary::cpuLimit(0x88, "Hi-Pass");       // another engine: the host table
    chk(la.cap == 1.0f && la.mask == 0 && lb.cap == 8.0f && lb.mask == 0x0A0u && lh.cap == 0.0f && lo.cap == 0.0f,
        "cpuLimit: the module's rule first, the host table for the rest");
    // a 1.4 module has no rules: the host table still protects it (nothing registered for the type)
    synthvary::g_moduleCpuRule = [](int, const char*, float*, uint32_t*) { return false; };
    chk(synthvary::cpuLimit(0x8E, "Antialias").cap == 2.0f && synthvary::cpuLimit(0x8E, "A Wave").mask == 0x2F0u && synthvary::cpuLimit(0x86, "Sync").cap == 0.0f,
        "cpuLimit: a module of ABI 1.4 stays on the host table");
    synthvary::g_moduleCpuRule = nullptr;
    chk(synthvary::cpuLimit(0x8E, "Antialias").cap == 2.0f, "cpuLimit: no module hook (build without a plugin host): the host table");
    // a Vary draw over the module's rule: Alpha (cap 0) never goes on, Beta never lands on a masked value
    synthvary::g_moduleCpuRule = [](int typeId, const char* name, float* c, uint32_t* m) { return typeId == 0x99 && plug::cpuRulesFind(g, gp, 4, name, c, m); };
    bool ok = true;
    uint32_t rng = 7u;
    for (int r = 0; ok && r < 2000; r++)
    {
        for (int i = 0; i < 2; i++)
        {
            synthvary::Param q;
            q.lo = kPs[i].min; q.hi = kPs[i].max; q.before = 0.0f; q.discrete = true;
            const synthvary::CpuLimit lim = synthvary::cpuLimit(0x99, kPs[i].name);
            q.cap = lim.cap; q.mask = lim.mask;
            float v = q.before;
            if (synthvary::draw(q, 100, rng, v)) { v = synthvary::capHeavy(v, q.before, lim.cap, lim.mask); }
            ok = ok && (i == 0 ? v == 0.0f : (v <= 8.0f && !synthvary::heavyValue(v, 0x0A0u)));
        }
    }
    synthvary::g_moduleCpuRule = nullptr;
    chk(ok, "cpu_rules: Vary over a module's rules keeps the heavy options off");
  }

#ifdef SYNTH_ENGINE_ACD
  // ---- paraphony (PLUG_EXT_CHORD, ACD built in): Chord Mode / Chord, the sequencer's routing (partChordPara, partNoteChord)
  {
    auto chk = [&](bool ok, const char* what) { printf("  %-62s %s\n", what, ok ? "OK" : "FAIL"); bad += !ok; };
    namespace acdp = ot::audio::acd;
    auto ps = Synth::createSynth([](size_t){return nullptr;});
    auto pst = ps->createPatchStore(Synth::FileSystemId::kPatches, true);
    const int acdType = int(InstrumentTypeId::kSimpleAnalogSynth);
    auto pp = std::shared_ptr<Patch>(pst->createPatch(acdType));
    Src psrc;
    auto pi = ps->createInstrument(0);
    pi->assignPatch(pp); pi->connect(psrc); pi->setVoiceCount(4); pi->setMidiChannel(0);
    std::shared_ptr<Instrument> parr[1] = { pi };
    ps->setup(std::span<std::shared_ptr<Instrument>>(parr,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    const open::ChordParams cp = open::chordParamsOf(open::engineDefForType(acdType));
    chk(cp.chord == acdp::kChord && cp.mode == acdp::kChordMode, "ACD answers the chord query (Chord, Chord Mode)");
    chk(pp->getMetadata().params.size() == size_t(acdp::kParamCount) && acdp::kParamCount == 32, "ACD has 32 parameters (29 + Chord Mode + Chord + Strum)");
    chk(cp.strum == acdp::kStrum, "ACD answers the strum parameter");
    // an open filter and a plain saw, so the chord notes are in the spectrum
    pp->setParamValue(acdp::kCutoff, 20000.0f, Patch::ParamChangeSource::kKnob);
    pp->setParamValue(acdp::kFilterEnv, 0.0f, Patch::ParamChangeSource::kKnob);
    pp->setParamValue(acdp::kAmpS, 1.0f, Patch::ParamChangeSource::kKnob);
    std::array<float,128> PL, PR, PA1, PA2; std::array<AudioBufferRef,2> paux{AudioBufferRef(PA1),AudioBufferRef(PA2)};
    std::vector<float> rec;
    auto pblk=[&](){ ps->renderAudioBuffer({AudioBufferRef(PL),AudioBufferRef(PR)}, std::span<AudioBufferRef>(paux), 0); rec.insert(rec.end(), PL.begin(), PL.end()); return peakOf(PL); };
    // Goertzel power of the recorded block range at f Hz, relative to the whole power
    auto tone = [&](double f) { const double w = 2 * M_PI * f / 44117.647; double s1 = 0, s2 = 0, all = 0;
      for (float x : rec) { const double s0 = x + 2 * std::cos(w) * s1 - s2; s2 = s1; s1 = s0; all += double(x) * x; }
      return (s1 * s1 + s2 * s2 - 2 * std::cos(w) * s1 * s2) / (all * double(rec.size()) / 2 + 1e-30); };
    auto hz = [](double n) { return 440.0 * std::pow(2.0, (n - 69) / 12.0); };
    auto play = [&](int note, int blocks) { rec.clear(); psrc.send(MidiEvent::Type::kNoteOn, 0, note, 100); for (int b = 0; b < 8; b++) pblk(); rec.clear();
      for (int b = 0; b < blocks; b++) pblk(); };
    auto stop = [&](int note) { psrc.send(MidiEvent::Type::kNoteOff, 0, note, 0); for (int b = 0; b < 400; b++) pblk(); };

    // Poly (the default): Chord is not sounded, the part is not paraphonic
    pp->setParamValue(acdp::kChord, 24.0f, Patch::ParamChangeSource::kKnob);   // maj7, ignored in Poly
    chk(!open::partChordPara(0), "Poly patch: partChordPara false");
    play(48, 64);
    const double polyE = tone(hz(52)), polyRoot = tone(hz(48));
    chk(open::voicesSounding() == 1 && polyE < 0.01 && polyRoot > 0.05, "Poly: one note sounds its root only (Chord ignored)");
    stop(48);
    // Para: the patch's Chord (maj7) on every note, one voice
    pp->setParamValue(acdp::kChordMode, 1.0f, Patch::ParamChangeSource::kKnob);
    chk(open::partChordPara(0), "Para patch: partChordPara true");
    play(48, 64);
    const double c = tone(hz(48)), e = tone(hz(52)), g = tone(hz(55)), b7 = tone(hz(59)), off = tone(hz(50.5));
    printf("  para maj7 on C3: C %.3f E %.3f G %.3f B %.3f off %.4f voices %d\n", c, e, g, b7, off, open::voicesSounding());
    chk(open::voicesSounding() == 1, "Para: a 4 note chord takes one pool voice");
    chk(c > 0.02 && e > 0.02 && g > 0.02 && b7 > 0.02 && off < 0.002, "Para: C E G B all in the spectrum, nothing between");
    stop(48);
    // the sequencer's MIDI Chord step: partNoteChord puts the step chord (m7, 20) in for the next note-on of that note only
    const float before = open::testParams(0)->end[acdp::kChord];
    open::partNoteChord(0, 48, 20);
    play(48, 64);
    const double eb = tone(hz(51)), bb = tone(hz(58)), eNat = tone(hz(52));
    printf("  step chord m7 on C3: Eb %.3f Bb %.3f E %.4f\n", eb, bb, eNat);
    chk(eb > 0.02 && bb > 0.02 && eNat < 0.002, "MIDI Chord step value (m7) overrides the patch Chord for its note");
    chk(open::testParams(0)->end[acdp::kChord] == before, "the part's Chord value is back after the note-on");
    stop(48);
    // the two appended chords: 68 minor add9 (0 3 7 14), 69 major add9 (0 4 7 14), the 9th one octave and a tone up
    chk(open::partChordPara(0, 68) && open::partChordPara(0, 69), "Para patch: partChordPara true for the add9 chords");
    chk(cp.last == 255, "ACD (built in, current table) takes every chord value");
    for (int ch = 68; ch <= 69; ch++)
    {
      open::partNoteChord(0, 48, uint8_t(ch));
      play(48, 64);
      const double third = tone(hz(ch == 68 ? 51 : 52)), wrong3 = tone(hz(ch == 68 ? 52 : 51)), fifth = tone(hz(55)), ninth = tone(hz(62));
      printf("  step chord %d on C3: third %.3f (other third %.4f) G %.3f D4 %.3f\n", ch, third, wrong3, fifth, ninth);
      chk(third > 0.02 && fifth > 0.02 && ninth > 0.02 && wrong3 < 0.005 && open::voicesSounding() == 1,
          ch == 68 ? "MIDI Chord 68 (m add9): C Eb G D4 on one voice" : "MIDI Chord 69 (add9): C E G D4 on one voice");
      stop(48);
    }
    // the seven appended four note chords 70..76 (the fifth dropped), on C3 = 48: the wanted notes sound on ONE voice, the quiet ones do not
    {
      const struct { int ch; const char* name; int up[3]; int quiet[2]; } k[] = {
        {70, "9", {52, 58, 62}, {55, 59}},   {71, "m9", {51, 58, 62}, {55, 59}},  {72, "maj9", {52, 59, 62}, {55, 58}},
        {73, "6/9", {52, 57, 62}, {55, 58}}, {74, "7#9", {52, 58, 63}, {55, 59}}, {75, "7b9", {52, 58, 61}, {55, 59}},
        {76, "7b5", {52, 54, 58}, {55, 59}},
      };
      chk(open::partChordPara(0, 76) && open::partChordPara(0, 70), "Para patch: partChordPara true for the 70..76 chords");
      for (const auto& c : k)
      {
        open::partNoteChord(0, 48, uint8_t(c.ch));
        play(48, 64);
        const double r = tone(hz(48)), a = tone(hz(c.up[0])), b = tone(hz(c.up[1])), d = tone(hz(c.up[2])), q0 = tone(hz(c.quiet[0])), q1 = tone(hz(c.quiet[1]));
        printf("  step chord %d (%s) on C3: root %.3f %d %.3f %d %.3f %d %.3f quiet %.4f %.4f\n", c.ch, c.name, r, c.up[0], a, c.up[1], b, c.up[2], d, q0, q1);
        char m[96];
        snprintf(m, sizeof(m), "MIDI Chord %d (%s): the root and three more notes on one voice, the other 7th and fifth quiet", c.ch, c.name);
        chk(r > 0.02 && a > 0.02 && b > 0.02 && d > 0.02 && q0 < 0.005 && q1 < 0.005 && open::voicesSounding() == 1, m);
        stop(48);
      }
    }
    // Strum FX (partNoteChord strum): up 10 units = 20 ms between notes, the notes of m7 on C3 start in blocks 0, 7, 14, 21
    {
      auto strumRun = [&](int8_t strum, std::vector<float>& all) {
        open::partNoteChord(0, 48, 20, strum);
        rec.clear(); psrc.send(MidiEvent::Type::kNoteOn, 0, 48, 100);
        for (int b = 0; b < 48; b++) pblk();
        all = rec; };
      auto toneIn = [&](const std::vector<float>& all, double f, int b0, int b1) {
        rec.assign(all.begin() + b0 * 128, all.begin() + b1 * 128); return tone(f); };
      const float stBefore = open::testParams(0)->end[acdp::kStrum];
      std::vector<float> up, down;
      strumRun(10, up);
      chk(open::testParams(0)->end[acdp::kStrum] == stBefore, "the part's Strum value is back after the note-on");
      stop(48);
      strumRun(-10, down);
      stop(48);
      std::vector<float> zero, none;
      strumRun(0, zero); stop(48);
      open::partNoteChord(0, 48, 20);
      rec.clear(); psrc.send(MidiEvent::Type::kNoteOn, 0, 48, 100); for (int b = 0; b < 48; b++) pblk(); none = rec; stop(48);
      // the windows overlap other chord tones (Goertzel leakage), so a late note is judged against the same window unstrummed
      const double refBb = toneIn(none, hz(58), 1, 19), refC = toneIn(none, hz(48), 1, 19);
      const double upC = toneIn(up, hz(48), 1, 6), upBbEarly = toneIn(up, hz(58), 1, 19), upBbLate = toneIn(up, hz(58), 23, 48);
      const double dnBb = toneIn(down, hz(58), 1, 6), dnCEarly = toneIn(down, hz(48), 1, 19), dnCLate = toneIn(down, hz(48), 23, 48);
      printf("  strum up: C %.3f, Bb before %.4f (unstrummed %.3f) after %.3f | down: Bb %.3f, C before %.4f (unstrummed %.3f) after %.3f\n",
             upC, upBbEarly, refBb, upBbLate, dnBb, dnCEarly, refC, dnCLate);
      chk(upC > 0.05 && upBbEarly * 5 < refBb && upBbEarly * 5 < upBbLate, "Para strum up: the root first, the top note after 3 gaps");
      chk(dnBb > 0.05 && dnCEarly * 5 < refC && dnCEarly * 5 < dnCLate, "Para strum down: the top first, the root after 3 gaps");
      chk(zero == none, "Strum 0 renders bit identical to no strum");
      // add9 (69) strums like the others: strum up 10 units, the D4 (the top note, 3 gaps in) starts after the root
      {
        open::partNoteChord(0, 48, 69);
        rec.clear(); psrc.send(MidiEvent::Type::kNoteOn, 0, 48, 100); for (int b = 0; b < 48; b++) pblk(); std::vector<float> a9none = rec; stop(48);
        open::partNoteChord(0, 48, 69, 10);
        rec.clear(); psrc.send(MidiEvent::Type::kNoteOn, 0, 48, 100); for (int b = 0; b < 48; b++) pblk(); std::vector<float> a9up = rec; stop(48);
        const double refD = toneIn(a9none, hz(62), 1, 19), earlyD = toneIn(a9up, hz(62), 1, 19), lateD = toneIn(a9up, hz(62), 23, 48);
        const double a9C = toneIn(a9up, hz(48), 1, 6);
        printf("  strum up on add9: C %.3f, D4 before %.4f (unstrummed %.3f) after %.3f\n", a9C, earlyD, refD, lateD);
        chk(a9C > 0.05 && earlyD * 5 < refD && earlyD * 5 < lateD, "Strum on MIDI Chord 69 (add9): the root first, the 9th after 3 gaps");
      }
    }
    open::partNoteChord(0, 60, 20);   // armed for C4, but E3 comes: not consumed, and the latch is dropped
    play(52, 32);
    chk(tone(hz(52 + 4)) > 0.02 && tone(hz(52 + 3)) < 0.002, "a chord latched for another note is not used (patch maj7 plays)");
    stop(52);
    play(60, 32);
    chk(tone(hz(64)) > 0.02 && tone(hz(63)) < 0.002, "the dropped latch does not leak into a later note");
    stop(60);
    // Para with Chord 0 (the note alone) renders exactly what Poly renders
    pp->setParamValue(acdp::kChord, 0.0f, Patch::ParamChangeSource::kKnob);
    play(45, 48); std::vector<float> para0 = rec; stop(45);
    pp->setParamValue(acdp::kChordMode, 0.0f, Patch::ParamChangeSource::kKnob);
    play(45, 48); std::vector<float> poly0 = rec; stop(45);
    chk(para0 == poly0, "Para with Chord = note renders bit identical to Poly");
  }
#endif

  // ---- global voice pool and governor: 3 ACD slots, 2 voices each per instrument, pool default 4
  auto check = [&](bool ok, const char* what) { printf("  %-62s %s\n", what, ok ? "OK" : "FAIL"); bad += !ok; };
  auto s3 = Synth::createSynth([](size_t){return nullptr;});
  auto st3 = s3->createPatchStore(Synth::FileSystemId::kPatches, true);
  std::shared_ptr<Patch> pat3[3]; std::shared_ptr<Instrument> ins3[3]; Src src3[3];
  for (int k = 0; k < 3; k++) {
    pat3[k] = std::shared_ptr<Patch>(st3->createPatch(kLead));
    ins3[k] = s3->createInstrument(k); ins3[k]->assignPatch(pat3[k]); ins3[k]->connect(src3[k]);
    ins3[k]->setVoiceCount(2); ins3[k]->setMidiChannel(0);
  }
  s3->setup(std::span<std::shared_ptr<Instrument>>(ins3,3), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
  float slotPk[3];
  auto renderAll = [&]() { for (int k = 0; k < 3; k++) { s3->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), k); slotPk[k] = peakOf(L); } };
  printf("voice pool: budget=%d cap=%d (default 4, max 16)\n", open::voiceBudget(), open::voiceCap());
  check(open::voiceBudget() == 4 && open::voiceCap() == 4, "default budget 4");
  int maxSounding = 0;
  const int notes[6][2] = {{0,60},{0,64},{1,67},{1,71},{2,72},{2,76}};   // {slot, note}: 6 notes over 3 slots
  for (const auto& n : notes) {
    src3[n[0]].send(MidiEvent::Type::kNoteOn, 0, n[1], 100);
    maxSounding = std::max(maxSounding, open::voicesSounding());
    renderAll(); renderAll();   // age the voices so "oldest" is defined
    maxSounding = std::max(maxSounding, open::voicesSounding());
  }
  for (int b = 0; b < 4; b++) renderAll();
  printf("6 notes over 3 slots: max voices sounding=%d final=%d slot peaks %.3f %.3f %.3f\n", maxSounding, open::voicesSounding(), slotPk[0], slotPk[1], slotPk[2]);
  check(maxSounding <= 4 && open::voicesSounding() == 4, "6 notes sound at most 4 voices (pool full)");
  check(slotPk[0] < 1e-4f && slotPk[1] > 1e-3f && slotPk[2] > 1e-3f, "the two oldest notes (slot 0) were stolen and went silent");
  open::setVoiceBudget(99);
  check(open::voiceBudget() == 16 && open::voiceBudget() == open::kMaxVoiceBudget, "budget clamps to 16 (the A/B Synth play page: two parts of 8)");
  src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100); src3[0].send(MidiEvent::Type::kNoteOn, 0, 64, 100); renderAll();
  check(open::voicesSounding() == 6, "budget 16: 3 slots x 2 voices = 6 (per-instrument cap 2 kept)");
  src3[0].send(MidiEvent::Type::kNoteOn, 0, 62, 100);
  check(open::voicesSounding() == 6, "third note on one slot steals inside the slot (cap 2)");
  open::setVoiceBudget(4);
  check(open::voicesSounding() == 4 && open::voiceCap() == 4, "budget back to 4 steals down to 4");
  for (int b = 0; b < 4; b++) renderAll();

  // simulated overload: 1015 permille blocks (the block budget is 522,240 cycles)
  const uint32_t kOver = 530000, kCalm = 156672;   // 1015 and 300 permille
  open::reportBlockCycles(kOver);
  printf("overload block: cap=%d sounding=%d cuts=%u\n", open::voiceCap(), open::voicesSounding(), open::governorCuts());
  check(open::voiceCap() == 3 && open::voicesSounding() == 3 && open::governorCuts() == 1, "overrun block cuts one voice (4 -> 3)");
  for (int b = 0; b < 80; b++) { open::reportBlockCycles(kOver); renderAll(); }
  check(open::governorCuts() == 1 && open::voiceCap() == 3, "no second cut within the 250 ms hold-off");
  src3[0].send(MidiEvent::Type::kNoteOn, 0, 50, 100); renderAll();
  check(open::voicesSounding() <= 3, "new notes respect the lowered cap");
  for (int b = 0; b < 40; b++) { open::reportBlockCycles(kOver); renderAll(); }
  printf("after 120 overload blocks: cap=%d sounding=%d cuts=%u\n", open::voiceCap(), open::voicesSounding(), open::governorCuts());
  check(open::governorCuts() >= 2 && open::voiceCap() <= 2, "sustained overload cuts again after the hold-off");
  int cap = open::voiceCap(), steps = 0, blocks = 0; bool stepOk = true;
  for (; blocks < 6000 && open::voiceCap() < 4; blocks++) {
    open::reportBlockCycles(kCalm); renderAll();
    if (open::voiceCap() != cap) { stepOk = stepOk && open::voiceCap() == cap + 1; cap = open::voiceCap(); steps++; printf("  restore at block %d: cap=%d\n", blocks, cap); }
  }
  check(open::voiceCap() == 4 && stepOk && steps >= 2, "calm blocks restore one voice at a time up to the budget (>= 2 s each)");
  check(blocks >= 690 * steps, "each restore needs 690 calm blocks (2 s)");
  for (const auto& n : notes) src3[n[0]].send(MidiEvent::Type::kNoteOn, 0, n[1] + 1, 100);
  check(open::voicesSounding() == 4, "after the restore the pool sounds 4 voices again");
  // Stop resets, offline render switches the governor off
  open::reportBlockCycles(kOver);
  check(open::voiceCap() == 3, "cut again");
  src3[0].send(MidiEvent::Type::kStop, 0, 0, 0);
  check(open::voiceCap() == 4, "transport Stop resets the cap to the budget");
  open::reportBlockCycles(kOver);
  open::setOffline(true);
  const uint32_t cutsOffline = open::governorCuts();
  for (int b = 0; b < 200; b++) open::reportBlockCycles(kOver);
  check(open::voiceCap() == 4 && open::governorCuts() == cutsOffline, "offline render: governor off, cap at the budget");
  open::setOffline(false);
  // project load: cap back at the budget, hold-off cleared (a cut right after), no voice left
  src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100); renderAll();
  open::reportBlockCycles(kOver);
  check(open::voiceCap() < 4 && open::voicesSounding() > 0, "overload again: cap cut below the budget, voices sounding");
  open::resetOnProjectLoad();
  check(open::voiceCap() == 4 && open::voicesSounding() == 0, "project load: cap back at the budget, voices cut");
  src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100); renderAll();   // inside the old 250 ms hold-off
  open::reportBlockCycles(kOver);
  check(open::voiceCap() < 4, "project load clears the hold-off: next overrun cuts at once");
  open::resetOnProjectLoad();
  // ---- 8 voices per instrument (4 before the Synth play page): the cap clamps at 8, one slot can fill the default pool of 4, a fifth note steals inside the slot
  {
    ins3[0]->setVoiceCount(9);
    check(ins3[0]->getVoiceCount() == 8, "Voices above 8 clamp to 8 (was 2)");
    ins3[0]->setVoiceCount(4); ins3[1]->setVoiceCount(4); ins3[2]->setVoiceCount(4);
    const int chord[5] = {48, 55, 60, 64, 67};
    for (int k = 0; k < 4; k++) { src3[0].send(MidiEvent::Type::kNoteOn, 0, chord[k], 100); renderAll(); renderAll(); }
    check(open::voicesSounding() == 4, "4 notes on one slot: 4 voices sound (pool default 4)");
    src3[0].send(MidiEvent::Type::kNoteOn, 0, chord[4], 100); renderAll(); renderAll();
    check(open::voicesSounding() == 4, "a fifth note steals inside the slot, still 4");
    src3[1].send(MidiEvent::Type::kNoteOn, 0, 72, 100); renderAll(); renderAll(); renderAll();
    check(open::voicesSounding() == 4 && slotPk[1] > 1e-3f, "a note on slot 2 takes a voice from the full pool (global victim), still 4");
    open::setVoiceBudget(8);
    for (int k = 0; k < 4; k++) { src3[2].send(MidiEvent::Type::kNoteOn, 0, 50 + 4 * k, 100); renderAll(); }
    src3[1].send(MidiEvent::Type::kNoteOn, 0, 76, 100); src3[1].send(MidiEvent::Type::kNoteOn, 0, 79, 100); src3[1].send(MidiEvent::Type::kNoteOn, 0, 83, 100); renderAll();
    src3[0].send(MidiEvent::Type::kNoteOn, 0, 40, 100); src3[0].send(MidiEvent::Type::kNoteOn, 0, 43, 100); renderAll(); renderAll();
    check(open::voicesSounding() == 8, "budget 8: pool full at 8 with 3 slots asking for 12");
    open::setVoiceBudget(4);
    for (int b = 0; b < 4; b++) renderAll();
    check(open::voicesSounding() == 4, "budget 4 again: down to 4");
    for (int k = 0; k < 3; k++) ins3[k]->setVoiceCount(2);
    open::resetOnProjectLoad();
    // the Synth play page: budget 8, one slot with 8 voices takes the whole pool, the ninth note steals the oldest voice of the slot, the exit puts 4 back
    open::setVoiceBudget(8);
    ins3[0]->setVoiceCount(8);
    const int chord8[9] = {36, 40, 43, 48, 52, 55, 60, 64, 67};
    for (int k = 0; k < 8; k++) { src3[0].send(MidiEvent::Type::kNoteOn, 0, chord8[k], 100); renderAll(); renderAll(); }
    check(open::voicesSounding() == 8, "8 voices per instrument: 8 notes on one slot, 8 voices sound (budget 8)");
    auto hasNote = [&](int note) {
      for (int sl = 0; sl < 8; sl++) { bool g; int n, id; if (open::testVoice(0, sl, g, n, id) && n == note && g) return true; }
      return false;
    };
    check(hasNote(36) && hasNote(55) && hasNote(60), "the 8 notes are on 8 records");
    src3[0].send(MidiEvent::Type::kNoteOn, 0, chord8[8], 100); renderAll(); renderAll();
    check(open::voicesSounding() == 8 && hasNote(67) && !hasNote(36) && hasNote(40), "a ninth note steals the oldest voice (36) of the slot, still 8");
    src3[0].send(MidiEvent::Type::kControlChange, 0, 123, 0); renderAll();
    check(!hasNote(40) && !hasNote(67) && !hasNote(52), "CC 123 on the part releases all 8 (no gated voice)");
    for (int k = 0; k < 8; k++) { src3[0].send(MidiEvent::Type::kNoteOn, 0, chord8[k], 100); renderAll(); }
    open::setVoiceBudget(4);
    for (int b = 0; b < 4; b++) renderAll();
    check(open::voicesSounding() == 4, "the exit of the page: budget 4 steals down to 4 at once");
    for (int k = 0; k < 3; k++) ins3[k]->setVoiceCount(2);
    open::resetOnProjectLoad();
  }
  // ---- note-on admission (live blocks with a cycle counter): a note-on that would take the estimated block over 95 % starts
  // at the start of the next block (one block late at most, never dropped). A fake counter: the renders cost 0 cycles, so
  // the estimate is now + the last block's render part + the learned costs (seeds 150 us + 32 us per note-on at first).
  {
    static uint32_t fakeNow = 0;
    auto fclk = []() -> uint32_t { return fakeNow; };
    auto hostBlock = [&](uint32_t start, uint32_t total, bool notesFirst, auto notes) {
      fakeNow = start; open::reportBlockStart(start, fclk);
      fakeNow = start + 5000; if (notesFirst) notes();
      fakeNow = start + 6000; renderAll();
      fakeNow = start + total; open::reportBlockCycles(total);
    };
    open::resetOnProjectLoad();
    check(open::admitPermille() == 870, "admission limit default 870 permille");
    open::setAdmitPermille(950);   // the numbers below are worked out for 950 (496,128 cycles)
    open::LoadStats st{};
    hostBlock(0, 400000, false, []{});            // block 1: the last block for the estimate (render part 394,000)
    open::loadStats(st);
    check(st.deferred == 0 && st.blocks == 1, "admission: a quiet block defers nothing");
    // block 2: 6,000 + 394,000 + 2 x 32,760 = 465,520 fits, the third note's estimate 498,280 does not (limit 496,128)
    int soundingIn2 = 0;
    hostBlock(1000000, 470000, true, [&]{
      src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      src3[1].send(MidiEvent::Type::kNoteOn, 0, 64, 100);
      src3[2].send(MidiEvent::Type::kNoteOn, 0, 67, 100);
      soundingIn2 = open::voicesSounding();
    });
    open::loadStats(st);
    printf("admission block 2: sounding=%d admitted=%u deferred=%u slot peaks %.3f %.3f %.3f\n", soundingIn2, st.admitted, st.deferred, slotPk[0], slotPk[1], slotPk[2]);
    check(st.admitted == 3 && st.deferred == 1 && soundingIn2 == 2 && slotPk[2] < 1e-6f, "3 note-ons in a hot block: 2 start, the third waits");
    hostBlock(2000000, 400000, false, []{});      // block 3: the waiting note starts first
    open::loadStats(st);
    printf("admission block 3: sounding=%d deferMaxUs=%u deferMaxBlock=%u slot 2 peak %.3f\n", open::voicesSounding(), st.deferMaxUs, st.deferMaxBlock, slotPk[2]);
    check(open::voicesSounding() == 3 && slotPk[2] > 1e-3f, "the waiting note-on sounds in the next block");
    check(st.deferMaxUs == (2000000 - 1005000) / 180 && st.deferMaxBlock == 1, "deferral delay = asked to the next block start (fake blocks 1,000,000 cycles apart)");
    // a note-off that comes while its note-on waits is kept: the note starts and is released. 490,000 cycle blocks (938 permille)
    // stay under the governor's risk line, so no cut takes a voice in between
    hostBlock(2500000, 490000, false, []{});
    hostBlock(3000000, 490000, true, [&]{ src3[0].send(MidiEvent::Type::kNoteOn, 0, 72, 100); src3[0].send(MidiEvent::Type::kNoteOff, 0, 72, 0); });
    open::loadStats(st);
    check(st.deferred == 2, "after a hot block (490,000 cycles) even one note-on waits");
    const int before = open::voicesSounding();
    fakeNow = 4000000; open::reportBlockStart(4000000, fclk);   // block 5 by hand: the voices are counted before its render
    const int after = open::voicesSounding();
    fakeNow = 4006000; renderAll(); fakeNow = 4490000; open::reportBlockCycles(490000);
    printf("note-off while waiting: sounding %d -> %d at the next block start\n", before, after);
    check(after == before + 1, "the deferred note with its note-off starts in the next block (then releases)");
    // Stop while a note-on waits: it starts and is released like the others, nothing is left in the queue
    hostBlock(4500000, 490000, false, []{});
    hostBlock(5000000, 400000, true, [&]{ src3[1].send(MidiEvent::Type::kNoteOn, 0, 74, 100); src3[1].send(MidiEvent::Type::kStop, 0, 0, 0); });
    open::loadStats(st);
    const uint32_t d0 = st.deferred;
    hostBlock(6000000, 400000, false, []{});
    open::loadStats(st);
    check(st.deferred == d0 && st.deferMaxBlock == 1, "Stop starts a waiting note-on, the next block starts nothing twice");
    // offline render: no admission, nothing waits
    open::setOffline(true);
    fakeNow = 7000000; open::reportBlockStart(7000000, fclk); fakeNow += 5000;
    src3[2].send(MidiEvent::Type::kNoteOn, 0, 50, 100); src3[2].send(MidiEvent::Type::kNoteOn, 0, 53, 100);
    open::loadStats(st);
    check(st.deferred == d0, "offline render: every note-on starts at once");
    open::setOffline(false);
    // resetLoadStats (Play): counters start again
    open::resetLoadStats(); open::loadStats(st);
    check(st.deferred == 0 && st.blocks == 0 && st.overruns == 0 && st.peakPermille == 0, "Play resets the load counters");
    // a waiting note-on in a full pool: its victim fades in the block the note-on came in, the next block renders only the new voice
    open::resetOnProjectLoad();
    hostBlock(7100000, 300000, true, [&]{ src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100); src3[0].send(MidiEvent::Type::kNoteOn, 0, 64, 100); });
    hostBlock(7200000, 300000, true, [&]{ src3[1].send(MidiEvent::Type::kNoteOn, 0, 67, 100); src3[1].send(MidiEvent::Type::kNoteOn, 0, 71, 100); });
    hostBlock(7300000, 490000, false, []{});
    open::loadStats(st);
    const uint32_t steals0 = st.steals, pre0 = st.preSteals;
    int full = 0, inBlock = 0;
    hostBlock(7400000, 490000, true, [&]{ full = open::voicesSounding(); src3[2].send(MidiEvent::Type::kNoteOn, 0, 72, 100); inBlock = open::voicesSounding(); });
    fakeNow = 7500000; open::reportBlockStart(7500000, fclk);
    const int next = open::voicesSounding();
    fakeNow = 7506000; renderAll(); fakeNow = 7900000; open::reportBlockCycles(400000);
    open::loadStats(st);
    printf("pre-steal: sounding %d, after the deferred note-on %d, next block %d, preSteals %u steals %u\n", full, inBlock, next, st.preSteals - pre0, st.steals - steals0);
    check(full == 4 && inBlock == 3 && next == 4 && st.preSteals == pre0 + 1 && st.steals == steals0, "full pool: the waiting note's victim fades at once, the next block steals nothing");
    // overrun count and peak
    hostBlock(8000000, 530000, false, []{});
    open::loadStats(st);
    check(st.overruns == 1 && st.peakPermille == 1014, "a 530,000 cycle block counts as an overrun, peak 1014 permille");
    open::BlockShot w{}, o{};
    open::loadShots(w, o);
    check(w.cycles == 530000 && o.cycles == 530000 && o.pre == 6000, "the worst and the last overrun block are kept with their start to render time");
    open::setAdmitPermille(2000);
    const uint32_t hi = open::admitPermille();
    open::setAdmitPermille(10);
    const uint32_t lo = open::admitPermille();
    open::setAdmitPermille(950);
    check(hi == 1000 && lo == 500 && open::admitPermille() == 950, "admission limit clamps to 500..1000 permille");
    // both blocks over the limit: the first note-on waits (the next block is no cheaper), the second starts now because the next
    // block would carry both (now 480,000 + c, next 480,000 + c0 + c1, c = the learned note-on cost of the part, over 16,128 here)
    open::resetOnProjectLoad();
    hostBlock(9000000, 480000, false, []{});
    open::resetLoadStats();
    int s0 = -1, s1 = -1;
    hostBlock(9100000, 400000, true, [&]{ src3[0].send(MidiEvent::Type::kNoteOn, 0, 60, 100); s0 = open::voicesSounding();
                                          src3[1].send(MidiEvent::Type::kNoteOn, 0, 64, 100); s1 = open::voicesSounding(); });
    open::loadStats(st);
    printf("two hot blocks: sounding after note 1 %d, after note 2 %d, deferred %u\n", s0, s1, st.deferred);
    check(s0 == 0 && s1 == 1 && st.deferred == 1, "both blocks over the limit: the note-on goes where the estimate is lower");
    // a block with note-ons whose synth render starts 54,000 cycles later than the first admission check guessed: learned (300 us)
    fakeNow = 9200000; open::reportBlockStart(9200000, fclk); fakeNow += 5000;
    src3[2].send(MidiEvent::Type::kNoteOn, 0, 50, 100);
    fakeNow = 9200000 + 60000; renderAll(); fakeNow = 9200000 + 400000; open::reportBlockCycles(400000);
    open::loadStats(st);
    check(st.stepPreUs == 300, "the render start a step block missed is learned (300 us) and added to the next estimates");
#ifdef SYNTH_ENGINE_ACD
    if (kLead == int(InstrumentTypeId::kSimpleAnalogSynth))
    {   // paraphony: a MIDI Chord note-on that has to wait keeps its chord value (Pending::chord) and starts with it in the next block
      namespace acdp = ot::audio::acd;
      pat3[2]->setParamValue(acdp::kChordMode, 1.0f, Patch::ParamChangeSource::kKnob);
      pat3[2]->setParamValue(acdp::kCutoff, 20000.0f, Patch::ParamChangeSource::kKnob);
      pat3[2]->setParamValue(acdp::kFilterEnv, 0.0f, Patch::ParamChangeSource::kKnob);
      pat3[2]->setParamValue(acdp::kAmpS, 1.0f, Patch::ParamChangeSource::kKnob);
      open::resetOnProjectLoad();
      hostBlock(10000000, 490000, false, []{});
      open::loadStats(st);
      const uint32_t dq = st.deferred;
      hostBlock(10500000, 490000, true, [&]{ open::partNoteChord(2, 48, 20); src3[2].send(MidiEvent::Type::kNoteOn, 0, 48, 100); });
      open::loadStats(st);
      const bool waited = st.deferred == dq + 1;
      std::vector<float> q;
      for (int b = 0; b < 72; b++) {
        fakeNow = 11000000 + uint32_t(b) * 500000; open::reportBlockStart(fakeNow, fclk);
        s3->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 2);
        if (b >= 8) q.insert(q.end(), L.begin(), L.end());
        open::reportBlockCycles(300000);
      }
      auto tn = [&](double n) { const double w = 2 * M_PI * 440.0 * std::pow(2.0, (n - 69) / 12.0) / 44117.647; double s1 = 0, s2 = 0, all = 0;
        for (float x : q) { const double s0 = x + 2 * std::cos(w) * s1 - s2; s2 = s1; s1 = s0; all += double(x) * x; }
        return (s1 * s1 + s2 * s2 - 2 * std::cos(w) * s1 * s2) / (all * double(q.size()) / 2 + 1e-30); };
      printf("queued chord note-on: waited %d, Eb %.3f Bb %.3f E %.4f\n", waited, tn(51), tn(58), tn(52));
      check(waited && tn(51) > 0.02 && tn(58) > 0.02 && tn(52) < 0.002, "a waiting MIDI Chord note-on starts with its chord (m7) next block");
      src3[2].send(MidiEvent::Type::kNoteOff, 0, 48, 0);
      pat3[2]->setParamValue(acdp::kChordMode, 0.0f, Patch::ParamChangeSource::kKnob);
      open::resetOnProjectLoad();
    }
#endif
    {   // note ids (open::noteTag, S-ID4): a note-off with an id ends the voice of that note only, a note-on that waits keeps its id
      auto gated = [&](int part, int note, int id) { int n = 0; for (int k = 0; k < 4; k++) { bool g; int nn, ii; n += open::testVoice(part, k, g, nn, ii) && g && nn == note && ii == id; } return n; };
      auto on = [&](int part) { int n = 0; for (int k = 0; k < 4; k++) { bool g; int nn, ii; n += open::testVoice(part, k, g, nn, ii); } return n; };
      const uint32_t T = 60000000;
      open::resetOnProjectLoad();
      hostBlock(T, 490000, false, []{});
      hostBlock(T + 500000, 490000, true, [&]{
        open::noteTag(7); src3[0].send(MidiEvent::Type::kNoteOn, 0, 72, 100);
        open::noteTag(8); src3[0].send(MidiEvent::Type::kNoteOff, 0, 72, 0);   // another note's off for the same pitch
        open::noteTag(0); });
      open::loadStats(st);
      const bool waited = st.deferred > 0 && on(0) == 0;
      fakeNow = T + 1000000; open::reportBlockStart(T + 1000000, fclk);
      check(waited && gated(0, 72, 7) == 1, "S-ID4 a waiting note-on keeps its id, the off of another note (same pitch) does not end it");
      open::noteTag(8); src3[0].send(MidiEvent::Type::kNoteOff, 0, 72, 0); open::noteTag(0);
      check(gated(0, 72, 7) == 1, "S-ID4 and another note's off later does not either");
      open::noteTag(7); src3[0].send(MidiEvent::Type::kNoteOff, 0, 72, 0); open::noteTag(0);
      check(gated(0, 72, 7) == 0 && on(0) == 1, "S-ID4 its own off ends it (the voice is on, released)");
      hostBlock(T + 1500000, 490000, false, []{});
      hostBlock(T + 2000000, 490000, true, [&]{
        open::noteTag(9); src3[1].send(MidiEvent::Type::kNoteOn, 0, 74, 100); src3[1].send(MidiEvent::Type::kNoteOff, 0, 74, 0); open::noteTag(0); });
      fakeNow = T + 2500000; open::reportBlockStart(T + 2500000, fclk);
      check(on(1) == 1 && gated(1, 74, 9) == 0, "S-ID4 a note-on that waits with its own off (same id) starts and is released");
      // the same pitch of two notes in one part (S-ID1) and a mono part (S-ID2), without the admission queue (offline: every note-on starts at once)
      open::resetOnProjectLoad();
      open::setOffline(true);
      open::noteTag(1); src3[2].send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      open::noteTag(2); src3[2].send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      open::noteTag(1); src3[2].send(MidiEvent::Type::kNoteOff, 0, 60, 0); open::noteTag(0);
      check(gated(2, 60, 2) == 1 && gated(2, 60, 1) == 0, "S-ID1 two notes of one pitch: the first note's off ends the first voice only");
      src3[2].send(MidiEvent::Type::kNoteOff, 0, 60, 0);
      check(gated(2, 60, 2) == 0, "S-ID5 an off without an id ends the voice of the pitch (as before)");
      open::noteTag(3); src3[2].send(MidiEvent::Type::kNoteOn, 0, 62, 100); open::noteTag(0);
      src3[2].send(MidiEvent::Type::kNoteOn, 0, 62, 100);
      open::noteTag(3); src3[2].send(MidiEvent::Type::kNoteOff, 0, 62, 0); open::noteTag(0);
      check(gated(2, 62, 3) == 0 && gated(2, 62, 0) == 1, "S-ID5 a note without an id (pad, MIDI in) is not ended by the off of a sequencer note of that pitch");
      open::resetOnProjectLoad();
      ins3[1]->setVoiceCount(1);
      open::noteTag(1); src3[1].send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      open::noteTag(2); src3[1].send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      open::noteTag(1); src3[1].send(MidiEvent::Type::kNoteOff, 0, 60, 0); open::noteTag(0);
      check(on(1) == 1 && gated(1, 60, 2) == 1, "S-ID2 mono part: the voice reused by the second note, the first note's off leaves it");
      open::noteTag(2); src3[1].send(MidiEvent::Type::kNoteOff, 0, 60, 0); open::noteTag(0);
      check(gated(1, 60, 2) == 0, "S-ID2 and the second note's own off ends it");
      ins3[1]->setVoiceCount(2);
      open::setOffline(false);
      open::resetOnProjectLoad();
    }
    open::setAdmitPermille(open::kAdmitPermille);
    check(open::admitPermille() == 870, "admission limit back at the default");
    open::resetOnProjectLoad();
    open::resetOnProjectLoad();
  }
  // ---- .patch save / load (open_patchio.cpp + OpenPatchStore) on an in-memory file system
  {
    auto s4 = Synth::createSynth([](size_t){return nullptr;});
    auto fsP = std::make_unique<MemFS>(); MemFS* mp = fsP.get();
    auto fsW = std::make_unique<MemFS>(); MemFS* mw = fsW.get();
    s4->addFileSystem(Synth::FileSystemId::kPatches, std::move(fsP)); s4->addFileSystem(Synth::FileSystemId::kWorkspace, std::move(fsW));
    auto ps = s4->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto ws = s4->createPatchStore(Synth::FileSystemId::kWorkspace, false);
    const struct { const char* name; InstrumentTypeId id; } kinds[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, ...) {#NAME, TYPE_ID},
#include "engine_list.h"
#undef SYNTH_ENGINE
    };
    const int nKinds = int(sizeof(kinds) / sizeof(kinds[0]));
    bool allSame = true, allIdem = true, allList = true;
    for (const auto& k : kinds) {
      auto a = ps->createPatch(int(k.id)); const auto& am = a->getMetadata();
      for (size_t i = 0; i < am.params.size(); i++) { const float lo = float(am.params[i].minValue), hi = float(am.params[i].maxValue); a->setParamValue(int(i), lo + (hi - lo) * (0.1f + 0.8f * float((i * 37) % 11) / 10.0f), Patch::ParamChangeSource::kKnob); }
      a->setMacroDisplayName(0, "My Macro"); a->setMacroBipolar(1, true); a->setMacroModifier(2, 0, 3); a->setMacroModifierAmount(2, 0, -0.75f);
      a->setMacroModifier(2, 1, 1); a->setMacroModifierAmount(2, 1, 0.5f);
      if (!ps->savePatch("t", *a)) { allSame = false; continue; }
      const auto& bytes = mp->files[std::string(k.name) + "/t.patch"];
      auto b = ps->createPatch(int(k.id)); const bool loaded = ps->loadPatch("t", *b, true);
      bool same = loaded;
      for (size_t i = 0; i < am.params.size() && same; i++) { same = *a->getParamValue(int(i)) == *b->getParamValue(int(i)); if (!same) printf("  %s param %zu (%s) saved %.9g loaded %.9g range %g..%g\n", k.name, i, am.params[i].displayName.c_str(), *a->getParamValue(int(i)), *b->getParamValue(int(i)), double(am.params[i].minValue), double(am.params[i].maxValue)); }
      const auto& bm = b->getMetadata();
      for (int m = 0; m < int(kMacroCount) && same; m++) {
        same = am.macros[m].displayName == bm.macros[m].displayName && am.macros[m].bipolar == bm.macros[m].bipolar && am.macros[m].modifiers.size() == bm.macros[m].modifiers.size();
        for (size_t t = 0; same && t < am.macros[m].modifiers.size(); t++) same = am.macros[m].modifiers[t].paramId == bm.macros[m].modifiers[t].paramId && am.macros[m].modifiers[t].amount == bm.macros[m].modifiers[t].amount;
      }
      printf("  %-5s .patch %zu bytes, round trip %s\n", k.name, bytes.size(), same ? "equal" : "DIFFERENT");
      allSame = allSame && same && bytes.size() > 1300 && bytes.size() < open::kPatchFileMax;
      ps->savePatch("t2", *b); allIdem = allIdem && mp->files[std::string(k.name) + "/t2.patch"] == bytes;
      auto names = ps->listPatchesByType(int(k.id)); allList = allList && names.size() == 2 && names[0] == "t" && names[1] == "t2";
    }
    check(allSame, "save -> load gives equal params and macros (all engines of this build)");
    check(allIdem, "load -> save writes the identical bytes (all engines of this build)");
    check(allList, "patch browser lists the saved patches, sorted, without the extension");
    // ---- macro depth mode: Add (legacy, bit identical) and Scale (headroom relative), flag in the .patch (field 100)
    {
      auto mp1 = ps->createPatch(int(kinds[0].id));
      auto& op = static_cast<open::OpenPatch&>(*mp1); const auto& mmd = mp1->getMetadata();
      check(op.macroScale(), "a new patch defaults to Scale");
      int pid = -1; for (size_t i = 0; i < mmd.params.size(); i++) if (float(mmd.params[i].maxValue) - float(mmd.params[i].minValue) >= 1.0f) { pid = int(i); break; }
      check(pid >= 0, "macro depth: found a parameter with a usable range");
      const float lo = float(mmd.params[pid].minValue), hi = float(mmd.params[pid].maxValue);
      mp1->setParamValue(pid, lo + 0.69f * (hi - lo), Patch::ParamChangeSource::kKnob);
      const float base = *mp1->getParamValue(pid);
      for (int m = 0; m < int(kMacroCount); m++) { mp1->setMacroBipolar(m, false); }
      mp1->clearMacroModifiers();
      mp1->setMacroModifier(0, 0, pid);
      auto pct = [&](int cc) { op.setMacroCC(0, uint8_t(cc)); return (*mp1->getParamFinalValue(pid) - lo) / (hi - lo) * 100.0f; };
      auto near = [](float a, float b) { return std::fabs(a - b) < 0.05f; };
      printf("  macro depth test param %d (%s) range %g..%g base %.2f%%\n", pid, mmd.params[pid].displayName.c_str(), double(lo), double(hi), double((base - lo) / (hi - lo) * 100.0f));
      // Add: exactly the old arithmetic
      mp1->setMacroModifierAmount(0, 0, 1.0f); op.setMacroScale(false);
      bool addExact = true;
      for (int cc = 0; cc < 128; cc++) { op.setMacroCC(0, uint8_t(cc)); const float want = std::clamp(base + 1.0f * (float(cc) * (1.0f / 127.0f)) * (hi - lo), lo, hi); addExact = addExact && *mp1->getParamFinalValue(pid) == want; }
      check(addExact, "Add: all 128 CC values bit identical to the old formula");
      const float a39 = pct(39), a40 = pct(40), a127 = pct(127);
      printf("  Add   base 69 amount +1.0: cc39 %.2f cc40 %.2f cc127 %.2f\n", double(a39), double(a40), double(a127));
      check(near(a39, 99.71f) && near(a40, 100.0f) && near(a127, 100.0f), "Add: base 69 +1.0, cc 39 -> 99.71, cc 40 clamps at 100");
      // Scale, positive
      op.setMacroScale(true);
      const float s0 = pct(0), s64 = pct(64), s127 = pct(127);
      printf("  Scale base 69 amount +1.0: cc0 %.2f cc64 %.2f cc127 %.2f\n", double(s0), double(s64), double(s127));
      check(near(s0, 69.0f) && near(s64, 84.62f) && near(s127, 100.0f), "Scale: base 69 +1.0, cc 64 -> 84.6, cc 127 -> 100");
      mp1->setMacroModifierAmount(0, 0, 0.5f);
      check(near(pct(127), 84.5f) && near(pct(64), 76.8f), "Scale: +0.5 sweeps half the headroom (cc 127 -> 84.5)");
      // Scale, negative
      mp1->setMacroModifierAmount(0, 0, -1.0f);
      const float n64 = pct(64), n127 = pct(127);
      printf("  Scale base 69 amount -1.0: cc64 %.2f cc127 %.2f\n", double(n64), double(n127));
      check(near(n64, 34.2f) && near(n127, 0.0f) && near(pct(0), 69.0f), "Scale: base 69 -1.0, cc 64 -> 34.2, cc 127 -> 0 (min)");
      // Scale, bipolar: sign of amount * mv picks the headroom
      mp1->setMacroModifierAmount(0, 0, 1.0f); mp1->setMacroBipolar(0, true);
      check(near(pct(63), 69.0f) && near(pct(127), 100.0f) && near(pct(0), 1.08f), "Scale bipolar +1.0: cc 63 -> base, 127 -> max, 0 -> 1.08");
      mp1->setMacroModifierAmount(0, 0, -1.0f);
      check(near(pct(127), 0.0f) && near(pct(0), 99.52f) && near(pct(63), 69.0f), "Scale bipolar -1.0: cc 127 -> min, cc 0 -> 99.52, cc 63 -> base");
      // Two macros on the same param add their offsets, final clamp keeps the range
      mp1->setMacroBipolar(0, false); mp1->setMacroModifierAmount(0, 0, 1.0f);
      mp1->setMacroModifier(1, 0, pid); mp1->setMacroModifierAmount(1, 0, 1.0f); op.setMacroCC(1, 127);
      check(near(pct(127), 100.0f), "Scale: two macros on one parameter stay clamped to max");
      op.setMacroCC(1, 0); mp1->setMacroModifier(1, 0, std::nullopt);
      // Codec: flag round trip, legacy file, byte layout
      mp1->setMacroModifierAmount(0, 0, 0.75f);
      op.setMacroScale(true); ps->savePatch("ms", *mp1);
      op.setMacroScale(false); ps->savePatch("ma", *mp1);
      const auto scaleBytes = mp->files[std::string(kinds[0].name) + "/ms.patch"], addBytes = mp->files[std::string(kinds[0].name) + "/ma.patch"];
      const uint8_t tail[] = { 0xA0, 0x06, 0x01 };
      check(scaleBytes.size() == addBytes.size() + 3 && std::equal(scaleBytes.end() - 3, scaleBytes.end(), tail) && std::equal(addBytes.begin(), addBytes.end(), scaleBytes.begin()),
            "codec: Scale file = Add file + 3 bytes (field 100 varint 1), Add writes no flag");
      auto ld = ps->createPatch(int(kinds[0].id)); auto& lop = static_cast<open::OpenPatch&>(*ld);
      check(lop.macroScale() && ps->loadPatch("ma", *ld, true) && !lop.macroScale(), "codec: a file without the flag loads as Add (into a default Scale patch)");
      check(ps->loadPatch("ms", *ld, true) && lop.macroScale(), "codec: a file with the flag loads as Scale");
      ps->savePatch("ms2", *ld); ps->loadPatch("ma", *ld, true); ps->savePatch("ma2", *ld);
      check(mp->files[std::string(kinds[0].name) + "/ms2.patch"] == scaleBytes && mp->files[std::string(kinds[0].name) + "/ma2.patch"] == addBytes, "codec: load -> save keeps the mode and the exact bytes, both modes");
      // A pre-flag file: Add bytes with the engine's real legacy layout (no field 100 anywhere) and one with an unknown mode value
      open::PatchData pd, ps2; check(open::decodePatch(addBytes.data(), addBytes.size(), pd) && open::decodePatch(scaleBytes.data(), scaleBytes.size(), ps2) && pd.macroMode == open::kMacroModeAdd && ps2.macroMode == open::kMacroModeScale && pd.extra.len == ps2.extra.len, "codec: legacy bytes decode as Add, field 100 is not kept as a raw field");
      auto bad = scaleBytes; bad.back() = 7; open::PatchData pb; check(open::decodePatch(bad.data(), bad.size(), pb) && pb.macroMode == open::kMacroModeAdd, "codec: an unknown mode value reads as Add");
      // Param/macro data is not touched by the mode
      auto cmpm = ps->createPatch(int(kinds[0].id)); ps->loadPatch("ms", *cmpm, true);
      check(*cmpm->getMacroModifierAmount(0, 0) == 0.75f && *cmpm->getParamValue(pid) == base, "codec: macro amount and parameter survive in Scale mode");
      // Persistence into project / patch FX copies: every patch is built by createPatch + loadPatch, so the default (Scale) only applies to new ones
    }
    // Wave file references (patch field 101, a wave parameter by file name): a patch holds the path of the file an engine parameter's index stands for. A patch
    // without one saves as before (no field), the path is in force only while the parameter still has the value it was stored with, an edit of the value
    // drops it, a file keeps what it cannot use
    {
      const std::string kn = kinds[0].name;
      auto wp = ps->createPatch(int(kinds[0].id)); auto& wop = static_cast<open::OpenPatch&>(*wp);
      int p = -1; for (int i = 0; i < wop.paramCount() && p < 0; i++) { const auto& d = wop.getDef()->params[i]; if (d.min <= 0 && d.max >= 5) p = i; }
      char path[open::kWavePath]; check(p >= 0, "waves: the engine has a parameter that takes the values 0 to 5 (a stand in for User)");
      if (p >= 0)
      {
        ps->savePatch("w0", wop); const auto plain = mp->files[kn + "/w0.patch"];
        check(wop.waveRefs().n == 0 && wop.waveRef(p, path, sizeof(path)) < 0 && plain.size() > 100, "waves: a new patch has no reference");
        wop.setParamValue(p, 3.0f, Patch::ParamChangeSource::kKnob);
        ps->savePatch("w1", wop); const auto three = mp->files[kn + "/w1.patch"];
        check(three.size() == plain.size(), "waves: a patch without a reference saves no field 101 (same size as before, only the value differs)");
        check(wop.setWaveRef(p, "AKWF_0004/AKWF_0301.wav") && wop.waveRef(p, path, sizeof(path)) == 23 && !std::strcmp(path, "AKWF_0004/AKWF_0301.wav"), "waves: setWaveRef stores the path with the current value");
        check(!wop.setWaveRef(p, "../x.wav") && !wop.setWaveRef(p, "x.txt") && !wop.setWaveRef(-1, "a.wav") && !wop.setWaveRef(1000, "a.wav") && wop.waveRefs().n == 1, "waves: a bad path or parameter is refused");
        ps->savePatch("w2", wop); const auto withRef = mp->files[kn + "/w2.patch"];
        const uint8_t tag[] = { 0xAA, 0x06 };
        check(withRef.size() > three.size() && std::search(withRef.begin(), withRef.end(), tag, tag + 2) != withRef.end() &&
                std::equal(three.begin(), three.begin() + 100, withRef.begin()), "waves: a patch with a reference is the same bytes plus field 101");
        auto rp = ps->createPatch(int(kinds[0].id)); auto& rop = static_cast<open::OpenPatch&>(*rp);
        check(ps->loadPatch("w2", *rp, true) && rop.waveRef(p, path, sizeof(path)) == 23 && !std::strcmp(path, "AKWF_0004/AKWF_0301.wav"), "waves: load reads the reference");
        ps->savePatch("w3", rop); check(mp->files[kn + "/w3.patch"] == withRef, "waves: load -> save keeps the exact bytes");
        // the same value again keeps it, another value drops it, the next save has no field
        rop.setParamValue(p, 3.0f, Patch::ParamChangeSource::kKnob); check(rop.waveRefs().n == 1, "waves: setting the value it has keeps the path");
        std::vector<float> keep(size_t(rop.paramCount())); rop.getValuesRaw(keep.data()); std::vector<float> other = keep; other[size_t(p)] = 4.0f;
        rop.setValuesRaw(other.data()); check(rop.waveRef(p, path, sizeof(path)) < 0 && rop.waveRefs().n == 1, "waves: Patch FX values that move the parameter switch the path off, it stays in the patch");
        rop.setValuesRaw(keep.data()); check(rop.waveRef(p, path, sizeof(path)) == 23, "waves: and back on with the value");
        rop.setParamValue(p, 4.0f, Patch::ParamChangeSource::kKnob);
        check(rop.waveRefs().n == 0 && rop.waveRef(p, path, sizeof(path)) < 0, "waves: the user picks another value: the path is dropped");
        ps->savePatch("w4", rop); auto w4 = mp->files[kn + "/w4.patch"]; check(w4.size() == three.size(), "waves: and the next save writes no field 101");
        // a file with no reference replaces one
        check(wop.waveRefs().n == 1 && ps->loadPatch("w1", wop, true) && wop.waveRefs().n == 0, "waves: loading a file without a reference clears the patch's");
        // a reference on a parameter this engine does not have is kept and written back
        auto d2 = std::make_unique<open::PatchData>(); wop.exportData(*d2);
        d2->waves.ref[0].param = int16_t(open::kMaxParams - 1); d2->waves.ref[0].index = 0; std::strcpy(d2->waves.ref[0].path, "z/far.wav"); d2->waves.n = 1;
        std::vector<uint8_t> fb(open::kPatchFileMax); fb.resize(open::encodePatch(*d2, fb.data(), fb.size()));
        auto dd = std::make_unique<open::PatchData>(); const bool dec = open::decodePatch(fb.data(), fb.size(), *dd); wop.importData(*dd);
        auto d3 = std::make_unique<open::PatchData>(); wop.exportData(*d3); std::vector<uint8_t> fb2(open::kPatchFileMax); fb2.resize(open::encodePatch(*d3, fb2.data(), fb2.size()));
        check(dec && wop.waveRef(open::kMaxParams - 1, path, sizeof(path)) < 0 && fb2 == fb, "waves: a reference on a parameter the engine lacks is not used and is written back byte for byte");
      }
    }
    // wrong engine, damaged file, missing file: load fails and leaves the patch alone
    const auto& kLast = kinds[nKinds - 1]; const std::string lastName = kLast.name, firstName = kinds[0].name;
    auto fat = ps->createPatch(int(kLast.id)); const float before = *fat->getParamValue(0);
    mp->files[lastName + "/short.patch"] = mp->files[lastName + "/t.patch"]; { // cut inside a field: the first length at which the file no longer decodes
      auto& f = mp->files[lastName + "/short.patch"]; const auto whole = f;
      for (size_t n = 60; n < whole.size(); n++) { open::PatchData tmp; if (!open::decodePatch(whole.data(), n, tmp)) { f.resize(n); break; } } }
    auto& trunc = mp->files[lastName + "/short.patch"];
    if (nKinds > 1) { mp->files[lastName + "/wrong.patch"] = mp->files[firstName + "/t.patch"];
      check(!ps->loadPatch("wrong", *fat, true), "a file of the first engine does not load into a patch of the last engine"); }
    check(!ps->loadPatch("short", *fat, true), "a file cut in the middle of a field is refused");
    check(!ps->loadPatch("missing", *fat, true) && *fat->getParamValue(0) == before, "a missing file fails and the patch is untouched");
    // An engine this build lacks: a .patch of it, its type id from a stock project and its folder must all be harmless
    // (no crash, no load, nothing listed, an Init patch of the first engine instead). PERC (.patch engine 6, Polyend
    // kDrumSynth) is that engine unless it is picked, else it is Shaping (kShapingSynth, never built, .patch engine 0x7E)
    {
#ifdef SYNTH_ENGINE_PERC
      const InstrumentTypeId kAbsent = InstrumentTypeId::kShapingSynth; const int kAbsentEngine = 0x7E; const char* const kAbsentName = "absent";
#else
      const InstrumentTypeId kAbsent = InstrumentTypeId::kDrumSynth; const int kAbsentEngine = 6 /* ot::kSynthEnginePerc */; const char* const kAbsentName = "PERC";
#endif
      auto src = ps->createPatch(kLead); open::PatchData pd; static_cast<open::OpenPatch&>(*src).exportData(pd);
      pd.engine = kAbsentEngine; uint8_t pbuf[4096]; const size_t pn = open::encodePatch(pd, pbuf, sizeof(pbuf));
      bool refused = pn > 0, untouched = true, decoded = pn > 0;
      for (const auto& kd : kinds) {
        const InstrumentTypeId k = kd.id;
        auto t = ps->createPatch(int(k)); const float b0 = *t->getParamValue(0);
        const char* nm = open::engineDefForType(int(k))->name;
        mp->files[std::string(nm) + "/absent.patch"].assign(pbuf, pbuf + pn);
        refused = refused && !ps->loadPatch("absent", *t, true); untouched = untouched && *t->getParamValue(0) == b0;
      }
      open::PatchData back; decoded = decoded && open::decodePatch(pbuf, pn, back) && open::typeForEngineId(back.engine) == -1;
      printf("  absent engine: %s (.patch engine %d)\n", kAbsentName, kAbsentEngine);
      check(decoded && refused && untouched, "a .patch of an engine this build lacks is refused by every engine and leaves the patch untouched");
      auto pp = ps->createPatch(int(kAbsent));   // stale type id from a stock project
      check(pp && pp->getMetadata().instrumentTypeId == kLead && int(pp->getMetadata().params.size()) == open::engineDefForType(kLead)->paramCount,
            "createPatch(absent type) falls back to an Init patch of the first engine");
      check(ps->listPatchesByType(int(kAbsent)).empty() && s4->getInstrumentName(int(kAbsent)).empty(),
            "an absent type lists no patches and has no instrument name");
      check(!ps->loadPatch("absent", *pp, true) && !ws->loadPatch("0", *pp, true), "loading into the fallback patch from an absent engine or missing files fails cleanly");
    }
#ifndef SYNTH_ENGINE_HANDTYPE
    // Hand-Type (stored 15, type id and .patch engine 0x87) is in the source tree but not in the release set: a project or a
    // patch from a build that has it is in the "missing" state (open_engine.h missingDef: one placeholder for every
    // plugin engine number, type open::kMissingTypeId): no parameters or engine, silent, its patch files never read into it or
    // written over
    {
      const InstrumentTypeId kHand = static_cast<InstrumentTypeId>(0x87);
      const int kMiss = open::kMissingTypeId;
      auto src = ps->createPatch(kLead); open::PatchData pd; static_cast<open::OpenPatch&>(*src).exportData(pd);
      pd.engine = 0x87; uint8_t pbuf[4096]; const size_t pn = open::encodePatch(pd, pbuf, sizeof(pbuf));
      bool refused = pn > 0, untouched = true;
      for (const auto& kd : kinds) {
        auto t = ps->createPatch(int(kd.id)); const float b0 = *t->getParamValue(0);
        mp->files[std::string(open::engineDefForType(int(kd.id))->name) + "/hand.patch"].assign(pbuf, pbuf + pn);
        refused = refused && !ps->loadPatch("hand", *t, true); untouched = untouched && *t->getParamValue(0) == b0;
      }
      const open::EngineDef* hd = open::missingDef(15);
      check(refused && untouched && open::typeForEngineId(0x87) == kMiss && hd && !open::engineOf(hd) && hd->paramCount == 0 &&
              hd->typeId == kMiss && open::engineDefForType(kMiss) == hd && open::typeForStored(15) == kMiss &&
              open::engineUiForStored(15) == -1 && !open::engineDefForType(int(kHand)) && std::string(open::missingName(15)) == "#15",
            "Hand-Type is not in this build: its .patch is refused by every engine, stored 15 is the missing placeholder (\"#15\" unnamed)");
      check(open::engineNameRemember(15, "HANDTYPE") && !open::engineNameRemember(15, "HANDTYPE") && std::string(open::missingName(15)) == "HANDTYPE" &&
              std::string(open::missingName(1)).empty(),
            "a remembered name (plug_synth.cpp /Plugins/names.txt) names the missing number, a number that is not missing has none");
      auto hp = ps->createPatch(kMiss);
      mw->files["0.patch"].assign(pbuf, pbuf + pn);
      const auto before = mw->files["0.patch"];
      check(hp && hp->getMetadata().instrumentTypeId == kMiss && hp->getMetadata().params.empty() && ps->listPatchesByType(kMiss).empty() &&
              ws->loadPatch("0", *hp, true) && ws->savePatch("0", *hp) && mw->files["0.patch"] == before && !mw->files.count("0.patch.tmp"),
            "a Hand-Type part is the placeholder: no parameters, its Workspace file loads as done and is never written over");
#ifdef SMOKE_PLUGIN_ENGINE
      const int nList = nKinds + 2 + kBig + CHIP_PLUG;   // the attached plugin engine, the library engine that is not installed, the big library
#else
      const int nList = nKinds + CHIP_PLUG;
#endif
      check(open::engineCount() == nList && open::engineUiForStored(open::engineAt(nList - 1).stored) == nList - 1 &&
              open::engineAt(0).builtin == 0, "the engine list is the built-in set (and the two plugin engines), by stored number");
    }
#endif
    // ANY plugin engine number is kept, no list. Stored 99 with .patch engine 0xC7 is in no table of this firmware (a
    // future engine): the part keeps its number (Synth::validateSynthPartSettings accepts it), shows "Missing: #99" or the remembered
    // name, plays nothing, and its slot files round-trip byte for byte (load, save, the backup an engine change makes, its restore)
    {
      const int kMiss = open::kMissingTypeId;
      const open::EngineDef* xd = open::missingDef(99);
      check(xd && !open::engineOf(xd) && open::typeForStored(99) == kMiss && open::engineUiForStored(99) == -1 &&
              std::string(open::missingName(99)) == "#99" && open::typeForEngineId(0xC7) == kMiss,
            "stored 99 / engine 0xC7 (in no list): the missing placeholder, \"Missing: #99\"");
      check(!open::missingDef(5) && open::typeForStored(5) == -1 && !open::missingDef(300) && open::typeForStored(300) == -1 &&
              !open::missingDef(-1) && open::typeForEngineId(0x7F) == -1 && open::typeForEngineId(7) == -1,
            "outside the plugin numbers (Polyend's 0 to 5 this build lacks, over 255, negative): no placeholder, the part takes the defaults");
      // CHIP is a plugin (chip.plg, stored 6, .patch engine 8): without it a part on CHIP and a CHIP .patch are Missing, not reset
#ifndef SMOKE_CHIP_PLUGIN   // (the variant with the CHIP plugin has it)
      check(open::missingDef(6) && !open::engineOf(open::missingDef(6)) && open::typeForStored(6) == kMiss && open::engineUiForStored(6) == -1 &&
              std::string(open::missingName(6)) == "CHIP" && open::typeForEngineId(8) == kMiss && !open::engineNameRemember(6, "CHIP"),
            "stored 6 / engine 8 (CHIP, a plugin): the missing placeholder, \"Missing: CHIP\" without the card having told the name");
#endif
      auto src = ps->createPatch(kLead); open::PatchData pd; static_cast<open::OpenPatch&>(*src).exportData(pd);
      pd.engine = 0xC7; uint8_t pbuf[4096]; const size_t pn = open::encodePatch(pd, pbuf, sizeof(pbuf));
      const std::vector<uint8_t> file0(pbuf, pbuf + pn);
      const std::vector<uint8_t> file3 = file0;   // slot 3
      mw->files["1.patch"] = file0; mw->files["1-3.patch"] = file3; mw->files.erase("1-b.patch");
      auto xp = ws->createPatch(kMiss);
      bool same = xp && xp->getMetadata().params.empty() && ws->loadPatch("1", *xp, true) && ws->savePatch("1", *xp) &&
                  ws->loadPatch("1-3", *xp, true) && ws->savePatch("1-3", *xp);
      open::patchBankSetLive(1, xp.get()); open::patchBankPreload(1, *xp, *ws);
      same = same && !open::patchBankApply(1, 3);   // no parameters: nothing to apply, nothing written
      // the part changes to a built-in engine: slot 0 of the missing engine is backed up first (as for any engine), then restored
      const bool backedUp = open::patchBackupSave(1, *xp, *ws) == open::Backup::kSaved && mw->files["1-b.patch"] == file0;
      open::patchBankSetLive(1, nullptr);
      auto lead = ws->createPatch(kLead); ws->savePatch("1", *lead);
      auto back = ws->createPatch(kMiss);
      const bool restored = open::patchBackupRestore(1, *back, *ws) && mw->files["1.patch"] == file0;
      check(same && mw->files["1.patch"] == file0 && mw->files["1-3.patch"] == file3 && !mw->files.count("1.patch.tmp"),
            "stored 99: its slot files load as done and are never written over (byte for byte)");
      check(backedUp && restored, "stored 99: an engine change backs its slot 0 up and switching back restores the same bytes");
      mw->files.erase("1.patch"); mw->files.erase("1-3.patch"); mw->files.erase("1-b.patch");
    }
    // workspace store: flat N.patch, as Synth::savePatchToWorkspace / loadPatchFromWorkspace use it
    auto w0 = ws->createPatch(kLead); const float w0v = float(w0->getMetadata().params[0].maxValue); w0->setParamValue(0, w0v, Patch::ParamChangeSource::kKnob);
    check(ws->savePatch("0", *w0) && mw->files.count("0.patch") == 1, "workspace store writes Workspace/0.patch (no type folder)");
    auto w1 = ws->createPatch(kLead);
    check(ws->loadPatch("0", *w1, true) && *w1->getParamValue(0) == w0v, "project reload: the edited value comes back from Workspace/0.patch");
    // ---- patch slots and the Patch step FX: <P>.patch is slot 0 (stock opens it), <P>-n.patch is slot n, all in the project
    {
      mw->files.clear();   // a clean Workspace
      // the raw values of the patch: getParamValue gives the edited ones while the FX has replaced them, these tests look at what plays
      auto sameValues = [](Patch& a, Patch& b) { const size_t n = a.getMetadata().params.size(); bool same = n == b.getMetadata().params.size();
        float va[open::kMaxParams], vb[open::kMaxParams];
        if (same) { static_cast<open::OpenPatch&>(a).getValuesRaw(va); static_cast<open::OpenPatch&>(b).getValuesRaw(vb); }
        for (size_t i = 0; i < n && same; i++) same = va[i] == vb[i]; return same; };
      auto fill = [](Patch& p, float t) { const auto& m = p.getMetadata();
        for (size_t i = 0; i < m.params.size(); i++) { const float a = float(m.params[i].minValue), b = float(m.params[i].maxValue); p.setParamValue(int(i), a + (b - a) * t, Patch::ParamChangeSource::kKnob); } };
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      bool names = true, fx = true, back = true, keepsMacros = true, bad = true, missing = true, sel = true, pend = true, edits = true,
           revert = true, engineKeeps = true, engineBack = true, changed = true;
      names = nameOf(0, 0) == "0" && nameOf(1, 0) == "1" && nameOf(0, 1) == "0-1" && nameOf(2, 15) == "2-15";
      int part = 0;
      for (const auto& k : kinds) {
        const int myPart = part++ % open::kPatchBankParts;
        auto base = ws->createPatch(int(k.id)), lo = ws->createPatch(int(k.id)), hi = ws->createPatch(int(k.id));
        fill(*base, 0.5f); fill(*lo, 0.1f); fill(*hi, 0.9f);
        // slot 0 = base, slot 1 = lo, slot 3 = hi, slot 2 has no file
        ws->savePatch(nameOf(myPart, 0), *base); ws->savePatch(nameOf(myPart, 1), *lo); ws->savePatch(nameOf(myPart, 3), *hi);
        const bool files = mw->files.count(nameOf(myPart, 0) + ".patch") && mw->files.count(nameOf(myPart, 1) + ".patch") &&
                           mw->files.count(nameOf(myPart, 3) + ".patch") && !mw->files.count(nameOf(myPart, 2) + ".patch");
        names = names && files;
        auto live = ws->createPatch(int(k.id));
        ws->loadPatch(nameOf(myPart, 0), *live, true); live->setMacroDisplayName(0, "Keep");   // not in any slot file
        changed = changed && !sameValues(*base, *lo) && !sameValues(*lo, *hi) && !sameValues(*base, *hi);
        open::patchBankSetLive(myPart, live.get());
        open::patchBankPreload(myPart, *live, *ws);
        // the FX: slot n copies the values of <P>-n.patch over the live patch, slot 0 (the open one) brings the edited values back
        fx = fx && open::patchBankApply(myPart, 1) && sameValues(*live, *lo);
        fx = fx && open::patchBankApply(myPart, 3) && sameValues(*live, *hi);
        fx = fx && open::patchBankApply(myPart, 0) && sameValues(*live, *base);
        keepsMacros = keepsMacros && live->getMetadata().macros[0].displayName == "Keep";
        // a slot with no file and slots out of range are ignored, the values stay
        open::patchBankApply(myPart, 1);
        for (int ign : {2, 4, 15, 16, 99, -1}) missing = missing && !open::patchBankApply(myPart, ign) && sameValues(*live, *lo);
        // edited, unsaved values of the open slot survive an FX round trip and a restore
        open::patchBankRestore(myPart);
        live->setParamValue(0, float(live->getMetadata().params[0].maxValue), Patch::ParamChangeSource::kKnob);
        auto edited = ws->createPatch(int(k.id)); ws->savePatch("edited", *live); ws->loadPatch("edited", *edited, true);
        open::patchBankApply(myPart, 3);
        back = back && sameValues(*live, *hi);
        open::patchBankRestore(myPart);
        back = back && sameValues(*live, *edited);
        open::patchBankApply(myPart, 3); open::patchBankApply(myPart, 0);
        back = back && sameValues(*live, *edited);
        mw->files.erase("edited.patch");
        ws->loadPatch(nameOf(myPart, 0), *live, true);   // back to the saved slot 0
        // the editor: open slot 1 (file), slot 2 (no file: a copy of the open one, nothing is written), slot 3 again
        sel = sel && open::patchBankCurrent(myPart) == 0 && open::patchBankSelect(myPart, 0, *live, *ws) == open::SlotSelect::kSame;
        sel = sel && open::patchBankSelect(myPart, 1, *live, *ws) == open::SlotSelect::kLoaded && sameValues(*live, *lo) && open::patchBankCurrent(myPart) == 1;
        sel = sel && open::patchBankSelect(myPart, 2, *live, *ws) == open::SlotSelect::kCopied && sameValues(*live, *lo) && open::patchBankCurrent(myPart) == 2;
        pend = pend && !mw->files.count(nameOf(myPart, 2) + ".patch");   // opening an empty slot writes no file
        pend = pend && !open::patchBankApply(myPart, 4) ;               // and the bank does not have it either
        // library preview over the pending copy, then Cancel: back to the slot it began from (slot 1)
        fill(*live, 0.3f);
        revert = revert && open::patchBankRevert(myPart, *live, *ws) && sameValues(*live, *lo);
        // a pending copy passed on: slot 4 is still a copy of slot 1
        revert = revert && open::patchBankSelect(myPart, 4, *live, *ws) == open::SlotSelect::kCopied;
        fill(*live, 0.3f);
        revert = revert && open::patchBankRevert(myPart, *live, *ws) && sameValues(*live, *lo);
        // the user edits slot 4 and the project saves it: the file <P>-4.patch appears and the FX can use it
        fill(*live, 0.7f);
        auto seven = ws->createPatch(int(k.id)); fill(*seven, 0.7f);
        open::patchSaveOpenSlot(myPart, *live, *ws);   // Synth::savePatchToWorkspace
        edits = edits && mw->files.count(nameOf(myPart, 4) + ".patch") == 1;
        edits = edits && open::patchBankSelect(myPart, 3, *live, *ws) == open::SlotSelect::kLoaded && sameValues(*live, *hi);
        edits = edits && open::patchBankApply(myPart, 4) && sameValues(*live, *seven) && open::patchBankApply(myPart, 3) && sameValues(*live, *hi);
        edits = edits && open::patchBankSelect(myPart, 0, *live, *ws) == open::SlotSelect::kLoaded && sameValues(*live, *base);
        // project reload: a fresh bank from the files gives the same slots and the editor is on slot 0 again
        open::patchBankPreload(myPart, *live, *ws);
        edits = edits && open::patchBankCurrent(myPart) == 0 && open::patchBankApply(myPart, 4) && sameValues(*live, *seven) && open::patchBankApply(myPart, 0);
        // engine change: the files of the old engine stay but are ignored by the new engine
        if (nKinds > 1) {
          const auto& other = kinds[(&k == &kinds[0]) ? 1 : 0];
          auto fresh = ws->createPatch(int(other.id));            // the Init patch of the new engine
          const size_t before = mw->files.size();
          open::patchBankSetLive(myPart, fresh.get());
          open::patchBankPreload(myPart, *fresh, *ws);            // what Synth::setInstrumentType does
          bool ignored = true;
          for (int sl = 0; sl < 16; sl++) ignored = ignored && !open::patchBankApply(myPart, sl == 0 ? 1 : sl);
          engineKeeps = engineKeeps && ignored && open::patchBankCurrent(myPart) == 0 && mw->files.size() == before;   // no file lost
          engineKeeps = engineKeeps && open::patchBankSelect(myPart, 1, *fresh, *ws) == open::SlotSelect::kOtherEngine && open::patchBankCurrent(myPart) == 1 - 1;
          engineKeeps = engineKeeps && open::patchBankSelect(myPart, 9, *fresh, *ws) == open::SlotSelect::kCopied;   // a free slot still opens
          // the part gets the first engine back: slot 0 is a new Init patch (as stock does), slots 1..15 come back
          auto init = ws->createPatch(int(k.id));
          ws->savePatch(nameOf(myPart, 0), *init);
          open::patchBankSetLive(myPart, live.get());
          open::patchBankPreload(myPart, *live, *ws);
          engineBack = engineBack && open::patchBankApply(myPart, 1) && sameValues(*live, *lo) && open::patchBankApply(myPart, 3) && sameValues(*live, *hi) && open::patchBankApply(myPart, 4) && sameValues(*live, *seven);
        }
        // a foreign file at a slot: the editor refuses it, the FX never uses it (engine of the file is not the part's)
        if (nKinds > 1) {
          auto foreign = ws->createPatch(int((&k == &kinds[0]) ? kinds[1].id : kinds[0].id)); ws->savePatch(nameOf(myPart, 6), *foreign);
          open::patchBankPreload(myPart, *live, *ws);
          sel = sel && !open::patchBankApply(myPart, 6) && open::patchBankSelect(myPart, 6, *live, *ws) == open::SlotSelect::kOtherEngine;
        }
        open::patchBankSetLive(myPart, nullptr);
        for (int sl = 0; sl < 16; sl++) mw->files.erase(nameOf(myPart, sl) + ".patch");
      }
      check(changed, "slot test patches differ from each other (all engines of this build)");
      check(names, "slot files: slot 0 is <P>.patch, slot n is <P>-n.patch (0-1, 2-15), only slots that were saved exist");
      check(fx, "Patch FX: value n copies slot n's file over the live patch, the open slot (0) brings the saved values back (all engines)");
      check(keepsMacros, "Patch FX leaves the macros of the part alone");
      check(missing, "Patch FX: a slot with no file and values 4, 15, 16, 99, -1 are ignored, the values stay");
      check(back, "Patch FX: edited, unsaved values of the open slot come back after the FX (restore or slot = open slot)");
      check(sel, "editor slot select: loads a slot file, an empty slot starts as a copy of the open one, a foreign file is refused");
      check(pend, "an empty slot opened in the editor writes no file and is not in the FX bank until it is saved");
      check(revert, "Cancel in the library browser reloads the open slot (a pending copy: the slot it began from)");
      check(edits, "a saved slot reaches the bank and the files, a project reload rebuilds the same bank on slot 0");
      check(nKinds < 2 || engineKeeps, "engine change: old slot files stay, are ignored and cannot be opened, empty slots still open");
      check(nKinds < 2 || engineBack, "engine change: switching back brings slots 1..15 of that engine back, slot 0 is the new Init");
    }
    // ---- Morph step FX (patchBankMorph): blend of the open slot (A) and a bank slot (B) by 0..100, every engine of this build
    {
      mw->files.clear();
      auto raw = [](Patch& p) { std::vector<float> v(p.getMetadata().params.size()); static_cast<open::OpenPatch&>(p).getValuesRaw(v.data()); return v; };
      auto fill = [](Patch& p, float t) { const auto& m = p.getMetadata();
        for (size_t i = 0; i < m.params.size(); i++) { const float a = float(m.params[i].minValue), b = float(m.params[i].maxValue); p.setParamValue(int(i), a + (b - a) * t, Patch::ParamChangeSource::kKnob); } };
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      // the kind of every parameter, written out again here from the Fmt list (not the firmware's morphKind): 0 lerp, 1 rounded, 2 switch at 50
      auto kindOf = [](open::Fmt f) { switch (f) {
          case open::Fmt::kEnum: case open::Fmt::kOnOff: case open::Fmt::kRatio:
#ifdef SYNTH_ENGINE_PERC
          case open::Fmt::kNote: case open::Fmt::kBodyWave:
#endif
            return 2;
          case open::Fmt::kInt: case open::Fmt::kSemi: return 1;
          default: return 0; } };
      bool ends = true, mid = true, half = true, target = true, bad = true, back = true, editor = true, cfg = true, step = true, anySwitch = false, anyLerp = false;
      int part = 0;
      for (const auto& k : kinds) {
        const int myPart = part++ % open::kPatchBankParts;
        auto base = ws->createPatch(int(k.id)), lo = ws->createPatch(int(k.id)), hi = ws->createPatch(int(k.id));
        fill(*base, 0.5f); fill(*lo, 0.1f); fill(*hi, 0.9f);
        ws->savePatch(nameOf(myPart, 0), *base); ws->savePatch(nameOf(myPart, 1), *lo); ws->savePatch(nameOf(myPart, 3), *hi);
        auto live = ws->createPatch(int(k.id));
        ws->loadPatch(nameOf(myPart, 0), *live, true);
        open::patchBankSetLive(myPart, live.get());
        open::patchBankPreload(myPart, *live, *ws);
        open::patchBankSetMorphTarget(myPart, -1);
        const auto A = raw(*live), L = raw(*lo), H = raw(*hi);
        const open::EngineDef* def = static_cast<open::OpenPatch&>(*live).getDef();
        // the ends are exactly the slots (the Patch FX path)
        ends = ends && open::patchBankMorph(myPart, 3, 100) && raw(*live) == H;
        ends = ends && open::patchBankMorph(myPart, 3, 0) && raw(*live) == A;
        ends = ends && open::patchBankMorph(myPart, 3, 255) && raw(*live) == H;   // past 100 is 100
        // 25 / 49 / 50 / 75: every parameter by its kind
        for (int amt : {25, 49, 50, 75}) {
          const bool ok = open::patchBankMorph(myPart, 3, amt);
          const auto V = raw(*live);
          bool same = ok && V.size() == A.size();
          for (size_t i = 0; same && i < V.size(); i++) {
            const int kd = def ? kindOf(def->params[i].fmt) : 0;
            const float lerp = A[i] + (H[i] - A[i]) * (float(amt) / 100.0f);
            float want = kd == 2 ? (amt >= 50 ? H[i] : A[i]) : kd == 1 ? std::nearbyint(lerp) : lerp;
            same = std::fabs(V[i] - want) <= 1e-4f * std::max(1.0f, std::fabs(want));
            const float lo_ = std::min(A[i], H[i]), hi_ = std::max(A[i], H[i]);
            same = same && V[i] >= lo_ - 0.5f && V[i] <= hi_ + 0.5f;   // never outside the two slots (a rounded one by half a step at most)
            if (kd == 2 && A[i] != H[i]) anySwitch = true;
            if (kd == 0 && A[i] != H[i]) anyLerp = true;
          }
          (amt == 50 || amt == 49 ? half : mid) = (amt == 50 || amt == 49 ? half : mid) && same;
        }
        // the macros and automation: A's below the half, B's from it
        open::patchBankMorph(myPart, 3, 49);
        cfg = cfg && &static_cast<open::OpenPatch&>(*live).live() == static_cast<open::OpenPatch&>(*live).ownCfg();
        open::patchBankMorph(myPart, 3, 50);
        cfg = cfg && &static_cast<open::OpenPatch&>(*live).live() != static_cast<open::OpenPatch&>(*live).ownCfg();
        // the editor shows the edited values while a blend plays
        for (size_t i = 0; i < A.size(); i++) editor = editor && *live->getParamValue(int(i)) == A[i];
        // the part's Morph target: -1 is slot 1 by default, then the slot that was set
        target = target && open::patchBankMorphTarget(myPart) == open::kMorphDefault;
        target = target && open::patchBankMorph(myPart, -1, 100) && raw(*live) == L;
        open::patchBankSetMorphTarget(myPart, 3);
        target = target && open::patchBankMorphTarget(myPart) == 3 && open::patchBankMorph(myPart, -1, 100) && raw(*live) == H;
        open::patchBankSetMorphTarget(myPart, 99);   // out of range: the default
        target = target && open::patchBankMorphTarget(myPart) == open::kMorphDefault;
        // B with no file (2), out of range or of no part: nothing changes
        open::patchBankMorph(myPart, 3, 30); const auto before = raw(*live);
        for (int ign : {2, 4, 16, 99}) bad = bad && !open::patchBankMorph(myPart, ign, 50) && raw(*live) == before;
        bad = bad && !open::patchBankMorph(-1, 3, 50) && !open::patchBankMorph(open::kPatchBankParts, 3, 50);
        // B = the open slot: A whatever the amount
        bad = bad && open::patchBankMorph(myPart, 0, 60) && raw(*live) == A;
        // after any blend the open slot's values come back (restore, Patch FX to the open slot, Morph 0)
        open::patchBankMorph(myPart, 3, 40); open::patchBankRestore(myPart); back = back && raw(*live) == A;
        open::patchBankMorph(myPart, 3, 40); back = back && open::patchBankApply(myPart, 0) && raw(*live) == A;
        open::patchBankMorph(myPart, 3, 40); back = back && open::patchBankMorph(myPart, 3, 0) && raw(*live) == A;
        // a blend after a Patch FX to slot 1 still starts from the open slot (A), not from slot 1
        open::patchBankApply(myPart, 1); const bool m1 = open::patchBankMorph(myPart, 3, 100) && raw(*live) == H;
        open::patchBankApply(myPart, 1); step = step && m1 && open::patchBankMorph(myPart, 1, 0) && raw(*live) == A;
        open::patchBankSetLive(myPart, nullptr);
        for (int sl = 0; sl < 16; sl++) mw->files.erase(nameOf(myPart, sl) + ".patch");
      }
      check(ends, "Morph FX: 0 plays the open slot, 100 (and more) the target slot, exactly (all engines)");
      check(mid, "Morph FX: 25 and 75 lerp numbers, round Int and Semi, keep discrete ones on the near slot (all engines)");
      check(half, "Morph FX: discrete parameters (Enum, On/Off, Ratio) switch at 50, 49 keeps the open slot's (all engines)");
      check(anyLerp && (nKinds < 2 || anySwitch), "Morph FX test patches have numeric and discrete parameters that differ");
      check(cfg, "Morph FX: the macros and automation are the open slot's below 50 and the target's from 50");
      check(editor, "Morph FX: the editor shows the open slot's edited values while a blend plays");
      check(target, "Morph target: default slot 1, a set target is used by a Morph FX without a Patch FX, out of range is the default");
      check(bad, "Morph FX: a target with no file, out of range or a bad part changes nothing, the open slot as target is the open slot");
      check(back, "Morph FX: restore, Patch FX to the open slot and Morph 0 all bring the open slot's values back");
      check(step, "Morph FX after a Patch FX blends from the open slot, not from the slot the Patch FX put in");
    }
    // ---- Morph target in the names file (m= line)
    {
      auto bytesOf = [](const char* t) { return std::vector<uint8_t>(t, t + std::strlen(t)); };
      uint8_t buf[open::kSlotNamesFileMax]; open::SlotNames in, out;
      in.morph = 1; bool m = open::encodeSlotNames(in, buf, sizeof(buf)) == 11;                     // the default: no line, no reason for a file
      m = m && !open::morphTargetSet(in);
      in.morph = 12; std::snprintf(in.name[2], sizeof(in.name[2]), "Pad");
      size_t n = open::encodeSlotNames(in, buf, sizeof(buf));
      m = m && std::string(reinterpret_cast<char*>(buf), n) == "tffnames 1\n2=Pad\nm=12\n";
      m = m && open::decodeSlotNames(buf, n, out) && out.morph == 12 && std::strcmp(out.name[2], "Pad") == 0;
      in.morph = 0; n = open::encodeSlotNames(in, buf, sizeof(buf));
      m = m && open::decodeSlotNames(buf, n, out) && out.morph == 0;                                // slot 0 is a valid target
      auto dec = [&](const char* t) { const auto v = bytesOf(t); open::decodeSlotNames(v.data(), v.size(), out); return int(out.morph); };
      m = m && dec("tffnames 1\n1=A\n") == -1 && dec("tffnames 1\nm=16\n") == -1 && dec("tffnames 1\nm=\n") == -1 && dec("tffnames 1\nm=3x\n") == -1;
      m = m && dec("tffnames 1\nm=007\n") == -1 && dec("tffnames 1\nm=7\r\n") == 7 && dec("tffnames 1\nm=4\nm=5\n") == 5;
      // a reader without the line (the 1.4.0 decoder skips any line that starts with neither a digit nor "b=") keeps the names
      m = m && dec("tffnames 1\nm=9\n3=Keep\n") == 9 && std::strcmp(out.name[3], "Keep") == 0;
      check(m, "names file m= line: written only for a target other than slot 1, read back, bad values ignored, names untouched");
      // the Workspace store: a part with only a Morph target gets a file, back to the default corrects it
      mw->files.clear(); open::SlotNames t; t.morph = 5;
      bool io = open::patchNamesWrite(2, *ws, t) && mw->files.count("2.names") == 1 && open::patchNamesRead(2, *ws, out) && out.morph == 5;
      t.morph = 1; io = io && open::patchNamesWrite(2, *ws, t) && mw->files["2.names"] == bytesOf("tffnames 1\n");
      mw->files.clear(); io = io && open::patchNamesWrite(2, *ws, t) && mw->files.count("2.names") == 0;   // default and no file: nothing written
      check(io, "names file: a Morph target alone writes the file, the default writes none (a project that never morphs gets no side file)");
      mw->files.clear();
    }
    // ---- real files from the device (project "OT Test 07 - VAP Only", one VAP part, saved by 1.1.0): slot 0 and slots 1..3 load,
    // slot 4 (named, never saved) opens as a copy, the names file reads (SMOKE_FIXTURES = synth-open/tools/fixtures)
#if defined(SMOKE_FIXTURES) && defined(SYNTH_ENGINE_VAP)
    {
      mw->files.clear();
      bool readAll = true;
      for (const char* f : {"0.patch", "0-1.patch", "0-2.patch", "0-3.patch", "0.names"}) {
        FILE* fp = std::fopen((std::string(SMOKE_FIXTURES) + "/ot-test-07/" + f).c_str(), "rb");
        readAll = readAll && fp; if (!fp) continue;
        auto& v = mw->files[f]; uint8_t b[4096]; size_t got; while ((got = std::fread(b, 1, sizeof(b), fp)) > 0) v.insert(v.end(), b, b + got);
        std::fclose(fp);
      }
      check(readAll, "device files: fixtures ot-test-07 read");
      bool dec = true;
      for (const char* f : {"0.patch", "0-1.patch", "0-2.patch", "0-3.patch"}) {
        open::PatchData pd; const auto& v = mw->files[f];
        const bool ok = open::decodePatch(v.data(), v.size(), pd) && open::typeForEngineId(pd.engine) == int(InstrumentTypeId::kVASynth);
        printf("  %s: %zu B, engine %d, %d params, %d macros -> %s\n", f, v.size(), int(pd.engine), pd.nParams, pd.nMacros, ok ? "VAP" : "REFUSED");
        dec = dec && ok;
      }
      check(dec, "device files: 0.patch and 0-1..0-3.patch decode as VAP");
      auto live = ws->createPatch(int(InstrumentTypeId::kVASynth));
      bool walk = ws->loadPatch("0", *live, true);
      open::patchBankSetLive(0, live.get());
      open::patchBankToSlotZero(0);
      open::patchBankPreload(0, *live, *ws);
      for (int sl : {1, 2, 3}) walk = walk && open::patchBankApply(0, sl);
      open::patchBankApply(0, 0);
      using SS = open::SlotSelect;
      const struct { int slot; SS want; } steps[] = {{1, SS::kLoaded}, {2, SS::kLoaded}, {3, SS::kLoaded}, {4, SS::kCopied}, {3, SS::kLoaded}, {0, SS::kLoaded}, {2, SS::kLoaded}, {0, SS::kLoaded}};
      auto walkSlots = [&](bool& ok) {
        for (const auto& st : steps) {
          const SS got = open::patchBankSelect(0, st.slot, *live, *ws);
          if (got != st.want) printf("  slot %d: select gave %d, want %d\n", st.slot, int(got), int(st.want));
          ok = ok && got == st.want;
        }
      };
      walkSlots(walk);
      check(walk, "device files: preload has slots 1..3, the editor walks 1 2 3 4 3 0 2 0 with no error");
      // the device error: no 8 KB block left on the heap, every slot select gave kError ("Error loading slot")
      // Patch FX bank populated: slots 1..3 apply and put exactly the values of their file into the live patch, slot 0 puts the edited ones back
      auto* livePatch = static_cast<open::OpenPatch*>(live.get());
      auto bankPopulated = [&](const char* tag) {
        bool ok = true;
        float edited[open::kMaxParams], got[open::kMaxParams], want[open::kMaxParams];
        livePatch->getValuesRaw(edited);
        int differ = 0;
        for (int sl : {1, 2, 3}) {
          open::PatchData pd; const auto& v = mw->files[sl == 1 ? "0-1.patch" : sl == 2 ? "0-2.patch" : "0-3.patch"];
          ok = ok && open::decodePatch(v.data(), v.size(), pd) && open::patchBankApply(0, sl);
          livePatch->getValuesRaw(got); livePatch->valuesFromData(pd, want);
          const bool same = std::memcmp(got, want, size_t(livePatch->paramCount()) * sizeof(float)) == 0;
          if (!same) printf("  %s: slot %d applied values differ from its file\n", tag, sl);
          ok = ok && same;
          differ += std::memcmp(got, edited, size_t(livePatch->paramCount()) * sizeof(float)) != 0;
        }
        ok = ok && open::patchBankApply(0, 0);
        livePatch->getValuesRaw(got);
        ok = ok && std::memcmp(got, edited, size_t(livePatch->paramCount()) * sizeof(float)) == 0 && differ > 0;
        if (!ok) printf("  %s: the Patch FX bank is empty or wrong (applied %d of 3 differ from slot 0)\n", tag, differ);
        return ok;
      };
      gShortHeap = 4096;   // the old 8 KB read buffer does not fit (the FX bank of a VAP part, 17 x 60 floats = 4080 B, still did)
      bool shortWalk = ws->loadPatch("0", *live, true);
      open::patchBankToSlotZero(0);
      open::patchBankPreload(0, *live, *ws);
      for (int sl : {1, 2, 3}) shortWalk = shortWalk && open::patchBankApply(0, sl);
      open::patchBankApply(0, 0);
      if (!shortWalk) printf("  short heap: load or preload failed\n");
      const bool fxPop4k = bankPopulated("4 KB cap");
      shortWalk = shortWalk && fxPop4k;
      walkSlots(shortWalk);
      auto saved = ws->createPatch(int(InstrumentTypeId::kVASynth));
      const bool sv = ws->savePatch("short", *live), ld = ws->loadPatch("short", *saved, true), rv = open::patchBankRevert(0, *live, *ws);
      if (!sv || !ld || !rv) printf("  short heap: save %d load %d revert %d\n", sv, ld, rv);
      shortWalk = shortWalk && sv && ld && rv;
      mw->files.erase("short.patch");
      gShortHeap = 0;
      check(shortWalk, "device files, no heap block over 4 KB: load, preload, walk, save and revert still work");
      check(fxPop4k, "device files, no heap block over 4 KB: Patch FX bank is populated after load (slots 1..3 apply their file values)");
      // the bank must not touch the heap at all: with nothing above 512 B it is still built
      gShortHeap = 512;
      open::patchBankToSlotZero(0);
      open::patchBankPreload(0, *live, *ws);
      check(bankPopulated("512 B cap"), "device files, no heap block over 512 B: Patch FX bank is still populated (rows are in SDRAM)");
      gShortHeap = 0;
      open::SlotNames nm;
      const bool names = open::patchNamesRead(0, *ws, nm) && std::strcmp(nm.name[1], "Brass Tacks") == 0 && std::strcmp(nm.name[2], "M1 Organ") == 0 &&
                         std::strcmp(nm.name[3], "Ratio") == 0 && std::strcmp(nm.name[4], "Ratio") == 0;
      check(names, "device files: 0.names gives Brass Tacks, M1 Organ, Ratio, Ratio for slots 1..4");
      open::patchBankSetLive(0, nullptr);
      mw->files.clear();
    }
#endif
    // ---- slot names side file <P>.names (open_slotnames.h codec, patchNamesRead / patchNamesWrite on the Workspace store)
    {
      mw->files.clear();
      auto bytesOf = [](const char* t) { return std::vector<uint8_t>(t, t + std::strlen(t)); };
      auto decode = [](const std::vector<uint8_t>& v, open::SlotNames& n) { return open::decodeSlotNames(v.data(), v.size(), n); };
      open::SlotNames in; std::snprintf(in.name[1], sizeof(in.name[1]), "Warm Pad"); std::snprintf(in.name[12], sizeof(in.name[12]), "Bass 12");
      std::snprintf(in.name[15], sizeof(in.name[15]), "%s", "0123456789012345678901234567890"); // 31 bytes, the longest
      // name[0] is the backup's name (b= line, tested with the slot 0 backup below), empty here: no line
      uint8_t buf[open::kSlotNamesFileMax]; const size_t n = open::encodeSlotNames(in, buf, sizeof(buf));
      const std::string text(reinterpret_cast<char*>(buf), n);
      check(text == "tffnames 1\n1=Warm Pad\n12=Bass 12\n15=0123456789012345678901234567890\n", "slot names file: text header, one slot=name line per named slot 1..15, no b= line without a backup");
      open::SlotNames out; const bool dec = open::decodeSlotNames(buf, n, out);
      bool same = dec; for (int sl = 1; sl < 16; sl++) same = same && std::strcmp(in.name[sl], out.name[sl]) == 0;
      check(same && out.name[0][0] == 0, "slot names file: encode then decode gives the same names (all 15 slots compared)");
      open::SlotNames full; for (int sl = 1; sl < 16; sl++) std::memset(full.name[sl], 'x', open::kSlotNameMax);
      check(open::encodeSlotNames(full, buf, sizeof(buf)) <= open::kSlotNamesFileMax && open::encodeSlotNames(full, buf, 5) == 0 && open::encodeSlotNames(full, buf, 40) == 0,
            "slot names file: the biggest file fits kSlotNamesFileMax, a too small buffer writes nothing");
      open::SlotNames cut; std::memset(cut.name[2], 'y', open::kSlotNameMax);
      const size_t cn = open::encodeSlotNames(cut, buf, sizeof(buf));
      check(cn == 11 + 2 + 31 + 1, "slot names file: a 31 byte name is written whole");
      // bounded reads of damaged files: nothing crashes, nothing past a limit is taken, good lines still count
      bool bad = true; open::SlotNames d;
      bad = bad && !decode(bytesOf(""), d) && !open::anySlotName(d);
      bad = bad && !decode(bytesOf("garbage\n1=Name\n"), d) && !open::anySlotName(d);                       // no header: the file is ignored whole
      bad = bad && !decode(bytesOf("tffnames 2\n1=Name\n"), d) && !open::anySlotName(d);                    // other version
      bad = bad && decode(bytesOf("tffnames 1\n"), d) && !open::anySlotName(d);                              // header only
      bad = bad && decode(bytesOf("tffnames 1\n0=zero\n16=sixteen\n99=x\n-1=neg\n1x=bad\n=none\n7=\n8\n"), d) && !open::anySlotName(d); // slot 0, 16.., malformed, empty name
      bad = bad && decode(bytesOf("tffnames 1\n3=0123456789012345678901234567890X\n"), d) && !open::anySlotName(d);         // 32 bytes: too long, skipped
      bad = bad && decode(bytesOf("tffnames 1\n4=ab\x01" "cd\n5=ok\n"), d) && d.name[4][0] == 0 && std::strcmp(d.name[5], "ok") == 0;   // control character: that line is skipped
      bad = bad && decode(bytesOf("tffnames 1\r\n2=Crlf\r\n"), d) == false;                                   // the header is exact: a CRLF file is not ours
      bad = bad && decode(bytesOf("tffnames 1\n2=Crlf\r\n6=Last"), d) && std::strcmp(d.name[2], "Crlf") == 0 && std::strcmp(d.name[6], "Last") == 0; // CR tolerated, no final newline
      bad = bad && decode(bytesOf("tffnames 1\n9=first\n9=second\n"), d) && std::strcmp(d.name[9], "second") == 0;           // duplicate: the last one
      { std::vector<uint8_t> big = bytesOf("tffnames 1\n"); while (big.size() < 5000) { auto l = bytesOf("1=a\n"); big.insert(big.end(), l.begin(), l.end()); }
        big.insert(big.end(), 3000, 'Z'); bad = bad && decode(big, d) && std::strcmp(d.name[1], "a") == 0; }                  // 8000 bytes: read stops at kSlotNamesFileMax
      { uint32_t seed = 12345; for (int round = 0; round < 3000; round++) { std::vector<uint8_t> r(size_t(seed % 700)); for (auto& b : r) { seed = seed * 1664525u + 1013904223u; b = uint8_t(seed >> 24); }
          if (round % 2 == 0 && r.size() > 11) std::memcpy(r.data(), "tffnames 1\n", 11);
          decode(r, d); for (int sl = 0; sl < 16; sl++) bad = bad && std::strlen(d.name[sl]) <= open::kSlotNameMax; } }          // random bytes, half of them behind a valid header
      check(bad, "slot names file: missing, empty, foreign, truncated and random files give no name or only the valid lines, names never pass 31 bytes");
      // the Workspace store: Workspace/<P>.names
      mw->files.clear(); mw->files["0.patch"] = bytesOf("stand-in patch bytes"); mw->files["0-1.patch"] = bytesOf("stand-in slot 1");
      const auto patchesBefore = mw->files;
      open::SlotNames back;
      bool io = !open::patchNamesRead(0, *ws, back) && !open::anySlotName(back);                                 // no file: unnamed, no crash
      io = io && open::patchNamesWrite(1, *ws, open::SlotNames()) && mw->files.count("1.names") == 0;           // nothing named and no file: nothing written
      io = io && open::patchNamesWrite(0, *ws, in) && mw->files.count("0.names") == 1 && mw->files.count("1.names") == 0;
      io = io && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Warm Pad") == 0 && std::strcmp(back.name[12], "Bass 12") == 0 && std::strcmp(back.name[15], in.name[15]) == 0 && back.name[2][0] == 0;
      io = io && !open::patchNamesRead(1, *ws, back) && !open::anySlotName(back);                                // another part has its own file
      open::SlotNames one; std::snprintf(one.name[1], sizeof(one.name[1]), "Renamed");
      io = io && open::patchNamesWrite(0, *ws, one) && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Renamed") == 0 && back.name[12][0] == 0; // a rewrite replaces the whole file
      io = io && open::patchNamesWrite(0, *ws, open::SlotNames()) && mw->files["0.names"] == bytesOf("tffnames 1\n") && open::patchNamesRead(0, *ws, back) && !open::anySlotName(back); // all names cleared: the file is corrected, not left stale
      mw->files["0.names"] = bytesOf("tffnames 1\n1=Fine\n\xff\xfe\x00\x01 junk"); io = io && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Fine") == 0;
      mw->files["0.names"] = std::vector<uint8_t>(100000, 'q'); io = io && !open::patchNamesRead(0, *ws, back) && !open::anySlotName(back);   // a huge foreign file is read up to the cap and refused
      mw->files["0.names"].clear(); io = io && !open::patchNamesRead(0, *ws, back);
      bool untouched = true; for (const auto& [k, v] : patchesBefore) untouched = untouched && mw->files.count(k) && mw->files[k] == v;
      check(io, "slot names: Workspace/<P>.names is written and read per part, a missing, empty or damaged file reads as no names, an unnamed part gets no file");
      check(untouched && mw->files.count("0.names") == 1, "slot names: the side file never touches a .patch file (stock files stay byte identical)");
      mw->files.clear();
    }
    // ---- full project cycle, as on the device: 3 parts with every slot 0..15 saved and named (31 byte names), Workspace -> project
    // folder (save) -> fresh Workspace (open), copied and pruned like Synth::copyWorkspacePatches, then the load path of
    // WorkspaceProjectLoad (bank preload twice per part as setInstrumentType + loadPatchFromWorkspace, names read). Every open is closed.
    {
      mw->files.clear(); mw->openNow = 0;
      const auto& k = kinds[0];
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      std::vector<std::unique_ptr<Patch>> slotPatch[open::kPatchBankParts];
      for (int pt = 0; pt < open::kPatchBankParts; pt++) {
        open::SlotNames nm;
        for (int sl = 0; sl < open::kPatchBankSlots; sl++) {
          auto p = ws->createPatch(int(k.id));
          const auto& m = p->getMetadata();
          for (size_t i = 0; i < m.params.size(); i++) { const float a = float(m.params[i].minValue), b = float(m.params[i].maxValue);
            p->setParamValue(int(i), a + (b - a) * float((sl * 7 + pt * 3 + int(i)) % 16) / 15.0f, Patch::ParamChangeSource::kKnob); }
          ws->savePatch(nameOf(pt, sl), *p); slotPatch[pt].push_back(std::move(p));
          if (sl > 0) std::snprintf(nm.name[sl], sizeof(nm.name[sl]), "P%d slot %02d name 0123456789abcd", pt, sl); // 31 bytes
        }
        open::patchNamesWrite(pt, *ws, nm);
      }
      // save: Workspace -> project, open: project -> a Workspace that still holds another project's files (slot 15 and names pruned)
      std::map<std::string, std::vector<uint8_t>> project = mw->files;
      mw->files.clear(); mw->files["0-15.patch"] = {1, 2, 3}; mw->files["1.names"] = {'x'};
      MemBankOps bankOps{ &project, &mw->files, "" };
      bool cyc = true;
      for (int pt = 0; pt < open::kPatchBankParts; pt++) cyc = cyc && open::copyPartBank(bankOps, pt, "S", "D", true);   // Synth::copyWorkspacePatches
      cyc = cyc && mw->files == project;
      std::unique_ptr<Patch> live[open::kPatchBankParts];
      for (int pt = 0; pt < open::kPatchBankParts; pt++) {
        live[pt] = ws->createPatch(int(k.id));
        open::patchBankSetLive(pt, live[pt].get());
        open::patchBankPreload(pt, *live[pt], *ws);                       // Synth::setInstrumentType
        cyc = cyc && ws->loadPatch(nameOf(pt, 0), *live[pt], true);       // Synth::loadWorkspacePatch
        open::patchBankPreload(pt, *live[pt], *ws);                       // Synth::reloadPatchBank
        open::SlotNames back; cyc = cyc && open::patchNamesRead(pt, *ws, back);
        for (int sl = 1; sl < open::kPatchBankSlots; sl++) { char want[40]; std::snprintf(want, sizeof(want), "P%d slot %02d name 0123456789abcd", pt, sl);
          cyc = cyc && std::strcmp(back.name[sl], want) == 0; }
        for (int sl = 15; sl >= 0; sl--) {
          cyc = cyc && open::patchBankApply(pt, sl);
          const auto& m = live[pt]->getMetadata();
          float got[open::kMaxParams], want[open::kMaxParams];   // what plays: getParamValue gives the edited values while the FX has replaced them
          static_cast<open::OpenPatch&>(*live[pt]).getValuesRaw(got); static_cast<open::OpenPatch&>(*slotPatch[pt][sl]).getValuesRaw(want);
          for (size_t i = 0; i < m.params.size() && cyc; i++) cyc = got[i] == want[i];
        }
        cyc = cyc && open::patchBankCurrent(pt) == 0;
      }
      check(cyc, "project cycle: 3 parts x 16 named slots save, copy and prune into a used Workspace, load, preload twice, every slot and name comes back");
      check(mw->openNow == 0, "project cycle: every file opened on the load and save path is closed again");
      bool zero = open::patchBankSelect(0, 5, *live[0], *ws) == open::SlotSelect::kLoaded && open::patchBankCurrent(0) == 5 && open::patchBankApply(0, 9);
      open::patchBankToSlotZero(0);   // Synth::loadPatchFromWorkspace, before slot 0 is read
      zero = zero && open::patchBankCurrent(0) == 0 && open::patchBankSelect(0, 0, *live[0], *ws) == open::SlotSelect::kSame;
      check(zero, "project load: the editor is back on slot 0 before slot 0 is read, a fallback save never writes a slot of the old project");
      for (int pt = 0; pt < open::kPatchBankParts; pt++) open::patchBankSetLive(pt, nullptr);
      mw->files.clear();
    }
    // ---- slot 0 backup of an engine change (<P>-b.patch): the file functions of the shim, then (below) the whole change with real files
    {
      mw->files.clear(); mw->openNow = 0;
      const int tA = int(kinds[0].id);
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      auto live = ws->createPatch(tA);
      open::patchBankSetLive(0, live.get());
      open::patchBankToSlotZero(0);
      open::patchBankPreload(0, *live, *ws);
      bool ok = nameOf(0, open::kBackupSlot) == "0-b" && nameOf(2, open::kBackupSlot) == "2-b" && nameOf(1, 15) == "1-15";
      using BK = open::Backup;
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSkipped && mw->files.count("0-b.patch") == 0;           // no slot 0 file yet: nothing to keep
      ws->savePatch("0", *live);
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSkipped && mw->files.count("0-b.patch") == 0;           // untouched Init: no backup
      const auto& m0 = live->getMetadata(); const float v0 = *live->getParamValue(0), hi = float(m0.params[0].maxValue), lo = float(m0.params[0].minValue);
      live->setParamValue(0, v0 == hi ? lo : hi, Patch::ParamChangeSource::kKnob);
      ws->savePatch("0", *live);
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSaved && mw->files["0-b.patch"] == mw->files["0.patch"];  // edited: byte copy
      const auto kept = mw->files["0-b.patch"];
      live->setParamValue(0, v0, Patch::ParamChangeSource::kKnob); ws->savePatch("0", *live);                          // slot 0 back to the Init values
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSkipped && mw->files["0-b.patch"] == kept;                // an older backup stays
      mw->files["0.patch"] = {1, 2, 3, 4};
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSkipped && mw->files["0-b.patch"] == kept;                // damaged slot 0 file: nothing to keep
      mw->files["0.patch"].assign(9000, 7);
      ok = ok && open::patchBackupSave(0, *live, *ws) == BK::kSkipped && mw->files["0-b.patch"] == kept;               // over kPatchFileMax
      check(ok, "slot 0 backup: an untouched Init, a damaged or missing slot 0 file leave the backup alone, an edited slot 0 is copied byte for byte");
      // restore: the backup is of this engine -> slot 0 file, live patch and bank; foreign engine, damaged or missing -> nothing changes
      ws->savePatch("0", *live);
      auto fresh = ws->createPatch(tA);
      bool rest = open::patchBackupRestore(0, *fresh, *ws) && mw->files["0.patch"] == kept && *fresh->getParamValue(0) == (v0 == hi ? lo : hi);
      open::patchBankSetLive(0, fresh.get()); open::patchBankPreload(0, *fresh, *ws);
      rest = rest && open::patchBankApply(0, 0);
      if (nKinds > 1) {
        const int tB = int(kinds[1].id); auto other = ws->createPatch(tB); const auto before = mw->files["0.patch"];
        rest = rest && !open::patchBackupRestore(0, *other, *ws) && mw->files["0.patch"] == before;                  // the backup is of engine A
      }
      mw->files["0-b.patch"] = {9, 9, 9}; auto f2 = ws->createPatch(tA); const auto before2 = mw->files["0.patch"];
      rest = rest && !open::patchBackupRestore(0, *f2, *ws) && mw->files["0.patch"] == before2;
      mw->files.erase("0-b.patch");
      rest = rest && !open::patchBackupRestore(0, *f2, *ws) && mw->files["0.patch"] == before2;
      check(rest, "slot 0 backup: restore needs a backup of the engine (the file's engine field decides), else slot 0 and the live patch stay");
      // no heap block over 512 B: backup and restore work through the SDRAM scratch
      mw->files["0.patch"] = kept; mw->files.erase("0-b.patch");
      gShortHeap = 512;
      const bool small = open::patchBackupSave(0, *live, *ws) == BK::kSaved && open::patchBackupRestore(0, *fresh, *ws);
      gShortHeap = 0;
      check(small && mw->files["0-b.patch"] == kept, "slot 0 backup: with no heap block over 512 B backup and restore still work (scratch in SDRAM)");
      check(mw->openNow == 0, "slot 0 backup: every file opened is closed again");
      // names file: the backup's name is the line b=<name>
      open::SlotNames in; std::snprintf(in.name[0], sizeof(in.name[0]), "Old Pad"); std::snprintf(in.name[3], sizeof(in.name[3]), "Three");
      uint8_t buf[open::kSlotNamesFileMax]; const size_t n = open::encodeSlotNames(in, buf, sizeof(buf));
      const std::string text(buf, buf + n);
      open::SlotNames out; const bool dec = open::decodeSlotNames(buf, n, out);
      open::SlotNames only; std::snprintf(only.name[0], sizeof(only.name[0]), "x");
      open::SlotNames d2;
      bool cod = text == "tffnames 1\nb=Old Pad\n3=Three\n" && dec && std::strcmp(out.name[0], "Old Pad") == 0 && std::strcmp(out.name[3], "Three") == 0 && open::anySlotName(only);
      const std::string junk = "tffnames 1\nb=\nb\nbb=x\n0=zero\nb=ok\n";
      cod = cod && open::decodeSlotNames(reinterpret_cast<const uint8_t*>(junk.data()), junk.size(), d2) && std::strcmp(d2.name[0], "ok") == 0 && d2.name[1][0] == 0;
      cod = cod && open::encodeSlotNames(in, buf, 16) == 0;                                                     // too small for the b= line
      std::memset(in.name[0], 'z', open::kSlotNameMax); for (int sl = 1; sl < 16; sl++) std::memset(in.name[sl], 'x', open::kSlotNameMax);
      cod = cod && open::encodeSlotNames(in, buf, sizeof(buf)) <= open::kSlotNamesFileMax && open::encodeSlotNames(in, buf, sizeof(buf)) > 500;
      check(cod, "slot names file: b=<name> carries the backup's name, slot 0 lines stay refused, the biggest file with a backup name still fits");
      open::patchBankSetLive(0, nullptr);
      mw->files.clear();
    }
#if defined(SMOKE_FIXTURES) && defined(SYNTH_ENGINE_VAP)
    // ---- the whole engine change with the real files of the device (project "OT Test 07 - VAP Only": VAP slot 0 and slots 1..3 named
    // Brass Tacks, M1 Organ, Ratio). The Model below mirrors, step for step, what Synth::backupSlotZero / setInstrumentType /
    // reloadPatchBank(keepNames) / restoreSlotZeroBackup / persistSlotNames / selectPatchSlot do around the shim calls (core Synth.cpp
    // is not compiled here): same calls in the same order, the names kept in the same places.
    {
      const int tV = int(InstrumentTypeId::kVASynth);
      int others[2] = { -1, -1 }, no = 0;
      for (const auto& kd : kinds) if (int(kd.id) != tV && no < 2) others[no++] = int(kd.id);
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      std::map<std::string, std::vector<uint8_t>> fixture;
      bool read = true;
      for (const char* f : {"0.patch", "0-1.patch", "0-2.patch", "0-3.patch", "0.names"}) {
        FILE* fp = std::fopen((std::string(SMOKE_FIXTURES) + "/ot-test-07/" + f).c_str(), "rb"); read = read && fp; if (!fp) continue;
        uint8_t b[4096]; size_t got; while ((got = std::fread(b, 1, sizeof(b), fp)) > 0) fixture[f].insert(fixture[f].end(), b, b + got);
        std::fclose(fp);
      }
      check(read && no == 2, "engine change: fixtures read and the build has two engines besides VAP");
      struct Model {
        std::unique_ptr<Patch> live; int type = 0; std::string name, projName, slotNames[16], backupName; bool dirty = false;
      } m;
      auto savePart = [&]() {                                           // Synth::savePatchToWorkspace
        const bool saved = open::patchSaveOpenSlot(0, *m.live, *ws); open::settleDirtyAfterSave(saved, m.dirty); return saved; };
      auto persist = [&]() {                                            // Synth::persistSlotNames
        open::SlotNames nm; std::snprintf(nm.name[0], sizeof(nm.name[0]), "%s", m.backupName.c_str());
        const int cur = open::patchBankCurrent(0);
        for (int sl = 1; sl < 16; sl++) { const std::string& s = sl == cur ? m.name : m.slotNames[sl]; if (s != "Unnamed") std::snprintf(nm.name[sl], sizeof(nm.name[sl]), "%s", s.c_str()); }
        open::patchNamesWrite(0, *ws, nm); };
      auto openProject = [&](const std::map<std::string, std::vector<uint8_t>>& project, int type, const char* slot0Name) {   // project open: copyWorkspacePatches, load path
        for (int sl = 0; sl <= open::kBackupSlot; sl++) { const std::string f = nameOf(0, sl) + ".patch";
          if (project.count(f)) mw->files[f] = project.at(f); else if (sl > 0) mw->files.erase(f); }
        if (project.count("0.names")) mw->files["0.names"] = project.at("0.names"); else mw->files.erase("0.names");
        m.type = type; m.live = ws->createPatch(type); open::patchBankSetLive(0, m.live.get());
        for (auto& s : m.slotNames) s.clear(); m.backupName.clear();
        open::patchBankPreload(0, *m.live, *ws);                                    // Synth::setInstrumentType
        open::patchBankToSlotZero(0);                                               // Synth::loadPatchFromWorkspace
        const bool loaded = ws->loadPatch("0", *m.live, true);
        open::patchBankPreload(0, *m.live, *ws);                                    // Synth::reloadPatchBank
        open::SlotNames nm; open::patchNamesRead(0, *ws, nm);                       // Synth::loadSlotNames
        for (int sl = 1; sl < 16; sl++) m.slotNames[sl] = nm.name[sl];
        m.backupName = nm.name[0]; m.name = m.projName = slot0Name; m.dirty = false; return loaded; };
      auto selectSlot = [&](int slot) {                                 // Synth::selectPatchSlot
        const int prev = open::patchBankCurrent(0);
        if (m.dirty) savePart();
        const auto r = open::patchBankSelect(0, slot, *m.live, *ws);
        if (r == open::SlotSelect::kLoaded || r == open::SlotSelect::kCopied) {
          m.slotNames[prev] = m.name;
          if (slot == 0) m.name = m.slotNames[0].empty() ? "Init" : m.slotNames[0];
          else if (r == open::SlotSelect::kLoaded) m.name = m.slotNames[slot].empty() ? "Unnamed" : m.slotNames[slot];
          m.dirty = false; persist(); }
        return r; };
      auto changeEngine = [&](int type) {                               // SynthEditor::changeSynthModel
        if (m.dirty && open::patchBankCurrent(0) > 0 && !savePart()) return false;   // Synth::flushPatchSlot
        if (m.dirty && !savePart()) return false;                       // Synth::backupSlotZero
        const auto bk = open::patchBackupSave(0, *m.live, *ws);
        if (!open::backupAllowsEngineChange(bk)) return false;          // a failed backup: the engine stays
        if (bk == open::Backup::kSaved) { m.backupName = m.projName; persist(); }
        m.type = type; auto fresh = ws->createPatch(type);              // Synth::setInstrumentType
        open::patchBankSetLive(0, fresh.get()); m.live = std::move(fresh); m.name = "Init";
        open::patchBankPreload(0, *m.live, *ws); m.slotNames[0].clear();
        if (open::patchBackupRestore(0, *m.live, *ws)) { m.name = m.backupName.empty() ? "Unnamed" : m.backupName; m.dirty = false; }   // Synth::restoreSlotZeroBackup
        else { open::patchSaveOpenSlot(0, *m.live, *ws); m.dirty = false; }                        // initCurrentPatch -> initPatch
        m.projName = m.name;
        persist(); return true; };                                       // the autosave that follows
      auto sameAsFile = [&](const std::vector<uint8_t>& file) {          // the live patch holds the values of that file
        open::PatchData pd; auto& op = static_cast<open::OpenPatch&>(*m.live);
        if (!open::decodePatch(file.data(), file.size(), pd) || open::typeForEngineId(pd.engine) != m.type) return false;
        float want[open::kMaxParams], got[open::kMaxParams]; op.valuesFromData(pd, want); op.getValuesRaw(got);
        return std::memcmp(want, got, size_t(op.paramCount()) * sizeof(float)) == 0; };
      auto engineOf = [&](const std::string& f) { open::PatchData pd; const auto& v = mw->files[f]; return open::decodePatch(v.data(), v.size(), pd) ? open::typeForEngineId(pd.engine) : -2; };
      auto namesFile = [&]() { open::SlotNames nm; open::patchNamesRead(0, *ws, nm); return nm; };
      auto start = [&]() { mw->files.clear(); mw->openNow = 0; return openProject(fixture, tV, "Fixture Zero"); };
      auto isInit = [&](int type) {                                     // slot 0 is an untouched Init of that engine: same bytes as a new patch saved
        auto p = ws->createPatch(type); open::PatchData pd; static_cast<open::OpenPatch&>(*p).exportData(pd);
        uint8_t b[4096]; const size_t n = open::encodePatch(pd, b, sizeof(b)); return mw->files["0.patch"] == std::vector<uint8_t>(b, b + n); };
      auto namesKept = [&]() { auto nm = namesFile();
        return std::strcmp(nm.name[1], "Brass Tacks") == 0 && std::strcmp(nm.name[2], "M1 Organ") == 0 && std::strcmp(nm.name[3], "Ratio") == 0 &&
               m.slotNames[1] == "Brass Tacks" && m.slotNames[2] == "M1 Organ" && m.slotNames[3] == "Ratio"; };

      // A -> B -> A
      bool ok = start() && sameAsFile(fixture["0.patch"]) && namesKept();
      changeEngine(others[0]);
      ok = ok && mw->files["0-b.patch"] == fixture["0.patch"] && engineOf("0.patch") == others[0] && isInit(others[0]) && m.name == "Init" && namesKept()
              && std::strcmp(namesFile().name[0], "Fixture Zero") == 0;
      check(ok, "engine change A to B: slot 0 file is backed up byte for byte, B starts with Init, the names of slots 1..3 stay in memory and in <P>.names");
      ok = open::patchBankSelect(0, 1, *m.live, *ws) == open::SlotSelect::kOtherEngine && open::patchBankCurrent(0) == 0;   // B cannot open the VAP slot files
      changeEngine(tV);
      ok = ok && mw->files["0.patch"] == fixture["0.patch"] && sameAsFile(fixture["0.patch"]) && m.name == "Fixture Zero" && m.projName == "Fixture Zero" && namesKept()
              && open::patchBankCurrent(0) == 0;
      for (int sl : {1, 2, 3}) ok = ok && open::patchBankApply(0, sl);      // the Patch FX bank has the three slots again
      open::patchBankApply(0, 0);
      ok = ok && selectSlot(2) == open::SlotSelect::kLoaded && sameAsFile(fixture["0-2.patch"]) && m.name == "M1 Organ" && selectSlot(0) == open::SlotSelect::kLoaded && m.name == "Fixture Zero";
      check(ok, "engine change A to B and back: slot 0 sound and name come back, slots 1..3 play and keep their names (memory and file)");

      // A -> B -> C -> A
      ok = start();
      changeEngine(others[0]); changeEngine(others[1]);
      ok = ok && mw->files["0-b.patch"] == fixture["0.patch"] && engineOf("0.patch") == others[1] && isInit(others[1]) && namesKept();
      changeEngine(tV);
      ok = ok && mw->files["0.patch"] == fixture["0.patch"] && sameAsFile(fixture["0.patch"]) && m.name == "Fixture Zero" && namesKept();
      changeEngine(others[1]); changeEngine(others[0]); changeEngine(tV);                   // and again, over a longer chain
      ok = ok && mw->files["0.patch"] == fixture["0.patch"] && m.name == "Fixture Zero" && namesKept();
      check(ok, "engine change A to B to C to A: an untouched Init of B does not push out the backup, A comes back with its sound, name and slot names");

      // slot 0 edited on B (documented trade-off): the backup is B's now, A gets Init
      ok = start(); changeEngine(others[0]);
      { const auto& md = m.live->getMetadata(); const float v = *m.live->getParamValue(0), hi = float(md.params[0].maxValue), lo = float(md.params[0].minValue);
        m.live->setParamValue(0, v == hi ? lo : hi, Patch::ParamChangeSource::kKnob); m.dirty = true; }
      changeEngine(tV);
      ok = ok && engineOf("0.patch") == tV && isInit(tV) && m.name == "Init" && engineOf("0-b.patch") == others[0] && namesKept();
      check(ok, "engine change: slot 0 edited on B, then B to A gives an Init for A (the one backup was replaced by B's edited patch), names 1..3 stay");

      // on slot 2: the backup is slot 0's file, not slot 2's (also with slot 2 edited and not yet saved)
      ok = start() && selectSlot(2) == open::SlotSelect::kLoaded && open::patchBankCurrent(0) == 2;
      { const float v = *m.live->getParamValue(0), hi = float(m.live->getMetadata().params[0].maxValue), lo = float(m.live->getMetadata().params[0].minValue);
        m.live->setParamValue(0, v == hi ? lo : hi, Patch::ParamChangeSource::kKnob); m.dirty = true; }
      changeEngine(others[0]);
      ok = ok && mw->files["0-b.patch"] == fixture["0.patch"] && mw->files["0-b.patch"] != fixture["0-2.patch"] && mw->files["0-2.patch"] != fixture["0-2.patch"]
              && engineOf("0.patch") == others[0] && open::patchBankCurrent(0) == 0 && m.name == "Init" && namesKept();
      changeEngine(tV);
      ok = ok && mw->files["0.patch"] == fixture["0.patch"] && open::patchBankCurrent(0) == 0 && m.name == "Fixture Zero" && open::patchBankSelect(0, 2, *m.live, *ws) == open::SlotSelect::kLoaded;
      check(ok, "engine change while on slot 2: slot 0's file is backed up (not slot 2's), the edit of slot 2 is saved, back on A slot 0 is restored");

      // save to the project and reopen: the backup, its name and the slot names are carried
      ok = start(); changeEngine(others[0]); persist();                                     // WorkspaceProjectSave -> saveDirtyWorkspacePatches
      const auto project = mw->files; const std::string projName = m.projName; const int projType = m.type;
      ok = ok && project.count("0-b.patch") == 1 && project.at("0-b.patch") == fixture["0.patch"];
      mw->files.clear(); mw->files["0-b.patch"] = {5, 5, 5}; mw->files["0-2.patch"] = {1}; mw->files["0.names"] = {'x'};   // another project's Workspace
      ok = ok && openProject(project, projType, projName.c_str()) && mw->files["0-b.patch"] == fixture["0.patch"] && std::strcmp(namesFile().name[0], "Fixture Zero") == 0 && m.backupName == "Fixture Zero" && namesKept();
      changeEngine(tV);                                                                      // B to A after the reopen (B's slot 0 is an untouched Init)
      ok = ok && mw->files["0.patch"] == fixture["0.patch"] && sameAsFile(fixture["0.patch"]) && m.name == "Fixture Zero" && namesKept();
      check(ok, "backup survives project save and reopen: <P>-b.patch and its name are carried, B back to A restores slot 0 in the reopened project");
      // a project without a backup prunes the Workspace's stale one: nothing is restored from another project
      auto noBackup = project; noBackup.erase("0-b.patch"); noBackup["0.names"] = fixture["0.names"];
      mw->files.clear(); mw->files["0-b.patch"] = mw->files.count("x") ? std::vector<uint8_t>() : fixture["0.patch"];
      ok = openProject(noBackup, projType, projName.c_str()) && mw->files.count("0-b.patch") == 0;
      changeEngine(tV);
      ok = ok && engineOf("0.patch") == tV && isInit(tV) && m.name == "Init";
      check(ok, "reopen of a project without a backup removes the Workspace's old backup: the engine change gives Init");
      check(mw->openNow == 0, "engine change: every file opened is closed again");
      open::patchBankSetLive(0, nullptr);
      mw->files.clear();
    }
#endif
    // ---- review blockers: edits while the Patch FX plays, the atomic save, a replaced patch, failed saves and copies, card read errors
    {
      mw->files.clear(); mw->openNow = 0; mw->healthy();
      const int T = kLead;
      auto nameOf = [](int part, int slot) { char n[8]; open::patchSlotName(part, slot, n); return std::string(n); };
      auto raw = [](Patch& p) { std::vector<float> v(open::kMaxParams); static_cast<open::OpenPatch&>(p).getValuesRaw(v.data()); v.resize(p.getMetadata().params.size()); return v; };
      auto fill = [](Patch& p, float t) { const auto& m = p.getMetadata();
        for (size_t i = 0; i < m.params.size(); i++) { const float a = float(m.params[i].minValue), b = float(m.params[i].maxValue); p.setParamValue(int(i), a + (b - a) * t, Patch::ParamChangeSource::kKnob); } };
      auto base = ws->createPatch(T), lo = ws->createPatch(T), hi = ws->createPatch(T), init = ws->createPatch(T);
      fill(*base, 0.5f); fill(*lo, 0.1f); fill(*hi, 0.9f);
      const auto baseV = raw(*base), loV = raw(*lo), hiV = raw(*hi), initV = raw(*init);
      const float p0 = baseV[0], edit0 = p0 == float(base->getMetadata().params[0].maxValue) ? float(base->getMetadata().params[0].minValue) : float(base->getMetadata().params[0].maxValue);
      auto editedV = baseV; editedV[0] = edit0;
      check(baseV != loV && loV != hiV && baseV != initV && edit0 != p0, "review blockers: the test slots differ from each other and from Init");
      // slot 0 = base, 1 = lo, 3 = hi on the card, the part's live patch loaded from slot 0, the bank built
      auto setup = [&]() {
        mw->files.clear(); mw->healthy(); ws->savePatch("0", *base); ws->savePatch("0-1", *lo); ws->savePatch("0-3", *hi);
        auto live = ws->createPatch(T); ws->loadPatch("0", *live, true);
        open::patchBankSetLive(0, live.get()); open::patchBankToSlotZero(0); open::patchBankPreload(0, *live, *ws); return live; };
      auto fileValues = [&](const char* name) { auto p = ws->createPatch(T); return ws->loadPatch(name, *p, true) ? raw(*p) : std::vector<float>(); };
      // B1: an edit made while the FX has slot 1 playing is not lost to the next restore, FX round trip or save
      {
        auto live = setup();
        open::patchBankApply(0, 1);
        bool ok = raw(*live) == loV && *live->getParamValue(0) == p0 && *live->getParamValueEditMapped(0) == *base->getParamValueEditMapped(0);   // reads: the edited value
        live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);                  // the knob (the caller holds the audio lock)
        ok = ok && raw(*live) == editedV && *live->getParamValue(0) == edit0;            // the edit is on the edited values, the FX values are gone from the part
        open::patchBankApply(0, 1); ok = ok && raw(*live) == loV;                        // the FX plays slot 1 again
        open::patchBankApply(0, 0); ok = ok && raw(*live) == editedV;                    // and goes back to the open slot: the edit is there
        open::patchBankApply(0, 3); open::patchBankRestore(0); ok = ok && raw(*live) == editedV;   // a restore keeps it too
        open::patchBankApply(0, 3);
        ok = ok && open::patchSaveOpenSlot(0, *live, *ws) && fileValues("0") == editedV;   // a save writes it
        check(ok, "B1: a knob edit made while the Patch FX plays another slot survives the FX, a restore and a save");
      }
      // B2: the file is one patch and the bank row is what was written, whatever the FX does before and while the file is written
      {
        auto live = setup();
        live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);
        open::patchBankApply(0, 1);                                                      // an FX step just before the save
        int fxRuns = 0; mw->onWrite = [&](const std::string&) { fxRuns++; open::patchBankApply(0, 3); };   // and one while the file is written
        bool ok = open::patchSaveOpenSlot(0, *live, *ws); mw->healthy();
        ok = ok && fxRuns > 0 && fileValues("0") == editedV;                             // neither slot 1 nor slot 3 reached the file, no mixture
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kLoaded && raw(*live) == loV;
        ok = ok && open::patchBankApply(0, 0) && raw(*live) == editedV;                  // the bank row of slot 0 is what was written
        check(ok, "B2: a save under FX steps writes the edited open slot and the bank follows the written values");
      }
      // B3: a replaced or loaded patch leaves no shadow of the previous one
      {
        auto live = setup();
        open::patchBankApply(0, 1);                                                      // shadow = slot 0's values, FX values live
        auto fresh = ws->createPatch(T);
        open::patchBankSetLive(0, fresh.get());                                          // Synth::setPatch: Init
        bool ok = open::patchBankApply(0, 0) && raw(*fresh) == initV;                    // the FX to the open slot does not write the old shadow
        ok = ok && open::patchSaveOpenSlot(0, *fresh, *ws) && fileValues("0") == initV;  // Init is saved as Init
        check(ok, "B3: Init after the FX ran saves the Init values, never the sound of the previous patch");
        live = setup();
        mw->onRead = [&](const std::string& path) { if (path == "0-1.patch") open::patchBankApply(0, 3); };   // the FX runs while slot 1 is read
        ok = open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kLoaded; mw->healthy();
        ok = ok && raw(*live) == loV;
        open::patchBankRestore(0); ok = ok && raw(*live) == loV;                         // the next restore does not overwrite the loaded slot
        live = setup(); live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);
        mw->onRead = [&](const std::string& path) { if (path == "0-2.patch") open::patchBankApply(0, 3); };   // slot 2 has no file: a copy of the open one
        ok = ok && open::patchBankSelect(0, 2, *live, *ws) == open::SlotSelect::kCopied; mw->healthy();
        ok = ok && raw(*live) == editedV && open::patchBankCurrent(0) == 2;              // the copy has the edited values, not slot 3's
        live = setup(); open::patchBankApply(0, 1);
        ok = ok && ws->loadPatch("0-3", *live, true); open::patchBankRestore(0); ok = ok && raw(*live) == hiV;   // a library load replaces the shadow too
        check(ok, "B3: a slot loaded or copied while the FX runs, and a library load, are not undone by the next restore");
      }
      // B4: a failed save is reported, the old file stays, nothing is published to the bank, and a slot switch is refused
      {
        auto live = setup();
        live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);
        const auto before = mw->files["0.patch"];
        bool ok = true;
        for (int mode = 0; mode < 3; mode++) {
          mw->healthy(); mw->failWrite = mode == 0; mw->failOpenWrite = mode == 1; mw->failReplace = mode == 2;
          ok = ok && !open::patchSaveOpenSlot(0, *live, *ws) && mw->files["0.patch"] == before;
          for (const auto& kv : mw->files) ok = ok && kv.first.find(".tmp") == std::string::npos;   // no half file left behind
        }
        mw->healthy();
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kLoaded && open::patchBankApply(0, 0) && raw(*live) == baseV;   // the bank row is the old file's
        check(ok, "B4: a save that fails (card full, open or rename fails) keeps the old file and the old bank row");
        live = setup(); live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);
        bool dirty = true;
        auto saveOpen = [&]() { if (!open::patchSaveOpenSlot(0, *live, *ws)) return false; dirty = false; return true; };       // Synth::savePatchToWorkspace
        auto selectSlot = [&](int slot) { if (dirty && !saveOpen()) return open::SlotSelect::kSaveFailed;                      // Synth::selectPatchSlot
                                          return open::patchBankSelect(0, slot, *live, *ws); };
        mw->failWrite = true;
        ok = selectSlot(1) == open::SlotSelect::kSaveFailed && dirty && open::patchBankCurrent(0) == 0 && raw(*live) == editedV && mw->files["0.patch"] == before;
        mw->healthy();
        ok = ok && selectSlot(1) == open::SlotSelect::kLoaded && !dirty && fileValues("0") == editedV;        // the retry saved the edits, then switched
        check(ok, "B4: with the card failing the edited slot stays open and dirty, after the failure clears the switch saves it first");
        const auto keep = mw->files["0-1.patch"]; mw->failWrite = true;
        ok = !ws->savePatch("0-1", *base) && mw->files["0-1.patch"] == keep && !ws->savePatch("newname", *base) && !mw->files.count("newname.patch");
        mw->healthy();
        check(ok, "B4: a library or Workspace save that fails keeps the old file and makes no new one");
      }
      // B5: the bank copy replaces a file only with a complete copy, deletes nothing before every copy worked, and fails loudly
      // N2: and removes a destination file only when the card said the source has none, never on a failed lookup
      {
        MemBankOps::Files S, D;
        auto reset = [&]() { S.clear(); D.clear();
          S["0.patch"] = {1}; S["0-1.patch"] = {2}; S["0-2.patch"] = {3}; S["0.names"] = {9};
          D["0.patch"] = {10}; D["0-1.patch"] = {11}; D["0-2.patch"] = {12}; D["0-5.patch"] = {15}; D["0-b.patch"] = {16}; D["0.names"] = {19}; };
        reset(); MemBankOps ops{ &S, &D, "0-2.patch" };
        bool ok = !open::copyPartBank(ops, 0, "S", "D", true) && D["0-2.patch"] == std::vector<uint8_t>{12} && D.count("0-5.patch") && D.count("0-b.patch") && ops.removed == 0;   // a failed copy: no file lost
        reset(); ops.failCopy = ""; ops.failRemove = true;
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", true) && D["0-1.patch"] == std::vector<uint8_t>{2};                           // a remove that fails is reported
        reset(); ops.failRemove = false;
        ok = ok && open::copyPartBank(ops, 0, "S", "D", true) && D["0-2.patch"] == std::vector<uint8_t>{3} && !D.count("0-5.patch") && !D.count("0-b.patch") && D["0.names"] == std::vector<uint8_t>{9};
        reset(); S.erase("0.patch"); S.erase("0.names");
        ok = ok && open::copyPartBank(ops, 0, "S", "D", true) && D["0.patch"] == std::vector<uint8_t>{10} && !D.count("0.names");       // slot 0 is never removed, the names file is
        check(ok, "B5: a failed bank copy reports it and deletes nothing, a good one replaces the files and prunes the slots the source lacks");
        // PD: a project save (prune false) removes the destination files of the slots the user deleted (the forget mask) and nothing else,
        // with their .bak, never slot 0, and not a file the source has
        reset(); ops.failCopy = ""; ops.failRemove = false; ops.removed = 0; ops.statErr.clear();
        D["0-5.patch.bak"] = {5}; S["0-1.patch"] = {2};
        ok = open::copyPartBank(ops, 0, "S", "D", false, (1u << 5) | (1u << 1)) && !D.count("0-5.patch") && !D.count("0-5.patch.bak")   // deleted: gone
          && D.count("0-b.patch") && D["0-1.patch"] == std::vector<uint8_t>{2};                                                           // not deleted / the source has it: copied
        reset();
        ok = ok && open::copyPartBank(ops, 0, "S", "D", false, 1u) && D.count("0-5.patch") && D["0.patch"] == std::vector<uint8_t>{1};     // bit 0 (slot 0) removes nothing
        reset(); ops.statErr = { "D\\0-5.patch" };
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", false, 1u << 5) && D.count("0-5.patch");                                         // unknown destination state: kept, reported
        reset(); ops.statErr.clear();
        ok = ok && open::copyPartBank(ops, 0, "S", "D", false) && D.count("0-5.patch");                                                 // no mask: a save removes nothing
        check(ok, "PD: a save removes the project folder's files of deleted slots only, with their .bak, never slot 0 or a file the source has");
        // N2: a source file that exists but whose lookup fails is not "absent": nothing is pruned, the saved destination file stays, the copy reports it
        reset(); S["0-7.patch"] = {7}; D["0-7.patch"] = {77}; ops.removed = 0; ops.statErr = { "S\\0-7.patch" };
        ok = !open::copyPartBank(ops, 0, "S", "D", true) && D["0-7.patch"] == std::vector<uint8_t>{77} && D.count("0-5.patch") && D.count("0-b.patch") && ops.removed == 0;
        reset(); ops.statErr = { "S\\0-5.patch" };                                  // the lookup of a slot the source does not have fails: not proof either
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", true) && D.count("0-5.patch") && D.count("0-b.patch") && ops.removed == 0;
        reset(); ops.statErr = { "S\\0-5.patch.bak" };                              // so does the lookup of its .bak
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", true) && D.count("0-5.patch") && ops.removed == 0;
        reset(); ops.statErr = { "D\\0-5.patch" };                                  // the destination's state unknown: not removed, not reported as pruned
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", true) && D.count("0-5.patch");
        reset(); ops.statErr.clear();
        check(ok, "N2: a failed lookup of a source file, its .bak or the destination file prunes nothing and fails the copy");
        // N1: a source file that an interrupted replace left at <file>.bak is copied from there, not taken for absent and pruned
        S["0-5.patch.bak"] = {55}; S["0-2.patch.bak"] = {33}; S.erase("0-2.patch"); D["0-6.patch.bak"] = {66}; D["0-6.patch"] = {6};
        ok = open::copyPartBank(ops, 0, "S", "D", true) && D["0-5.patch"] == std::vector<uint8_t>{55} && D["0-2.patch"] == std::vector<uint8_t>{33}
             && !D.count("0-6.patch") && !D.count("0-6.patch.bak") && !D.count("0-b.patch");   // a pruned slot takes its .bak with it, the others are not pruned
        check(ok, "N1: the bank copy takes a file from <file>.bak when the canonical one is gone, and prunes a slot together with its .bak");
      }
      // R6: the project save copy (Workspace -> Projects, prune false) deletes nothing in Projects, whatever the Workspace lacks
      {
        MemBankOps::Files W, P;   // "S" the Workspace, "D" Projects
        W["0.patch"] = {1}; W["0-1.patch"] = {2};   // the Workspace lacks slot 5, the backup, the names and slot 1's neighbour
        P["0.patch"] = {10}; P["0-1.patch"] = {11}; P["0-5.patch"] = {15}; P["0-5.patch.bak"] = {16}; P["0-b.patch"] = {17}; P["0.names"] = {19}; P["0-7.patch.bak"] = {77};
        const MemBankOps::Files before = P;
        MemBankOps ops{ &W, &P, "" };
        bool ok = open::copyPartBank(ops, 0, "S", "D", false) && ops.removed == 0;
        ok = ok && P["0.patch"] == std::vector<uint8_t>{1} && P["0-1.patch"] == std::vector<uint8_t>{2};   // what the Workspace has is copied
        P["0.patch"] = before.at("0.patch"); P["0-1.patch"] = before.at("0-1.patch");
        ok = ok && P == before;                                                       // every other file and .bak of Projects is as it was
        W.clear(); W["0.patch"] = {1};                                                // a Workspace with one file: all the slot files of Projects stay
        ok = ok && open::copyPartBank(ops, 0, "S", "D", false) && ops.removed == 0 && P.size() == before.size();
        ops.statErr = { "S\\0-5.patch" };                                              // a source lookup error still fails the copy and deletes nothing
        ok = ok && !open::copyPartBank(ops, 0, "S", "D", false) && ops.removed == 0 && P.size() == before.size();
        ops.statErr.clear(); ops.failRemove = true;                                   // and the save never calls remove at all
        ok = ok && open::copyPartBank(ops, 0, "S", "D", false) && ops.removed == 0;
        check(ok, "R6: a project save copy only copies the Workspace files that exist and deletes nothing in Projects");
        // the project open copy (prune true) clears the stale files of the previous project in the Workspace
        MemBankOps::Files O;                                                          // "S" Projects (the project has slot 0 only), "D" the Workspace
        O["0.patch"] = {1};
        MemBankOps::Files Ws; Ws["0.patch"] = {9}; Ws["0-5.patch"] = {5}; Ws["0-5.patch.bak"] = {6}; Ws["0.names"] = {7};
        MemBankOps oops{ &O, &Ws, "" };
        check(open::copyPartBank(oops, 0, "S", "D", true) && Ws["0.patch"] == std::vector<uint8_t>{1} && !Ws.count("0-5.patch") && !Ws.count("0-5.patch.bak") && !Ws.count("0.names"),
              "R6: a project open copy removes the slot files of the previous project from the Workspace");
      }
      // R3-B1: project open (ProjectOpen::openProjectFinish): a bank copy that fails twice loads the requested project like stock, it never
      // falls into the new empty project (that deletes the copied Workspace), and the copy gets exactly one retry
      {
        auto flow = [](int copyOk, bool workspaceOpens, int& copies, int& created, int& opens, int& settled) {
          copies = created = opens = settled = 0;
          open::openProjectAfterBankCopy([&]() { return ++copies > copyOk; },       // the first `copyOk` calls fail
                                         [&]() { settled++; },
                                         [&]() { opens++; return workspaceOpens || created > 0; },
                                         [&]() { created++; });
        };
        int copies, created, opens, settled;
        flow(2, true, copies, created, opens, settled);                                            // fails twice: loads the requested project
        bool ok = copies == 2 && created == 0 && opens == 1 && settled == 1;
        flow(1, true, copies, created, opens, settled);                                            // a hiccup, the retry works
        ok = ok && copies == 2 && created == 0 && opens == 1;
        flow(0, true, copies, created, opens, settled);                                            // no error: one copy only
        ok = ok && copies == 1 && created == 0 && opens == 1;
        flow(2, false, copies, created, opens, settled);                                           // a Workspace that cannot be opened keeps the stock fallback
        ok = ok && created == 1 && opens == 2;
        check(ok, "R3-B1: a bank copy that fails twice still loads the requested project, the empty project stays for a Workspace that cannot open");
      }
      // R3-B3: the destination paths of the FileManager go up to PATCH_SIZE 255 (254 characters): replace and recovery work for them,
      // the old 128 B buffer refused every path of 124 characters or more
      {
        bool ok = true;
        for (size_t len : { size_t(123), size_t(124), size_t(160), size_t(250), size_t(254) }) {
          std::string to = std::string(len - 11, 'd') + "\\0-15.patch";                    // len characters, ends like a slot file
          ok = ok && to.size() == len;
          RenameOps card; card.f[to] = "old"; card.f[to + ".tmp"] = "new";
          ok = ok && open::replaceFileOps(card, (to + ".tmp").c_str(), to.c_str()) && card.f.size() == 1 && card.f[to] == "new";   // replaced, no .bak left
          RenameOps cut; cut.f[to + ".bak"] = "old";                                                                                // an interrupted replace
          ok = ok && open::recoverBackupOps(cut, to.c_str()) == open::Presence::kPresent && cut.f.size() == 1 && cut.f[to] == "old";
        }
        std::string over(300, 'x');                                                            // above anything the FileManager makes: refused, nothing touched
        RenameOps card; card.f[over] = "old"; card.f[over + ".tmp"] = "new";
        ok = ok && !open::replaceFileOps(card, (over + ".tmp").c_str(), over.c_str()) && card.f[over] == "old" && card.f.size() == 2;
        check(ok, "R3-B3: replace and recovery work for destination paths up to 254 characters");
      }
      // N1: replaceFileOps over a card with FatFs rename rules, any rename failing and the power going at any step. The old file is never lost:
      // after the reader's recovery the file is the old one or the new one, and a replace that said true leaves the new one
      {
        bool ok = true; int stranded = 0, scenarios = 0;
        for (int mask = 0; mask < 8; mask++) for (int power = -1; power < 8; power++) {
          RenameOps card; card.f["D\\0.patch"] = "old"; card.f["D\\0.patch.tmp"] = "new"; card.failMask = mask; card.powerAfter = power;
          const bool done = open::replaceFileOps(card, "D\\0.patch.tmp", "D\\0.patch");
          if (!card.f.count("D\\0.patch")) stranded++;                  // the state the loaders used to leave alone
          card.failMask = 0; card.powerAfter = -1; card.dead = false;     // the next start, a healthy card
          const auto rec = open::recoverBackupOps(card, "D\\0.patch");
          const std::string now = card.f.count("D\\0.patch") ? card.f["D\\0.patch"] : std::string("MISSING");
          ok = ok && rec == open::Presence::kPresent && (now == "old" || now == "new") && (!done || now == "new");
          if (done && power < 0) ok = ok && card.f.size() == 1;           // no .bak left behind after a clean replace
          scenarios++;
        }
        ok = ok && stranded > 0 && scenarios == 72;
        RenameOps card; card.f["D\\0.patch.bak"] = "old"; card.f["D\\0.patch.tmp"] = "half";                 // power lost between the two renames: .bak and a leftover .tmp
        ok = ok && open::recoverBackupOps(card, "D\\0.patch") == open::Presence::kPresent && card.f["D\\0.patch"] == "old" && card.f.count("D\\0.patch.tmp"); // .tmp is never promoted
        RenameOps lost; ok = ok && open::recoverBackupOps(lost, "D\\0.patch") == open::Presence::kAbsent;   // nothing there, nothing to restore
        RenameOps both; both.f["D\\0.patch"] = "new"; both.f["D\\0.patch.bak"] = "old"; ok = ok && open::recoverBackupOps(both, "D\\0.patch") == open::Presence::kPresent && both.f["D\\0.patch"] == "new";   // a present file is never replaced
        RenameOps first; first.f["D\\0.patch.tmp"] = "new";                                                  // no old file: the new one is installed, an orphan .bak goes
        first.f["D\\0.patch.bak"] = "older"; ok = ok && open::replaceFileOps(first, "D\\0.patch.tmp", "D\\0.patch") && first.f["D\\0.patch"] == "new" && !first.f.count("D\\0.patch.bak");
        RenameOps unk; unk.f["D\\0.patch"] = "old"; unk.f["D\\0.patch.tmp"] = "new"; unk.powerAfter = 0;      // the card cannot say whether there is an old file: nothing is touched
        ok = ok && !open::replaceFileOps(unk, "D\\0.patch.tmp", "D\\0.patch") && unk.f["D\\0.patch"] == "old" && unk.f["D\\0.patch.tmp"] == "new";
        check(ok, "N1: a replace that fails or loses power at any step leaves the old or the new file after the reader's recovery, never none");
      }
      // N1: the readers (patch, names, backup, slot select, bank) move <file>.bak back before they take a file for missing, and nothing falls back to Init
      {
        auto live = setup();
        auto strand = [&](const char* name) { const std::string f = std::string(name); mw->files[f + ".bak"] = mw->files[f]; mw->files.erase(f); mw->files[f + ".tmp"] = {1, 2, 3}; };
        strand("0.patch");
        auto probe = ws->createPatch(T);
        bool ok = ws->loadPatch("0", *probe, true) && raw(*probe) == baseV && mw->files.count("0.patch") && !mw->files.count("0.patch.bak");   // slot 0 loads the old file, not Init
        strand("0-1.patch");
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kLoaded && raw(*live) == loV && mw->files.count("0-1.patch");   // a slot select, not an empty copy
        strand("0-3.patch"); open::patchBankPreload(0, *live, *ws); ok = ok && open::patchBankApply(0, 3) && raw(*live) == hiV;                // the bank counts the slot
        open::SlotNames nm; std::snprintf(nm.name[2], sizeof(nm.name[2]), "Pad"); ok = ok && open::patchNamesWrite(0, *ws, nm);
        strand("0.names"); open::SlotNames back; ok = ok && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[2], "Pad") == 0 && mw->files.count("0.names");
        mw->files["0-b.patch"] = mw->files["0-3.patch"]; strand("0-b.patch");   // a backup of this engine at <P>-b.patch.bak
        { auto l2 = ws->createPatch(T); open::patchBankSetLive(0, l2.get()); ok = ok && open::patchBackupRestore(0, *l2, *ws) && raw(*l2) == hiV && fileValues("0") == hiV; open::patchBankSetLive(0, live.get()); }
        // the card cannot say, or the move back fails: an error, never "missing"
        live = setup(); strand("0-1.patch"); mw->statError = { "0-1.patch.bak" };
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kError && open::patchBankCurrent(0) == 0;
        mw->healthy(); mw->failReplace = true;                                                                     // the move back fails
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kError && !mw->files.count("0-1.patch") && mw->files.count("0-1.patch.bak");
        mw->healthy(); ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kLoaded && raw(*live) == loV;
        check(ok, "N1: every reader moves <file>.bak back when the canonical file is gone, a failed move back or lookup is an error, not an empty slot");
      }
      // S4: a file that is there but does not open is an error, not an empty slot (an edit of the "empty" copy would overwrite the real slot)
      {
        auto live = setup(); mw->failOpenRead = { "0-1.patch" };
        auto probe = ws->createPatch(T);
        bool ok = open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kError && open::patchBankCurrent(0) == 0 && !ws->loadPatch("0-1", *probe, true);
        mw->healthy(); mw->failOpenRead = { "0-2.patch" };                                    // slot 2 has no file: confirmed absent, a copy as before
        ok = ok && open::patchBankSelect(0, 2, *live, *ws) == open::SlotSelect::kCopied;
        mw->healthy(); open::SlotNames nm; std::snprintf(nm.name[1], sizeof(nm.name[1]), "Kept"); ok = ok && open::patchNamesWrite(0, *ws, nm);
        const auto names = mw->files["0.names"]; open::SlotNames back;
        mw->failOpenRead = { "0.names" };                                                     // the names file does not open: unread, not empty
        ok = ok && !open::patchNamesRead(0, *ws, back) && !open::patchNamesWrite(0, *ws, open::SlotNames()) && mw->files["0.names"] == names;
        mw->healthy(); ok = ok && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Kept") == 0;
        check(ok, "S4: an existing file that fails to open is an error for the slot select and the names (nothing is overwritten), a missing one is an empty slot");
      }
      // N3: the engine change stops when the backup of slot 0 failed, and goes on when there was nothing to keep. N4: a failed save keeps the part dirty
      {
        auto live = setup();                                                                  // slot 0 = base (not an Init): worth a backup
        const auto kept = mw->files["0.patch"];
        mw->failReplace = true;
        const auto fail = open::patchBackupSave(0, *live, *ws);                              // the backup cannot be written
        mw->healthy(); mw->readFailAt = 20;
        const auto readFail = open::patchBackupSave(0, *live, *ws);                          // slot 0 cannot be read
        mw->healthy(); mw->failOpenRead = { "0.patch" };
        const auto openFail = open::patchBackupSave(0, *live, *ws);
        mw->healthy();
        bool ok = fail == open::Backup::kFailed && readFail == open::Backup::kFailed && openFail == open::Backup::kFailed && !open::backupAllowsEngineChange(fail)
                  && !open::backupAllowsEngineChange(readFail) && !open::backupAllowsEngineChange(openFail) && !mw->files.count("0-b.patch") && mw->files["0.patch"] == kept;
        const auto saved = open::patchBackupSave(0, *live, *ws);
        ok = ok && saved == open::Backup::kSaved && open::backupAllowsEngineChange(saved) && mw->files["0-b.patch"] == kept;
        mw->files.erase("0.patch");                                                          // no slot 0 file at all: nothing to keep, the change goes on
        const auto none = open::patchBackupSave(0, *live, *ws);
        mw->files["0.patch"] = {0xFF, 0xFF, 0xFF};                                           // a file that is no patch: nothing worth keeping either
        const auto junk = open::patchBackupSave(0, *live, *ws);
        ok = ok && none == open::Backup::kSkipped && junk == open::Backup::kSkipped && open::backupAllowsEngineChange(none) && open::backupAllowsEngineChange(junk);
        ws->savePatch("0", *init);                                                           // an untouched Init is skipped
        ok = ok && open::patchBackupSave(0, *live, *ws) == open::Backup::kSkipped && mw->files["0-b.patch"] == kept;
        check(ok, "N3: a backup that cannot be written or read ends in kFailed and stops the engine change, no file or an Init is a skip");
        // the engine change of the Model: a failed backup leaves the engine, the live patch and slot 0's file alone
        live = setup(); mw->failReplace = true;
        bool dirty = false; const auto before = mw->files["0.patch"];
        auto changeEngine = [&]() { const auto bk = open::patchBackupSave(0, *live, *ws); return open::backupAllowsEngineChange(bk); };   // Synth::backupSlotZero's verdict
        ok = !changeEngine() && mw->files["0.patch"] == before && raw(*live) == baseV;
        mw->healthy(); ok = ok && changeEngine() && mw->files["0-b.patch"] == before;
        check(ok, "N3: the engine change is refused while the backup fails and goes through when it works");
        // N4: accept a library patch on a clean slot, its Workspace save fails: the part is dirty, a slot select does not discard it, a retry saves it
        live = setup(); dirty = false;
        live->setParamValue(0, edit0, Patch::ParamChangeSource::kKnob);                      // the accepted library patch (not dirty: loading never sets it)
        auto saveOpen = [&]() { const bool s = open::patchSaveOpenSlot(0, *live, *ws); open::settleDirtyAfterSave(s, dirty); return s; };   // Synth::savePatchToWorkspace
        auto selectSlot = [&](int slot) { if (dirty && !saveOpen()) return open::SlotSelect::kSaveFailed; return open::patchBankSelect(0, slot, *live, *ws); };   // Synth::selectPatchSlot
        mw->failWrite = true; ok = !saveOpen() && dirty;                                    // the accept's save fails
        ok = ok && selectSlot(1) == open::SlotSelect::kSaveFailed && open::patchBankCurrent(0) == 0 && raw(*live) == editedV;   // the slot select does not discard it
        mw->healthy(); ok = ok && saveOpen() && !dirty && fileValues("0") == editedV;
        dirty = true; mw->failReplace = true; ok = ok && !saveOpen() && dirty; mw->healthy(); ok = ok && saveOpen() && !dirty;   // a retry after another failure
        check(ok, "N4: a failed save keeps the part dirty on every path, also for a clean slot, so a slot select retries the save instead of discarding the patch");
      }
      // S6: the data of a new patch comes from the engine definition, same bytes as a fresh OpenPatch gives, for every engine of the build
      {
        bool ok = true;
        for (const auto& kd : kinds) {
          auto p = ws->createPatch(int(kd.id)); auto& op = static_cast<open::OpenPatch&>(*p);
          auto a = std::make_unique<open::PatchData>(), b = std::make_unique<open::PatchData>();
          op.exportData(*a); open::initPatchData(*op.getDef(), *b);
          std::vector<uint8_t> ea(open::kPatchFileMax), eb(open::kPatchFileMax);
          const size_t na = open::encodePatch(*a, ea.data(), ea.size()), nb = open::encodePatch(*b, eb.data(), eb.size());
          const bool same = na > 0 && na == nb && std::memcmp(ea.data(), eb.data(), na) == 0;
          if (!same) printf("  S6: %s init data differs (%zu vs %zu bytes)\n", kd.name, na, nb);
          ok = ok && same;
        }
        check(ok, "S6: initPatchData (no OpenPatch, no heap) encodes to the same bytes as a new patch of every engine");
      }
      // S1: a card read error is not the end of the file
      {
        auto live = setup(); auto probe = ws->createPatch(T);
        const auto file = mw->files["0-1.patch"]; open::PatchData pd; size_t cut = 0;
        for (size_t k = 1; k < file.size() && !cut; k++) if (open::decodePatch(file.data(), k, pd) && open::typeForEngineId(pd.engine) == T) cut = k;   // a prefix that would pass as a whole patch
        mw->readFailAt = int(cut);
        bool ok = cut > 0 && !ws->loadPatch("0-1", *probe, true) && raw(*probe) == initV;
        ok = ok && open::patchBankSelect(0, 1, *live, *ws) == open::SlotSelect::kError && open::patchBankCurrent(0) == 0 && raw(*live) == baseV;
        mw->healthy();
        open::SlotNames nm; std::snprintf(nm.name[1], sizeof(nm.name[1]), "Lead one"); ok = ok && open::patchNamesWrite(0, *ws, nm);
        const auto names = mw->files["0.names"]; open::SlotNames back;
        mw->readFailAt = 4;
        ok = ok && !open::patchNamesRead(0, *ws, back) && !open::patchNamesWrite(0, *ws, open::SlotNames()) && mw->files["0.names"] == names;   // the unread names are not overwritten by empty ones
        mw->healthy();
        ok = ok && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Lead one") == 0 && open::patchNamesWrite(0, *ws, back);
        check(ok, "S1: a read error ends a patch or names read as an error, no prefix is taken for the file and empty names do not replace unread ones");
      }
      // R3-B2: one card error while the project load reads the names must not fail every later project save. The save reads the names again
      // (Synth::persistSlotNames), keeps the names on the card, merges the edits made since, and when the file still cannot be read it
      // leaves the file alone and does not fail the save
      {
        mw->healthy();
        open::SlotNames nm; std::snprintf(nm.name[1], sizeof(nm.name[1]), "Lead one"); std::snprintf(nm.name[3], sizeof(nm.name[3]), "Pad");
        bool ok = open::patchNamesWrite(0, *ws, nm);
        const auto names = mw->files["0.names"]; open::SlotNames back;
        mw->failOpenRead = { "0.names" };                                                       // the load: the names file does not open once
        ok = ok && !open::patchNamesRead(0, *ws, back);
        open::SlotNames mem; std::snprintf(mem.name[2], sizeof(mem.name[2]), "Mine");           // what the part has in memory: all empty but an edit
        ok = ok && open::patchNamesPersist(0, *ws, mem) && mw->files["0.names"] == names && !mem.name[1][0];   // still failing: saved, file untouched
        mw->healthy();                                                                          // the card recovers
        ok = ok && open::patchNamesPersist(0, *ws, mem) && std::strcmp(mem.name[1], "Lead one") == 0;          // the save succeeds, merged set handed back
        ok = ok && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Lead one") == 0 && std::strcmp(back.name[2], "Mine") == 0 && std::strcmp(back.name[3], "Pad") == 0;
        mw->failOpenRead = { "0.names" };                                                       // a second hiccup, edit of a slot the card also names
        ok = ok && !open::patchNamesRead(0, *ws, back);
        open::SlotNames mem2; std::snprintf(mem2.name[1], sizeof(mem2.name[1]), "Edited");
        mw->healthy();
        ok = ok && open::patchNamesPersist(0, *ws, mem2) && open::patchNamesRead(0, *ws, back) && std::strcmp(back.name[1], "Edited") == 0 && std::strcmp(back.name[2], "Mine") == 0 && std::strcmp(back.name[3], "Pad") == 0;   // the memory wins, the rest stays
        check(ok, "R3-B2: a names file that was unreadable at load is read again at save: names kept, edits merged, an unreadable file does not fail the save");
      }
      check(mw->openNow == 0, "review blockers: every file opened is closed again");
      open::patchBankSetLive(0, nullptr);
      mw->files.clear();
    }
#ifdef OT_ORACLE
    // OpenTracker's own codec as oracle: its Init patches load here and our files decode and re-encode there byte for byte
    bool oraOk = true; int engIds[4] = { ot::kSynthEngineAcd, ot::kSynthEngineFat, ot::kSynthEngineVap, ot::kSynthEngineWtfm };
    for (int e = 0; e < 4; e++) {
      ot::SynthPatch sp; ot::patchInit(engIds[e], &sp); std::vector<uint8_t> ref(8192); size_t n = 0; ot::encodePatch(sp, ref.data(), ref.size(), &n); ref.resize(n);
      mp->files[std::string(kinds[e].name) + "/ref.patch"] = ref;
      auto p = ps->createPatch(int(kinds[e].id)); const bool l = ps->loadPatch("ref", *p, true);
      ps->savePatch("ref2", *p); const auto& mine = mp->files[std::string(kinds[e].name) + "/ref2.patch"];
      ot::SynthPatch back; const bool dec = ot::decodePatch(mine.data(), mine.size(), &back) == ot::PatchStatus::kOk;
      std::vector<uint8_t> re(8192); size_t rn = 0; if (dec) ot::encodePatch(back, re.data(), re.size(), &rn); re.resize(rn);
      printf("  oracle %-5s ref %zu bytes, ours %zu bytes: %s, OT re-encodes ours %s\n", kinds[e].name, ref.size(), mine.size(), mine == ref ? "identical" : "DIFFERENT", re == mine ? "identically" : "DIFFERENTLY");
      oraOk = oraOk && l && dec && re == mine && mine == ref;
    }
    check(oraOk, "OpenTracker oracle: its Init patches round-trip through ours byte for byte");
#endif
  }
#ifdef SYNTH_ENGINE_ACD
  // ---- pitch bend (MIDI kPitchBendChange, also what the Micro-tune FX sends): +-1 semitone at +-8191/-8192
  {
    auto s5 = Synth::createSynth([](size_t){return nullptr;});
    auto st5 = s5->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto p5 = std::shared_ptr<Patch>(st5->createPatch(int(InstrumentTypeId::kSimpleAnalogSynth)));
    for (auto [id, v] : { std::pair{17, 1.0f}, {14, 0.0f}, {9, 20000.0f} }) p5->setParamValue(id, v, Patch::ParamChangeSource::kKnob);   // steady: sustain 1, no filter env
    Src src5; auto i5 = s5->createInstrument(0); i5->assignPatch(p5); i5->connect(src5); i5->setVoiceCount(1); i5->setMidiChannel(0);
    std::shared_ptr<Instrument> a5[1] = { i5 };
    s5->setup(std::span<std::shared_ptr<Instrument>>(a5,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    auto bend = [&](int v) { MidiEvent ev{}; ev.type = MidiEvent::Type::kPitchBendChange; ev.channel = 0; ev.data.pitchBendChange.value = int16_t(v); (*src5.cb.lock())(ev, 0); };
    auto crossings = [&](int blocks) { int zc = 0; float prev = 0; for (int b = 0; b < blocks; b++) { s5->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); for (float v : L) { if (v > 0 && prev <= 0) zc++; prev = v; } } return zc; };
    src5.send(MidiEvent::Type::kNoteOn, 0, 57, 100); crossings(10);
    const int base = crossings(200);
    bend(8191); crossings(2); const int up = crossings(200);
    bend(-8192); crossings(2); const int down = crossings(200);
    bend(0); crossings(2); const int back = crossings(200);
    printf("  pitch bend: rising crossings per 200 blocks base=%d up=%d down=%d back=%d (expect x1.059 and x0.944)\n", base, up, down, back);
    check(std::fabs(float(up) / base - 1.0595f) < 0.02f, "bend +8191 raises a held note by about one semitone");
    check(std::fabs(float(down) / base - 0.9439f) < 0.02f, "bend -8192 lowers it by about one semitone");
    check(std::abs(back - base) <= 2, "bend 0 returns to the note pitch");
    // the Synth play page sets a live range per part: 2 st by default there, 12 st at most from its Bend column, 0 turns the wheel off, 1 is the stock value again
    open::partBendRange(0, 2.0f);
    bend(8191); crossings(2); const int up2 = crossings(200);
    bend(-8192); crossings(2); const int down2 = crossings(200);
    open::partBendRange(0, 12.0f);
    bend(8191); crossings(2); const int up12 = crossings(200);
    open::partBendRange(0, 0.0f);
    bend(8191); crossings(2); const int up0 = crossings(200);
    open::partBendRange(0, 1.0f);
    bend(8191); crossings(2); const int up1 = crossings(200);
    bend(0); crossings(2);
    printf("  bend range: base=%d range2 up=%d down=%d range12 up=%d range0 up=%d range1 up=%d\n", base, up2, down2, up12, up0, up1);
    check(std::fabs(float(up2) / base - 1.1225f) < 0.03f && std::fabs(float(down2) / base - 0.8909f) < 0.03f, "bend range 2: +-8191 is +-2 semitones");
    check(std::fabs(float(up12) / base - 2.0f) < 0.06f, "bend range 12: the full wheel is an octave");
    check(std::abs(up0 - base) <= 2, "bend range 0: the wheel does nothing");
    check(std::abs(up1 - up) <= 2, "bend range 1 is the stock value again, bit for bit the same as the first bend");
    bend(8191); src5.send(MidiEvent::Type::kStop, 0, 0, 0); src5.send(MidiEvent::Type::kNoteOn, 0, 57, 100); crossings(10);
    check(std::abs(crossings(200) - base) <= 2, "transport Stop resets the bend");
  }
#endif
#if defined(SYNTH_ENGINE_CHIP) || defined(SMOKE_CHIP_PLUGIN)
  // ---- CHIP: pulse model, steady tone, bend and glide. The hosted voice must follow the shim's bend and report silence
  {
#ifdef SMOKE_CHIP_PLUGIN
    check(chipAdded && open::engineUiForStored(6) >= 0 && open::engineAt(open::engineUiForStored(6)).builtin == -1 && open::typeForStored(6) == 8 &&
            open::typeForEngineId(8) == 8 && open::engineIdForType(8) == 8 && !open::missingDef(6),
          "CHIP plugin: listed at stored 6 by its numbers (type 8, .patch engine 8), not missing, sits between PERC and the other plugins");
#endif
    auto s6 = Synth::createSynth([](size_t){return nullptr;});
    auto st6 = s6->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto p6 = std::shared_ptr<Patch>(st6->createPatch(int(InstrumentTypeId::kChiptuneSynth)));
    // Model 2A03 pulse, no PWM, no sub, open filter, no crush, sustain 1
    for (auto [id, v] : { std::pair{0, 0.0f}, {5, 0.0f}, {6, 0.0f}, {17, 18000.0f}, {19, 0.0f}, {20, 16.0f}, {15, 1.0f} })
      p6->setParamValue(id, v, Patch::ParamChangeSource::kKnob);
    Src src6; auto i6 = s6->createInstrument(0); i6->assignPatch(p6); i6->connect(src6); i6->setVoiceCount(1); i6->setMidiChannel(0);
    std::shared_ptr<Instrument> a6[1] = { i6 };
    s6->setup(std::span<std::shared_ptr<Instrument>>(a6,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    auto bend = [&](int v) { MidiEvent ev{}; ev.type = MidiEvent::Type::kPitchBendChange; ev.channel = 0; ev.data.pitchBendChange.value = int16_t(v); (*src6.cb.lock())(ev, 0); };
    auto crossings = [&](int blocks) { int zc = 0; float prev = 0; for (int b = 0; b < blocks; b++) { s6->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); for (float v : L) { if (v > 0 && prev <= 0) zc++; prev = v; } } return zc; };
    src6.send(MidiEvent::Type::kNoteOn, 0, 57, 100); crossings(10);
    const int base = crossings(200);
    bend(8191); crossings(2); const int up = crossings(200);
    bend(0); crossings(2); const int back = crossings(200);
    printf("  CHIP pulse: rising crossings per 200 blocks base=%d up=%d back=%d (expect x1.059)\n", base, up, back);
    check(base > 100, "CHIP pulse at A3 sounds with the expected cycle count");
    check(std::fabs(float(up) / base - 1.0595f) < 0.03f, "CHIP follows the shim's pitch bend (+1 semitone)");
    check(std::abs(back - base) <= 2, "CHIP bend 0 returns to the note pitch");
    src6.send(MidiEvent::Type::kNoteOff, 0, 57, 0);
    float rel = 1; for (int b = 0; b < 400; b++) { s6->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); rel = peakOf(L); }
    check(rel < 1e-4f, "CHIP releases to silence after note off");
    // two voices on one slot, then steal: each voice object plays its own note
    i6->setVoiceCount(2);
    src6.send(MidiEvent::Type::kNoteOn, 0, 57, 100); src6.send(MidiEvent::Type::kNoteOn, 0, 64, 100); src6.send(MidiEvent::Type::kNoteOn, 0, 69, 100);
    float pk2 = 0; for (int b = 0; b < 40; b++) { s6->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); pk2 = std::max(pk2, peakOf(L)); }
    check(std::isfinite(pk2) && pk2 > 1e-3f, "CHIP: three notes on a 2 voice slot (one steal) stay finite and audible");
  }
#endif
#ifdef SYNTH_ENGINE_JU6
  // ---- JU6: the chorus (slotPost) runs on the slot's own bus: stereo when on, mono when off, with a tail after note off
  {
    auto s7 = Synth::createSynth([](size_t){return nullptr;});
    auto st7 = s7->createPatchStore(Synth::FileSystemId::kPatches, true);
    Src src7[2]; std::shared_ptr<Patch> p7[2]; std::shared_ptr<Instrument> i7[2];
    for (int k = 0; k < 2; k++) {   // slot 0 = JU6 with chorus II, slot 1 = JU6 chorus off: no bleed between slots
      p7[k] = std::shared_ptr<Patch>(st7->createPatch(0x81));
      p7[k]->setParamValue(22, k == 0 ? 2.0f : 0.0f, Patch::ParamChangeSource::kKnob);
      i7[k] = s7->createInstrument(k); i7[k]->assignPatch(p7[k]); i7[k]->connect(src7[k]); i7[k]->setVoiceCount(1); i7[k]->setMidiChannel(0);
    }
    std::shared_ptr<Instrument> a7[2] = { i7[0], i7[1] };
    s7->setup(std::span<std::shared_ptr<Instrument>>(a7,2), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    auto diff = [&](int slot, int blocks, float& pk) { double d = 0; pk = 0; for (int b = 0; b < blocks; b++) { s7->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), slot); /* mono mix in this call */ } return d; };
    (void)diff;
    // render both slots through the main (summing) path to look at L and R separately
    auto mainPath = [&](int blocks, double& dLR, float& pk) { dLR = 0; pk = 0; for (int b = 0; b < blocks; b++) { s7->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}); for (int i = 0; i < 128; i++) { dLR += std::fabs(L[i] - R[i]); pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i]))); } } };
    double dLR; float pk;
    src7[1].send(MidiEvent::Type::kNoteOn, 0, 57, 100);   // chorus off only
    mainPath(120, dLR, pk);
    check(pk > 1e-3f && dLR < 1e-6, "JU6 chorus off: sounds, L == R");
    src7[0].send(MidiEvent::Type::kNoteOn, 0, 57, 100);   // chorus II too
    mainPath(120, dLR, pk);
    check(std::isfinite(pk) && dLR > 1e-3, "JU6 chorus II on slot 0: the mix is stereo");
    src7[1].send(MidiEvent::Type::kNoteOff, 0, 57, 0); src7[0].send(MidiEvent::Type::kNoteOff, 0, 57, 0);
    mainPath(40, dLR, pk);
    float tailPk = 0; for (int b = 0; b < 3; b++) { mainPath(1, dLR, pk); tailPk = std::max(tailPk, pk); }
    mainPath(1200, dLR, pk);   // pk is the maximum over these blocks, so look at a few more afterwards
    mainPath(10, dLR, pk);
    printf("  JU6 after release: pk=%g\n", pk);
    for (int k = 0; k < 2; k++) { s7->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), k); printf("    slot %d alone: pk=%g\n", k, peakOf(L)); }
    check(std::isfinite(pk) && pk < 1e-4f, "JU6 released: voices and chorus tail end in silence");
  }
#endif
  // ---- ids: the canonical stored numbers and the .patch engine numbers of the picked engines are unique and map back
  {
    struct Row { const char* name; int stored; int type; int patchEngine; } rows[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, FACTORY, DEF, PATCH_ENGINE, ...) {#NAME, STORED, int(TYPE_ID), PATCH_ENGINE},
#include "engine_list.h"
#undef SYNTH_ENGINE
    };
    bool uniq = true, back = true;
    for (size_t a = 0; a < sizeof(rows) / sizeof(rows[0]); a++) {
      back = back && open::engineIdForType(rows[a].type) == rows[a].patchEngine && open::typeForEngineId(rows[a].patchEngine) == rows[a].type;
      for (size_t b = a + 1; b < sizeof(rows) / sizeof(rows[0]); b++)
        uniq = uniq && rows[a].stored != rows[b].stored && rows[a].type != rows[b].type && rows[a].patchEngine != rows[b].patchEngine;
      printf("  %-5s stored %d, type id %d, .patch engine %d\n", rows[a].name, rows[a].stored, rows[a].type, rows[a].patchEngine);
    }
    check(uniq, "stored numbers, type ids and .patch engine numbers are unique");
    check(back, ".patch engine number <-> type id round trip for every picked engine");
  }
#ifdef SYNTH_ENGINE_PERC
  // ---- PERC: one hit per drum sounds and is finite, the kit overlaps inside one voice, velocity scales the hit, the
  // unmapped notes (61 63 68 70) are silent, everything dies out
  {
    auto s9 = Synth::createSynth([](size_t){return nullptr;});
    auto st9 = s9->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto p9 = std::shared_ptr<Patch>(st9->createPatch(int(InstrumentTypeId::kDrumSynth)));
    Src src9; auto i9 = s9->createInstrument(0); i9->assignPatch(p9); i9->connect(src9); i9->setVoiceCount(2); i9->setMidiChannel(0);
    std::shared_ptr<Instrument> a9[1] = { i9 };
    s9->setup(std::span<std::shared_ptr<Instrument>>(a9,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    auto blk9 = [&]() { s9->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); return peakOf(L); };
    check(i9->getVoiceCount() == 2 && p9->getMetadata().maxVoices == 1, "PERC: the patch metadata caps it at 1 voice");
    // Hit one note, return peak and energy of the next n blocks; wait until the kit is silent first
    auto hit = [&](int note, int vel, int n, double& rms) {
      src9.send(MidiEvent::Type::kStop, 0, 0, 0); for (int b = 0; b < 1500; b++) blk9();   // the drums of an earlier hit ring on after Stop
      src9.send(MidiEvent::Type::kNoteOn, 0, note, vel);
      float pk = 0; double en = 0; for (int b = 0; b < n; b++) { pk = std::max(pk, blk9()); for (int i = 0; i < 128; i++) en += double(L[i]) * L[i]; }
      rms = std::sqrt(en / (n * 128.0)); return pk;
    };
    const struct { const char* name; int note; } drums[] = { {"kick", 60}, {"snare", 62}, {"closed hat", 64}, {"open hat", 67}, {"cymbal", 69}, {"perc", 71}, {"tom", 48}, {"tom high", 84} };
    bool all = true;
    for (const auto& d : drums) {
      double r; const float pk = hit(d.note, 100, 40, r);
      printf("  PERC %-10s note %3d peak=%.4f rms=%.4f\n", d.name, d.note, pk, r);
      all = all && std::isfinite(pk) && pk > 1e-3f && pk < 4.0f;
    }
    check(all, "PERC: kick, snare, both hats, cymbal, perc and two toms sound, finite and below 4.0");
    bool silent = true; for (int note : {61, 63, 68, 70}) { double r; const float pk = hit(note, 100, 20, r); silent = silent && pk < 1e-4f; }
    check(silent, "PERC: notes 61 63 68 70 play nothing");
    double rHi, rLo; hit(60, 127, 20, rHi); hit(60, 40, 20, rLo);
    printf("  PERC kick rms vel 127 %.4f, vel 40 %.4f\n", rHi, rLo);
    check(rLo < 0.6 * rHi && rLo > 0.1 * rHi, "PERC: velocity scales the hit (vel 40 is clearly quieter than 127)");
    // overlap: kick, then snare 20 blocks later: the kick still rings under the snare (peak above the snare alone)
    double r; const float snareOnly = hit(62, 100, 20, r);
    src9.send(MidiEvent::Type::kStop, 0, 0, 0); for (int b = 0; b < 1500; b++) blk9();
    src9.send(MidiEvent::Type::kNoteOn, 0, 60, 100); for (int b = 0; b < 20; b++) blk9();
    src9.send(MidiEvent::Type::kNoteOn, 0, 62, 100); float both = 0; for (int b = 0; b < 20; b++) both = std::max(both, blk9());
    printf("  PERC snare alone %.4f, kick then snare %.4f\n", snareOnly, both);
    check(std::isfinite(both) && both > snareOnly * 0.9f, "PERC: a second drum does not cut the first (one voice, drums overlap)");
    // all notes at once and then release: finite, and the kit ends in silence
    for (int note : {60, 62, 64, 69, 71, 48}) src9.send(MidiEvent::Type::kNoteOn, 0, note, 127);
    float pkAll = 0; for (int b = 0; b < 100; b++) pkAll = std::max(pkAll, blk9());
    for (int note : {60, 62, 64, 69, 71, 48}) src9.send(MidiEvent::Type::kNoteOff, 0, note, 0);
    float tail = 0; for (int b = 0; b < 1800; b++) blk9(); for (int b = 0; b < 4; b++) tail = std::max(tail, blk9());
    printf("  PERC six drums at once peak=%.4f, after release+5 s peak=%.6f\n", pkAll, tail);
    check(std::isfinite(pkAll) && pkAll > 1e-3f && tail < 1e-4f, "PERC: six drums together stay finite and the kit dies out");
  }
#endif

  // ---- every picked engine: ids, parameter sweep, velocity, polyphony (and the T-Type note map)
  {
    struct Id { const char* name; int stored, typeId, patchId; } ids[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, FACTORY, DEF, PATCH_ENGINE, ...) {#NAME, STORED, int(TYPE_ID), PATCH_ENGINE},
#include "engine_list.h"
#undef SYNTH_ENGINE
    };
    const int nIds = int(sizeof(ids) / sizeof(ids[0]));
    bool uniq = true;
    for (int i = 0; i < nIds; i++) for (int j = i + 1; j < nIds; j++)
      if (ids[i].stored == ids[j].stored || ids[i].typeId == ids[j].typeId || ids[i].patchId == ids[j].patchId || !strcmp(ids[i].name, ids[j].name)) {
        printf("  clash: %s / %s\n", ids[i].name, ids[j].name); uniq = false; }
    check(uniq, "engine names, stored numbers, type ids and .patch ids are unique");
    // the numbers the browser editor stores (patches saved by the editor load on the device): pinned
    static const struct { const char* name; int stored, patchId; } kPin[] = {
      {"ACD",0,1},{"FAT",1,2},{"VAP",2,4},{"WTFM",3,5},{"PERC",4,6},{"CHIP",6,8},{"JU6",7,0x81},{"PHZ",8,0x82},{"FM4",9,0x80},{"DTYPE",10,0xA2},
      {"CSTYPE",11,0x83},{"ATYPE",12,0x84},{"TTYPE",13,0x85},{"8TYPE",14,0x86},{"HANDTYPE",15,0x87},{"BTYPE",16,0x88},{"ARCTYPE",17,0x89},{"PLK",18,0x8A} };
    bool pinned = true, roundTrip = true;
    for (const auto& id : ids) {
      bool found = false;
      for (const auto& pin : kPin) if (!strcmp(pin.name, id.name)) { found = true; pinned = pinned && pin.stored == id.stored && pin.patchId == id.patchId && (id.patchId < 0x80 || id.patchId == id.typeId); }
      pinned = pinned && found;
      roundTrip = roundTrip && open::engineIdForType(id.typeId) == id.patchId && open::typeForEngineId(id.patchId) == id.typeId;
    }
    check(pinned, "stored numbers, .patch ids and OpenTracker type ids match the browser editor table (D-Type 0xA2, PHZ 0x82)");
    check(roundTrip, ".patch engine id <-> type id round trips for every engine");

    // One note on a fresh synth with the default patch, one parameter changed. out = 40 blocks of L then R.
    auto renderCase = [&](int typeId, int note, int vel, int pidx, float pval, std::vector<float>& out) {
      auto sx = Synth::createSynth([](size_t){return nullptr;});
      auto stx = sx->createPatchStore(Synth::FileSystemId::kPatches, true);
      auto px = std::shared_ptr<Patch>(stx->createPatch(typeId));
      if (pidx >= 0) px->setParamValue(pidx, pval, Patch::ParamChangeSource::kKnob);
      Src sr; auto ix = sx->createInstrument(0); ix->assignPatch(px); ix->connect(sr); ix->setVoiceCount(2); ix->setMidiChannel(0);
      std::shared_ptr<Instrument> ax[1] = { ix };
      sx->setup(std::span<std::shared_ptr<Instrument>>(ax,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
      std::array<float,128> l, r, a1, a2; std::array<AudioBufferRef,2> au{AudioBufferRef(a1),AudioBufferRef(a2)};
      sr.send(MidiEvent::Type::kNoteOn, 0, note, vel);
      out.clear(); float pk = 0;
      for (int b = 0; b < 40; b++) { sx->renderAudioBuffer({AudioBufferRef(l),AudioBufferRef(r)}, std::span<AudioBufferRef>(au), 0); pk = std::max(pk, peakOf(l)); out.insert(out.end(), l.begin(), l.end()); out.insert(out.end(), r.begin(), r.end()); }
      return pk;
    };
    auto energy = [](const std::vector<float>& v) { double e = 0; for (float x : v) e += double(x) * x; return std::sqrt(e / double(v.size())); };
    for (const auto& id : ids) {
      const open::EngineDef& d = *open::engineDefForType(id.typeId);
      const int note = (id.typeId == int(InstrumentTypeId::kDrumSynth) || id.typeId == 0x85) ? 60 : 57;
      std::vector<float> base, alt;
      const float pkBase = renderCase(id.typeId, note, 100, -1, 0, base);
      // a kit engine (PERC, T-Type) has one parameter group per drum: the sweep plays one note per drum there
      std::vector<int> sweepNotes = { note };
      if (d.maxVoices == 1) sweepNotes = { 60, 61, 62, 63, 64, 66, 68, 69, 70, 48, 52, 56 };
      std::vector<std::vector<float>> bases(sweepNotes.size());
      for (size_t k = 0; k < sweepNotes.size(); k++) renderCase(id.typeId, sweepNotes[k], 100, -1, 0, bases[k]);
      int changed = 0; std::string still;
      for (int i = 0; i < d.paramCount; i++) {
        const open::ParamDef& pd = d.params[i];
        const float v = pd.def < pd.max ? pd.max : pd.min;
        bool diff = false;
        for (size_t k = 0; k < sweepNotes.size() && !diff; k++) {
          const float pk = renderCase(id.typeId, sweepNotes[k], 100, i, v, alt);
          if (!std::isfinite(pk)) { printf("  %s param %d (%s) = %g: NOT FINITE\n", id.name, i, pd.name, v); bad++; diff = true; }
          for (size_t q = 0; q < alt.size() && !diff; q++) diff = std::fabs(bases[k][q] - alt[q]) > 1e-6f;
        }
        changed += diff; if (!diff) still += (still.empty() ? "" : ",") + std::to_string(i);
      }
      std::vector<float> lo, hi; const float pkLo = renderCase(id.typeId, note, 32, -1, 0, lo); const float pkHi = renderCase(id.typeId, note, 127, -1, 0, hi);
      const double eLo = energy(lo), eHi = energy(hi);
#ifdef SMOKE_CHIP_PLUGIN
      polysynth::open::chipTestForgetVoices();   // entries keyed by voice record address: a stale key can alias a new record
#endif
      // polyphony: 4 voice instrument: 2 notes -> min(2, maxVoices) voices, 4 notes -> min(4, maxVoices), a fifth steals
      auto sp = Synth::createSynth([](size_t){return nullptr;});
      auto stp = sp->createPatchStore(Synth::FileSystemId::kPatches, true);
      auto pp = std::shared_ptr<Patch>(stp->createPatch(id.typeId));
      Src spr; auto ip = sp->createInstrument(0); ip->assignPatch(pp); ip->connect(spr); ip->setVoiceCount(4); ip->setMidiChannel(0);
      std::shared_ptr<Instrument> ap[1] = { ip };
      sp->setup(std::span<std::shared_ptr<Instrument>>(ap,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
      std::array<float,128> l, r, a1, a2; std::array<AudioBufferRef,2> au{AudioBufferRef(a1),AudioBufferRef(a2)};
      auto blkp = [&]() { sp->renderAudioBuffer({AudioBufferRef(l),AudioBufferRef(r)}, std::span<AudioBufferRef>(au), 0); return peakOf(l); };
      const int n1 = note == 60 ? 60 : 57, n2 = note == 60 ? 62 : 64, n3 = note == 60 ? 64 : 72;
      spr.send(MidiEvent::Type::kNoteOn, 0, n1, 100); for (int b = 0; b < 4; b++) blkp();
      spr.send(MidiEvent::Type::kNoteOn, 0, n2, 100); for (int b = 0; b < 4; b++) blkp();
      const int v2 = open::voicesSounding();
      spr.send(MidiEvent::Type::kNoteOn, 0, n3, 100); for (int b = 0; b < 4; b++) blkp();
      spr.send(MidiEvent::Type::kNoteOn, 0, n3 + 3, 100); for (int b = 0; b < 4; b++) blkp();
      const int v4 = open::voicesSounding();
      spr.send(MidiEvent::Type::kNoteOn, 0, n3 + 7, 100); float pkP = 0; for (int b = 0; b < 20; b++) pkP = std::max(pkP, blkp());
      const int v3 = open::voicesSounding();   // after the 5th note
      const int want = d.maxVoices < 4 ? d.maxVoices : 4;
      printf("%-8s sweep: %d of %d params change the output%s%s | velocity 32 -> 127: peak %.3f -> %.3f, rms %.3f -> %.3f | voices after 2 / 4 / 5 notes: %d / %d / %d (max %d)\n",
             id.name, changed, d.paramCount, still.empty() ? "" : ", unchanged: ", still.size() > 150 ? (still.substr(0, 150) + "..").c_str() : still.c_str(), pkLo, pkHi, eLo, eHi, v2, v4, v3, d.maxVoices);
      check(std::isfinite(pkBase) && pkBase > 1e-4f && changed >= 3 && changed * 5 >= d.paramCount, (std::string(id.name) + ": default patch sounds, parameter changes alter the output").c_str());
      check(std::isfinite(pkLo) && std::isfinite(pkHi) && pkLo > 1e-5f && pkHi > 1e-4f, (std::string(id.name) + ": velocity 32 and 127 both sound, finite").c_str());
      check(v2 == (d.maxVoices < 2 ? d.maxVoices : 2) && v4 == want && v3 == want && std::isfinite(pkP) && pkP > 1e-4f, (std::string(id.name) + ": voices follow the cap (4, kit engines 1), a fifth note steals").c_str());
      if (id.typeId == 0x85) {
        // T-Type note map (ttype.cpp drumForNote): 60 kick, 61 rim, 62 snare, 63 and 71 clap, 64..67 hat closed .. open, 68 cowbell,
        // 69 crash, 70 ride, 48..59 the three toms (4 semitones each), below 48 the low tom, 72 and up wraps onto 60..71
        bool all = true; std::vector<float> tmp;
        for (int nn : {36, 47, 48, 52, 56, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 84}) {
          const float pk = renderCase(id.typeId, nn, 100, -1, 0, tmp);
          if (!std::isfinite(pk) || pk < 1e-3f) { printf("  T-Type note %d: peak %g FAIL\n", nn, pk); all = false; }
        }
        check(all, "T-Type: every note of the map (36..72, 84) plays a drum, finite");
        renderCase(id.typeId, 62, 100, -1, 0, tmp); const double snareE = energy(tmp);
        std::vector<float> kick; renderCase(id.typeId, 60, 100, -1, 0, kick); const double kickE = energy(kick);
        std::vector<float> hit; renderCase(id.typeId, 60, 40, -1, 0, hit);
        check(kickE > 1e-4 && snareE > 1e-4 && energy(hit) < 0.9 * kickE && energy(hit) > 0.05 * kickE, "T-Type: velocity (Accent) scales a hit, kick and snare differ");
        // kit semantics: kick, then a snare 20 blocks later: the kick still rings under it (one voice, drums overlap)
        auto s9 = Synth::createSynth([](size_t){return nullptr;});
        auto st9 = s9->createPatchStore(Synth::FileSystemId::kPatches, true);
        auto p9 = std::shared_ptr<Patch>(st9->createPatch(id.typeId));
        Src src9; auto i9 = s9->createInstrument(0); i9->assignPatch(p9); i9->connect(src9); i9->setVoiceCount(2); i9->setMidiChannel(0);
        std::shared_ptr<Instrument> a9[1] = { i9 };
        s9->setup(std::span<std::shared_ptr<Instrument>>(a9,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
        auto blk9 = [&]() { s9->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); return peakOf(L); };
        float snareOnly = 0; src9.send(MidiEvent::Type::kNoteOn, 0, 62, 100); for (int b = 0; b < 20; b++) snareOnly = std::max(snareOnly, blk9());
        src9.send(MidiEvent::Type::kStop, 0, 0, 0); for (int b = 0; b < 1500; b++) blk9();
        src9.send(MidiEvent::Type::kNoteOn, 0, 60, 100); for (int b = 0; b < 20; b++) blk9();
        src9.send(MidiEvent::Type::kNoteOn, 0, 62, 100); float both = 0; for (int b = 0; b < 20; b++) both = std::max(both, blk9());
        printf("  T-Type snare alone %.4f, kick then snare %.4f\n", snareOnly, both);
        check(std::isfinite(both) && both > snareOnly * 0.9f, "T-Type: a second drum does not cut the first (one voice, drums overlap)");
        for (int nn : {60, 62, 64, 66, 69, 70, 48, 52}) src9.send(MidiEvent::Type::kNoteOn, 0, nn, 127);
        float pkAll = 0; for (int b = 0; b < 100; b++) pkAll = std::max(pkAll, blk9());
        for (int b = 0; b < 3000; b++) blk9(); float tail = 0; for (int b = 0; b < 4; b++) tail = std::max(tail, blk9());
        printf("  T-Type eight drums at once peak=%.4f, after 8.7 s peak=%.6f\n", pkAll, tail);
        check(std::isfinite(pkAll) && pkAll > 1e-3f && tail < 1e-4f, "T-Type: eight drums together stay finite and the kit dies out");
      }
    }
  }
  // ---- idle part: open::partIdle is what PolySynth::update asks to skip a part that renders nothing (no blocks sent at all)
  {
    auto sI = Synth::createSynth([](size_t){return nullptr;});
    auto stI = sI->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto pI = std::shared_ptr<Patch>(stI->createPatch(kLead));
    Src srcI; auto iI = sI->createInstrument(0); iI->assignPatch(pI); iI->connect(srcI); iI->setVoiceCount(1); iI->setMidiChannel(0);
    std::shared_ptr<Instrument> aI[1] = { iI };
    sI->setup(std::span<std::shared_ptr<Instrument>>(aI,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    auto blkI = [&]() { sI->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); return peakOf(L); };
    check(open::partIdle(0), "idle part: 1 voice allowed, nothing sounding -> partIdle");
    check(!open::partIdle(1) && !open::partIdle(-1), "a part that does not exist is never idle (old full path)");
    srcI.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
    check(!open::partIdle(0), "note on: the part is not idle (checked before the first block renders)");
    float pkI = 0; for (int b = 0; b < 40; b++) pkI = std::max(pkI, blkI());
    check(!open::partIdle(0) && pkI > 1e-3f, "note held: not idle, sounds");
    srcI.send(MidiEvent::Type::kNoteOff, 0, 57, 0);
    check(!open::partIdle(0), "note off: the release still sounds, not idle");
    for (int b = 0; b < 3000 && !open::partIdle(0); b++) blkI();
    float tailI = 0; for (int b = 0; b < 4; b++) tailI = std::max(tailI, blkI());
    check(open::partIdle(0) && tailI < 1e-4f, "voice ended: idle again and the block it would have sent is silent");
    srcI.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
    iI->setVoiceCount(0);
    check(open::partIdle(0), "Voices set to 0: idle");
  }
  // ---- synth automation (synth-open/open_mod.h, .patch field 64): codec, block rate math, the render hook, gates, Patch FX, identity
  {
    using open::ModSlot; using open::ModType; using open::ModKind; using open::PatchData;
    auto sameSlot = [](const ModSlot& a, const ModSlot& b) {
      return a.type == b.type && a.kind == b.kind && a.index == b.index && a.nth == b.nth && a.amount == b.amount && a.shape == b.shape &&
             a.speed == b.speed && a.attack == b.attack && a.decay == b.decay && a.sustain == b.sustain && a.release == b.release &&
             std::strcmp(a.name, b.name) == 0; };
    // top level field list of an encoded file: {field, offset, size}
    struct FieldAt { uint32_t f; size_t at, n; };
    auto fields = [](const uint8_t* p, size_t n) { std::vector<FieldAt> out; size_t i = 0;
      auto var = [&](uint64_t& v) { v = 0; for (int s = 0; i < n; s += 7) { const uint8_t b = p[i++]; v |= uint64_t(b & 0x7F) << s; if (!(b & 0x80)) return true; } return false; };
      while (i < n) { const size_t at = i; uint64_t t, v; if (!var(t)) break; const int wt = int(t & 7);
        if (wt == 0) var(v); else if (wt == 1) i += 8; else if (wt == 5) i += 4; else { var(v); i += size_t(v); }
        out.push_back({ uint32_t(t >> 3), at, i - at }); } return out; };
    auto encode = [](const PatchData& d) { std::vector<uint8_t> b(open::kPatchFileMax); b.resize(open::encodePatch(d, b.data(), b.size())); return b; };
    auto initData = [&](int typeId) { auto p = store->createPatch(typeId); auto d = std::make_unique<PatchData>(); static_cast<open::OpenPatch&>(*p).exportData(*d); return d; };
    const open::EngineDef* leadDef = open::engineDefForType(kLead);

    // F5, a patch with more parameters than the engine reports (an older engine .plg saving a patch of a newer release): the trailing values and
    // the macro targets on them are kept and written back byte for byte, a normal patch saves as before, loading is not changed
    {
      const int N = leadDef->paramCount;
      auto filled = [&](int extra) {                  // a file of an engine with N + extra parameters, a macro with a target on the last one
        auto d = initData(kLead); d->nParams = N + extra;
        for (int k = 0; k < extra; k++) d->values[N + k] = (k == 1 ? NAN : 0.125f + 0.5f * float(k));
        open::PatchMacroData& m = d->macros[0]; m = open::PatchMacroData{}; std::strcpy(m.name, "Tail");
        m.param[0] = 2; m.amount[0] = 0.25f; m.param[1] = int16_t(N + extra - 1); m.amount[1] = -0.75f; m.param[2] = 5; m.amount[2] = 0.5f; m.count = 3;
        return d; };
      if (N + 10 <= open::kMaxParams)
      {
        // a normal patch: nothing is carried, the save is what it was
        auto n0 = initData(kLead); const auto b0 = encode(*n0);
        auto pn = store->createPatch(kLead); auto& opn = static_cast<open::OpenPatch&>(*pn);
        auto dn = std::make_unique<PatchData>(); open::decodePatch(b0.data(), b0.size(), *dn); opn.importData(*dn);
        auto en = std::make_unique<PatchData>(); opn.exportData(*en);
        check(en->nParams == N && encode(*en) == b0, "F5: a normal patch (parameter count = the engine's) saves byte identical, no tail");

        const auto want = encode(*filled(2));
        auto pd = std::make_unique<PatchData>(); const bool dec = open::decodePatch(want.data(), want.size(), *pd);
        auto pl = store->createPatch(kLead); auto& opl = static_cast<open::OpenPatch&>(*pl);
        opl.importData(*pd);
        auto ed = std::make_unique<PatchData>(); opl.exportData(*ed);
        const auto got = encode(*ed);
        check(dec && pd->nParams == N + 2 && ed->nParams == N + 2 && got == want,
              "F5: a patch with N+2 parameters saved through an engine that reports N keeps the 2 extra values and the macro target on them byte identical");
        check(ed->values[N] == 0.125f && std::isnan(ed->values[N + 1]) && ed->macros[0].param[1] == N + 1 && ed->macros[0].amount[1] == -0.75f && ed->macros[0].count == 3,
              "F5: the kept tail has the values, the absent slot and the target at its slot");

        // loading is unchanged: the engine sees the same values and macro targets as from the file cut to N parameters
        auto cut = filled(2); cut->nParams = N; cut->macros[0].param[1] = 0; cut->macros[0].amount[1] = 0; cut->macros[0].count = 2;
        auto pc = store->createPatch(kLead); auto& opc = static_cast<open::OpenPatch&>(*pc);
        const auto cutBytes = encode(*cut); auto dc = std::make_unique<PatchData>(); open::decodePatch(cutBytes.data(), cutBytes.size(), *dc); opc.importData(*dc);
        float va[open::kMaxParams], vb[open::kMaxParams]; opl.getValuesRaw(va); opc.getValuesRaw(vb);
        check(std::memcmp(va, vb, sizeof(float) * N) == 0 && opl.paramCount() == N && pl->getMetadata().params.size() == size_t(N) &&
              pl->getMetadata().macros[0].modifiers.size() == pc->getMetadata().macros[0].modifiers.size() && pl->getMetadata().macros[0].modifiers.size() == 2,
              "F5: loading is unchanged: same values, same parameter table and only the known macro targets for the engine");
        // a second import of a normal file replaces the tail (a patch select must not carry the last file's tail)
        opl.importData(*dn); auto er = std::make_unique<PatchData>(); opl.exportData(*er);
        check(er->nParams == N && encode(*er) == b0, "F5: importing a normal file after one with a tail drops the tail");

        // bounded: 8 values and 8 targets at most, the rest is dropped and logged, what fits is kept
        auto big = filled(10); for (int t = 3; t < 6; t++) { big->macros[0].param[t] = int16_t(N + 2 + t); big->macros[0].amount[t] = 0.5f; }
        big->macros[0].count = 6;
        for (int mm = 1; mm < 4; mm++) { big->macros[mm] = open::PatchMacroData{}; for (int t = 0; t < 3; t++) { big->macros[mm].param[t] = int16_t(N + t); big->macros[mm].amount[t] = 0.25f; } big->macros[mm].count = 3; }
        const auto bigBytes = encode(*big);
        auto pb = std::make_unique<PatchData>(); open::decodePatch(bigBytes.data(), bigBytes.size(), *pb);
        auto pbp = store->createPatch(kLead); auto& opb = static_cast<open::OpenPatch&>(*pbp);
#ifndef TAIL_RED_BASELINE
        const int dropped0 = open::gPatchTailDropped;
#endif
        opb.importData(*pb); auto eb = std::make_unique<PatchData>(); opb.exportData(*eb);
        bool firstKept = eb->nParams == N + open::kTailParams;
        for (int k = 0; k < open::kTailParams; k++) firstKept = firstKept && (std::isnan(eb->values[N + k]) ? std::isnan(big->values[N + k]) : eb->values[N + k] == big->values[N + k]);
        int carried = 0; for (int mm = 0; mm < 4; mm++) for (int t = 0; t < 6; t++) carried += eb->macros[mm].param[t] >= N;
        check(firstKept && carried <= open::kTailTargets && carried >= 1,
              "F5: past the cap (8 values, 8 targets) the first 8 values and the targets that fit are kept, the rest is dropped");
#ifndef TAIL_RED_BASELINE
        check(open::gPatchTailDropped - dropped0 >= 2, "F5: what is dropped past the cap is logged (counted on the host)");
#endif
      }
    }

    // codec
    {
      auto d = initData(kLead);
      d->macroMode = open::kMacroModeAdd; // the Add form: field 64 is then the last field (Scale appends field 100, checked below)
      const auto plain = encode(*d);
      bool no64 = !plain.empty(); for (const auto& f : fields(plain.data(), plain.size())) no64 = no64 && f.f != open::kModField;
      check(no64, "automation: a patch with every slot Off has no field 64");
      ModSlot a[4];
      a[0].type = ModType::kLfo; a[0].kind = ModKind::kParam; a[0].index = 9; std::strcpy(a[0].name, "Cutoff"); a[0].nth = 0; a[0].amount = -37; a[0].shape = 4; a[0].speed = 28;
      a[1].type = ModType::kEnv; a[1].kind = ModKind::kMacro; a[1].index = 5; a[1].amount = 100; a[1].attack = 10000; a[1].decay = 0; a[1].sustain = 100; a[1].release = 1300;
      a[2].type = ModType::kEnv; a[2].kind = ModKind::kParam; a[2].index = 63; std::strcpy(a[2].name, "Attack"); a[2].nth = 2; a[2].amount = -100; a[2].attack = 0; a[2].decay = 990; a[2].sustain = 0; a[2].release = 0;
      a[3].type = ModType::kLfo; a[3].kind = ModKind::kParam; a[3].index = 0; std::strcpy(a[3].name, "Osc Shape"); a[3].amount = 1; a[3].shape = 0; a[3].speed = 0;
      for (int s = 0; s < 4; s++) d->mod[s] = a[s];
      const auto full = encode(*d);
      auto back = std::make_unique<PatchData>();
      bool rt = !full.empty() && open::decodePatch(full.data(), full.size(), *back);
      for (int s = 0; s < 4; s++) rt = rt && sameSlot(back->mod[s], a[s]);
      check(rt, "automation codec: 4 slots, every field, round trip");
      size_t block = 0; bool last64 = false; std::vector<FieldAt> ff = fields(full.data(), full.size());
      for (size_t k = 0; k < ff.size(); k++) if (ff[k].f == open::kModField) { block = ff[k].n; last64 = k + 1 == ff.size(); }
      check(block > 0 && last64 && full[ff.back().at] == 0x82 && full[ff.back().at + 1] == 0x04, "automation codec: field 64 (tag 82 04) after Extra, the last field");
      {
        auto ds = std::make_unique<PatchData>(*d); ds->macroMode = open::kMacroModeScale; const auto fs = encode(*ds); const auto ffs = fields(fs.data(), fs.size());
        check(ffs.size() >= 2 && ffs.back().f == open::kMacroModeField && ffs[ffs.size() - 2].f == open::kModField && ffs.back().n == 3 &&
                fs[ffs.back().at] == 0xA0 && fs[ffs.back().at + 1] == 0x06 && fs.size() == full.size() + 3,
              "automation codec: with Scale, field 100 (a0 06 01) follows field 64 as the last field");
      }
      // an Off slot between two active ones is an empty slot, trailing Off slots are not written
      auto d2 = initData(kLead); d2->mod[0] = a[0]; d2->mod[2] = a[1];
      const auto mid = encode(*d2); auto b2 = std::make_unique<PatchData>();
      check(open::decodePatch(mid.data(), mid.size(), *b2) && sameSlot(b2->mod[0], a[0]) && b2->mod[1].type == ModType::kOff && sameSlot(b2->mod[2], a[1]) &&
              b2->mod[3].type == ModType::kOff, "automation codec: an Off slot in the middle stays Off, the slots keep their places");
      // worst case: 4 envelopes, 20 character names, every number at its top
      auto dw = initData(kLead);
      for (int s = 0; s < 4; s++) { ModSlot& m = dw->mod[s]; m.type = ModType::kEnv; m.kind = ModKind::kParam; m.index = open::kMaxParams - 1; std::memset(m.name, 'W', open::kModNameMax); m.name[open::kModNameMax] = 0;
        m.nth = 255; m.amount = -100; m.shape = 4; m.speed = 28; m.attack = m.decay = m.release = 10000; m.sustain = 100; }
      const auto worst = encode(*dw);
      size_t wblock = 0; for (const auto& f : fields(worst.data(), worst.size())) if (f.f == open::kModField) wblock = f.n;
      printf("  automation: worst field 64 = %zu B (kModBlockMax %zu), 4 slot example = %zu B\n", wblock, open::kModBlockMax, block);
      check(!worst.empty() && wblock > 0 && wblock <= open::kModBlockMax, "automation codec: the worst block fits kModBlockMax");
      check(open::kModField == 64 && open::kModField > 11 && open::kModField != 16, "automation codec: field 64 collides with nothing (1..11, 16)");
      // an old reader keeps the block raw: worst block plus the largest raw part of the fixtures stays under kRawMax
      size_t rawMax = 0;
      for (const char* fx : { SMOKE_FIXTURES "/ot-test-07/0.patch", SMOKE_FIXTURES "/ot-test-07/0-1.patch", SMOKE_FIXTURES "/ot-test-07/0-2.patch", SMOKE_FIXTURES "/ot-test-07/0-3.patch" }) {
        FILE* fp = std::fopen(fx, "rb"); if (!fp) { check(false, "automation: fixture file opens"); continue; }
        std::vector<uint8_t> fb(open::kPatchFileMax); fb.resize(std::fread(fb.data(), 1, fb.size(), fp)); std::fclose(fp);
        auto fd = std::make_unique<PatchData>(); const bool dec = open::decodePatch(fb.data(), fb.size(), *fd); rawMax = std::max<size_t>(rawMax, fd->extra.len);
        check(dec && !open::modAnyOn(fd->mod) && encode(*fd) == fb, "automation: a fixture file without automation re-encodes byte identical");
      }
      printf("  automation: largest raw part of the fixtures %zu B, worst block %zu B, kRawMax %zu B\n", rawMax, wblock, open::kRawMax);
      check(wblock + rawMax + 64 <= open::kRawMax, "automation codec: an old reader's raw budget holds the worst block, the names and room for field 16");
      // version 4 (a later image): kept raw, written back as it was, automation Off
      std::vector<uint8_t> v2 = plain; const uint8_t blk2[] = { 0x82, 0x04, 0x06, 0x08, 0x04, 0x12, 0x02, 0x08, 0x01 };
      v2.insert(v2.end(), blk2, blk2 + sizeof(blk2));
      auto d3 = std::make_unique<PatchData>();
      check(open::decodePatch(v2.data(), v2.size(), *d3) && !open::modAnyOn(d3->mod) && encode(*d3) == v2, "automation codec: a version 4 block is kept raw and written back byte identical");
      // the raw version 2 block gives way when this image's automation is set
      d3->mod[0] = a[0]; const auto v2own = encode(*d3); int n64 = 0; for (const auto& f : fields(v2own.data(), v2own.size())) n64 += f.f == open::kModField;
      check(n64 == 1, "automation codec: own automation replaces a raw block of another version (one field 64)");
      // part destinations (kPart): field 64 version 2 only when a part slot is on, every other patch stays version 1 byte for byte
      {
        auto modVersion = [&](const std::vector<uint8_t>& v) -> int {
          for (const auto& f : fields(v.data(), v.size())) if (f.f == open::kModField) {
            size_t q = f.at + 2; while (v[q] & 0x80) q++; q++;   // tag (2 B), length varint
            return v[q] == 0x08 ? v[q + 1] : -1; }
          return 0; };
        check(modVersion(full) == 1 && modVersion(plain) == 0, "part codec: param and macro slots only write version 1, no slot writes no field 64 (as before)");
        auto dback = std::make_unique<PatchData>(); open::decodePatch(full.data(), full.size(), *dback);
        check(encode(*dback) == full, "part codec: a version 1 patch round trips byte identical");
        auto dp = std::make_unique<PatchData>(*d);
        dp->mod[1] = ModSlot{}; dp->mod[1].type = ModType::kLfo; dp->mod[1].kind = ModKind::kPart; dp->mod[1].index = open::kPartGain; dp->mod[1].amount = -30; dp->mod[1].shape = 3; dp->mod[1].speed = 10;
        const auto pbytes = encode(*dp);
        auto pback = std::make_unique<PatchData>();
        bool prt = !pbytes.empty() && open::decodePatch(pbytes.data(), pbytes.size(), *pback);
        for (int s2 = 0; s2 < 4; s2++) prt = prt && sameSlot(pback->mod[s2], dp->mod[s2]);
        check(modVersion(pbytes) == 2 && prt && pback->mod[1].kind == ModKind::kPart && pback->mod[1].index == open::kPartGain && encode(*pback) == pbytes,
              "part codec: a part slot writes version 2, it round trips and re-encodes byte identical");
        // a 1.4.0 codec (reads version 1 only): the block stays raw, the part destinations are not decoded, a resave writes it back byte identical
        open::gModMaxVersion = 1;
        auto pold = std::make_unique<PatchData>();
        const bool oldLoad = open::decodePatch(pbytes.data(), pbytes.size(), *pold);
        const bool oldKeeps = oldLoad && !open::modAnyOn(pold->mod) && encode(*pold) == pbytes;
        auto vold = std::make_unique<PatchData>(); const bool v1load = open::decodePatch(full.data(), full.size(), *vold);
        const bool v1same = v1load && open::modAnyOn(vold->mod) && encode(*vold) == full;
        open::gModMaxVersion = 3;
        check(oldKeeps, "part codec: a 1.4.0 codec keeps a version 2 block raw and writes it back byte identical");
        check(v1same, "part codec: a 1.4.0 codec still reads and writes the version 1 patch (no change for patches without a part slot)");
        // an Off slot that carries a kPart kind (the editor switched it Off) is not a part slot: version 1 or no field
        auto dq = std::make_unique<PatchData>(*d); for (int s2 = 0; s2 < 4; s2++) { dq->mod[s2] = ModSlot{}; dq->mod[s2].kind = ModKind::kPart; }
        check(encode(*dq) == plain, "part codec: Off slots with kind kPart write nothing");
        // out of range indices are unresolved, not a crash
        ModSlot bad; bad.type = ModType::kLfo; bad.kind = ModKind::kPart; bad.index = 9; open::modSanitize(bad);
        check(open::modResolve(nullptr, bad) == -1 && bad.type == ModType::kLfo, "part codec: a part index past 3 resolves to nothing");
        ModSlot bad2; bad2.type = ModType::kLfo; bad2.kind = ModKind(3); open::modSanitize(bad2);
        check(bad2.type == ModType::kOff, "part codec: a kind past kPart is Off (as kind 2 was on 1.4.0)");

        // 2.1.1: the LFO shapes from Exp Up on and Retrig write version 3, every other patch keeps its bytes
        {
          // the bytes of the 2.1.0 codec for the two patches above (size and FNV-1a 64, taken from the d5c38b927 build of this test)
          const auto fnv = [](const std::vector<uint8_t>& v) { uint64_t h = 1469598103934665603ull; for (uint8_t x : v) { h ^= x; h *= 1099511628211ull; } char b[40]; snprintf(b, sizeof b, "%zu:%016llx", v.size(), (unsigned long long)h); return std::string(b); };
          check(fnv(full) == "1919:a6c417cfc1136b94" && fnv(pbytes) == "1920:65e25acd34a208e4",
                "automation codec: a patch without the 2.1.1 shapes or Retrig encodes the same bytes as 2.1.0 (version 1 and version 2)");
          auto d31 = std::make_unique<PatchData>(*d);
          d31->mod[1] = ModSlot{}; d31->mod[1].type = ModType::kLfo; d31->mod[1].kind = ModKind::kPart; d31->mod[1].index = open::kPartPan; d31->mod[1].shape = 7; d31->mod[1].speed = 12; d31->mod[1].amount = 40; d31->mod[1].trig = 1;
          d31->mod[2] = ModSlot{}; d31->mod[2].type = ModType::kLfo; d31->mod[2].kind = ModKind::kParam; d31->mod[2].index = 9; std::strcpy(d31->mod[2].name, "Cutoff"); d31->mod[2].shape = 10; d31->mod[2].trig = 1;
          d31->mod[3] = ModSlot{}; d31->mod[3].type = ModType::kLfo; d31->mod[3].kind = ModKind::kParam; d31->mod[3].index = 0; std::strcpy(d31->mod[3].name, "Osc Shape"); d31->mod[3].shape = 5;
          const auto b31 = encode(*d31); auto back31 = std::make_unique<PatchData>();
          bool rt31 = !b31.empty() && open::decodePatch(b31.data(), b31.size(), *back31);
          for (int s2 = 0; s2 < 4; s2++) rt31 = rt31 && sameSlot(back31->mod[s2], d31->mod[s2]) && back31->mod[s2].trig == d31->mod[s2].trig;
          check(modVersion(b31) == 3 && rt31 && encode(*back31) == b31, "2.1.1 codec: shapes 5..10 and Retrig write version 3, round trip and re-encode byte identical");
          // one slot that needs it makes the block version 3, the old shapes of the other slots are the same slots as before
          auto d32 = std::make_unique<PatchData>(*d); d32->mod[0].trig = 1;
          check(modVersion(encode(*d32)) == 3, "2.1.1 codec: Retrig alone writes version 3");
          auto d33 = std::make_unique<PatchData>(*d); d33->mod[0].shape = 4; d33->mod[0].trig = 0;
          check(modVersion(encode(*d33)) == 1, "2.1.1 codec: Random with Free stays version 1");
          // an envelope never writes shape or Retrig meaning: a stale trig on an Env slot stays version 1 and writes no field 13
          auto d34 = std::make_unique<PatchData>(*d); d34->mod[1].trig = 1; d34->mod[1].shape = 9;
          auto d35 = std::make_unique<PatchData>(*d34); d35->mod[1].trig = 0;
          check(modVersion(encode(*d34)) == 1 && encode(*d34) == encode(*d35), "2.1.1 codec: Retrig on an envelope slot is not written (version 1)");
          // a 2.1.0 codec (reads up to version 2): the version 3 block stays raw, automation Off here, the resave writes it back byte identical
          open::gModMaxVersion = 2;
          auto p210 = std::make_unique<PatchData>();
          const bool kept210 = open::decodePatch(b31.data(), b31.size(), *p210) && !open::modAnyOn(p210->mod) && encode(*p210) == b31;
          auto p210b = std::make_unique<PatchData>(); const bool v2same210 = open::decodePatch(pbytes.data(), pbytes.size(), *p210b) && open::modAnyOn(p210b->mod) && encode(*p210b) == pbytes;
          open::gModMaxVersion = 3;
          check(kept210, "2.1.1 codec: a 2.1.0 codec keeps a version 3 block raw and writes it back byte identical");
          check(v2same210, "2.1.1 codec: a 2.1.0 codec still reads and writes the version 2 patch (no change without the new shapes)");
          // ranges at import
          ModSlot s11; s11.type = ModType::kLfo; s11.shape = 11; s11.trig = 2; open::modSanitize(s11);
          ModSlot s10; s10.type = ModType::kLfo; s10.shape = 10; s10.trig = 1; open::modSanitize(s10);
          check(s11.shape == ModSlot{}.shape && s11.trig == 0 && s10.shape == 10 && s10.trig == 1, "2.1.1 codec: a shape past 10 and a trig past 1 fall back, 10 and 1 stay");
          // worst case: 4 LFO slots, 20 character names, every number at its top, shape 10 and Retrig
          auto dz = std::make_unique<PatchData>(*d);
          for (int s2 = 0; s2 < 4; s2++) { ModSlot& m = dz->mod[s2]; m = ModSlot{}; m.type = ModType::kLfo; m.kind = ModKind::kParam; m.index = open::kMaxParams - 1; std::memset(m.name, 'W', open::kModNameMax); m.name[open::kModNameMax] = 0;
            m.nth = 255; m.amount = -100; m.shape = 10; m.speed = 28; m.trig = 1; m.attack = m.decay = m.release = 10000; m.sustain = 100; }
          const auto bz = encode(*dz); size_t zblock = 0; for (const auto& f : fields(bz.data(), bz.size())) if (f.f == open::kModField) zblock = f.n;
          printf("  automation: worst version 3 field 64 = %zu B (kModBlockMax %zu)\n", zblock, open::kModBlockMax);
          check(!bz.empty() && zblock > 0 && zblock <= open::kModBlockMax, "2.1.1 codec: the worst version 3 block fits kModBlockMax");
        }
      }
      // malformed inside its length: dropped, the file still loads
      for (const auto& bad64 : { std::vector<uint8_t>{ 0x82, 0x04, 0x05, 0x08, 0x01, 0x12, 0x05, 0x08 }, std::vector<uint8_t>{ 0x82, 0x04, 0x04, 0xFF, 0xFF, 0xFF, 0xFF } }) {
        std::vector<uint8_t> g = plain; g.insert(g.end(), bad64.begin(), bad64.end());
        auto dg = std::make_unique<PatchData>();
        check(open::decodePatch(g.data(), g.size(), *dg) && !open::modAnyOn(dg->mod) && dg->nParams == d->nParams, "automation codec: a truncated or garbage block loads with automation Off");
      }
      // an image without automation (field 64 unknown) keeps it raw and writes it back identical
      open::gModDecodeOff = true;
      auto d4 = std::make_unique<PatchData>();
      check(open::decodePatch(full.data(), full.size(), *d4) && !open::modAnyOn(d4->mod) && d4->extra.len >= block && encode(*d4) == full,
            "automation codec: an older image keeps field 64 raw and re-encodes the file byte identical");
      open::gModDecodeOff = false;
    }

    // block rate math
    {
      bool inRange = true;
      for (int sh = 0; sh < open::kLfoShapes; sh++) for (int k = 0; k <= 1000; k++) { const float v = open::modShape(sh, k / 1000.0f * 0.9999f, 0.3f); inRange = inRange && v >= -1.0f && v <= 1.0f; }
      check(inRange, "automation: every LFO shape stays in -1..1");
      {
        // the sample page's curves (instrMods.h expUp, expDown) on the synth page
        bool curves = std::fabs(open::modShape(5, 0.0f, 0) + 1.0f) < 1e-6f && std::fabs(open::modShape(5, 0.5f, 0) + 0.75f) < 1e-6f && std::fabs(open::modShape(5, 1.0f, 0) - 1.0f) < 1e-6f &&
                      std::fabs(open::modShape(6, 0.0f, 0) - 1.0f) < 1e-6f && std::fabs(open::modShape(6, 0.5f, 0) + 0.75f) < 1e-6f && std::fabs(open::modShape(6, 1.0f, 0) + 1.0f) < 1e-6f;
        for (int k = 0; k <= 20; k++) { const float x = k / 20.0f; curves = curves && std::fabs(open::modShape(8, x, 0) - open::modShape(2, x, 0)) < 1e-6f && open::modShape(9, x, 0) == open::modShape(3, x, 0) && open::modShape(7, x, 0.3f) == 0.3f && open::modShape(10, x, 0.3f) == 0.3f; }
        check(curves, "2.1.1 shapes: Exp Up x^3, Exp Down (1-x)^3, Tri Once and Sqr Once are the Triangle and the Square, Drunk and Rnd Once hold the sample");
        ModSlot c; c.type = ModType::kLfo; c.speed = 14; c.dest = 0; c.amount = 100;
        // Exp Up and Exp Down run through their period and wrap like the Saw
        for (int sh : { 5, 6 }) {
          c.shape = uint8_t(sh); open::ModState st; open::modReset(st, 0); float lo = 9, hi = -9; bool mono = true, wrapped = false; float prev = sh == 5 ? -2.0f : 2.0f;
          for (int b = 0; b < 2000; b++) { const float ph = st.phase; open::modStep(c, st, 120); if (st.phase < ph) { wrapped = true; break; }
            lo = std::min(lo, st.out); hi = std::max(hi, st.out); if (sh == 5 ? st.out < prev : st.out > prev) mono = false; prev = st.out; }
          check(wrapped && mono && lo >= -1.0f && hi <= 1.0f && (sh == 5 ? lo < -0.99f && hi > 0.8f : hi > 0.99f && lo < -0.8f), sh == 5 ? "2.1.1 shapes: Exp Up rises from -1 to 1 over one period and wraps" : "2.1.1 shapes: Exp Down falls from 1 to -1 over one period and wraps");
        }
        // Drunk: one step per period of at most half the range (a quarter of 0..1), inside -1..1, it wanders
        c.shape = 7; c.speed = 28; open::ModState ds; open::modReset(ds, 1); open::modSync(c, ds);
        float last = ds.level, maxStep = 0, minV = 9, maxV = -9; int steps = 0; bool inside = true;
        for (int b = 0; b < 4000; b++) { open::modStep(c, ds, 120); if (ds.level != last) { maxStep = std::max(maxStep, std::fabs(ds.level - last)); steps++; last = ds.level; }
          inside = inside && ds.level >= -1.0f && ds.level <= 1.0f; minV = std::min(minV, ds.level); maxV = std::max(maxV, ds.level); }
        check(steps > 20 && inside && maxStep <= 0.5f + 1e-5f && maxV - minV > 0.3f && std::fabs(ds.out - ds.out) == 0.0f, "2.1.1 shapes: Drunk steps from the last value (at most 0.5 in -1..1), stays inside and wanders");
        // Once: one period from the note, then the end value holds
        for (int sh : { 8, 9, 10 }) {
          c.shape = uint8_t(sh); c.speed = 14; open::ModState os; open::modReset(os, 2); open::modSync(c, os); open::modNoteOn(c, os, true);
          int blocks = 0; for (; blocks < 5000 && os.phase < 1.0f; blocks++) open::modStep(c, os, 120);
          open::modStep(c, os, 120); const float endV = os.out; bool holds = os.phase == 1.0f; for (int b = 0; b < 3000; b++) { open::modStep(c, os, 120); holds = holds && os.out == endV && os.phase == 1.0f; }
          const float want = sh == 8 ? 0.0f : (sh == 9 ? -1.0f : os.level);
          check(blocks > 5 && blocks < 5000 && holds && std::fabs(endV - want) < 1e-5f, sh == 8 ? "2.1.1 shapes: Tri Once plays one period then holds 0" : (sh == 9 ? "2.1.1 shapes: Sqr Once plays one period then holds -1" : "2.1.1 shapes: Rnd Once holds its value after one period"));
          // the next note restarts it, also while a voice still sounds (Free, not after silence)
          open::modNoteOn(c, os, false); check(os.phase == 0.0f, sh == 8 ? "2.1.1 shapes: Tri Once restarts at a note that is not after silence" : (sh == 9 ? "2.1.1 shapes: Sqr Once restarts at a note that is not after silence" : "2.1.1 shapes: Rnd Once restarts at a note that is not after silence"));
        }
        // Rnd Once draws a new value at each note
        { c.shape = 10; open::ModState rs; open::modReset(rs, 3); open::modSync(c, rs); std::set<float> seen; for (int n = 0; n < 8; n++) { open::modNoteOn(c, rs, false); open::modStep(c, rs, 120); seen.insert(rs.out); }
          check(seen.size() >= 6, "2.1.1 shapes: Rnd Once draws a new value at every note"); }
        // Retrig: a Free LFO keeps running at a note that is not after silence, a Retrig LFO restarts, both restart after silence
        { c.shape = 1; c.speed = 14; c.trig = 0; open::ModState fs; open::modReset(fs, 0); open::modSync(c, fs); open::modNoteOn(c, fs, true);
          for (int b = 0; b < 40; b++) open::modStep(c, fs, 120);
          const float ph = fs.phase; open::modNoteOn(c, fs, false); const bool freeKeeps = fs.phase == ph && ph > 0.1f;
          ModSlot r = c; r.trig = 1; open::ModState rs; open::modReset(rs, 0); open::modSync(r, rs); open::modNoteOn(r, rs, true);
          for (int b = 0; b < 40; b++) open::modStep(r, rs, 120);
          const bool retrigRuns = rs.phase > 0.1f; open::modNoteOn(r, rs, false); const bool retrigRestarts = rs.phase == 0.0f;
          open::modNoteOn(c, fs, true);
          check(freeKeeps && retrigRuns && retrigRestarts && fs.phase == 0.0f, "2.1.1 Retrig: Free keeps the phase at a note while a voice sounds, Retrig restarts it, after silence both restart"); }
        // a shape before Exp Up with Free behaves exactly as before: the random draw at note on after silence, none otherwise
        { ModSlot q; q.type = ModType::kLfo; q.shape = 4; q.dest = 0; q.amount = 100; q.speed = 14; open::ModState a1, a2; open::modReset(a1, 0); open::modReset(a2, 0); open::modSync(q, a1); open::modSync(q, a2);
          open::modNoteOn(q, a1, true); uint32_t rngRef = a2.rng; a2.phase = 0.0f; a2.level = open::modRandomValue(rngRef);
          check(a1.level == a2.level && a1.rng == rngRef, "2.1.1 Retrig: Random with Free draws as 2.1.0 did at a note after silence");
          const uint32_t rngBefore = a1.rng; const float lvlBefore = a1.level; open::modNoteOn(q, a1, false);
          check(a1.rng == rngBefore && a1.level == lvlBefore, "2.1.1 Retrig: Random with Free draws nothing at a note while a voice sounds"); }
      }
      bool period = true;
      for (float bpm : { 60.0f, 120.0f, 200.0f }) for (int sp : { 6, 10, 14, 20 }) {
        ModSlot c; c.type = ModType::kLfo; c.shape = 1; c.speed = uint8_t(sp); c.dest = 0; c.amount = 100;
        open::ModState st; open::modReset(st, 0); int b = 1;
        for (; b < 100000; b++) { const float before = st.phase; open::modStep(c, st, bpm); if (st.phase < before) break; }
        const float want = 15000.0f / bpm * open::kModRate[sp] / open::kModBlockMs;
        period = period && std::fabs(float(b) - want) <= 1.0f;
        if (std::fabs(float(b) - want) > 1.0f) printf("  LFO period at %.0f BPM speed %d: %d blocks, want %.2f\n", bpm, sp, b, want);
      }
      check(period, "automation: LFO period in blocks = 15000 / bpm * rate / 2.9013 ms within one block (60, 120, 200 BPM)");
      ModSlot rc; rc.type = ModType::kLfo; rc.shape = 4; rc.speed = 28; rc.dest = 0; rc.amount = 100;
      open::ModState r1, r2; open::modReset(r1, 2); open::modReset(r2, 2); bool rep = true; float prevOut = 0; int changes = 0;
      for (int b = 0; b < 400; b++) { open::modStep(rc, r1, 120); open::modStep(rc, r2, 120); rep = rep && r1.out == r2.out; changes += b && r1.out != prevOut; prevOut = r1.out; }
      check(rep && changes > 50, "automation: Random is repeatable after a reset and steps at every wrap");
      // envelope
      ModSlot e; e.type = ModType::kEnv; e.dest = 0; e.amount = 100; e.attack = 100; e.decay = 100; e.sustain = 50; e.release = 100;
      open::ModState es; open::modReset(es, 0); open::modSync(e, es); open::modNoteOn(e, es, true); int toTop = 1;
      for (; toTop < 1000; toTop++) { open::modStep(e, es, 120); if (es.level >= 1.0f) break; }
      check(std::abs(toTop - 35) <= 1, "automation: a 100 ms attack reaches 1 in 35 blocks (+-1)");
      for (int b = 0; b < 200; b++) open::modStep(e, es, 120);
      check(es.stage == open::EnvStage::kSustain && std::fabs(es.out - 0.5f) < 1e-6f, "automation: decay ends on the sustain level and holds");
      open::modGateOff(e, es); int toZero = 1;
      for (; toZero < 1000; toZero++) { open::modStep(e, es, 120); if (es.level <= 0.0f) break; }
      check(std::abs(toZero - 35) <= 1 && es.stage == open::EnvStage::kIdle, "automation: release from the sustain level takes the Release time");
      open::modNoteOn(e, es, true); for (int b = 0; b < 10; b++) open::modStep(e, es, 120);
      const float midLevel = es.level; open::modGateOff(e, es); open::modStep(e, es, 120);
      int relBlocks = 1; for (; relBlocks < 1000 && es.level > 0.0f; relBlocks++) open::modStep(e, es, 120);
      check(midLevel > 0.2f && midLevel < 0.4f && std::abs(relBlocks - 35) <= 1, "automation: release from a level below the peak also takes the Release time");
      open::modNoteOn(e, es, true); for (int b = 0; b < 40; b++) open::modStep(e, es, 120); open::modGateOff(e, es);
      for (int b = 0; b < 10; b++) open::modStep(e, es, 120);
      const float relLevel = es.level; open::modNoteOn(e, es, false); open::modStep(e, es, 120);
      check(relLevel > 0.1f && es.level > relLevel && es.level < relLevel + 0.05f && es.stage == open::EnvStage::kAttack, "automation: a retrigger restarts the attack from the current level");
      ModSlot z = e; z.attack = 0; z.decay = 0; z.release = 0;
      open::ModState zs; open::modReset(zs, 0); open::modSync(z, zs); open::modNoteOn(z, zs, true);
      open::modStep(z, zs, 120); const bool a0 = zs.level == 1.0f; open::modStep(z, zs, 120); const bool d0 = zs.level == 0.5f;
      open::modGateOff(z, zs); open::modStep(z, zs, 120);
      check(a0 && d0 && zs.level == 0.0f, "automation: 0 ms attack, decay and release are one block each");
      bool law = open::modStepToTime(0) == 0 && open::modStepToTime(100) == 1000 && open::modStepToTime(190) == 10000 && open::modTimeToStep(10000) == 190;
      for (int sp = 0; sp <= open::kModTimeSteps; sp++) law = law && open::modTimeToStep(open::modStepToTime(sp)) == sp;
      check(law, "automation: the 190 step time law round trips 0..10000 ms");
    }

    // identity: every eligible param of every engine round trips by index, enums, switches and unused slots are never listed
    {
      struct EK { const char* name; InstrumentTypeId id; } eks[] = {
#define SYNTH_ENGINE(NAME, STORED, TYPE_ID, ...) {#NAME, TYPE_ID},
#include "engine_list.h"
#undef SYNTH_ENGINE
      };
      // the wave group of each engine, pinned (a change to a param table or to isWaveParam shows up here)
      const std::map<std::string, int> kWavePin = { {"ACD", 3}, {"FAT", 1}, {"VAP", 4}, {"WTFM", 2}, {"PERC", 12}, {"CHIP", 3} };
      bool byIndex = true, never = true;
      for (const auto& k : eks) {
        const open::EngineDef* def = open::engineDefForType(int(k.id)); if (!def) continue;
        int16_t pick[open::kModPickMax]; const int n = open::modPicker(def, pick);
        std::string wave; int nWave = 0;
        while (nWave < n && pick[nWave] < open::kModPickMacro) { wave += wave.empty() ? "" : ", "; wave += def->params[pick[nWave]].name; nWave++; }
        int eligible = 0;
        for (int i = 0; i < def->paramCount; i++) {
          const auto& pd = def->params[i]; const bool el = open::modEligible(pd); eligible += el;
          bool listed = false; for (int j = 0; j < n; j++) listed = listed || pick[j] == i;
          never = never && listed == el && (!el || (pd.fmt != open::Fmt::kEnum && pd.fmt != open::Fmt::kOnOff && pd.min != pd.max));
          if (el) { ModSlot s; s.type = ModType::kLfo; open::modSetDest(*def, s, i); s.dest = -1; byIndex = byIndex && open::modResolve(def, s) == i; }
        }
        printf("  automation %-5s eligible %2d of %2d, wave group %d: %s\n", k.name, eligible, def->paramCount, nWave, wave.c_str());
        never = never && n == eligible + open::kModMacros + open::kModParts;
        for (int m = 0; m < open::kModMacros; m++) never = never && pick[nWave + m] == open::kModPickMacro + m;
        const int pinned = kWavePin.count(k.name) ? kWavePin.at(k.name) : -1;
        if (pinned >= 0 && pinned != nWave) { printf("  %s: wave group %d, pinned %d\n", k.name, nWave, pinned); never = false; }
      }
      {
        // wave file parameters (an integer 0..1024 named "<x> File"): listed while /Waves holds a wave, left out of the picker when it holds none
        static const open::ParamDef kFp[] = {
          { "A Wave", 0, 0, 10, open::Fmt::kEnum, open::CurveKind::kLinear, nullptr },
          { "A File", 0, 0, 1024, open::Fmt::kInt, open::CurveKind::kLinear, nullptr },
          { "A Level", 1, 0, 1, open::Fmt::kPct, open::CurveKind::kLinear, nullptr },
          { "Count", 0, 0, 1024, open::Fmt::kInt, open::CurveKind::kLinear, nullptr },   // 0..1024 but not named File: stays
          { "B File", 0, 0, 1024, open::Fmt::kInt, open::CurveKind::kLinear, nullptr } };
        open::EngineDef fd{}; fd.name = "FILEPARAM"; fd.params = kFp; fd.paramCount = 5;
        int16_t withFiles[open::kModPickMax], noFiles[open::kModPickMax];
        const int nw = open::modPicker(&fd, withFiles), nn = open::modPicker(&fd, noFiles, true);
        bool hasA = false, hasB = false, noA = true, noB = true, hasCount = false;
        for (int i = 0; i < nw; i++) { hasA = hasA || withFiles[i] == 1; hasB = hasB || withFiles[i] == 4; }
        for (int i = 0; i < nn; i++) { hasCount = hasCount || noFiles[i] == 3; noA = noA && noFiles[i] != 1; noB = noB && noFiles[i] != 4; }
        check(nw == 4 + open::kModMacros + open::kModParts && nn == 2 + open::kModMacros + open::kModParts && hasCount && hasA && hasB && noA && noB && open::waveFileShape(kFp[1]) && !open::waveFileShape(kFp[3]) && !open::waveFileShape(kFp[0]),
              "automation picker: wave file parameters are listed with files and left out without, other integers stay");
        check(!open::waveFileShape("A Wave", true, 0, 1024) && !open::waveFileShape("File", true, 0, 1024) && !open::waveFileShape("A File", true, 0, 1023) && open::waveFileShape("Osc 2 File", true, 0, 1024),
              "wave file parameter shape: name ends in ' File', integer, 0..1024");
      }
      check(byIndex, "automation identity: every eligible param of every engine resolves by its index");
      check(never, "automation identity: enums, on/off and unused (min == max) params are never listed, macros after the wave group (pinned counts)");
      // a table a plugin update reordered: the slot follows the param by name
      if (leadDef && leadDef->paramCount > 9) {
        std::vector<open::ParamDef> swapped(leadDef->params, leadDef->params + leadDef->paramCount);
        int target = -1; for (int i = 0; i < leadDef->paramCount; i++) if (open::modEligible(leadDef->params[i])) { target = i; break; }
        int other = leadDef->paramCount - 1; while (other > target && !open::modEligible(leadDef->params[other])) other--;
        std::swap(swapped[target], swapped[other]);
        open::EngineDef re = *leadDef; re.params = swapped.data();
        ModSlot s; s.type = ModType::kLfo; open::modSetDest(*leadDef, s, target);
        check(target >= 0 && other > target && open::modResolve(&re, s) == other, "automation identity: a reordered table resolves by name");
      }
#ifdef SYNTH_ENGINE_WTFM
      {
        const open::EngineDef& w = open::kWtfmDef; int at[3] = { -1, -1, -1 }, na = 0;
        for (int i = 0; i < w.paramCount && na < 3; i++) if (std::strcmp(w.params[i].name, "Attack") == 0) at[na++] = i;
        bool nthOk = na == 3;
        for (int k = 0; k < na; k++) { ModSlot s; s.type = ModType::kEnv; open::modSetDest(w, s, at[k]); nthOk = nthOk && s.nth == k; s.index = 0; nthOk = nthOk && open::modResolve(&w, s) == at[k]; }
        check(nthOk, "automation identity: WTFM's three Attack params resolve by occurrence (nth 0, 1, 2)");
      }
#endif
      ModSlot ph; ph.type = ModType::kLfo; ph.kind = ModKind::kParam; ph.index = 3; std::strcpy(ph.name, "Cutoff");
      open::EngineDef place = {}; place.name = "X";
      check(open::modResolve(&place, ph) == -1 && open::modResolve(nullptr, ph) == -1, "automation identity: a placeholder engine (no params) resolves nothing");
    }

#ifdef SYNTH_ENGINE_ACD
    if (kLead == int(InstrumentTypeId::kSimpleAnalogSynth)) {
      auto s7 = Synth::createSynth([](size_t){return nullptr;});
      auto fs7 = std::make_unique<MemFS>(); MemFS* m7 = fs7.get();
      s7->addFileSystem(Synth::FileSystemId::kWorkspace, std::move(fs7));
      auto ws7 = s7->createPatchStore(Synth::FileSystemId::kWorkspace, false);
      std::shared_ptr<Patch> p7(ws7->createPatch(kLead));
      auto& op = static_cast<open::OpenPatch&>(*p7);
      const open::EngineDef& acd = *op.getDef();
      int cutoff = -1; for (int i = 0; i < acd.paramCount; i++) if (std::strcmp(acd.params[i].name, "Cutoff") == 0) cutoff = i;
      Src src7; auto i7 = s7->createInstrument(0); i7->assignPatch(p7); i7->connect(src7); i7->setVoiceCount(4); i7->setMidiChannel(0);
      std::shared_ptr<Instrument> a7[1] = { i7 };
      s7->setup(std::span<std::shared_ptr<Instrument>>(a7,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
      auto blk7 = [&]() { s7->renderAudioBuffer({AudioBufferRef(L),AudioBufferRef(R)}, std::span<AudioBufferRef>(aux), 0); return peakOf(L); };
      auto endOf = [&](int i) { return open::testParams(0)->end[i]; };
      auto toIdle = [&]() { for (int b = 0; b < 3000 && !open::partIdle(0); b++) blk7(); };
      const float rng = float(acd.params[cutoff].max - acd.params[cutoff].min);
      op.setMacroScale(false); // these cases pin the Add arithmetic (amount * macro * range), Scale has its own cases further up
      // LFO on Cutoff, base in the middle so the sweep never clamps (a clamped value does not change, so serial would not move)
      p7->setParamValue(cutoff, 10000.0f, Patch::ParamChangeSource::kKnob);
      float raw0[open::kMaxParams]; op.getValuesRaw(raw0);
      float base = *p7->getParamValue(cutoff);
      ModSlot lfo; lfo.type = ModType::kLfo; lfo.shape = 2; lfo.speed = 14; lfo.amount = 40; open::modSetDest(acd, lfo, cutoff);
      op.setModSlot(0, lfo);
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
      float lo = 1e9f, hi = -1e9f; uint32_t ser = 0; int bumps = 0; float pk7 = 0;
      for (int b = 0; b < 100; b++) { pk7 = std::max(pk7, blk7()); const float v = endOf(cutoff); lo = std::min(lo, v); hi = std::max(hi, v);
        bumps += b && open::testParams(0)->serial != ser; ser = open::testParams(0)->serial; }
      float raw1[open::kMaxParams]; op.getValuesRaw(raw1);
      printf("  automation LFO on ACD Cutoff: end %.0f .. %.0f Hz over 100 blocks (base %.0f), serial bumps %d of 99\n", lo, hi, base, bumps);
      check(pk7 > 1e-3f && hi - lo > 0.4f * rng && bumps == 99, "automation hook: an LFO on Cutoff moves params.end every block, serial bumps every block");
      check(*p7->getParamValue(cutoff) == base && std::memcmp(raw0, raw1, sizeof(float) * acd.paramCount) == 0 && *p7->getParamFinalValue(cutoff) == base,
            "automation hook: getParamValue, getValuesRaw and the final value stay unmodulated");
      // off: no more bumps
      const ModSlot off; op.setModSlot(0, off); blk7(); ser = open::testParams(0)->serial; int offBumps = 0;
      for (int b = 0; b < 50; b++) { blk7(); offBumps += open::testParams(0)->serial != ser; ser = open::testParams(0)->serial; }
      check(offBumps == 0 && endOf(cutoff) == base, "automation hook: every slot Off, the values are the patch's and serial stays");
      // part destinations (kPart): a slot on Part Pan / Gain / sends hands its output to the audio engine (open::partAuto) and never touches a param
      {
        float pv[open::kModParts] = { 0, 0, 0, 0 };
        check(open::partAuto(0, pv) == 0, "part automation: no part slot, no part output (the engine's per block check is one load)");
        ModSlot pan; pan.type = ModType::kLfo; pan.shape = 3; pan.speed = 14; pan.amount = 50; open::modSetDest(acd, pan, open::kModPickPart + open::kPartPan);
        check(pan.kind == ModKind::kPart && pan.dest == open::kPartPan && open::modPickCode(pan) == open::kModPickPart + open::kPartPan &&
              !pan.name[0] && open::modResolve(&acd, pan) == open::kPartPan && open::modResolve(nullptr, pan) == open::kPartPan,
              "part automation: the picker code sets kind kPart and index 0..3, no name, every engine resolves it (a placeholder too)");
        op.setModSlot(0, pan);
        ser = open::testParams(0)->serial; int pbumps = 0; float plo = 1e9f, phi = -1e9f; bool maskOk = true;
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
        for (int b = 0; b < 100; b++) { blk7(); pbumps += open::testParams(0)->serial != ser; ser = open::testParams(0)->serial;
          const uint8_t mk = open::partAuto(0, pv); maskOk = maskOk && mk == (1u << open::kPartPan); plo = std::min(plo, pv[open::kPartPan]); phi = std::max(phi, pv[open::kPartPan]); }
        printf("  automation square on Part Pan (50 %%): offset %.1f .. %.1f pan points over 100 blocks, param serial bumps %d\n", plo, phi, pbumps);
        check(maskOk && std::fabs(plo + 100.0f) < 0.01f && std::fabs(phi - 100.0f) < 0.01f, "part automation: a square at 50 % on Pan swings the part pan by -100 .. +100 points (range 200)");
        check(pbumps <= 1 && endOf(cutoff) == base && std::memcmp(raw0, raw1, sizeof(float) * acd.paramCount) == 0,
              "part automation: a part slot moves no engine param (the param refresh skip stays, no serial bump per block)");
        // envelope on Gain: sustain 100 % at amount -25 % = -27 dB, and two slots on the same destination add up
        ModSlot gain; gain.type = ModType::kEnv; gain.attack = 0; gain.decay = 0; gain.sustain = 100; gain.amount = -25; open::modSetDest(acd, gain, open::kModPickPart + open::kPartGain);
        op.setModSlot(1, gain); op.setModSlot(0, off);
        src7.send(MidiEvent::Type::kNoteOn, 0, 60, 100); for (int b = 0; b < 4; b++) blk7();
        uint8_t mk = open::partAuto(0, pv);
        check(mk == (1u << open::kPartGain) && std::fabs(pv[open::kPartGain] + 27.0f) < 0.01f, "part automation: an envelope on Gain at -25 % holds -27 dB while the note is held (range 108 dB)");
        ModSlot gain2 = gain; gain2.amount = 10; op.setModSlot(2, gain2);
        src7.send(MidiEvent::Type::kNoteOn, 0, 62, 100); for (int b = 0; b < 4; b++) blk7();
        mk = open::partAuto(0, pv);
        check(mk == (1u << open::kPartGain) && std::fabs(pv[open::kPartGain] + 27.0f - 10.8f) < 0.01f, "part automation: two slots on one destination add up");
        ModSlot rv = pan; rv.shape = 2; open::modSetDest(acd, rv, open::kModPickPart + open::kPartReverb); op.setModSlot(3, rv);
        for (int b = 0; b < 8; b++) blk7();
        mk = open::partAuto(0, pv);
        check(mk == ((1u << open::kPartGain) | (1u << open::kPartReverb)), "part automation: the mask names the destinations that have a slot (Gain and Reverb send)");
        // Off: nothing is left (the engine clears the base value back in)
        op.setModSlot(1, off); op.setModSlot(2, off); op.setModSlot(3, off); blk7();
        check(open::partAuto(0, pv) == 0, "part automation: every part slot Off, no part output (the base value is back)");
        // a slot on a param and one on a part destination at the same time, each in its place
        ModSlot both = pan; both.shape = 3; open::modSetDest(acd, both, open::kModPickPart + open::kPartDelay); op.setModSlot(0, both);
        ModSlot par; par.type = ModType::kLfo; par.shape = 3; par.speed = 14; par.amount = 40; open::modSetDest(acd, par, cutoff); op.setModSlot(1, par);
        float clo = 1e9f, chi = -1e9f; for (int b = 0; b < 60; b++) { blk7(); clo = std::min(clo, endOf(cutoff)); chi = std::max(chi, endOf(cutoff)); }
        mk = open::partAuto(0, pv);
        check(mk == (1u << open::kPartDelay) && chi - clo > 0.3f * rng, "part automation: a param slot and a part slot together, the cutoff moves and the delay send is the part's");
        op.setModSlot(0, off); op.setModSlot(1, off); blk7(); blk7();
      }
      p7->setParamValue(cutoff, acd.params[cutoff].def, Patch::ParamChangeSource::kKnob); base = *p7->getParamValue(cutoff);
      // macro destination: Macro 1 (Cutoff, 0.4) at 0, a square on it moves cutoff by 0.4 of the range in the high half
      ModSlot mac; mac.type = ModType::kLfo; mac.shape = 3; mac.speed = 14; mac.amount = 100; open::modSetDest(acd, mac, open::kModPickMacro + 0);
      op.setModSlot(0, mac); float mlo = 1e9f, mhi = -1e9f;
      for (int b = 0; b < 100; b++) { blk7(); mlo = std::min(mlo, endOf(cutoff)); mhi = std::max(mhi, endOf(cutoff)); }
      printf("  automation square on Macro 1: cutoff %.0f .. %.0f Hz\n", mlo, mhi);
      check(mac.kind == ModKind::kMacro && mac.dest == 0 && std::fabs(mlo - base) < 1e-3f && std::fabs(mhi - std::min(base + 0.4f * rng, float(acd.params[cutoff].max))) < 1.0f,
            "automation hook: a macro destination moves the macro's targets (square 0 .. 1 on Macro 1)");
      // macro plus slot on one param: summed, clamped once
      ModSlot env; env.type = ModType::kEnv; env.attack = 0; env.decay = 0; env.sustain = 100; env.amount = 30; open::modSetDest(acd, env, cutoff);
      op.setModSlot(0, env); op.setMacroCC(0, 64);
      src7.send(MidiEvent::Type::kNoteOn, 0, 60, 100); for (int b = 0; b < 4; b++) blk7();
      const float wantSum = std::clamp(base + 0.4f * (64.0f / 127.0f) * rng + 0.3f * rng, float(acd.params[cutoff].min), float(acd.params[cutoff].max));
      const float gotSum = endOf(cutoff);
      ModSlot big = env; big.amount = 100; op.setModSlot(0, big); for (int b = 0; b < 3; b++) blk7();
      printf("  automation macro + slot on Cutoff: %.1f Hz (want %.1f), at 100 %% %.1f Hz\n", gotSum, wantSum, endOf(cutoff));
      check(std::fabs(gotSum - wantSum) < 1.0f && endOf(cutoff) == float(acd.params[cutoff].max), "automation hook: macro and slot on one param add up, clamped once at the top");
      op.setMacroCC(0, 0); op.setModSlot(0, off);
      src7.send(MidiEvent::Type::kStop, 0, 0, 0); toIdle();

      // gates: LFO phase resets only after silence, the envelope on every note, release with the last gate
      ModSlot saw; saw.type = ModType::kLfo; saw.shape = 1; saw.speed = 6; saw.amount = 50; open::modSetDest(acd, saw, cutoff);
      op.setModSlot(0, saw);
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
      const float atStart = open::testModOut(0, 0);
      for (int b = 0; b < 20; b++) blk7();
      const float mid = open::testModOut(0, 0);
      src7.send(MidiEvent::Type::kNoteOn, 0, 60, 100);
      const float afterOverlap = open::testModOut(0, 0);
      src7.send(MidiEvent::Type::kNoteOff, 0, 57, 0); src7.send(MidiEvent::Type::kNoteOff, 0, 60, 0);
      toIdle();
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
      const float afterIdle = open::testModOut(0, 0);
      printf("  automation LFO gate: start %.3f, after 20 blocks %.3f, overlapping note %.3f, after silence %.3f\n", atStart, mid, afterOverlap, afterIdle);
      check(atStart == -0.5f && mid > atStart && afterOverlap == mid && afterIdle == -0.5f, "automation gate: LFO phase resets on a note after silence only");
      src7.send(MidiEvent::Type::kNoteOff, 0, 57, 0); toIdle();
      ModSlot ev; ev.type = ModType::kEnv; ev.attack = 100; ev.decay = 100; ev.sustain = 50; ev.release = 200; ev.amount = 100; open::modSetDest(acd, ev, cutoff);
      op.setModSlot(1, ev); op.setModSlot(0, off);
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 200; b++) blk7();
      const float sus = open::testModOut(0, 1);
      src7.send(MidiEvent::Type::kNoteOn, 0, 60, 100); blk7(); blk7();
      const float retrig = open::testModOut(0, 1);
      for (int b = 0; b < 200; b++) blk7();
      src7.send(MidiEvent::Type::kNoteOff, 0, 57, 0); for (int b = 0; b < 5; b++) blk7();
      const float oneHeld = open::testModOut(0, 1);
      src7.send(MidiEvent::Type::kNoteOff, 0, 60, 0); for (int b = 0; b < 5; b++) blk7();
      const float released = open::testModOut(0, 1);
      printf("  automation envelope gate: sustain %.3f, retrigger %.3f, one note held %.3f, released %.3f\n", sus, retrig, oneHeld, released);
      check(sus == 0.5f && retrig > sus && oneHeld == 0.5f && released < 0.5f, "automation gate: envelope restarts on every note, release when the last gate is released");
      toIdle();
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 200; b++) blk7();
      src7.send(MidiEvent::Type::kStop, 0, 0, 0); for (int b = 0; b < 5; b++) blk7();
      const float stopped = open::testModOut(0, 1);
      src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 200; b++) blk7();
      src7.send(MidiEvent::Type::kControlChange, 0, MidiEvent::Data::ControlChange::kAllNotesOffCC, 0); for (int b = 0; b < 5; b++) blk7();
      check(stopped < 0.5f && open::testModOut(0, 1) < 0.5f, "automation gate: Stop and All Notes Off (releaseAll) release the envelope");
      toIdle();

      // Patch FX (fix/ptfx-automation): the FX makes the live patch read the other slot's macros and automation along with its values (a row of
      // SlotCfg, one pointer). The open slot's own data (what the editor shows, what a save writes) is never touched. A slot select (importData)
      // loads the file and ends the FX state.
      {
        m7->files.clear();
        op.setModSlot(1, off); op.setModSlot(0, lfo);
        ws7->savePatch("0", *p7);
        auto other = ws7->createPatch(kLead); other->setParamValue(cutoff, float(acd.params[cutoff].min), Patch::ParamChangeSource::kKnob);
        ModSlot oe = ev; oe.amount = -20; static_cast<open::OpenPatch&>(*other).setModSlot(2, oe);
        ws7->savePatch("0-1", *other);
        open::patchBankSetLive(0, p7.get()); open::patchBankToSlotZero(0); open::patchBankPreload(0, *p7, *ws7);
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 10; b++) blk7();
        check(&op.live() == op.ownCfg() && op.live().mod[0].type == ModType::kLfo && op.live().modOn, "automation Patch FX: before the FX the live config is the patch's own");
        const uint8_t serFx = op.modSerial();
        const bool fxOn = open::patchBankApply(0, 1);
        for (int b = 0; b < 200; b++) blk7();
        open::SlotCfg lc; op.liveCfg(lc);
        check(fxOn && &op.live() != op.ownCfg() && lc.mod[0].type == ModType::kOff && lc.mod[2].type == ModType::kEnv && lc.mod[2].amount == -20 && lc.modOn &&
                op.modSerial() == serFx, "automation Patch FX: slot 1's automation is live, the modulators are not restarted (modSerial stays)");
        check(sameSlot(op.modSlot(0), lfo) && op.modSlot(2).type == ModType::kOff && op.ownCfg()->mod[0].type == ModType::kLfo && op.ownCfg()->mod[2].type == ModType::kOff,
              "automation Patch FX: the open slot's own automation (editor, save) is untouched while the FX plays another slot");
        const float o0 = open::testModOut(0, 0), o2 = open::testModOut(0, 2);
        check(o0 == 0.0f && o2 < -0.09f && o2 > -0.11f, "automation Patch FX: the output follows the new slot, the LFO slot that is Off reads 0, the envelope that began under the held note sits at sustain x -20 %");
        open::patchBankApply(0, 0); blk7();
        check(&op.live() == op.ownCfg() && open::testModOut(0, 2) == 0.0f, "automation Patch FX: back on the open slot the live config is the patch's own and the envelope slot that is Off again reads 0");
        for (int b = 0; b < 20; b++) blk7();
        check(open::testModOut(0, 0) != 0.0f, "automation Patch FX: the LFO slot that was Off starts when its slot is back");
        open::patchBankApply(0, 1); for (int b = 0; b < 3; b++) blk7();
        const uint8_t serBefore = op.modSerial();
        open::patchBankApply(0, 0);
        const bool selOk = open::patchBankSelect(0, 1, *p7, *ws7) == open::SlotSelect::kLoaded;
        blk7();
        check(selOk && op.modSerial() != serBefore && &op.live() == op.ownCfg() && op.modSlot(0).type == ModType::kOff && op.modSlot(2).type == ModType::kEnv && op.modSlot(2).amount == -20 &&
                open::testModOut(0, 0) == 0.0f, "automation Patch FX: a slot select brings that slot file's automation and restarts the modulators");
        open::patchBankSelect(0, 0, *p7, *ws7);
        check(sameSlot(op.modSlot(0), lfo), "automation Patch FX: back on slot 0 its automation is there again");
        src7.send(MidiEvent::Type::kStop, 0, 0, 0); toIdle();
        open::patchBankSetLive(0, nullptr);
      }

      // Patch FX state policy: a modulator whose slot has the same type before and after the change goes on (LFO phase, envelope stage and level),
      // a slot whose type changes starts new, a slot that goes Off is cleared. An envelope that starts under a held note attacks at once. The gate
      // stays with the part: a release after the change releases the envelope of the new slot.
      {
        m7->files.clear();
        ModSlot lfoA; lfoA.type = ModType::kLfo; lfoA.shape = 2; lfoA.speed = 14; lfoA.amount = 50; open::modSetDest(acd, lfoA, cutoff);
        ModSlot lfoB = lfoA; lfoB.amount = 80;
        ModSlot envA; envA.type = ModType::kEnv; envA.attack = 100; envA.decay = 100; envA.sustain = 50; envA.release = 200; envA.amount = 100; open::modSetDest(acd, envA, cutoff);
        ModSlot envB = envA; envB.sustain = 80; envB.amount = 60;
        std::shared_ptr<Patch> pa(ws7->createPatch(kLead)); std::shared_ptr<Patch> pb(ws7->createPatch(kLead));
        auto& oa = static_cast<open::OpenPatch&>(*pa); auto& ob = static_cast<open::OpenPatch&>(*pb);
        oa.setModSlot(0, lfoA); oa.setModSlot(1, envA); oa.setModSlot(3, lfoA);
        ob.setModSlot(0, lfoB); ob.setModSlot(1, envB); ob.setModSlot(2, envB);
        ws7->savePatch("0", *pa); ws7->savePatch("0-1", *pb);
        i7->assignPatch(pa);
        open::patchBankSetLive(0, pa.get()); open::patchBankToSlotZero(0); open::patchBankPreload(0, *pa, *ws7);
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 100; b++) blk7();
        const float lfoBefore = open::testModOut(0, 0) / 0.5f;       // triangle value -1..1
        const float envBefore = open::testModOut(0, 1);              // sustain 50 % x 100 %
        check(std::fabs(envBefore - 0.5f) < 1e-6f && open::testModOut(0, 2) == 0.0f && open::testModOut(0, 3) != 0.0f, "automation state policy: set-up, envelope at its sustain, slot 2 Off, slot 3 running");
        open::patchBankApply(0, 1); blk7();
        const float lfoAfter = open::testModOut(0, 0) / 0.8f;
        const float envAfter = open::testModOut(0, 1);               // new sustain 80 % x 60 %: the stage is kept, the level is the new sustain at once
        const float newEnv = open::testModOut(0, 2);                 // Off -> envelope under a held note
        check(std::fabs(lfoAfter - lfoBefore) < 0.12f && lfoAfter != 0.0f, "automation state policy: LFO to LFO keeps its phase (the triangle goes on, one block of slope, not back to 0)");
        check(std::fabs(envAfter - 0.48f) < 1e-5f, "automation state policy: envelope to envelope keeps its stage (sustain of the new slot at once, no attack from 0)");
        check(newEnv > 0.0f && newEnv < 0.05f && open::testModOut(0, 3) == 0.0f, "automation state policy: Off to envelope attacks under the held note, LFO to Off is cleared");
        for (int b = 0; b < 40; b++) blk7();
        check(open::testModOut(0, 2) > 0.3f, "automation state policy: the new envelope goes on up (no stuck envelope)");
        const float env2Held = open::testModOut(0, 2);
        src7.send(MidiEvent::Type::kNoteOff, 0, 57, 0); for (int b = 0; b < 5; b++) blk7();
        check(open::testModOut(0, 1) < envAfter && open::testModOut(0, 2) < env2Held, "automation state policy: the release of the last note releases the envelopes of the live config");
        toIdle();
        // the same slot twice in a row is no change
        open::patchBankApply(0, 0);
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); for (int b = 0; b < 100; b++) blk7();
        const uint8_t cs = oa.cfgSerial();
        open::patchBankApply(0, 1); blk7(); const uint8_t cs1 = oa.cfgSerial(); const float v1 = open::testModOut(0, 1);
        open::patchBankApply(0, 1); blk7();
        check(cs1 != cs && oa.cfgSerial() == cs1 && std::fabs(v1 - 0.48f) < 1e-5f && open::testModOut(0, 1) == v1, "automation state policy: the same slot on two steps in a row changes nothing");
        open::patchBankApply(0, 0); const uint8_t cs2 = oa.cfgSerial(); open::patchBankApply(0, 0);
        check(oa.cfgSerial() == cs2 && &oa.live() == oa.ownCfg(), "automation state policy: the open slot twice in a row changes nothing either");
        src7.send(MidiEvent::Type::kStop, 0, 0, 0); toIdle();
        // an engine change or a project load retires the bank: the live config is the patch's own again
        open::patchBankApply(0, 1);
        open::patchBankPreload(0, *pa, *ws7);
        check(&oa.live() == oa.ownCfg(), "automation Patch FX: a new bank (preload) takes the patch back to its own config");
        open::patchBankSetLive(0, nullptr);
        i7->assignPatch(p7);
      }

      // Patch FX and macros: targets, amounts and the bipolar flag come with the slot, the macro position goes to the resting place of its flag, an
      // edit while the FX plays another slot lands on the open slot and takes the values back
      {
        m7->files.clear();
        std::shared_ptr<Patch> pa(ws7->createPatch(kLead)); std::shared_ptr<Patch> pb(ws7->createPatch(kLead));
        auto& oa = static_cast<open::OpenPatch&>(*pa); auto& ob = static_cast<open::OpenPatch&>(*pb);
        pb->setMacroBipolar(0, true); pb->setMacroModifierAmount(0, 0, -0.5f); pb->setParamValue(cutoff, float(acd.params[cutoff].min), Patch::ParamChangeSource::kKnob);
        ws7->savePatch("0", *pa); ws7->savePatch("0-1", *pb);
        i7->assignPatch(pa);
        open::patchBankSetLive(0, pa.get()); open::patchBankToSlotZero(0); open::patchBankPreload(0, *pa, *ws7);
        const float aAmount = pa->getMetadata().macros[0].modifiers[0].amount;
        float restA = *pa->getMacroValue(0);
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); blk7();
        const bool on = open::patchBankApply(0, 1); blk7();
        check(on && oa.live().macro[0].bipolar == 1 && oa.live().macro[0].count >= 1 && oa.live().macro[0].amount[0] == -0.5f && oa.ownCfg()->macro[0].bipolar == 0 &&
                pa->getMetadata().macros[0].modifiers[0].amount == aAmount && !pa->getMetadata().macros[0].bipolar,
              "macros Patch FX: slot 1's macro (bipolar, other amount) is live, the open slot's metadata and own config are not touched");
        check(*pa->getMacroValue(0) != restA && oa.live().macro[0].bipolar == 1,
              "macros Patch FX: the macro position went to the centre of the bipolar macro");
        check(std::fabs(endOf(cutoff) - float(acd.params[cutoff].min)) < 1e-3f, "macros Patch FX: at the centre the bipolar macro adds nothing, the value is slot 1's");
        oa.setMacroCC(0, 127); blk7();
        check(endOf(cutoff) < float(acd.params[cutoff].min) + 1.0f, "macros Patch FX: a full turn adds slot 1's amount (negative: stays at the lower end of the range)");
        oa.setMacroCC(0, 63);
        open::patchBankApply(0, 0); blk7();
        check(&oa.live() == oa.ownCfg() && *pa->getMacroValue(0) == restA, "macros Patch FX: back on the open slot the macro is on its resting place of the open slot's flag");
        // edit while the FX plays slot 1
        open::patchBankApply(0, 1); blk7();
        float vals[open::kMaxParams]; oa.getValuesRaw(vals);
        const bool fxVals = vals[cutoff] == float(acd.params[cutoff].min);
        pa->setMacroModifierAmount(0, 0, 0.25f);
        oa.getValuesRaw(vals);
        check(fxVals && &oa.live() == oa.ownCfg() && oa.live().macro[0].amount[0] == 0.25f && vals[cutoff] == acd.params[cutoff].def,
              "macros Patch FX: a macro edit during the FX lands on the open slot and brings the open slot's values and config back");
        open::patchBankApply(0, 1); blk7();
        oa.setModSlot(2, lfo);
        check(&oa.live() == oa.ownCfg() && oa.live().mod[2].type == ModType::kLfo && oa.ownCfg() == &oa.live(), "macros Patch FX: an automation edit during the FX lands on the open slot and takes the FX off");
        // the bank row of the open slot follows a save (publish): the FX to another slot and back keeps working
        open::patchBankApply(0, 1);
        pb->setMacroBipolar(0, false);
        // config of a file is what an import makes of it, for every slot of a stress like set
        auto dd = std::make_unique<PatchData>(); ob.exportData(*dd);
        open::SlotCfg row; oa.cfgFromData(*dd, row);
        ob.importData(*dd);
        check(std::memcmp(&row, ob.ownCfg(), sizeof(row)) == 0, "macros Patch FX: the bank row of a file equals the own config an import of the file makes (macros, destinations, flags)");
        {   // a part destination goes through the same resolve path: the row of a file with a Part Pan slot equals the import's own config, partOn names the slot
          for (int s3 = 0; s3 < open::kModSlots; s3++) dd->mod[s3] = ModSlot{};
          dd->mod[1].type = ModType::kLfo; dd->mod[1].kind = ModKind::kPart; dd->mod[1].index = open::kPartPan; dd->mod[1].amount = 40;
          open::SlotCfg prow; oa.cfgFromData(*dd, prow);
          ob.importData(*dd);
          check(std::memcmp(&prow, ob.ownCfg(), sizeof(prow)) == 0 && prow.partOn == 2 && prow.modOn == 0 && prow.mod[1].kind == ModKind::kPart && prow.mod[1].dest == open::kPartPan,
                "part automation: the Patch FX bank row of a file with a Part Pan slot equals the own config of its import (partOn bit of the slot, modOn 0)");
        }
        src7.send(MidiEvent::Type::kStop, 0, 0, 0); toIdle();
        open::patchBankSetLive(0, nullptr);
        i7->assignPatch(p7);
      }

      // unresolved destination: kept, drives nothing, written back byte identical
      {
        auto d = initData(kLead); ModSlot u; u.type = ModType::kLfo; u.kind = ModKind::kParam; u.index = 3; std::strcpy(u.name, "Gone Param"); u.amount = 80; u.speed = 20;
        d->mod[1] = u; const auto bytes = encode(*d);
        auto dd = std::make_unique<PatchData>(); open::decodePatch(bytes.data(), bytes.size(), *dd);
        op.importData(*dd);
        src7.send(MidiEvent::Type::kNoteOn, 0, 57, 100); blk7(); const uint32_t s0 = open::testParams(0)->serial; for (int b = 0; b < 30; b++) blk7();
        auto out = std::make_unique<PatchData>(); op.exportData(*out);
        check(op.modSlot(1).dest == -1 && op.modSlot(1).type == ModType::kLfo && open::testParams(0)->serial == s0 && encode(*out) == bytes,
              "automation identity: a missing name stays unresolved, modulates nothing and is written back byte identical");
        src7.send(MidiEvent::Type::kStop, 0, 0, 0); toIdle();
      }

      // slot 0 backup of an engine change: the block comes back with the backup, a fresh patch is still initPatchData (no block)
      {
        m7->files.clear();
        auto live = ws7->createPatch(kLead); static_cast<open::OpenPatch&>(*live).setModSlot(3, ev);
        open::patchBankSetLive(0, live.get()); open::patchBankToSlotZero(0); open::patchBankPreload(0, *live, *ws7);
        ws7->savePatch("0", *live);
        const bool saved = open::patchBackupSave(0, *live, *ws7) == open::Backup::kSaved;
        auto fresh = ws7->createPatch(kLead);
        auto fd = std::make_unique<PatchData>(); static_cast<open::OpenPatch&>(*fresh).exportData(*fd);
        auto idd = std::make_unique<PatchData>(); open::initPatchData(*leadDef, *idd);
        const bool initSame = encode(*fd) == encode(*idd) && !open::modAnyOn(fd->mod);
        ws7->savePatch("0", *fresh);
        const bool restored = open::patchBackupRestore(0, *fresh, *ws7);
        check(saved && initSame && restored && sameSlot(static_cast<open::OpenPatch&>(*fresh).modSlot(3), ev),
              "automation backup: an untouched patch equals initPatchData, slot 0 with a block is backed up and restored with it");
        open::patchBankSetLive(0, nullptr);
      }
    }
#endif
  }
  printf(bad ? "SMOKE TEST FAILED\n" : "voice pool, governor, patch files and pitch bend OK\n");
#ifdef SMOKE_PLUGIN_ENGINE
  {
    const int ui = open::engineUiForStored(7);
    const bool placed = ui > 0 && open::engineAt(ui).builtin == -1 && open::engineAt(ui).def == &plugDef &&
                        open::engineAt(ui - 1).stored < 7 && (ui + 1 >= open::engineCount() || open::engineAt(ui + 1).stored > 7);
    check(addOk && !dupStored && !dupPatch, "plugin engine: added, a second one with a taken stored number or .patch id is refused");
    check(placed && !open::missingDef(7) && open::typeForStored(7) == 0x81, "plugin engine: sits by its stored number, not missing");
    check(!open::engineListAdd(&dupDef, 31, 0x92), "plugin engine: nothing is added once the synth started");
    auto sp = Synth::createSynth([](size_t){return nullptr;});
    auto pst = sp->createPatchStore(Synth::FileSystemId::kPatches, true);
    auto pj = pst->createPatch(0x81);
    open::PatchData pd;
    static_cast<open::OpenPatch&>(*pj).exportData(pd);
    uint8_t pb[4096];
    const size_t pn = open::encodePatch(pd, pb, sizeof(pb));
    open::PatchData back;
    check(pj->getMetadata().instrumentTypeId == 0x81 && int(pj->getMetadata().params.size()) == plugDef.paramCount && pd.engine == 0x81 &&
            pn && open::decodePatch(pb, pn, back) && open::typeForEngineId(back.engine) == 0x81 && open::engineIdForType(0x81) == 0x81,
          "plugin engine: its patch carries engine 0x81 and reads back as the plugin's type");

    // The 100 engine library (picker order, registry, names), 40 missing numbers with remembered names, names.txt round trip
    {
      const int ui0 = open::engineUiForStored(140);
      bool order = bigAdded == kBig && ui0 > 0 && open::engineAt(ui0 - 1).stored < 140;
      for (int i = 0; i < kBig; i++)
        order = order && open::engineUiForStored(140 + i) == ui0 + i && open::engineAt(ui0 + i).def == &bigDef[i] &&
                open::engineAt(ui0 + i).builtin == -1 && open::typeForStored(140 + i) == 0x1000 + i && open::engineIdForType(0x1000 + i) == 0x200 + i &&
                open::typeForEngineId(0x200 + i) == 0x1000 + i && !open::missingDef(140 + i);
      for (int ui = 1; ui < open::engineCount(); ui++) order = order && open::engineAt(ui - 1).stored < open::engineAt(ui).stored;
      check(order && oddRefused, "100 library engines: listed by stored number in the picker order, numbers outside 6..255 refused");
      bool reg = true;
      for (int i : {0, 39, 40, 99}) {
        auto bp = pst->createPatch(0x1000 + i);
        reg = reg && bp && bp->getMetadata().instrumentTypeId == 0x1000 + i && bp->getMetadata().params.empty() &&
              sp->getInstrumentName(0x1000 + i) == bigName[i];
      }
      check(reg, "100 library engines: every one has its registry entry (name, Init patch of its type), no heap map entry needed");
      bool missing = true;
      for (int st = 100; st < 140; st++) {
        char nm[9]; snprintf(nm, sizeof(nm), "MIS%03d", st);
        missing = missing && open::missingDef(st) && open::engineNameRemember(st, nm) && std::string(open::missingName(st)) == nm;
      }
      check(missing, "40 missing numbers (100..139): each the placeholder, each named by its remembered name (no name limit)");
      // names.txt: every number 6..255 known, written, read back line by line (plug_synth.cpp namesRead), nothing new learned
      for (int st = 6; st <= 255; st++) {
        char nm[9]; snprintf(nm, sizeof(nm), "N%03d", st);
        if (st < 100 || st >= 140) open::engineNameRemember(st, nm);
      }
      static char txt[8192];
      const int len = open::engineNamesText(txt, int(sizeof(txt)));
      int lines = 0; bool same = len > 0 && len < int(sizeof(txt)) - 1;
      for (int i = 0; i < len;) {
        int e = i; while (e < len && txt[e] != '\n' && txt[e] != '\r') e++;
        const std::string line(txt + i, size_t(e - i));
        if (!line.empty()) {
          char* q = nullptr; const long st = strtol(line.c_str(), &q, 10); while (*q == ' ') q++;
          same = same && !open::engineNameRemember(int(st), q);
          lines++;
        }
        i = e + 1;
      }
      check(same && lines == 250 && std::string(open::missingName(120)) == "MIS120" && std::string(open::missingName(99)) == "N099",
            "names.txt with all 250 plugin numbers: written and read back, every line known (nothing learned), nothing refused");
    }

    // A listed engine that is not installed, then attached; a plugin engine detached while a part plays it
    const int lui = open::engineUiForStored(8);
    check(libOk && lui >= 0 && open::engineAt(lui).def == &libDef && !open::engineOf(&libDef) && !open::missingDef(8),
          "library engine: listed before it is installed, no engine yet");
    auto pl = pst->createPatch(0x82);
    check(pl && pl->getMetadata().params.empty() && !open::patchStale(*pl), "library engine not attached: a patch without parameters, not stale");
    {
      // automation on a part whose plugin is not attached: the slot is kept as read (no params to resolve against) and written back
      auto pdm = std::make_unique<open::PatchData>(); open::ModSlot u; u.type = open::ModType::kEnv; u.index = 12; std::strcpy(u.name, "Shape 1"); u.nth = 1; u.amount = -40;
      pdm->mod[2] = u; auto& plo = static_cast<open::OpenPatch&>(*pl); plo.importData(*pdm);
      auto pdo = std::make_unique<open::PatchData>(); plo.exportData(*pdo); const open::ModSlot& g = pdo->mod[2];
      check(plo.modSlot(2).dest == -1 && g.type == u.type && g.index == u.index && g.nth == u.nth && g.amount == u.amount && std::strcmp(g.name, u.name) == 0,
            "automation: a placeholder engine (plugin not attached) keeps the slot untouched");
    }
    libDef = open::kAcdDef;   // what plug_synth.cpp attach() fills in
    libDef.name = "PHZ";
    libDef.typeId = 0x82;
    libDef.inst = open::kAcdDef.engine();
    check(open::patchStale(*pl) && !open::patchStale(*pst->createPatch(0x82)),
          "attached: the patch made without it is stale (Synth::setInstrumentType makes it again), a new one is not");
    std::shared_ptr<Patch> pg(pst->createPatch(0x81));
    Src srcG; auto iG = sp->createInstrument(0); iG->assignPatch(pg); iG->connect(srcG); iG->setVoiceCount(1); iG->setMidiChannel(0);
    std::shared_ptr<Instrument> aG[1] = { iG };
    sp->setup(std::span<std::shared_ptr<Instrument>>(aG,1), {}, nullptr, []{ return tiny::optional<float>(120.0f); });
    float GL[kAudioBufferSize], GR[kAudioBufferSize];
    std::array<AudioBufferRef, 2> gaux = { AudioBufferRef(GL), AudioBufferRef(GR) };
    auto blkG = [&]() { sp->renderAudioBuffer({AudioBufferRef(GL),AudioBufferRef(GR)}, std::span<AudioBufferRef>(gaux), 0);
                        float m = 0; for (float v : GL) m = std::max(m, std::fabs(v)); return m; };
    srcG.send(MidiEvent::Type::kNoteOn, 0, 57, 100);
    float pkG = 0; for (int b = 0; b < 20; b++) pkG = std::max(pkG, blkG());
    ot::audio::ISynthEngine* const was = plugDef.inst;
    plugDef.inst = nullptr;     // plug_synth.cpp detach(): the adapter goes first ...
    open::engineGone(&plugDef); // ... and the parts on it let go
    float afterG = 0; for (int b = 0; b < 4; b++) afterG = std::max(afterG, blkG());
    srcG.send(MidiEvent::Type::kNoteOn, 0, 60, 100);
    for (int b = 0; b < 4; b++) afterG = std::max(afterG, blkG());
    check(pkG > 1e-3f && afterG == 0.0f && open::partIdle(0), "engineGone: a part playing the engine is cut and stays silent, even for new notes");
    plugDef.inst = was;
  }
#endif
  return bad ? 1 : 0;
}
