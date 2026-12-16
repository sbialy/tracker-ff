// Host test of the engine switch maps (core/synth/synth_engineset.h): stored numbers, .patch ids and the one byte rewrite of a .patch file.
// NOT firmware.
//   c++ -std=c++20 -O1 -Wall -Wextra -I core/synth synth-open/tools/engineset_test.cpp -o /tmp/engineset_test && /tmp/engineset_test
#include "synth_engineset.h"

#include <cstdio>
#include <cstring>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}
}   // namespace

// Use our synths, one part (engineset::switchPart): a model card of 4 slot files (0 absent at slot 3), a part that fails at any step keeps its
// stock engine and every file with the stock id, nothing staged is left (review 2.1 R2-18 remainder and the partial copy of review 2.1 r1)
struct Card
{
    int file[4] = { 1, 1, 1, 0 };     // the id each slot file holds: 1 stock, 2 ours, 0 no file
    int staged[4] = { 0, 0, 0, 0 };   // <f>.new with that id
    int engine = 1;                   // 1 stock, 2 ours
    int failStage = -1, failCommit = -1;
    bool attachOk = true;
    int committed = 0;
    bool stage(int)
    {
        for (int k = 0; k < 4; k++)
        {
            if (!file[k]) continue;
            if (k == failStage) return false;
            staged[k] = 2;
        }
        return true;
    }
    void unstage(int) { for (int& v : staged) v = 0; }
    bool attach(int) { engine = 2; return attachOk; }
    void revert(int) { engine = 1; }
    bool commit(int)
    {
        committed = 0;
        for (int k = 0; k < 4; k++)
        {
            if (!staged[k]) continue;
            if (k == failCommit) return false;
            file[k] = staged[k];
            staged[k] = 0;
            committed |= 1 << k;
        }
        return true;
    }
    void rollback(int) { for (int k = 0; k < 4; k++) if ((committed >> k) & 1) file[k] = 1; }
    bool allIds(int id) const { return file[0] == id && file[1] == id && file[2] == id && file[3] == 0; }
    bool clean() const { return !staged[0] && !staged[1] && !staged[2] && !staged[3]; }
};

void switchOne()
{
    using engineset::PartSwitch;
    {
        Card c;
        check(engineset::switchPart(c, 0) == PartSwitch::kSwitched && c.engine == 2 && c.allIds(2) && c.clean(), "switch: the part plays ours, every slot file holds the ids of ours");
    }
    {
        Card c;
        c.failStage = 1;
        check(engineset::switchPart(c, 0) == PartSwitch::kCopyFailed && c.engine == 1 && c.allIds(1) && c.clean(),
              "partial copy (slot 1 refused): the part keeps its stock engine and every file, no .new left");
    }
    {
        Card c;
        c.attachOk = false;
        check(engineset::switchPart(c, 0) == PartSwitch::kAttachFailed && c.engine == 1 && c.allIds(1) && c.clean(),
              "R2-18: the engine does not attach: the part keeps its stock engine and its patch files are not rewritten");
    }
    {
        Card c;
        c.failCommit = 2;
        check(engineset::switchPart(c, 0) == PartSwitch::kCommitFailed && c.engine == 1 && c.allIds(1) && c.clean(),
              "slot 2 not put in place: slots 0 and 1 get the stock ids back, the part keeps its stock engine");
    }
}

int main()
{
    switchOne();
    using namespace engineset;
    bool maps = true;
    for (int s = 0; s < kCount; s++)
    {
        maps = maps && isStock(s) && !isOurs(s) && toOurs(s) == kStoredOurs + s && isOurs(toOurs(s)) && toStock(toOurs(s)) == s;
        maps = maps && patchToOurs(kPatchStock[s]) == kPatchOurs + s && patchToStock(kPatchOurs + s) == kPatchStock[s];
    }
    check(maps, "the five engines map stored and patch ids both ways");
    check(!isStock(5) && !isOurs(5) && toStock(5) == 5 && toOurs(5) == 5, "DIRT (5) has no open engine and never maps");
    check(!isOurs(29) && !isOurs(35) && toStock(29) == 29 && toStock(35) == 35 && toStock(7) == 7 && toOurs(7) == 7, "other engines (plugins, CHIP 6) are left alone");
    check(!isStock(-1) && toOurs(-1) == -1, "a missing engine (-1) is left alone");
    check(patchToStock(1) == -1 && patchToOurs(3) == -1 && patchToOurs(0x20) == -1, "an id of the other side is refused");
    // the patch file: 08 <id> then a protobuf body that must not change
    uint8_t f[8] = { 0x08, 0x21, 0x32, 0x05, 1, 2, 3, 4 };
    const uint8_t keep[8] = { 0x08, 0x02, 0x32, 0x05, 1, 2, 3, 4 };
    check(patchRewrite(f, sizeof f, true) && !memcmp(f, keep, sizeof f), "FAT-FF patch (0x21) -> stock FAT (2), the other bytes are untouched");
    check(patchRewrite(f, sizeof f, false) && f[1] == 0x21 && f[0] == 0x08 && f[2] == 0x32, "and back to 0x21");
    uint8_t g[2] = { 0x08, 0x81 };
    check(!patchRewrite(g, 2, true) && g[1] == 0x81, "a plugin patch (0x81) is not touched");
    uint8_t h[2] = { 0x0A, 0x21 };
    check(!patchRewrite(h, 2, true) && h[1] == 0x21, "a file that does not start with field 1 is not touched");
    check(!patchRewrite(h, 1, true), "a file of one byte is refused");
    // the used-part test (shared by the original's question and the Tracker+/Mini "use ours" action): fresh default = WTFM ACD VAP with patch Init
    check(!partUsed(0, 3, "Init") && !partUsed(1, 0, "Init") && !partUsed(2, 2, "Init"), "the three default parts (WTFM ACD VAP, Init) are not used");
    check(partUsed(0, 1, "Init") && partUsed(1, 3, "Init") && partUsed(2, 0, "Init"), "another engine on a default part counts as used");
    check(partUsed(0, 3, "Lead") && partUsed(1, 0, "init") && partUsed(2, 2, ""), "another patch name (also init in lower case, or empty) counts as used");
    printf(g_fail ? "RESULT: RED (%d failing)\n" : "RESULT: GREEN\n", g_fail);
    return g_fail ? 1 : 0;
}
