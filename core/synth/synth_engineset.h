#pragma once
// Engine switch (Tracker+ and Mini): the open ACD FAT VAP WTFM PERC of tracker-ff as plugin engines under their own numbers, picked per
// part next to the closed library's engines of the same names (engines/engines.json, group "ours"). A part that plays one of ours stores
// stored 30..34 in memory. Every file a project is written to (project.mt, the part patch files) carries the STOCK numbers instead, so
// the original Tracker and every older tracker-ff firmware, which have these five open engines built in under 0..4 and the patch ids
// 1 2 4 5 6, open the project and play the same engines. Which parts are "ours" is the key eng.ours of project.mtff (a bit per part).
//   stored   stock 0 ACD  1 FAT  2 VAP  3 WTFM  4 PERC   ->  ours 30 31 32 33 34
//   .patch   field 1 (engine) stock 1 2 4 5 6          ->  ours 0x20 .. 0x24 (also the plugin type id)
// Header only and free of polysynth types, so the host test (synth-open/tools/engineset_test.cpp) builds it as the image does.
#include <cstdint>
#include <cstring>

namespace engineset
{
constexpr int kStoredOurs = 30;    // ours: stored 30 + stock number
constexpr int kCount = 5;
constexpr int kPatchOurs = 0x20;   // ours: .patch engine and type id 0x20 + stock number (below 128: one varint byte)
constexpr uint8_t kPatchStock[kCount] = { 1, 2, 4, 5, 6 };   // stock number -> the .patch engine id (PERC is 6, WTFM 5, VAP 4)

constexpr bool isOurs(int stored) { return stored >= kStoredOurs && stored < kStoredOurs + kCount; }
constexpr bool isStock(int stored) { return stored >= 0 && stored < kCount; }   // ACD FAT VAP WTFM PERC (DIRT 5 has no open engine)
constexpr int toStock(int stored) { return isOurs(stored) ? stored - kStoredOurs : stored; }
constexpr int toOurs(int stored) { return isStock(stored) ? stored + kStoredOurs : stored; }

// The .patch engine id of the other side. -1: not an id of that side
constexpr int patchToStock(int id) { return id >= kPatchOurs && id < kPatchOurs + kCount ? kPatchStock[id - kPatchOurs] : -1; }
constexpr int patchToOurs(int id)
{
    for (int i = 0; i < kCount; i++)
    {
        if (kPatchStock[i] == id) return kPatchOurs + i;
    }
    return -1;
}

// A .patch file starts with field 1 (engine) as a one byte varint: 08 <id>. The file bytes with the id changed, false when the file is
// not that shape or holds another id. toStock: ours -> stock, else stock -> ours. Nothing else in the file changes (no CRC in the format).
inline bool patchRewrite(uint8_t* data, uint32_t size, bool toStockIds)
{
    if (size < 2 || data[0] != 0x08)
    {
        return false;
    }
    const int to = toStockIds ? patchToStock(data[1]) : patchToOurs(data[1]);
    if (to < 0)
    {
        return false;
    }
    data[1] = uint8_t(to);
    return true;
}

// A part the project really uses: not a fresh default part. The engine of a new project is WTFM ACD VAP with the patch "Init" and project.mt has no
// "used" mark, so a part with another engine or another patch name counts and a default part that was only edited does not. The question of the
// original and the "use ours" action of Tracker+ and Mini share this test (USER DECISION 2026-12-01: it stays as it is, not stricter)
constexpr int kFreshEngine[3] = { 3, 0, 2 };   // part 0 WTFM, part 1 ACD, part 2 VAP (stored numbers)
inline bool partUsed(int part, int stored, const char* patchName)
{
    return stored != kFreshEngine[part] || strcmp(patchName, "Init") != 0;
}

// project.mtff key eng.ours: bit p = part p plays one of ours
constexpr uint8_t kMaskAll = 0x07;   // kSynthParts = 3
// Use our synths (Synth::useOurEngines), one part. The part's Workspace files get the ids of ours only once its engine attached, so a part that
// fails keeps its stock engine and its files as they were (review 2.1 R2-18: the files were rewritten first and a part whose engine then failed
// to attach kept the rewritten patch and showed Missing. Review 2.1 r1: a slot file the card failed to rewrite did not stop the switch, the
// part played ours with a slot file of the stock id). Ops:
//   stage(p)    every slot file of the part with the ids of ours beside it (<f>.new). False: the card failed, nothing of the part changed
//   unstage(p)  removes what stage wrote
//   attach(p)   the part to the engine of ours. False: it did not attach (Missing)
//   revert(p)   the part back to its stock engine and the patch of its files as they are
//   commit(p)   the staged files take the place of the slot files. False: one failed (the committed ones hold the ids of ours)
//   rollback(p) the committed slot files get the stock ids again
enum class PartSwitch : uint8_t { kSwitched, kCopyFailed, kAttachFailed, kCommitFailed };
template <class Ops> PartSwitch switchPart(Ops& ops, int p)
{
    if (!ops.stage(p))
    {
        ops.unstage(p);
        return PartSwitch::kCopyFailed;
    }
    if (!ops.attach(p))
    {
        ops.unstage(p);
        ops.revert(p);
        return PartSwitch::kAttachFailed;
    }
    if (!ops.commit(p))
    {
        ops.rollback(p);
        ops.unstage(p);
        ops.revert(p);
        return PartSwitch::kCommitFailed;
    }
    return PartSwitch::kSwitched;
}
}   // namespace engineset
