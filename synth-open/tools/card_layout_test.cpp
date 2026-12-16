// The two SD card layouts of 2.1 (core/source/CardLayout.cpp, CE 1.1 plan round R1): the system root (/System, else /.system, else none)
// and the per category answer: the folder under the root when it exists, else the old root folder when it exists, else the root one when
// the root exists (a first write), else the old one. The card is a set of paths, FAT lookups ignore case.
#include "CardLayout.h"
#include "Platform.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#define CHECK(c)                                                          \
    do                                                                    \
    {                                                                     \
        if (!(c))                                                         \
        {                                                                 \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);              \
            std::exit(1);                                                 \
        }                                                                 \
    } while (0)

namespace
{
std::string lower(const char* p)
{
    std::string s(p);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Only exists() matters here, the rest is the abstract surface
class CardFs : public FileSystem
{
  public:
    std::set<std::string> paths;   // lower case, absolute, one entry per file or folder
    bool inserted = true;
    int existsCalls = 0;
    void add(const char* p) { paths.insert(lower(p)); }
    bool isSdCardInserted() override { return inserted; }
    void setMountEventCallback(CardStateChangeCallback) override {}
    bool remount() override { return true; }
    bool exists(const char* p) override
    {
        existsCalls++;
        std::string s = lower(p);
        if (!s.empty() && s[0] != '/') s = "/" + s;
        return paths.count(s) != 0;
    }
    bool rename(const char*, const char*) override { return false; }
    bool mkdir(uint8_t, const char*, bool) override { return false; }
    bool remove(const char*) override { return false; }
    bool removeDirWithFiles(const char*) override { return false; }
    bool removeOnlyDirFiles(const char*) override { return false; }
    size_t getFileSize(const char*) override { return 0; }
    size_t getFileSize(FileHandle) override { return 0; }
    size_t getFileAvailable(FileHandle) override { return 0; }
    std::tuple<bool, FileHandle> openFile(const char*, FileOpenMode, FileHandle*) override { return { false, nullptr }; }
    int32_t readFile(void*, size_t, FileHandle) override { return 0; }
    int32_t writeFile(const void*, size_t, FileHandle) override { return 0; }
    bool seekFileCur(int, FileHandle) override { return false; }
    bool seekFile(uint32_t, FileHandle) override { return false; }
    void closeFile(FileHandle, bool) override {}
    void endFile(FileHandle) override {}
    bool isFileOpen(FileHandle) override { return false; }
    bool enableFastSeek(FileHandle, uint32_t*, uint32_t, uint32_t*, uint32_t*) override { return false; }
    bool readSectorsAsync(uint8_t*, uint32_t, uint32_t) override { return false; }
    bool pollAsyncRead(bool*) override { return false; }
    bool waitAsyncRead() override { return false; }
    bool isAsyncReadBusy() override { return false; }
    int createInstrumentsList(const char*, char**, uint8_t, uint32_t*) override { return 0; }
    int countContainedFiles(const char*) override { return 0; }
    int createFilesList(const char*, uint8_t, char**, uint8_t, uint16_t, enListFileFilter, uint16_t, uint16_t, enListFileFilter) override
    {
        return 0;
    }
    void listDirContents(const char*, DirContentType, std::function<bool(const char*)>, char*, int, int, int& count, char**) override
    {
        count = 0;
    }
    int readNbFiles(const char*) override { return 0; }
    bool nesDir_open(const char*) override { return false; }
    bool nesDir_readItem(char*, uint8_t*, uint8_t*, uint32_t*) override { return false; }
    void nesDir_close() override {}
};

std::string dirOf(FileSystem* fs, cardlayout::Cat c)
{
    char b[64];
    const char* r = cardlayout::dir(fs, c, b, sizeof b);
    CHECK(r == b);
    return b;
}
std::string cfgOf(FileSystem* fs)
{
    char b[64];
    cardlayout::configPath(fs, b, sizeof b);
    return b;
}
using namespace cardlayout;
}   // namespace

int main()
{
    // 1. an empty card: no root, every category answers the old root folder (a first write creates it there, R1 never makes /System),
    //    .psyn has no old place and answers the CE default, the config is the old file
    {
        CardFs fs;
        CHECK(root(&fs) == nullptr);
        CHECK(dirOf(&fs, kEffects) == "/Effects");
        CHECK(dirOf(&fs, kThemes) == "/Themes");
        CHECK(dirOf(&fs, kFonts) == "/Fonts");
        CHECK(dirOf(&fs, kEnvelopes) == "/Envelopes");
        CHECK(dirOf(&fs, kSnapshots) == "/Snapshots");
        CHECK(dirOf(&fs, kImages) == "/Images");
        CHECK(dirOf(&fs, kPatches) == "/Patches");
        CHECK(dirOf(&fs, kSynths) == "/System/Synths");
        CHECK(cfgOf(&fs) == "/trackerConfig");
    }
    // 2. no card object, a card out: the same as an empty card (nothing dereferenced)
    {
        CHECK(root(nullptr) == nullptr);
        CHECK(dirOf(nullptr, kThemes) == "/Themes");
        CardFs fs;
        fs.inserted = false;
        CHECK(dirOf(&fs, kPatches) == "/Patches");
    }
    // 3. a CE 1.1 card with /System only: every category is under the root, also the ones with no folder yet (a first write goes there)
    {
        CardFs fs;
        for (const char* p : { "/System", "/System/Effects", "/System/Themes", "/System/Fonts", "/System/Synths", "/System/Synths/Patches",
                               "/System/Synths/Patches/ACD", "/System/Envelopes" })
            fs.add(p);
        CHECK(std::strcmp(root(&fs), "/System") == 0);
        CHECK(dirOf(&fs, kEffects) == "/System/Effects");
        CHECK(dirOf(&fs, kThemes) == "/System/Themes");
        CHECK(dirOf(&fs, kFonts) == "/System/Fonts");
        CHECK(dirOf(&fs, kEnvelopes) == "/System/Envelopes");
        CHECK(dirOf(&fs, kSnapshots) == "/System/Snapshots");   // not there yet, the root is
        CHECK(dirOf(&fs, kImages) == "/System/Images");
        CHECK(dirOf(&fs, kPatches) == "/System/Synths/Patches");
        CHECK(dirOf(&fs, kSynths) == "/System/Synths");
        CHECK(cfgOf(&fs) == "/System/FF/trackerConfig");   // no file yet, the root exists
    }
    // 4. the same on a hidden /.system card
    {
        CardFs fs;
        for (const char* p : { "/.system", "/.system/Effects", "/.system/Synths", "/.system/Synths/Patches" })
            fs.add(p);
        CHECK(std::strcmp(root(&fs), "/.system") == 0);
        CHECK(dirOf(&fs, kEffects) == "/.system/Effects");
        CHECK(dirOf(&fs, kThemes) == "/.system/Themes");
        CHECK(dirOf(&fs, kPatches) == "/.system/Synths/Patches");
        CHECK(dirOf(&fs, kSynths) == "/.system/Synths");
        CHECK(cfgOf(&fs) == "/.system/FF/trackerConfig");
    }
    // 5. both roots: /System wins, as in CE (SdPaths.cpp:13-37), the .system folders are ignored
    {
        CardFs fs;
        for (const char* p : { "/System", "/.system", "/.system/Effects", "/.system/Themes", "/System/Fonts" })
            fs.add(p);
        CHECK(std::strcmp(root(&fs), "/System") == 0);
        CHECK(dirOf(&fs, kEffects) == "/System/Effects");   // not there, the root is
        CHECK(dirOf(&fs, kThemes) == "/System/Themes");
        CHECK(dirOf(&fs, kFonts) == "/System/Fonts");
    }
    // 6. an old FF card: no root, every folder at the card root
    {
        CardFs fs;
        for (const char* p : { "/Effects", "/Themes", "/Fonts", "/Envelopes", "/Snapshots", "/Images", "/Patches", "/Patches/ACD", "/trackerConfig" })
            fs.add(p);
        CHECK(root(&fs) == nullptr);
        CHECK(dirOf(&fs, kEffects) == "/Effects");
        CHECK(dirOf(&fs, kThemes) == "/Themes");
        CHECK(dirOf(&fs, kFonts) == "/Fonts");
        CHECK(dirOf(&fs, kEnvelopes) == "/Envelopes");
        CHECK(dirOf(&fs, kSnapshots) == "/Snapshots");
        CHECK(dirOf(&fs, kImages) == "/Images");
        CHECK(dirOf(&fs, kPatches) == "/Patches");
        CHECK(cfgOf(&fs) == "/trackerConfig");
    }
    // 7. an old FF card that also has /System for the .psyn engines (2.1 today): the old folders stay in use, the .psyn folder is the root one
    {
        CardFs fs;
        for (const char* p : { "/System", "/System/Synths", "/Effects", "/Themes", "/Patches", "/trackerConfig" })
            fs.add(p);
        CHECK(dirOf(&fs, kEffects) == "/Effects");
        CHECK(dirOf(&fs, kThemes) == "/Themes");
        CHECK(dirOf(&fs, kPatches) == "/Patches");
        CHECK(dirOf(&fs, kFonts) == "/System/Fonts");   // neither exists, a first write goes to the root
        CHECK(dirOf(&fs, kSynths) == "/System/Synths");
        CHECK(cfgOf(&fs) == "/trackerConfig");   // the old file is read and written until it moves, never split
    }
    // 8. mixed per category: some moved (root), some not (old), some in both (root wins)
    {
        CardFs fs;
        for (const char* p : { "/System", "/System/Themes", "/System/Synths/Patches", "/Effects", "/Fonts", "/System/Fonts", "/Snapshots", "/Images" })
            fs.add(p);
        CHECK(dirOf(&fs, kThemes) == "/System/Themes");
        CHECK(dirOf(&fs, kPatches) == "/System/Synths/Patches");
        CHECK(dirOf(&fs, kEffects) == "/Effects");
        CHECK(dirOf(&fs, kFonts) == "/System/Fonts");
        CHECK(dirOf(&fs, kSnapshots) == "/Snapshots");
        CHECK(dirOf(&fs, kImages) == "/Images");
        CHECK(dirOf(&fs, kEnvelopes) == "/System/Envelopes");
    }
    // 9. the old patch library on a .system card
    {
        CardFs fs;
        for (const char* p : { "/.system", "/Patches" })
            fs.add(p);
        CHECK(dirOf(&fs, kPatches) == "/Patches");
        CHECK(dirOf(&fs, kThemes) == "/.system/Themes");
    }
    // 10. FAT ignores case: system, SYSTEM and System are one folder (CE shows lower case system as the visible root)
    {
        CardFs fs;
        fs.add("/system");
        fs.add("/system/themes");
        CHECK(std::strcmp(root(&fs), "/System") == 0);
        CHECK(dirOf(&fs, kThemes) == "/System/Themes");
    }
    // 11. the IMX settings file: FF's own file in <root>/FF first, then the old file, CE's <root>/trackerConfig is never used
    {
        CardFs fs;
        fs.add("/System");
        fs.add("/System/trackerConfig");   // CE's struct, not ours
        CHECK(cfgOf(&fs) == "/System/FF/trackerConfig");
        fs.add("/trackerConfig");
        CHECK(cfgOf(&fs) == "/trackerConfig");
        fs.add("/System/FF/trackerConfig");
        CHECK(cfgOf(&fs) == "/System/FF/trackerConfig");
        CardFs only;
        only.add("/.system");
        only.add("/.system/trackerConfig");
        CHECK(cfgOf(&only) == "/.system/FF/trackerConfig");   // CE's file does not count, a first file goes to FF
        only.add("/trackerConfig");
        CHECK(cfgOf(&only) == "/trackerConfig");
        only.add("/.system/FF/trackerConfig");
        CHECK(cfgOf(&only) == "/.system/FF/trackerConfig");
    }
    // 12. nothing is cached: a root that appears or goes (USB drive mode) is seen by the next call
    {
        CardFs fs;
        CHECK(dirOf(&fs, kEffects) == "/Effects");
        fs.add("/System");
        CHECK(dirOf(&fs, kEffects) == "/System/Effects");
        fs.paths.erase("/system");
        fs.add("/.system");
        CHECK(dirOf(&fs, kEffects) == "/.system/Effects");
    }
    // 13. a small buffer is cut, never overrun
    {
        CardFs fs;
        fs.add("/System");
        char b[8];
        cardlayout::dir(&fs, kPatches, b, sizeof b);
        CHECK(std::strlen(b) == 7);
    }
    std::printf("card_layout_test: all passed\n");
    return 0;
}
