// The card Io of the CE .psyn host (core/synth/engines/PsynCardIo.h, what Synth.cpp hands to psynimx::scan) over a FileSystem double that
// keeps the IMX listDirContents contract (platforms/imx/source/FileSystemImpl.cpp): `count` is the capacity of the list in and the
// number of names out, the assert on count 0 is compiled out (-DNDEBUG), a name the filter refuses or longer than maxNameLen takes no
// place, the listing stops when the names buffer is full, and the names are sorted after the cut. 2.1 delta review finding 1: Synth.cpp
// passed count 0, so no .psyn was ever listed on Tracker+ and Mini. Also: only .psyn names take a place, so other files of the folder
// never crowd one out, the list stops at max, read honours the offset and write makes the whole file.
#include "PsynCardIo.h"

#include <algorithm>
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

namespace
{
// /System/Synths of a card: names in directory (FAT) order, contents by name
class ImxFs : public FileSystem
{
  public:
    std::vector<std::string> order;
    std::map<std::string, std::string> files;
    int lastCountIn = -1;
    struct Open
    {
        std::string path;
        size_t pos = 0;
    } open;
    void add(const std::string& name, const std::string& body = "x")
    {
        order.push_back(name);
        files["/System/Synths/" + name] = body;
    }
    bool isSdCardInserted() override { return true; }
    void setMountEventCallback(CardStateChangeCallback) override {}
    bool remount() override { return true; }
    bool exists(const char* p) override { return files.count(p) != 0; }
    bool rename(const char*, const char*) override { return false; }
    bool mkdir(uint8_t, const char*, bool) override { return true; }
    bool remove(const char* p) override { return files.erase(p) != 0; }
    bool removeDirWithFiles(const char*) override { return false; }
    bool removeOnlyDirFiles(const char*) override { return false; }
    size_t getFileSize(const char* p) override { return files[p].size(); }
    size_t getFileSize(FileHandle) override { return 0; }
    size_t getFileAvailable(FileHandle) override { return 0; }
    std::tuple<bool, FileHandle> openFile(const char* p, FileOpenMode m, FileHandle*) override
    {
        if (m == FileOpenMode::kWriteCreateNew)
        {
            files[p] = "";
        }
        else if (!files.count(p))
        {
            return { false, nullptr };
        }
        open = Open{ p, 0 };
        return { true, &open };
    }
    int32_t readFile(void* d, size_t n, FileHandle) override
    {
        const std::string& b = files[open.path];
        const size_t k = std::min(n, b.size() - std::min(b.size(), open.pos));
        std::memcpy(d, b.data() + open.pos, k);
        open.pos += k;
        return int32_t(k);
    }
    int32_t writeFile(const void* d, size_t n, FileHandle) override
    {
        files[open.path].append(static_cast<const char*>(d), n);
        return int32_t(n);
    }
    bool seekFileCur(int, FileHandle) override { return false; }
    bool seekFile(uint32_t off, FileHandle) override
    {
        if (off > files[open.path].size()) return false;
        open.pos = off;
        return true;
    }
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
    // FileSystemImpl::listDirContents of platforms/imx, kFiles, as built with -DNDEBUG
    void listDirContents(const char* dir, DirContentType type, std::function<bool(const char*)> filter, char* buf, int bufSize,
                         int maxLen, int& count, char** list) override
    {
        lastCountIn = count;
        if (std::strcmp(dir, "/System/Synths") != 0 || type != kFiles)
        {
            count = 0;
            return;
        }
        int pos = 0;
        size_t f = 0;
        while (pos < count)
        {
            if (f >= order.size()) break;
            const std::string& nm = order[f++];
            if (filter != nullptr && !filter(nm.c_str())) continue;
            const int len = int(nm.size()) + 1;
            if (len > bufSize) break;
            if (len > maxLen) continue;
            list[pos] = buf;
            std::snprintf(buf, size_t(maxLen + 1), "%s", nm.c_str());
            buf += len;
            bufSize -= len;
            pos++;
        }
        count = pos;
        std::sort(list, list + count, [](const char* a, const char* b) { return strcasecmp(a, b) < 0; });
    }
    int readNbFiles(const char*) override { return 0; }
    bool nesDir_open(const char*) override { return false; }
    bool nesDir_readItem(char*, uint8_t*, uint8_t*, uint32_t*) override { return false; }
    void nesDir_close() override {}
};

constexpr int kN = polysynth::psynimx::kFileNameBytes;
std::vector<std::string> listed(ImxFs& fs, int max)
{
    std::vector<char> names(size_t(max) * kN, '\0');
    const int n = polysynth::psynimx::cardList(fs, "/System/Synths", names.data(), max);
    std::vector<std::string> out;
    for (int i = 0; i < n; i++) out.emplace_back(names.data() + i * kN);
    return out;
}
}   // namespace

