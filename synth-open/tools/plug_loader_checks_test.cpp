// Host test of the plugin loader checks of review 2.1 round 6 (synth-open/plug_synth_check.h, plug_cpu_rules.h, plug_bank.h, plug_load.h).
//
//   c++ -std=c++20 -O1 -Wall -Wextra -I synth-open synth-open/tools/plug_loader_checks_test.cpp -o /tmp/t && /tmp/t
//
// Checked (each row fails on the code before the round):
//   - finding 12: the IMX attach checks every table of a synth engine against the slot the loader placed it in, as the MK66 checkSynth
//     does against its text: a parameter name, a section table, a null section table with a count, a wild function pointer, a descriptor
//     outside the slot, a cpu_rules table outside the text. A good engine inside its slot passes, and so does one with no bounds known
//     (the harness's fake engines) as long as its pointers are not null
//   - R2-17: an engine whose type_id is not the manifest's is refused before it is registered
//   - finding 5 / R2-1: work_bytes over plug::kSynthWorkMax is refused before any allocation
//   - plug_load.h loadImage reports the text and rw span of the image it placed (the bounds the attach uses)
//   - finding 17: a NaN or infinite CAP rule is dropped by cpuRulesCopy, a finite one is kept
//   - R2-28: with two CAP rules on parameters of one name the smallest cap wins, in either order
//   - R2-19: the bank opens the library's full .plg name (39 characters), not its own 23 character copy
//   - R2-27: a header that claims more image than the bank entry holds gives no padding (the stage is not cleared past its end)
//   - finding 24: plug::checkDesc (plug_desc_check.h descOk) bounds the whole descriptor (struct_size), the parameter table, every name
//     up to its NUL and refuses an image range of size 0. The IMX synth descriptor (checkSynthDesc) bounds struct_size too
#include "plug_synth_check.h"
#include "plug_desc_check.h"
#include "plug_cpu_rules.h"
#include "plug_bank.h"
#include "plug_load.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

// ---- a synth engine laid out in one byte array as a loader would place it: text first, then rw
constexpr uint32_t kLayoutT = 0x12345678u;
constexpr plug::SynthLimits kLim{kLayoutT, 84u, 10u, plug::kSynthWorkMax, 0u, 8u, 256u};   // the IMX limits (PlugSynthVoice.cpp attach)
constexpr plug::SynthLimits kLimMk66{kLayoutT, 84u, 10u, plug::kSynthWorkMax, 1u, 4u, uint32_t(PLUG_FMT_COUNT)};

struct Image
{
    alignas(16) uint8_t bytes[4096];
    plug_desc* desc;
    plug_ext_synth* ext;
    plug_synth_param* params;
    plug_synth_section* sections;
    uint8_t* ids;
    plug_cpu_rule* rules;
    plug::Span span;
};

void fnOn(void*, const void*, const void*) {}
void fnOff(void*, const void*) {}
uint32_t fnRender(void*, const void*, float, float, float*, float*) { return 0; }
const void* fnQuery(uint32_t) { return nullptr; }

// Host function pointers have no Thumb bit and are not in the image: the rows that check functions use a fake text address for them
template <class T> T* at(Image& im, uint32_t off) { return reinterpret_cast<T*>(im.bytes + off); }

const char* str(Image& im, uint32_t off, const char* s)
{
    memcpy(im.bytes + off, s, strlen(s) + 1);
    return reinterpret_cast<const char*>(im.bytes + off);
}

