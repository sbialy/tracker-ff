// The slice a Slice step FX value picks (review 2.1 R2-32): the value modulo the instrument's slices, slice 0 for an instrument with none.
// The bare modulo divided by zero for an instrument with no slices: undefined behaviour (the M4 UDIV gives 0, so the slice was the raw FX
// value, which setForcedSlice then clamped to 0, an x86 host build traps). Pure integer code, it runs in the sequencer tick.
#pragma once

#include <stdint.h>

namespace seqslice
{

inline uint8_t ofFx(uint8_t fxVal, uint8_t sliceNumber)
{
    return sliceNumber ? uint8_t(fxVal % sliceNumber) : 0;
}

} // namespace seqslice
