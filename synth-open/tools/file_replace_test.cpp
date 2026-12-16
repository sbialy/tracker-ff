// Host test of core/FileManager/fileReplace.h (poly-neon-review-210 finding 20): a pattern file, its FX3/FX4 sidecar and every file written
// through filereplace::commit is never empty, cut or gone after a power cut at any card step, once the next read ran recover(). An in-memory
// card with FatFs rename rules (no rename over a file) that loses power after N operations. NOT firmware.
//
//   c++ -std=c++20 -O1 -Wall -Wextra -I core/FileManager synth-open/tools/file_replace_test.cpp -o /tmp/file_replace_test && /tmp/file_replace_test
#include "fileReplace.h"

char filereplace::g_bak[filereplace::kPathMax];
char filereplace::g_tmp[filereplace::kPathMax];

#include <cstdio>
#include <map>
#include <string>

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

struct Card
{
    std::map<std::string, std::string> files;
    int budget = 1 << 30;   // card operations left before the power goes
    bool step()
    {
        if (budget <= 0) return false;
        budget--;
        return true;
    }
    bool exists(const char* p) { return step() && files.count(p) != 0; }
    bool remove(const char* p) { return step() && files.erase(p) == 1; }
    bool rename(const char* a, const char* b)
    {
        if (!step() || !files.count(a) || files.count(b)) return false;   // FatFs: no rename over a file
        files[b] = files[a];
        files.erase(a);
        return true;
    }
    // the stock save: remove, then write (one step per write here)
    bool writeNew(const char* p, const std::string& v)
    {
        if (!step() || files.count(p)) return false;
        files[p] = "";
        if (!step()) return false;   // created, nothing written: the empty file of a cut
        files[p] = v;
        return true;
    }
};

// the firmware's order (fileManagerPattern.cpp writePatternFile, fx34_io.cpp writeAll): tmp written whole, then commit
bool save(Card& c, const char* path, const std::string& v)
{
    const char* tmp = filereplace::tmpOf(path);
    if (!tmp) return false;
    if (c.exists(tmp)) c.remove(tmp);
    if (!c.writeNew(tmp, v)) return false;
    return filereplace::commit(c, tmp, path);
}
}   // namespace

int main()
{
    const char* kPat = "Workspace/patterns/pattern_01.mtp";
    {
        Card c;
        c.files[kPat] = "OLD";
        check(save(c, kPat, "NEW") && c.files[kPat] == "NEW" && c.files.size() == 1, "commit: the new file in place, no .tmp and no .bak left");
        Card d;
        check(save(d, kPat, "NEW") && d.files[kPat] == "NEW" && d.files.size() == 1, "commit: a first save (no old file) works");
    }
    {   // a cut at every card step of a save over an old file: after the next read's recover() the pattern is the old or the new one, never
        // empty, cut or gone
        int cuts = 0, old = 0, neu = 0, bad = 0;
        for (int k = 0; k < 20; k++)
        {
            Card c;
            c.files[kPat] = "OLD";
            c.budget = k;
            const bool done = save(c, kPat, "NEW");
            if (done) break;
            cuts++;
            c.budget = 1 << 30;   // power back
            filereplace::recover(c, kPat);
            const auto it = c.files.find(kPat);
            if (it != c.files.end() && it->second == "OLD") old++;
            else if (it != c.files.end() && it->second == "NEW") neu++;
            else bad++;
            // the next save after the cut works and leaves nothing behind
            if (!save(c, kPat, "NEXT") || c.files[kPat] != "NEXT" || c.files.size() != 1) bad++;
        }
        printf("      %d cut points: old %d, new %d, lost or cut %d\n", cuts, old, neu, bad);
        check(cuts >= 5 && bad == 0 && old + neu == cuts, "cut: at every step the pattern reads back old or new, the save after it cleans up");
    }
    {   // recover: the .bak goes back only when the file is gone
        Card c;
        c.files[std::string(kPat) + ".bak"] = "OLD";
        c.files[std::string(kPat) + ".tmp"] = "HALF";
        check(filereplace::recover(c, kPat) && c.files[kPat] == "OLD" && !c.files.count(std::string(kPat) + ".bak"), "recover: an absent file comes back from .bak");
        check(c.files[std::string(kPat) + ".tmp"] == "HALF" && c.files[kPat] == "OLD", "recover: a .tmp is never promoted");
        Card d;
        d.files[kPat] = "CUR";
        d.files[std::string(kPat) + ".bak"] = "OLDER";
        check(filereplace::recover(d, kPat) && d.files[kPat] == "CUR", "recover: a file that is there is left as it is");
        Card e;
        check(!filereplace::recover(e, kPat), "recover: no file and no .bak is no file");
    }
    {   // names
        std::string longPath(256, 'a');
        check(filereplace::tmpOf(longPath.c_str()) == nullptr, "names: a path with no room for .tmp gives nullptr, nothing written under a cut name");
        check(std::string(filereplace::tmpOf(kPat)) == std::string(kPat) + ".tmp", "names: <path>.tmp");
    }
    printf("%s: %d failed\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail ? 1 : 0;
}