// textLen: the text part of bytes (the rest is rw). Functions point into the text with the Thumb bit (never called here)
void build(Image& im, uint32_t textLen = 3072)
{
    memset(im.bytes, 0, sizeof im.bytes);
    const uintptr_t base = uintptr_t(im.bytes);
    auto thumb = [&](uint32_t off) { return reinterpret_cast<void*>(base + off + 1); };
    im.params = at<plug_synth_param>(im, 0x100);
    const char* names[3] = {str(im, 0x40, "Cut"), str(im, 0x48, "Res"), str(im, 0x50, "Res")};
    for (int i = 0; i < 3; i++) im.params[i] = plug_synth_param{names[i], 0.0f, 0.0f, 10.0f, uint8_t(PLUG_FMT_PCT), uint8_t(PLUG_CURVE_LINEAR), nullptr};
    im.ids = at<uint8_t>(im, 0x200);
    im.ids[0] = 0, im.ids[1] = 1;
    im.sections = at<plug_synth_section>(im, 0x210);
    im.sections[0].name = str(im, 0x60, "Main");
    im.sections[0].short_name = im.sections[0].name;
    im.sections[0].ids = reinterpret_cast<decltype(im.sections[0].ids)>(im.ids);
    im.sections[0].count = 2;
    im.rules = at<plug_cpu_rule>(im, 0x240);
    im.rules[0] = plug_cpu_rule PLUG_CPU_CAP_RULE(0, 5.0f);
    im.desc = at<plug_desc>(im, 0x300);
    im.desc->struct_size = sizeof(plug_desc);
    im.desc->kind = PLUG_KIND_SYNTH;
    im.desc->query = reinterpret_cast<const void* (*)(uint32_t)>(thumb(0x10));
    im.desc->init = reinterpret_cast<int32_t (*)(void*, const plug_host*)>(thumb(0x14));
    im.ext = at<plug_ext_synth>(im, textLen + 0x20);   // the extension struct in the rw (allowed, as on the MK66)
    plug_ext_synth& x = *im.ext;
    x.struct_size = sizeof(plug_ext_synth);
    x.layout = kLayoutT;
    x.stored = 30, x.patch_engine = 30, x.type_id = 30;
    x.name = str(im, 0x70, "ACD-FF");
    x.params = im.params;
    x.param_count = 3;
    x.sections = im.sections;
    x.section_count = 1;
    x.volume_param = -1;
    x.max_voices = 4;
    x.note_on = reinterpret_cast<decltype(x.note_on)>(thumb(0x20));
    x.note_off = reinterpret_cast<decltype(x.note_off)>(thumb(0x24));
    x.render = reinterpret_cast<decltype(x.render)>(thumb(0x28));
    x.cpu_rules = im.rules;
    x.cpu_rule_count = 1;
    im.span = plug::Span{base, textLen, base + textLen, uint32_t(sizeof im.bytes) - textLen};
}

