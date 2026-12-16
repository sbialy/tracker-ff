// Host test of the drive state key of the Synth Automation (core/synth/autoDriveKey.h, review finding 26): the state belongs to a patch pointer AND
// the setPatch generation, so a patch load that keeps the pointer (Synth::loadPatch fills the part's patch in place) or a freed patch that comes
// back at its address starts the state over. NOT firmware.
//
//   c++ -std=c++20 -O1 -Wall -Wextra -I core/synth synth-open/tools/auto_drive_key_test.cpp -o /tmp/auto_drive_key_test
#include "autoDriveKey.h"

#include <cstdio>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail++;
}
} // namespace

int main()
{
    int a = 0, b = 0;
    uint32_t gen[2] = {};
    AutoDriveKey k{};
    check(!k.owns(&a, gen[0]), "a zeroed key owns no patch");
    k.take(&a, gen[0]);
    check(k.owns(&a, gen[0]), "after take it owns the patch and generation");
    check(!k.owns(&b, gen[0]), "another patch is not owned");
    gen[0]++; // setPatch: a load keeps the pointer, a freed patch can return at its address
    check(!k.owns(&a, gen[0]), "the same pointer after a setPatch is not owned (ABA)");
    k.take(&a, gen[0]);
    check(k.owns(&a, gen[0]), "taken again for the new generation");
    check(!k.owns(&a, gen[1]), "the generation of another part is another key");
    printf(g_fail ? "FAILED %d\n" : "ALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
