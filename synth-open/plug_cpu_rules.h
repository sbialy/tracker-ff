// The cpu_rules of a plugin synth engine (ABI 1.5, plug_abi.h plug_ext_synth.cpu_rules), as the host keeps them: a copy of the
// entries that passed the checks, looked up by parameter name for the patch Vary (core/synth/SynthVaryRule.h g_moduleCpuRule).
// Header only and free of firmware types, so plug_synth.cpp and the host smoke test run the same lines.
#pragma once

#include "plug/plug_abi.h"

#include <stdint.h>
#include <string.h>

namespace plug
{
struct CpuRuleTable
{
    int16_t k;   // library entry the rules belong to, -1 free
    uint8_t n;
    plug_cpu_rule r[PLUG_CPU_RULES_MAX];
};

// Copy the rules of x into t. inText: the caller checked that the rule array lies inside the engine's text. Nothing is read unless
// struct_size covers cpu_rule_count (an engine of ABI 1.4 and older ends before it), a table of more than PLUG_CPU_RULES_MAX or
// outside the text is ignored whole, an entry whose param is not below param_count or whose kind is unknown is dropped, and so is a CAP
// rule whose cap is NaN or infinite (review 2.1 finding 17: Vary compares before > cap and takes std::min(v, cap), a NaN cap made the rule
// a no-op that still replaced the host table entry). A MASK covers enum values 0..31 only (SynthVaryRule.h heavyValue).
// Returns the number of rules kept
inline bool cpuCapFinite(float cap)
{
    uint32_t b;
    memcpy(&b, &cap, 4);
    return (b & 0x7F800000u) != 0x7F800000u;   // the bits, not isfinite: a -ffinite-math-only build may fold isfinite to true
}

inline uint8_t cpuRulesCopy(CpuRuleTable& t, const plug_ext_synth* x, bool inText)
{
    t.n = 0;
    if (!PLUG_HAS(x, plug_ext_synth, cpu_rule_count) || !x->cpu_rules || !x->cpu_rule_count || x->cpu_rule_count > PLUG_CPU_RULES_MAX || !inText)
        return 0;
    for (uint32_t i = 0; i < x->cpu_rule_count; i++)
    {
        const plug_cpu_rule& r = x->cpu_rules[i];
        if (r.param >= x->param_count || (r.kind != PLUG_CPU_CAP && r.kind != PLUG_CPU_MASK) || (r.kind == PLUG_CPU_CAP && !cpuCapFinite(r.cap)))
            continue;
        t.r[t.n++] = r;
    }
    return t.n;
}

// The rules of t for the parameter `name` of the engine whose parameters are params[0..count): a CAP rule sets *cap, a MASK rule
// *mask. Vary asks by name (the host table is keyed by it too) and 8-Type has three parameters called Sync, so every parameter of
// that name counts and their rules add up: the masks are or'ed, the smallest cap wins (review 2.1 R2-28, the last one used to). False = no rule
// for it (the host table answers)
inline bool cpuRulesFind(const CpuRuleTable& t, const plug_synth_param* params, int count, const char* name, float* cap, uint32_t* mask)
{
    bool found = false, capped = false;
    for (int p = 0; p < count; p++)
    {
        if (!params[p].name || strcmp(params[p].name, name) != 0) continue;
        for (uint8_t i = 0; i < t.n; i++)
        {
            if (t.r[i].param != p) continue;
            if (t.r[i].kind == PLUG_CPU_CAP)
            {
                *cap = capped && *cap < t.r[i].cap ? *cap : t.r[i].cap;
                capped = true;
            }
            else *mask |= t.r[i].mask;
            found = true;
        }
    }
    return found;
}
}   // namespace plug