void synthChecks()
{
    Image im;
    build(im);
    check(plug::checkSynthDesc(im.desc, im.span) == plug::kSynthOk, "12: a good descriptor inside the slot passes");
    check(plug::checkSynthExt(im.ext, im.span, kLim, 30) == plug::kSynthOk, "12: a good engine inside its slot passes (the manifest's type)");
    check(plug::cpuRulesInSpan(im.ext, im.span), "12: its cpu_rules table is in the text");

    struct Bad
    {
        const char* what;
        void (*edit)(Image&);
        int want;
    };
    static char outside[16] = "Far";
    static plug_synth_param farParams[1];
    const Bad bad[] = {
      {"12: a parameter name outside the slot", [](Image& im) { im.params[1].name = outside; }, plug::kSynthExt},
      {"12: the parameter table outside the slot", [](Image& im) { im.ext->params = farParams; }, plug::kSynthExt},
      {"12: sections null with a count (makeMetadata read it)", [](Image& im) { im.ext->sections = nullptr; }, plug::kSynthExt},
      {"12: a section's id past param_count", [](Image& im) { im.ids[1] = 3; }, plug::kSynthExt},
      {"12: render outside the text (in the rw)", [](Image& im) { im.ext->render = reinterpret_cast<decltype(im.ext->render)>(uintptr_t(im.bytes) + 3072 + 1); }, plug::kSynthExt},
      {"12: note_on without the Thumb bit", [](Image& im) { im.ext->note_on = reinterpret_cast<decltype(im.ext->note_on)>(uintptr_t(im.bytes) + 0x20); }, plug::kSynthExt},
      {"12: a wild optional function (set_work)", [](Image& im) { im.ext->set_work = reinterpret_cast<decltype(im.ext->set_work)>(uintptr_t(0x1001)); }, plug::kSynthExt},
      {"12: 11 sections", [](Image& im) { im.ext->section_count = 11; }, plug::kSynthExt},
      {"12: 9 voices (the IMX pool stops at 8)", [](Image& im) { im.ext->max_voices = 9; }, plug::kSynthExt},
      {"12: another layout", [](Image& im) { im.ext->layout ^= 1; }, plug::kSynthLayout},
      {"R2-17: the type_id is not the manifest's", [](Image& im) { im.ext->type_id = 3; }, plug::kSynthType},
      {"5: work_bytes over the cap", [](Image& im) { im.ext->work_bytes = plug::kSynthWorkMax + 8; }, plug::kSynthWork},
    };
    for (const Bad& b : bad)
    {
        Image t;
        build(t);
        b.edit(t);
        check(plug::checkSynthExt(t.ext, t.span, kLim, 30) == b.want, b.what);
    }
    {
        Image t;
        build(t);
        t.ext->work_bytes = 8772;   // PLK, the largest shipped
        check(plug::checkSynthExt(t.ext, t.span, kLim, 30) == plug::kSynthOk, "5: PLK's 8,772 B of work memory passes");
        t.ext->work_bytes = plug::kSynthWorkMax;
        check(plug::checkSynthExt(t.ext, t.span, kLim, -1) == plug::kSynthOk, "5: work_bytes at the cap passes, any type (-1)");
    }
    {   // the stock engines as plugins (build_ours.py) on the IMX: their stock voice count, PERC's shim formats past PLUG_FMT_UNIT
        Image t;
        build(t);
        t.ext->max_voices = 8;
        t.params[2].fmt = uint8_t(PLUG_FMT_COUNT + 1);
        check(plug::checkSynthExt(t.ext, t.span, kLim, 30) == plug::kSynthOk, "12: IMX: 8 voices and a shim format past PLUG_FMT_UNIT pass (ACD..PERC as plugins)");
        check(plug::checkSynthExt(t.ext, t.span, kLimMk66, 30) == plug::kSynthExt, "12: the MK66 limits (1..4 voices, PLUG_FMT_COUNT) refuse them");
        t.ext->max_voices = 0;
        t.params[2].fmt = uint8_t(PLUG_FMT_PCT);
        check(plug::checkSynthExt(t.ext, t.span, kLim, 30) == plug::kSynthOk, "12: IMX: max_voices 0 (one voice) passes as before");
    }
    {
        Image t;
        build(t);
        t.ext->cpu_rules = reinterpret_cast<const plug_cpu_rule*>(outside);
        check(!plug::cpuRulesInSpan(t.ext, t.span), "12: a cpu_rules table outside the text is not read (cpuRulesCopy gets inText false)");
    }
    {   // the descriptor
        Image t;
        build(t);
        static plug_desc farDesc;
        farDesc = *t.desc;
        check(plug::checkSynthDesc(&farDesc, t.span) == plug::kSynthDesc, "12: a descriptor outside the slot");
        t.desc->query = reinterpret_cast<const void* (*)(uint32_t)>(uintptr_t(t.bytes) + 0x10);
        check(plug::checkSynthDesc(t.desc, t.span) == plug::kSynthDesc, "12: a query without the Thumb bit");
        build(t);
        t.desc->kind = PLUG_KIND_MASTER_INSERT;
        check(plug::checkSynthDesc(t.desc, t.span) == plug::kSynthDesc, "12: not a synth");
    }
    {   // no bounds known (the harness's fakes): host pointers pass, nulls and counts are still checked
        Image t;
        build(t);
        t.ext->note_on = fnOn;
        t.ext->note_off = fnOff;
        t.ext->render = fnRender;
        t.desc->query = fnQuery;
        t.desc->init = nullptr;
        const plug::Span none{};
        check(plug::checkSynthDesc(t.desc, none) == plug::kSynthOk && plug::checkSynthExt(t.ext, none, kLim, -1) == plug::kSynthOk,
              "12: no bounds known: a good fake passes");
        t.ext->sections = nullptr;
        check(plug::checkSynthExt(t.ext, none, kLim, -1) == plug::kSynthExt, "12: no bounds known: null sections with a count is still refused");
    }
}

