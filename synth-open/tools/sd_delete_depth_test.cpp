// SdCard::delete_node of both platforms against an in-memory FatFs: the depth cap of 8 (stack_recursion.txt), the path buffer limit and the
// path restore. sd_delete_depth_test.sh cuts the function out of platforms/mk66/3rdparty/SD/SD.cpp and platforms/imx/sdmmc/sd/SD.cpp
// and builds this file once per copy with SD_NODE_INC naming the cut.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

typedef char TCHAR;
typedef unsigned UINT;
#define _T(x) x
enum FRESULT : int { FR_OK = 0, FR_NO_PATH = 5, FR_DENIED = 7 };
constexpr uint8_t AM_DIR = 0x10;
struct FILINFO
{
    uint8_t fattrib;
    TCHAR fname[256];
};
struct DIR
{
    std::vector<std::string> names;
    size_t next = 0;
};

// the card: every path, a folder or a file
static std::map<std::string, bool> g_card;  // path -> is a folder
static int g_open = 0, g_maxOpen = 0;

static std::string parentOf(const std::string& p) { return p.substr(0, p.rfind('/')); }

FRESULT f_opendir(DIR* d, const TCHAR* path)
{
    auto it = g_card.find(path);
    if (it == g_card.end() || !it->second)
        return FR_NO_PATH;
    d->names.clear();
    d->next = 0;
    for (auto& e : g_card)
        if (e.first.size() > it->first.size() && parentOf(e.first) == it->first)
            d->names.push_back(e.first.substr(it->first.size() + 1));
    if (++g_open > g_maxOpen)
        g_maxOpen = g_open;
    return FR_OK;
}
FRESULT f_readdir(DIR* d, FILINFO* fno)
{
    fno->fname[0] = 0;
    if (d->next < d->names.size())
    {
        const std::string& n = d->names[d->next++];
        snprintf(fno->fname, sizeof(fno->fname), "%s", n.c_str());
        fno->fattrib = 0;  // the caller's path is not known here: the folder bit comes from the card below
    }
    return FR_OK;
}
FRESULT f_closedir(DIR*)
{
    g_open--;
    return FR_OK;
}
FRESULT f_unlink(const TCHAR* path)
{
    auto it = g_card.find(path);
    if (it == g_card.end())
        return FR_NO_PATH;
    if (it->second)
        for (auto& e : g_card)
            if (e.first.size() > it->first.size() && parentOf(e.first) == it->first)
                return FR_DENIED;  // a folder that is not empty
    g_card.erase(it);
    return FR_OK;
}

struct SdCard
{
    FRESULT delete_node(TCHAR* path, UINT sz_buff, FILINFO* fno, bool removeDir = true, uint8_t depth = 1);
};

// f_readdir cannot see the folder bit from a bare name, so the cut function reads through this wrapper: it fills fattrib from the
// card with the parent path the function itself keeps in its buffer
static FRESULT readdirWithAttr(DIR* d, FILINFO* fno, const TCHAR* parent)
{
    FRESULT fr = f_readdir(d, fno);
    if (fr == FR_OK && fno->fname[0])
    {
        std::string full = std::string(parent) + "/" + fno->fname;
        auto it = g_card.find(full);
        fno->fattrib = (it != g_card.end() && it->second) ? AM_DIR : 0;
    }
    return fr;
}

// the cut function calls f_readdir(&dir, fno) with path holding "<folder>/" at that point: the macro passes the folder to the wrapper
#define f_readdir(d, f) readdirWithAttr((d), (f), std::string(path, i - 1).c_str())
#include SD_NODE_INC
#undef f_readdir

static int g_fails = 0;
static void expect(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fails++;
}

// root "/R", then a chain of `levels` folders in total (R is level 1), each with one file, names of `nameLen` characters
static void makeChain(int levels, int nameLen)
{
    g_card.clear();
    g_card["/R"] = true;
    g_card["/R/f.txt"] = false;
    std::string p = "/R";
    for (int l = 2; l <= levels; l++)
    {
        p += "/" + std::string(nameLen, 'a' + (l % 26));
        g_card[p] = true;
        g_card[p + "/f.txt"] = false;
    }
}

static FRESULT runDelete(const char* start, bool removeDir, std::string* after = nullptr)
{
    char buff[256];
    memset(buff, 'z', sizeof(buff));
    strcpy(buff, start);
    FILINFO fno;
    SdCard sd;
    g_open = g_maxOpen = 0;
    FRESULT fr = sd.delete_node(buff, 255, &fno, removeDir);
    if (after)
        *after = buff;
    return fr;
}

int main()
{
    std::string after;

    makeChain(8, 1);
    FRESULT fr = runDelete("/R", true, &after);
    expect(fr == FR_OK && g_card.empty(), "a tree of 8 levels is deleted whole");
    expect(g_maxOpen == 8, "it nests 8 calls");
    expect(after == "/R", "the path buffer holds the start path again");

    makeChain(9, 1);
    fr = runDelete("/R", true, &after);
    expect(fr == 101, "a tree of 9 levels fails with 101");
    expect(g_maxOpen <= 8, "it never nests past 8 calls");
    expect(g_card.count("/R") == 1, "the top folder is kept");
    expect(after == "/R", "the path buffer holds the start path again after the failure");

    makeChain(120, 1);  // the PC made tree of the review: 127 levels fit the 255 byte buffer with 1 character names
    fr = runDelete("/R", true);
    expect(fr == 101 && g_maxOpen <= 8, "a tree of 120 levels fails with 101 at 8 nested calls");

    makeChain(4, 100);  // 3 nested names of 100 characters pass the 255 byte buffer: the overflow must stop before it nests or unlinks
    fr = runDelete("/R", true);
    expect(fr == 100, "a path past the 255 byte buffer fails with 100");
    expect(g_maxOpen <= 3, "the overflowing folder name is not opened");
    expect(g_card.count("/R") == 1, "the top folder is kept");

    makeChain(3, 2);
    fr = runDelete("/R", false);
    expect(fr == FR_OK && g_card.size() == 1 && g_card.count("/R") == 1, "removeDir false empties the folder and keeps it");

    printf("RESULT: %s (%d failing)\n", g_fails ? "RED" : "GREEN", g_fails);
    return g_fails ? 1 : 0;
}