int main()
{
    using polysynth::psynimx::isPsynFile;
    CHECK(isPsynFile("OXIDE.psyn") && isPsynFile("a.PSYN") && !isPsynFile(".psyn") && !isPsynFile("x.psyn.txt") && !isPsynFile("psyn"));

    // 1. a CE card: three engines between other files, in directory order. All three come back, sorted, and the capacity went in
    {
        ImxFs fs;
        fs.add("readme.txt");
        fs.add("PLUCK.psyn");
        fs.add("Samples.zip");
        fs.add("OXIDE.psyn");
        fs.add("psyn_ids.txt");
        fs.add("Bell.PSYN");
        const auto l = listed(fs, 32);
        std::printf("case 1: %zu listed, capacity in %d\n", l.size(), fs.lastCountIn);
        CHECK(fs.lastCountIn >= 32);
        CHECK(l.size() == 3);
        CHECK(l[0] == "Bell.PSYN" && l[1] == "OXIDE.psyn" && l[2] == "PLUCK.psyn");
    }
    // 2. 300 other files first in directory order (a long name each): they would fill the 1,536 B names buffer, the .psyn still lists
    {
        ImxFs fs;
        char nm[64];
        for (int i = 0; i < 300; i++)
        {
            std::snprintf(nm, sizeof nm, "sample_with_a_long_name_%03d.wav", i);
            fs.add(nm);
        }
        fs.add("OXIDE.psyn");
        const auto l = listed(fs, 32);
        std::printf("case 2: %zu listed\n", l.size());
        CHECK(l.size() == 1 && l[0] == "OXIDE.psyn");
    }
    // 3. 40 engines: the first 32 by name, and a 47 char name (no room for the NUL in 48 B with the IMX maxNameLen rule) is skipped
    {
        ImxFs fs;
        char nm[64];
        for (int i = 39; i >= 0; i--)
        {
            std::snprintf(nm, sizeof nm, "E%02d.psyn", i);
            fs.add(nm);
        }
        fs.add(std::string(42, 'L') + ".psyn");
        const auto l = listed(fs, 32);
        std::printf("case 3: %zu listed, first %s last %s\n", l.size(), l.empty() ? "-" : l.front().c_str(),
                    l.empty() ? "-" : l.back().c_str());
        CHECK(l.size() == 32 && l.front() == "E00.psyn" && l.back() == "E31.psyn");
    }
    // 4. read at an offset, a missing file, write makes the whole file
    {
        ImxFs fs;
        fs.add("A.psyn", "0123456789");
        char b[16] = {};
        CHECK(polysynth::psynimx::cardRead(fs, "/System/Synths/A.psyn", 4, b, 3) == 3 && !std::memcmp(b, "456", 3));
        CHECK(polysynth::psynimx::cardRead(fs, "/System/Synths/A.psyn", 0, b, 16) == 10 && !std::memcmp(b, "0123456789", 10));
        CHECK(polysynth::psynimx::cardRead(fs, "/System/Synths/none.psyn", 0, b, 16) == -1);
        CHECK(polysynth::psynimx::cardWrite(fs, "/System/Synths/A.psyn", "abc", 3) == 3 && fs.files["/System/Synths/A.psyn"] == "abc");
    }
    std::printf("psyn_io_test: PASS\n");
    return 0;
}