// ---- plug_load.h: the span of a placed image
struct NoCache
{
    void cleanDCache(const void*, uint32_t) {}
    void invalidateICache() {}
    void barrier() {}
};

void loadSpan()
{
    std::vector<uint8_t> f(64 + 96 + 256 + 4, 0);
    plug_file_header h{};
    h.magic = PLUG_MAGIC;
    h.header_size = 64 + 96;
    h.abi_major = PLUG_ABI_MAJOR;
    h.min_host = 1;
    h.kind = PLUG_KIND_SYNTH;
    h.cpu = PLUG_CPU_CM4F;
    h.image_size = 256;
    h.rw_offset = 192;
    h.bss_size = 64;
    h.entry_offset = 8;
    h.rebase_count = 1;
    const uint32_t off = 16, v = 200;   // a word of the text naming the rw
    memcpy(&f[64 + 96 + 256], &off, 4);
    memcpy(&f[64 + 96 + 16], &v, 4);
    h.crc32 = plug::crc32(0, f.data() + 64, uint32_t(f.size() - 64));
    memcpy(f.data(), &h, sizeof h);
    alignas(8) static uint8_t slot[1024];
    uint32_t entry = 0;
    NoCache ops;
    plug::Span sp;
    const plug::Err e = plug::loadImage(f.data(), uint32_t(f.size()), PLUG_KIND_SYNTH, slot, sizeof slot, 0x80100000u, entry, ops, &sp);
    check(e == plug::kOk && entry == (0x80100000u + 8u | 1u), "load: the image loads");
    check(sp.text == 0x80100000u && sp.textLen == 192 && sp.rw == 0x80100000u + 192 && sp.rwLen == 64 + 64,
          "12: the loader reports text [run, run + rw_offset) and rw [run + rw_offset, + rw bytes + bss)");
    f[64 + 96 + 3] ^= 1;   // damaged: no span
    check(plug::loadImage(f.data(), uint32_t(f.size()), PLUG_KIND_SYNTH, slot, sizeof slot, 0x80100000u, entry, ops, &sp) == plug::kCrc &&
            sp.textLen == 0,
          "12: a refused image reports no span");
}

