// Stored numbers of the CE .psyn engines (core/synth/engines/PsynIds.h, the numbering step of PsynSynthVoice.cpp scan) against a card
// double. 2.1 delta review finding 2: the number was a probe from the code name hash in file name order on every scan, so after a
// reboot, a deleted file or a new colliding file an engine's number went to another engine, which then opened and overwrote the first
// one's patch. Rows: PAD and PLUCK collide (FNV-1a as the host), the numbers survive a reboot with the two files in the other name order, the
// deletion of the first one and a new colliding file that sorts first, a second file of the same code name is refused, a card that
// cannot take the map refuses only the new numbers, the 33rd code name is refused, bad map lines are skipped and a failed map read is
// tried once more.
#include "PsynIds.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#define CHECK(c)                                                          \
    do                                                                    \
    {                                                                     \
        if (!(c))                                                         \
        {                                                                 \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);              \
            std::exit(1);                                                 \
        }                                                                 \
    } while (0)

namespace ids = polysynth::psynimx::ids;

namespace
{
std::map<std::string, std::string> g_card;   // path -> content
bool g_readOnly = false;
int g_failReads = 0;   // the next n reads fail
int g_writes = 0;

int32_t cardRead(const char* path, uint32_t off, void* buf, uint32_t cap)
{
    if (g_failReads > 0)
    {
        g_failReads--;
        return -1;
    }
    auto it = g_card.find(path);
    if (it == g_card.end() || off > it->second.size()) return -1;
    const size_t n = std::min<size_t>(cap, it->second.size() - off);
    std::memcpy(buf, it->second.data() + off, n);
    return int32_t(n);
}
int32_t cardWrite(const char* path, const void* buf, uint32_t len)
{
    if (g_readOnly) return -1;
    g_writes++;
    g_card[path].assign(static_cast<const char*>(buf), len);
    return int32_t(len);
}

// psynup::fnv1aUpdate from kFnv1aOffsetBasis (core/synth/psyn/psyn_loader_core.h, not host clean on 64 bit), pinned below by the review's
// slots: PAD and PLUCK both 234
uint32_t hashOf(const char* c)
{
    uint32_t h = 2166136261u;
    for (const char* p = c; *p; p++)
    {
        h ^= uint8_t(*p);
        h *= 16777619u;
    }
    return h;
}
int slotOf(const char* c) { return ids::kFirst + int(hashOf(c) % uint32_t(ids::kCount)); }

// one scan after a boot (the map in RAM starts empty, as PsynSynthVoice's SDRAM state after a power cycle): the code names of the
// accepted .psyn files in file name order, their numbers
std::vector<int> boot(const std::vector<const char*>& codes)
{
    ids::Map m;
    ids::clear(m);
    std::memset(&m, 0x5a, sizeof m);   // garbage SDRAM: number() must not trust it
    char text[ids::kTextMax];
    std::vector<uint32_t> h;
    for (const char* c : codes) h.push_back(hashOf(c));
    std::vector<int16_t> out(codes.size(), 99);
    ids::number(cardRead, cardWrite, m, text, int(sizeof text), codes.data(), h.data(), int(codes.size()), out.data());
    return std::vector<int>(out.begin(), out.end());
}
void show(const char* what, const std::vector<const char*>& c, const std::vector<int>& n)
{
    std::printf("%-40s", what);
    for (size_t i = 0; i < c.size(); i++) std::printf(" %s=%d", c[i], n[i]);
    std::printf("\n");
}
}   // namespace

