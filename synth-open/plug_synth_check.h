// The checks the IMX host (Tracker+ / Mini, core/synth/engines/PlugSynthVoice.cpp attach) runs on a synth plugin before any of its tables
// is read: the conditions of the MK66 host's checkDesc (plug_host.cpp) and checkSynth (plug_synth.cpp) against the slot the IMX loader
// placed the engine in (review 2.1 finding 12: the IMX attach bounded nothing, a null `sections` with a count faulted makeMetadata, a
// wild `cpu_rules` was read). checkSynth stays where it is on the MK66: synth-open/tools/validate_synth.py cuts it out of plug_synth.cpp
// by its text. Same conditions here, in the same order, plus the type of the manifest (R2-17) and the work memory cap (finding 5, R2-1).
// Header only and free of firmware types, so the host test (synth-open/tools/plug_loader_checks_test.cpp) runs the same lines.
#pragma once

#include "plug/plug_abi.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace plug
{
// Where an engine's bytes are: text = [text, text + textLen) (code, constants, the descriptor and its tables), rw = [rw, rw + rwLen)
// (initial data and bss). textLen 0: no bounds known (the harness's fake engines in host memory), then only null pointers and counts
// are checked, as the IMX loader did before.
struct Span
{
    uintptr_t text = 0;
    uint32_t textLen = 0;
    uintptr_t rw = 0;
    uint32_t rwLen = 0;
};

// The limits of the host that runs the engine
struct SynthLimits
{
    uint32_t layout;       // PLUG_SYNTH_LAYOUT of the host's own types
    uint32_t paramMax;     // parameters (ot::audio::kSynthParamMax)
    uint32_t sectionMax;   // 10 (plug_synth.cpp kSynthSectionMax)
    uint32_t workMax;      // work_bytes an engine may ask for
    uint32_t voiceMin;     // max_voices: the MK66 takes 1..4 (plug_abi.h), the IMX 0..8 (0 plays one voice, the IMX voice pool and pageVoiceCap stop at 8,
    uint32_t voiceMax;     // the stock engines as plugins, build_ours.py, declare their stock count)
    uint32_t fmtCount;     // plug_synth_param.fmt below this: PLUG_FMT_COUNT on the MK66, 256 on the IMX (its formatValue prints any other
                           // value as a number: the built-in PERC as a plugin uses the shim's formats past PLUG_FMT_UNIT)
};

// Work memory one engine may ask for on the IMX: the MK66 arena (plug_synth.cpp kWorkBytes), so an engine that runs on the original fits.
// PLK 8,772 B is the largest shipped. Above it the attach refuses before any allocation: the IMX malloc traps on a null (review 2.1 R2-1)
constexpr uint32_t kSynthWorkMax = 20480;

enum SynthCheck : int
{
    kSynthOk = 0,
    kSynthDesc = -3,     // no descriptor, not a synth, no query, or outside the text
    kSynthExt = -4,      // the extension or one of its tables
    kSynthLayout = -5,   // another layout of the host's types
    kSynthWork = -7,     // work_bytes over the cap
    kSynthType = -8,     // the file's type_id is not the one its manifest listed
};

inline bool spanIn(const Span& s, const void* p)
{
    return s.textLen ? uintptr_t(p) - s.text < s.textLen : p != nullptr;
}

inline bool spanInAny(const Span& s, const void* p)
{
    return s.textLen ? uintptr_t(p) - s.text < s.textLen || (s.rwLen && uintptr_t(p) - s.rw < s.rwLen) : p != nullptr;
}

// A function: Thumb and in the text (only when the bounds are known), else null when it is optional
inline bool spanFn(const Span& s, const void* f, bool need)
{
    if (!f) return !need;
    return s.textLen ? (uintptr_t(f) & 1u) && uintptr_t(f) - 1u - s.text < s.textLen : true;
}

inline SynthCheck checkSynthDesc(const plug_desc* d, const Span& s)
{
    if (!d || !spanIn(s, d) || d->kind != PLUG_KIND_SYNTH || d->struct_size < offsetof(plug_desc, query)) return kSynthDesc;
    if (s.textLen && d->struct_size > s.textLen - (uintptr_t(d) - s.text)) return kSynthDesc;   // the whole descriptor (finding 24)
    if (!spanFn(s, reinterpret_cast<const void*>(d->query), true) || !spanFn(s, reinterpret_cast<const void*>(d->init), false)) return kSynthDesc;
    return kSynthOk;
}

// checkSynth of plug_synth.cpp with the IMX limits, then the manifest's type (wantType < 0: any) and the work cap
inline SynthCheck checkSynthExt(const plug_ext_synth* x, const Span& s, const SynthLimits& lim, int32_t wantType)
{
    constexpr uint32_t kExt11 = offsetof(plug_ext_synth, service);
    if (!x || !spanInAny(s, x) || x->struct_size < kExt11) return kSynthExt;
    if (x->layout != lim.layout) return kSynthLayout;
    const uint32_t np = x->param_count;
    if (!spanIn(s, x->name) || !x->name[0] || strnlen(x->name, 9) > 8 || strchr(x->name, '/') || np > lim.paramMax ||
        x->section_count > lim.sectionMax || x->macro_count > 6 || x->max_voices < lim.voiceMin || x->max_voices > lim.voiceMax || x->volume_param >= int32_t(np) ||
        x->volume_param < -1 || !spanFn(s, reinterpret_cast<const void*>(x->note_on), true) ||
        !spanFn(s, reinterpret_cast<const void*>(x->note_off), true) || !spanFn(s, reinterpret_cast<const void*>(x->render), true))
        return kSynthExt;
    const void* const opt[] = {reinterpret_cast<const void*>(x->prepare), reinterpret_cast<const void*>(x->slot_reset),
                               reinterpret_cast<const void*>(x->set_tempo), reinterpret_cast<const void*>(x->slot_post),
                               reinterpret_cast<const void*>(x->set_send_tap), reinterpret_cast<const void*>(x->set_work)};
    for (const void* f : opt)
        if (!spanFn(s, f, false)) return kSynthExt;
    if ((PLUG_HAS(x, plug_ext_synth, service) && !spanFn(s, reinterpret_cast<const void*>(x->service), false)) ||
        (PLUG_HAS(x, plug_ext_synth, view) && !spanFn(s, reinterpret_cast<const void*>(x->view), false)))
        return kSynthExt;
    if (np && (!spanIn(s, x->params) || !spanIn(s, x->params + np - 1))) return kSynthExt;
    for (uint32_t i = 0; i < np; i++)
    {
        const plug_synth_param& p = x->params[i];
        if (!spanIn(s, p.name) || p.fmt >= lim.fmtCount || p.curve >= PLUG_CURVE_COUNT || !(p.max >= p.min)) return kSynthExt;
        if (p.fmt == PLUG_FMT_ENUM)
        {
            const uint32_t ne = uint32_t(p.max) + 1u;
            if (p.min != 0.0f || p.max > 127.0f || !spanIn(s, p.enum_names) || !spanIn(s, p.enum_names + ne - 1)) return kSynthExt;
            for (uint32_t k = 0; k < ne; k++)
                if (!spanIn(s, p.enum_names[k])) return kSynthExt;
        }
        else if (p.enum_names && (!spanIn(s, p.enum_names) || !spanIn(s, p.enum_names[0])))
            return kSynthExt;
    }
    if (x->section_count && (!spanIn(s, x->sections) || !spanIn(s, x->sections + x->section_count - 1))) return kSynthExt;
    for (uint32_t i = 0; i < x->section_count; i++)
    {
        const plug_synth_section& c = x->sections[i];
        if (!spanIn(s, c.name) || !spanIn(s, c.short_name) || (c.count && (!spanIn(s, c.ids) || !spanIn(s, c.ids + c.count - 1))))
            return kSynthExt;
        for (uint32_t k = 0; k < c.count; k++)
            if (c.ids[k] >= np) return kSynthExt;
    }
    if (x->macro_count && (!spanIn(s, x->macros) || !spanIn(s, x->macros + x->macro_count - 1))) return kSynthExt;
    for (uint32_t m = 0; m < x->macro_count; m++)
    {
        const plug_synth_macro& c = x->macros[m];
        if (!spanIn(s, c.name) || c.count > 2 || (c.count && c.targets[0].param >= np) || (c.count > 1 && c.targets[1].param >= np))
            return kSynthExt;
    }
    if (wantType >= 0 && x->type_id != wantType) return kSynthType;
    if (x->work_bytes > lim.workMax) return kSynthWork;
    return kSynthOk;
}

// The ABI 1.5 rule table inside the text (cpuRulesCopy's inText), as plug_synth.cpp cpuStore asks it
inline bool cpuRulesInSpan(const plug_ext_synth* x, const Span& s)
{
    return PLUG_HAS(x, plug_ext_synth, cpu_rule_count) && x->cpu_rules && x->cpu_rule_count && x->cpu_rule_count <= PLUG_CPU_RULES_MAX &&
           spanIn(s, x->cpu_rules) && spanIn(s, x->cpu_rules + x->cpu_rule_count - 1);
}
}   // namespace plug