// ---- plug_cpu_rules.h
void cpuRules()
{
    const char* names[3] = {"Cut", "Res", "Res"};
    plug_synth_param params[3];
    for (int i = 0; i < 3; i++) params[i] = plug_synth_param{names[i], 0.0f, 0.0f, 10.0f, uint8_t(PLUG_FMT_PCT), uint8_t(PLUG_CURVE_LINEAR), nullptr};
    plug_ext_synth x{};
    x.struct_size = sizeof x;
    x.params = params;
    x.param_count = 3;
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    plug_cpu_rule r[4] = {PLUG_CPU_CAP_RULE(0, 5.0f), PLUG_CPU_CAP_RULE(1, 0.0f), PLUG_CPU_CAP_RULE(2, 0.0f), PLUG_CPU_MASK_RULE(0, 4u)};
    r[1].cap = nan;
    r[2].cap = inf;
    x.cpu_rules = r;
    x.cpu_rule_count = 4;
    plug::CpuRuleTable t{};
    check(plug::cpuRulesCopy(t, &x, true) == 2, "17: NaN and +inf CAP rules are dropped, the finite CAP and the MASK are kept");
    float cap = std::numeric_limits<float>::max();
    uint32_t mask = 0;
    check(!plug::cpuRulesFind(t, params, 3, "Res", &cap, &mask), "17: no rule left for Res: the host table answers");
    r[1].cap = -inf;
    check(plug::cpuRulesCopy(t, &x, true) == 2, "17: -inf is dropped too");
    // R2-28: two CAP rules on the two parameters named Res, either order: the smallest wins
    for (int order = 0; order < 2; order++)
    {
        plug_cpu_rule c[2] = {PLUG_CPU_CAP_RULE(1, order ? 7.0f : 3.0f), PLUG_CPU_CAP_RULE(2, order ? 3.0f : 7.0f)};
        x.cpu_rules = c;
        x.cpu_rule_count = 2;
        plug::cpuRulesCopy(t, &x, true);
        cap = std::numeric_limits<float>::max();
        mask = 0;
        const bool found = plug::cpuRulesFind(t, params, 3, "Res", &cap, &mask);
        check(found && cap == 3.0f, order ? "R2-28: caps 7 then 3 on params of one name: 3" : "R2-28: caps 3 then 7 on params of one name: 3 (the last one won)");
    }
    {   // a cap above what the caller passed in still applies: the first cap found replaces the caller's value
        plug_cpu_rule c[1] = {PLUG_CPU_CAP_RULE(0, 9.0f)};
        x.cpu_rules = c;
        x.cpu_rule_count = 1;
        plug::cpuRulesCopy(t, &x, true);
        cap = 2.0f;
        mask = 0;
        check(plug::cpuRulesFind(t, params, 3, "Cut", &cap, &mask) && cap == 9.0f, "R2-28: one cap rule sets the cap whatever the caller held");
    }
}

