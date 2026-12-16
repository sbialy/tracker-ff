// Host test of the engine id alias resolver (synth-open/engine_alias.h): the table, the resolve order, the varint head rewrite (1 -> 2 and 2 -> 1 bytes),
// the parameter walker and the rewritten stream. NOT firmware. Patches are SYNTHETIC bytes built here (08 <id> + N field 6 entries + a name): no upstream
// preset or wav is in any test, fixture or doc (DO NOT SHIP).
//   c++ -std=c++20 -O1 -Wall -Wextra -I synth-open synth-open/tools/engine_alias_test.cpp -o /tmp/engine_alias_test && /tmp/engine_alias_test
#include "engine_alias.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

// The engine list of a Plus unit as engines/engines.json of 2.1.0 has it (patch ids) with the stock six. Parameter counts are fixtures: OXIDE 29 (our
// oxide.plg), D-Type 41, PHZ 33, the rest 20 or unknown (-1, the closed library built-ins have no count on Plus/Mini)
const enginealias::Engine kEngines[] = {
    { "ACD", 1, -1, 0 },      { "FAT", 2, -1, 0 },       { "VAP", 4, -1, 0 },      { "WTFM", 5, -1, 0 },    { "PERC", 6, -1, 0 },
    { "DIRT", 7, -1, 0 },     { "CHIP", 8, 20, 0 },      { "JU6", 129, 20, 0 },    { "FM4", 128, 20, 0 },   { "B-TYPE", 136, 20, 0 },
    { "PHZ", 130, 33, 0 },    { "D-TYPE", 162, 41, 0 },  { "CS-TYPE", 131, 20, 0 }, { "A-TYPE", 132, 20, 0 }, { "T-TYPE", 133, 20, 0 },
    { "8-TYPE", 134, 20, 0 }, { "HAND-TYPE", 135, 20, 0 }, { "ARC-TYPE", 137, 20, 0 }, { "PLK", 138, 20, 0 }, { "ALCO", 142, 20, 0 },
    { "OXIDE", 145, 29, 0 },  { "ACD-FF", 32, 20, 0 },   { "FAT-FF", 33, 20, 0 }, { "VAP-FF", 34, 20, 0 }, { "WTFM-FF", 35, 20, 0 },
    { "PERC-FF", 36, 20, 0 }, { "XENO", 480, 12, 0 },    { "ASKS", 481, -1, 0x1234 },
};
bool atEngine(int i, void*, enginealias::Engine& out) { out = kEngines[i]; return true; }
const enginealias::Catalog kCat = { int(sizeof kEngines / sizeof kEngines[0]), atEngine, nullptr };

// a synthetic patch: 08 <id varint>, n field 6 entries of one float each, a name field (3)
std::vector<uint8_t> makePatch(int id, int n)
{
    std::vector<uint8_t> v;
    uint8_t h[enginealias::kHeadMax];
    const int hl = enginealias::makeHead(id, h);
    v.insert(v.end(), h, h + hl);
    for (int i = 0; i < n; i++)
    {
        const uint8_t e[7] = { 0x32, 0x05, 0x0d, uint8_t(i), 0, 0x80, 0x3f };
        v.insert(v.end(), e, e + 7);
    }
    const char* name = "Synthetic";
    v.push_back(0x1a);
    v.push_back(uint8_t(strlen(name)));
    v.insert(v.end(), name, name + strlen(name));
    return v;
}

struct MemReader
{
    const std::vector<uint8_t>* d;
    size_t pos = 0;
    int read(uint8_t* p, int n)
    {
        const size_t k = n < int(d->size() - pos) ? size_t(n) : d->size() - pos;
        memcpy(p, d->data() + pos, k);
        pos += k;
        return int(k);
    }
    bool seekCur(int off)
    {
        const long t = long(pos) + off;
        if (t < 0 || size_t(t) > d->size()) return false;
        pos = size_t(t);
        return true;
    }
};

int patchIdOf(const char* name)
{
    for (const auto& e : kEngines)
        if (enginealias::sameName(e.name, name)) return e.patchId;
    return -99;
}
}   // namespace

