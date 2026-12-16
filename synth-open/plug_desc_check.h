// The descriptor check of every loaded plugin (plug::checkDesc in plug_host.cpp, MK66 and IMX inserts, the MK66 synth bank) as a header,
// so the host test (synth-open/tools/plug_loader_checks_test.cpp) runs the same lines. Review 2.1 finding 24: the check bounded only the
// first byte of plug_desc and of every name string, a descriptor whose struct_size ran past the image or a name without its NUL inside
// the image passed, and an image range of size 0 passed everything. Now the whole struct_size, the whole parameter and name arrays and
// every string up to its NUL must lie inside [base, base + size), size 0 is refused.
#pragma once

#include "plug/plug_abi.h"

#include <stddef.h>
#include <stdint.h>

namespace plug
{
// n bytes from p inside [base, base + size)
inline bool descBlockIn(uintptr_t p, uintptr_t n, uintptr_t base, uint32_t size)
{
    return p >= base && p - base <= size && n <= size - (p - base);
}

inline bool descFnIn(uintptr_t f, uintptr_t base, uint32_t size)
{
    return (f & 1u) && descBlockIn(f & ~uintptr_t(1), 2, base, size);
}

// A string and its NUL inside the image
inline bool descStrIn(const char* s, uintptr_t base, uint32_t size)
{
    const uintptr_t p = uintptr_t(s);
    if (!descBlockIn(p, 1, base, size)) return false;
    for (const char* e = s; uintptr_t(e) - base < size; e++)
        if (!*e) return true;
    return false;
}

// count pointers to strings, the array and each string inside the image
inline bool descNamesIn(const char* const* a, uint32_t count, uintptr_t base, uint32_t size)
{
    if (!count) return true;
    if (!a || count > size / sizeof(*a) || !descBlockIn(uintptr_t(a), uintptr_t(count) * sizeof(*a), base, size)) return false;
    for (uint32_t e = 0; e < count; e++)
        if (!descStrIn(a[e], base, size)) return false;
    return true;
}

// The conditions plug::checkDesc returns kOk for: d and its struct_size bytes, init and process (Thumb), set_param, the parameter table,
// every name, unit and enum or end name in the image, num_params <= maxParams, instance_size <= 16 KB
inline bool descOk(const plug_desc* d, uintptr_t base, uint32_t size, uint32_t wantKind, uint32_t maxParams)
{
    if (!size || !d || !descBlockIn(uintptr_t(d), offsetof(plug_desc, query), base, size)) return false;
    if (d->struct_size < offsetof(plug_desc, query) || !descBlockIn(uintptr_t(d), d->struct_size, base, size) || d->kind != wantKind)
        return false;
    if (!descFnIn(uintptr_t(d->init), base, size) || !descFnIn(uintptr_t(d->process), base, size)) return false;
    if (d->set_param && !descBlockIn(uintptr_t(d->set_param) & ~uintptr_t(1), 2, base, size)) return false;
    if (d->num_params > maxParams ||
        (d->num_params && !descBlockIn(uintptr_t(d->params), uintptr_t(d->num_params) * sizeof(plug_param), base, size)))
        return false;
    for (uint32_t i = 0; i < d->num_params; i++)
    {
        const plug_param& pp = d->params[i];
        if (!descStrIn(pp.name, base, size) || pp.max < pp.min) return false;
        if (pp.unit && !descStrIn(pp.unit, base, size)) return false;
        if (pp.enum_count && !descNamesIn(pp.enum_names, pp.enum_count, base, size)) return false;
        // a numeric parameter that names its ends (PLUG_PARAM_NAME_*): the names must be in the image like an enum's
        if (!descNamesIn(pp.enum_names, plug_param_name_count(&pp), base, size)) return false;
    }
    return d->instance_size <= 16384;
}
}   // namespace plug