// ---- plug_bank.h
// ---- finding 24: plug::checkDesc of every loaded plugin (inserts, the MK66 synth bank)
void descChecks()
{
    // the image is the first 1,024 B of a 2,048 B buffer: a table or string that runs off the image still reads valid memory, so only
    // the end checks can refuse it
    alignas(16) static uint8_t mem[2048];
    uint8_t* const img = mem;
    const uintptr_t base = uintptr_t(img);
    const uint32_t size = 1024;
    const char* const mix = reinterpret_cast<const char*>(img + 0x40);
    auto reset = [&]() -> plug_desc* {
        memset(mem, 0, sizeof mem);
        plug_param* pp = reinterpret_cast<plug_param*>(img + 0x100);
        memcpy(img + 0x40, "Mix", 4);
        memcpy(img + 0x48, "%", 2);
        pp[0].name = mix;
        pp[0].unit = reinterpret_cast<const char*>(img + 0x48);
        pp[0].min = 0.0f, pp[0].max = 1.0f;
        plug_desc* d = reinterpret_cast<plug_desc*>(img + 0x200);
        d->struct_size = sizeof(plug_desc);
        d->kind = PLUG_KIND_MASTER_INSERT;
        d->init = reinterpret_cast<decltype(d->init)>(base + 0x11);
        d->process = reinterpret_cast<decltype(d->process)>(base + 0x21);
        d->params = pp;
        d->num_params = 1;
        return d;
    };
    plug_desc* d = reset();
    check(plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a good descriptor inside the image passes");
    check(!plug::descOk(d, base, 0, PLUG_KIND_MASTER_INSERT, 32), "24: an image range of size 0 is refused (it passed everything)");
    {   // the descriptor's struct_size runs past the image: its first byte is inside
        d = reset();
        plug_desc* tail = reinterpret_cast<plug_desc*>(img + size - offsetof(plug_desc, query));   // ABI 1.0 part inside
        *tail = *d;
        check(!plug::descOk(tail, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a descriptor whose struct_size runs past the image");
        tail = reinterpret_cast<plug_desc*>(img + size - sizeof(plug_desc));
        *tail = *d;
        check(plug::descOk(tail, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: the same descriptor ending on the image's last byte passes");
    }
    {   // a name whose first byte is the last byte of the image and whose NUL is past it
        d = reset();
        memcpy(img + size - 1, "XY", 3);
        plug_param* pp = const_cast<plug_param*>(d->params);
        pp[0].name = reinterpret_cast<const char*>(img + size - 1);
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a parameter name without its NUL inside the image");
        img[size - 1] = 0;
        check(plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: the same name with its NUL as the last byte passes");
    }
    {
        d = reset();
        memcpy(img + size - 2, "kg", 3);
        const_cast<plug_param*>(d->params)[0].unit = reinterpret_cast<const char*>(img + size - 2);
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a unit string running off the image");
    }
    {   // two parameters, the second one past the image end (its name is a good string inside)
        d = reset();
        plug_param* pp = reinterpret_cast<plug_param*>(img + size - sizeof(plug_param));
        pp[0] = d->params[0];
        pp[1] = d->params[0];
        d->params = pp;
        d->num_params = 1;
        check(plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a one entry table ending on the last byte passes");
        d->num_params = 2;
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a parameter table running off the image");
    }
    {   // an enum name array whose second pointer is past the image end (both point at a good string inside)
        d = reset();
        plug_param* pp = const_cast<plug_param*>(d->params);
        const char** names = reinterpret_cast<const char**>(img + size - sizeof(char*));
        names[0] = mix;
        names[1] = mix;
        pp[0].enum_names = names;
        pp[0].enum_count = 1;
        pp[0].max = 0.0f;
        check(plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: a one name enum array ending on the last byte passes");
        pp[0].enum_count = 2;
        pp[0].max = 1.0f;
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: an enum name array running off the image");
    }
    {
        d = reset();
        d->process = reinterpret_cast<decltype(d->process)>(base + size + 1);
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: process past the image (kept)");
        d = reset();
        d->num_params = 33;
        check(!plug::descOk(d, base, size, PLUG_KIND_MASTER_INSERT, 32), "24: 33 parameters (kept)");
    }
    {   // IMX synth descriptor: the whole struct_size in the slot text
        Image t;
        build(t);
        plug_desc* td = reinterpret_cast<plug_desc*>(t.bytes + 3072 - offsetof(plug_desc, query) - 8);   // query in, the rest out
        *td = *t.desc;
        td->struct_size = offsetof(plug_desc, query) + 16;   // a newer ABI's longer descriptor, 8 B past the text
        check(plug::checkSynthDesc(td, t.span) == plug::kSynthDesc, "24: IMX synth descriptor whose struct_size runs past the text");
        td->struct_size = offsetof(plug_desc, query) + 8;
        check(plug::checkSynthDesc(td, t.span) == plug::kSynthOk, "24: the same at a size that ends inside the text passes");
    }
}

void bank()
{
    plug::BankEntry e{};
    const char* full = "a_long_synth_plugin_name_0123456789.plg";   // 39 characters, the most the scan lists
    check(strlen(full) == 39 && plug::isPlugName(full), "R2-19: a 39 character name is a plugin name for the scan");
    snprintf(e.file, sizeof e.file, "%s", full);   // what the install keeps (plug_synth.cpp loadEngine)
    check(strcmp(plug::bankFile(e, full), full) == 0, "R2-19: the bank opens the library's full name, not its 23 character copy");
    check(strcmp(plug::bankFile(e, nullptr), e.file) == 0, "R2-19: no library entry: the bank's own name");
    uint32_t pad = 7;
    check(plug::bankPad(1024, 1000, pad) && pad == 24, "R2-27: 24 B of padding after a 1,000 B image in a 1,024 B entry");
    pad = 7;
    check(!plug::bankPad(1024, 1028, pad) && pad == 7, "R2-27: a header with more image than the entry: refused, no padding (the memset size wrapped)");
}
}   // namespace

int main()
{
    synthChecks();
    loadSpan();
    cpuRules();
    bank();
    descChecks();
    printf("%s  %d failed\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail ? 1 : 0;
}