int main()
{
    using namespace enginealias;

    // T-H1: every id of ours in its own folder or with no hint stays, counted or not
    {
        bool ok = true;
        for (const auto& e : kEngines)
        {
            const int nohint = resolve(e.patchId, nullptr, -1, kCat);   // 0x82 (PHZ) is the one id a row moves: it needs the count
            if (nohint != (e.patchId == 0x82 ? kNeedCount : kKeep)) ok = false;
            if (resolve(e.patchId, e.name, e.paramCount, kCat) != kKeep) ok = false;
            if (resolve(e.patchId, nullptr, e.paramCount, kCat) != kKeep) ok = false;
        }
        check(ok, "T-H1 every engine of the list: its own id in its own folder or without a hint is kept");
    }

    // T-H2: 0x64 with 29 and 30 parameters and no hint is OXIDE, 0x91
    {
        check(resolve(0x64, nullptr, -1, kCat) == kNeedCount, "T-H2 0x64 without a count asks for the count");
        check(resolve(0x64, nullptr, 29, kCat) == 0x91, "T-H2 0x64 + 29 parameters, no hint: OXIDE 0x91");
        check(resolve(0x64, nullptr, 30, kCat) == 0x91, "T-H2 0x64 + 30 parameters, no hint: OXIDE 0x91");
        check(resolve(0x64, "OXIDE", -1, kCat) == 0x91, "T-H2 0x64 in Patches/OXIDE/: OXIDE with no count needed");
        auto p = makePatch(0x64, 30);
        int hl = 0;
        check(parseHead(p.data(), 4, hl) == 0x64 && hl == 2, "T-H2 the head of 08 64 parses");
        uint8_t nh[kHeadMax];
        const int nl = makeHead(0x91, nh);
        check(nl == 3 && nh[0] == 0x08 && nh[1] == 0x91 && nh[2] == 0x01, "T-H2 the new head is 08 91 01");
        MemReader r{ &p };
        check(countParams(r) == 30, "T-H2 the walker counts 30 field 6 entries");
    }

    // T-H3: 0x64 with 12 parameters and no hint: no change
    check(resolve(0x64, nullptr, 12, kCat) == kKeep, "T-H3 0x64 + 12 parameters, no hint: kept");
    check(resolve(0x64, "FAT", -1, kCat) == kKeep, "T-H3 0x64 in Patches/FAT/ (a row names it, another engine): kept");

    // T-H4: 0x82 with D-Type's count, PHZ's count, both equal
    {
        check(resolve(0x82, nullptr, 41, kCat) == 0xA2, "T-H4 0x82 + D-Type's 41 parameters: D-Type 0xA2");
        check(resolve(0x82, nullptr, 33, kCat) == kKeep, "T-H4 0x82 + PHZ's 33 parameters: kept (PHZ)");
        check(resolve(0x82, nullptr, 7, kCat) == kKeep, "T-H4 0x82 + 7 parameters: kept");
        check(resolve(0x82, nullptr, -1, kCat) == kNeedCount, "T-H4 0x82 without a count asks for it");
        check(resolve(0x82, "D-Type", -1, kCat) == 0xA2, "T-H4 0x82 in Patches/D-Type/: D-Type, no count needed");
        check(resolve(0x82, "PHZ", -1, kCat) == kKeep, "T-H4 0x82 in Patches/PHZ/: PHZ");
        // both equal: PHZ has the same count as D-Type, the owner wins
        static const Engine same[] = { { "PHZ", 130, 41, 0 }, { "D-TYPE", 162, 41, 0 } };
        const Catalog c2 = { 2, [](int i, void*, Engine& out) { out = same[i]; return true; }, nullptr };
        check(resolve(0x82, nullptr, 41, c2) == kKeep, "T-H4 0x82 with PHZ and D-Type of one count and no hint: PHZ keeps it");
        check(resolve(0x82, "D-Type", 41, c2) == 162, "T-H4 ... and the D-Type folder still wins");
    }

    // T-H5: a foreign id in the folder of engine X is X when X's count agrees
    {
        check(resolve(123, "XENO", -1, kCat) == kNeedCount, "T-H5 foreign 123 in Patches/XENO/ asks for the count");
        check(resolve(123, "XENO", 12, kCat) == 480, "T-H5 foreign 123 + XENO's 12 parameters: XENO");
        check(resolve(123, "XENO", 13, kCat) == kKeep, "T-H5 foreign 123 + another count: kept");
        check(resolve(123, nullptr, 12, kCat) == kKeep, "T-H5 foreign 123 without a folder is never taken by count alone");
        // an engine of unknown count: the dynamic range of upstream decides
        check(resolve(123, "ASKS", -1, kCat) == 481, "T-H5 foreign 123 in the folder of an engine with no count: its engine (upstream range)");
        check(resolve(1500, "ASKS", -1, kCat) == kKeep, "T-H5 foreign 1500 (outside 100..998) in that folder: kept");
        check(resolve(0x1234, nullptr, -1, kCat) == 481, "T-H5 a .psyn's requested id 0x1234 is a read alias");
    }

    // T-H6: ids of ours never move
    check(resolve(0x80, "OXIDE", 29, kCat) == kKeep, "T-H6 FM4 0x80 in Patches/OXIDE/: kept");
    check(resolve(0x91, "FM4", 20, kCat) == kKeep, "T-H6 OXIDE 0x91 in Patches/FM4/: kept");
    check(resolve(0x82, "FM4", 41, kCat) == kKeep, "T-H6 0x82 in Patches/FM4/ (not the D-Type folder): kept");

    // older poly-editor CHIP builds
    check(resolve(0x10, nullptr, -1, kCat) == 8, "0x10 without a hint: CHIP 8 (older poly-editor builds)");

    // T-H7: head rewrite 1 -> 2 bytes and 2 -> 1, reads across the splice, seek to 0 and mid-file
    {
        struct Case { int from, to; };
        const Case cases[] = { { 0x64, 0x91 }, { 0x91, 0x64 }, { 0x05, 0x91 }, { 0x91, 0x05 }, { 0x82, 0xA2 }, { 0x64, 0x7F }, { 0x7F, 0x80 }, { 0x3FFF, 0x01 }, { 0x01, 0x3FFF } };
        bool allOk = true;
        for (const Case& cs : cases)
        {
            const auto orig = makePatch(cs.from, 29);
            const auto want = makePatch(cs.to, 29);
            int oldLen = 0;
            const int id = parseHead(orig.data(), int(orig.size() < 4 ? orig.size() : 4), oldLen);
            uint8_t nh[kHeadMax];
            const int nl = makeHead(cs.to, nh);
            if (id != cs.from || nl == 0) { allOk = false; continue; }
            for (int chunk : { 1, 2, 3, 5, 17, 64, 4096 })
            {
                MemReader src{ &orig };
                uint8_t first[kHeadMax];
                const int got = src.read(first, kHeadMax);
                Splice<MemReader> sp;
                if (!sp.begin(src, got, oldLen, nh, nl)) { allOk = false; break; }
                std::vector<uint8_t> out;
                for (;;)
                {
                    uint8_t b[4096];
                    const int g = sp.read(src, b, chunk);
                    if (g <= 0) break;
                    out.insert(out.end(), b, b + g);
                }
                if (out != want) { allOk = false; printf("   stream differs %x -> %x chunk %d (%zu vs %zu)\n", cs.from, cs.to, chunk, out.size(), want.size()); }
            }
            // seek: to 0 after a full read, to the middle, back over the splice
            MemReader src{ &orig };
            uint8_t first[kHeadMax];
            const int got = src.read(first, kHeadMax);
            Splice<MemReader> sp;
            sp.begin(src, got, oldLen, nh, nl);
            std::vector<uint8_t> buf(want.size());
            if (sp.read(src, buf.data(), int(buf.size())) != int(buf.size()) || buf != want) allOk = false;
            if (!sp.seekCur(src, -int(want.size()))) allOk = false;             // to 0
            uint8_t two[2];
            if (sp.read(src, two, 2) != 2 || memcmp(two, want.data(), 2) != 0) allOk = false;
            if (!sp.seekCur(src, 40)) allOk = false;                             // forward to 42
            uint8_t at[3];
            if (sp.read(src, at, 3) != 3 || memcmp(at, want.data() + 42, 3) != 0) allOk = false;
            if (!sp.seekCur(src, -45)) allOk = false;                            // back across the head to 0
            if (sp.read(src, at, 3) != 3 || memcmp(at, want.data(), 3) != 0) allOk = false;
            if (sp.seekCur(src, -10)) allOk = false;                             // before the start refuses
            if (!sp.seekCur(src, 1) || sp.read(src, at, 1) != 1 || at[0] != want[4]) allOk = false;   // a seek that ends inside the old head bytes
        }
        check(allOk, "T-H7 head rewrite grows 1->2 / 3 and shrinks 2 -> 1: the logical stream equals the rewritten file for every chunk size, seeks to 0, mid-file, back");
    }

    // the walker on odd streams
    {
        std::vector<uint8_t> empty;
        MemReader r0{ &empty };
        check(countParams(r0) == 0, "walker: an empty stream has 0 parameters");
        std::vector<uint8_t> bad = { 0x08, 0x64, 0x32, 0x7F, 0x01 };   // a field 6 longer than the stream
        MemReader r1{ &bad };
        check(countParams(r1) == -1, "walker: a truncated entry is -1");
        std::vector<uint8_t> wire3 = { 0x08, 0x64, 0x33 };             // a group start: not our format
        MemReader r2{ &wire3 };
        check(countParams(r2) == -1, "walker: an unknown wire type is -1");
        auto big = makePatch(0x64, 5);
        big.insert(big.end(), 9000, 0);   // trailing zero bytes are field 0 / wire 0: valid varints, more than the limit
        MemReader r3{ &big };
        check(countParams(r3, 8192) == -1, "walker: a stream past the limit is -1");
        const auto a = makePatch(0x91, 29);
        MemReader r4{ &a };
        check(countParams(r4) == 29, "walker: 29 parameters");
        int hl = 0;
        const uint8_t one[2] = { 0x08, 0x05 };
        check(parseHead(one, 2, hl) == 5 && hl == 2, "head: one byte id");
        const uint8_t notf1[3] = { 0x10, 0x05, 0x00 };
        check(parseHead(notf1, 3, hl) == -1, "head: not field 1");
        const uint8_t cut[2] = { 0x08, 0x91 };
        check(parseHead(cut, 2, hl) == -1, "head: a cut varint");
    }
    check(patchIdOf("OXIDE") == 145 && patchIdOf("DTYPE") == 162, "names fold: D-Type is DTYPE");

    printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
