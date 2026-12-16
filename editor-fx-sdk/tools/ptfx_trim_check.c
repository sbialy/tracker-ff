// Host check of an effect that shortens the selection by returning fewer samples than it was given (Delete, editor-fx-sdk/effects/delete_selection.c).
// The firmware loop (core/effector/mtEffectModular.cpp updateProcessing) adds the returned count to the processed samples, ends the run on a count of 0
// and then cuts the selection to the processed samples, so the contract is: the first block returns exactly 1 and writes the first input frame of every
// channel, the next returns 0. Built with the effect's C source: clang ... ptfx_trim_check.c delete_selection.c
#include <stdint.h>
#include <stdio.h>
#include "tracker_plugin.h"

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host);
int32_t plugin_process_block(const int16_t** in, int16_t** out, uint32_t samples, uint8_t channels);

int main(void)
{
    static int16_t inL[8192], inR[8192], outL[8192], outR[8192];
    for (int i = 0; i < 8192; i++) { inL[i] = (int16_t)(1000 + i); inR[i] = (int16_t)(-2000 - i); }
    const int16_t* in[2] = {inL, inR};
    int16_t* out[2] = {outL, outR};
    int bad = 0;
    for (int run = 0; run < 2; run++)   // a second run after a new init (the host calls plugin_init at every Apply)
    {
        plugin_init(0, 0, 0);
        const int32_t a = plugin_process_block(in, out, 8192, 2);
        const int32_t b = plugin_process_block(in, out, 8192, 2);
        const int32_t c = plugin_process_block(in, out, 8192, 2);
        if (a != 1 || b != 0 || c != 0) { printf("FAIL run %d: counts %d %d %d, want 1 0 0\n", run, (int)a, (int)b, (int)c); bad++; }
        if (outL[0] != 1000 || outR[0] != -2000) { printf("FAIL run %d: first frame %d %d, want 1000 -2000\n", run, outL[0], outR[0]); bad++; }
        outL[0] = outR[0] = 0;
    }
    printf("trim contract: %s\n", bad ? "FAIL" : "PASS (1 sample kept, then 0)");
    return bad ? 1 : 0;
}