int main()
{
    // a collision of real code names: PAD and PLUCK share a hash slot (review finding 2), and a third name that sorts before both
    const int s = slotOf("PAD");
    std::printf("PAD %d PLUCK %d\n", slotOf("PAD"), slotOf("PLUCK"));
    CHECK(s == 234 && slotOf("PLUCK") == s);
    char third[8] = {};
    for (int i = 0; i < 100000 && !third[0]; i++)
    {
        char c[8];
        std::snprintf(c, sizeof c, "A%d", i);
        if (slotOf(c) == s) std::memcpy(third, c, sizeof c);
    }
    CHECK(third[0]);
    std::printf("third colliding code name %s\n", third);

    // 1. a new card, PAD.psyn and PLUCK.psyn: PAD takes the hash slot, PLUCK the next one, the map is on the card
    {
        auto n = boot({ "PAD", "PLUCK" });
        show("1 new card [PAD PLUCK]", { "PAD", "PLUCK" }, n);
        CHECK(n[0] == s && n[1] == s + 1);
        CHECK(g_card.count(ids::kMapFile) == 1);
        std::printf("map: %s", g_card[ids::kMapFile].c_str());
    }
    // 2. reboot with the files renamed so PLUCK sorts first: same numbers
    {
        auto n = boot({ "PLUCK", "PAD" });
        show("2 reboot [PLUCK PAD]", { "PLUCK", "PAD" }, n);
        CHECK(n[0] == s + 1 && n[1] == s);
    }
    // 3. PAD deleted, reboot: PLUCK keeps its number, PAD's stays free for PAD
    {
        const int w = g_writes;
        auto n = boot({ "PLUCK" });
        show("3 reboot, PAD gone [PLUCK]", { "PLUCK" }, n);
        CHECK(n[0] == s + 1);
        CHECK(g_writes == w);   // nothing new: the card is not written
    }
    // 4. a new colliding engine whose file sorts first: it gets a free number, PAD and PLUCK keep theirs
    {
        auto n = boot({ third, "PAD", "PLUCK" });
        show("4 new colliding file sorts first", { third, "PAD", "PLUCK" }, n);
        CHECK(n[1] == s && n[2] == s + 1 && n[0] >= ids::kFirst && n[0] != s && n[0] != s + 1);
    }
    // 5. two files with the same code name: the first one in file name order plays, the second is refused
    {
        auto n = boot({ "PLUCK", "PLUCK", "PAD" });
        show("5 PLUCK twice", { "PLUCK", "PLUCK", "PAD" }, n);
        CHECK(n[0] == s + 1 && n[1] == ids::kDuplicate && n[2] == s);
    }
    // 6. a card that does not take the map: a known engine keeps its number, a new one is refused (kUnsaved), nothing is stored for it
    {
        g_readOnly = true;
        auto n = boot({ "BELL", "PAD" });
        show("6 read only card [BELL PAD]", { "BELL", "PAD" }, n);
        CHECK(n[0] == ids::kUnsaved && n[1] == s);
        g_readOnly = false;
    }
    // 7. a failed map read is tried once more: the numbers stay
    {
        g_failReads = 1;
        auto n = boot({ "PAD", "PLUCK" });
        show("7 one failed map read", { "PAD", "PLUCK" }, n);
        CHECK(n[0] == s && n[1] == s + 1);
    }
    // 8. bad lines of the map are skipped, a number or a code name met before too
    {
        ids::Map m;
        const char* t = "999 X\n234 PAD\r\n234 OTHER\nabc\n235 PAD\n236 \n237 TOOLONGNAME\n238 OK";
        ids::parse(m, t, int(std::strlen(t)));
        int used = 0;
        for (int i = 0; i < ids::kCount; i++) used += m.code[i][0] != 0;
        std::printf("8 parse: %d entries, 234=%s 238=%s\n", used, m.code[234 - ids::kFirst], m.code[238 - ids::kFirst]);
        CHECK(used == 2 && !std::strcmp(m.code[234 - ids::kFirst], "PAD") && !std::strcmp(m.code[238 - ids::kFirst], "OK"));
        char out[ids::kTextMax];
        const int len = ids::format(m, out, int(sizeof out));
        CHECK(std::string(out, size_t(len)) == "234 PAD\n238 OK\n");
    }
    // 9. a full map: 32 code names ever, the 33rd is refused and the others keep their numbers
    {
        g_card.clear();
        std::vector<std::string> names;
        for (int i = 0; i < ids::kCount; i++) names.push_back("E" + std::to_string(i));
        std::vector<const char*> c;
        for (auto& x : names) c.push_back(x.c_str());
        auto n = boot(c);
        bool all = true;
        for (int v : n) all = all && v >= ids::kFirst && v < ids::kFirst + ids::kCount;
        CHECK(all);
        auto n2 = boot({ "NEW", c[0] });
        show("9 full map", { "NEW", c[0] }, n2);
        CHECK(n2[0] == ids::kFull && n2[1] == n[0]);
    }
    // 10. a .system card: the map is read and written at the file number() is given (CardLayout.h kSynths), kMapFile stays untouched
    {
        g_card.clear();
        const char* codes[] = { "PAD" };
        const uint32_t h[] = { hashOf("PAD") };
        ids::Map m;
        char text[ids::kTextMax];
        int16_t out[1] = { 99 };
        ids::number(cardRead, cardWrite, m, text, int(sizeof text), codes, h, 1, out, "/.system/Synths/psyn_ids.txt");
        CHECK(out[0] >= ids::kFirst && g_card.count("/.system/Synths/psyn_ids.txt") == 1 && g_card.count(ids::kMapFile) == 0);
        ids::Map m2;
        int16_t out2[1] = { 99 };
        ids::number(cardRead, cardWrite, m2, text, int(sizeof text), codes, h, 1, out2, "/.system/Synths/psyn_ids.txt");
        CHECK(out2[0] == out[0]);
    }
    std::printf("psyn_ids_test: PASS\n");
    return 0;
}
