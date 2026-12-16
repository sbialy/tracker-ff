// Which patch the drive state of a part (Synth_auto_imx.inc) belongs to (review finding 26). The pointer alone is not an identity: a patch
// load (Synth::loadPatch) fills the part's patch object in place and hands the same pointer to setPatch, and a freed patch can come back at
// its address. Every setPatch counts a generation, so the state starts over for the same pointer too.
#pragma once
#include <cstdint>

struct AutoDriveKey
{
    const void* patch; // no initialisers: the state lives in SDRAM noinit and a constructor must not write it at boot (sdram-static-init)
    uint32_t gen;
    bool owns(const void* p, uint32_t g) const { return patch == p && gen == g; }
    void take(const void* p, uint32_t g)
    {
        patch = p;
        gen = g;
    }
};
