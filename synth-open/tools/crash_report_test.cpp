// Crash report (core/include/CrashReport.h, core/source/CrashReport.cpp): a record is injected, the file on an in-memory card is checked
// for content and size, the report is written once, the folder keeps 20 files (the oldest go), a cause this build does not know prints as its
// number, a failed write keeps the record for the next boot, and the notice and its key dismissal fire once.
#include "CrashReport.h"
#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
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

// the memory card: path -> content
class MemFs : public FileSystem
{
  public:
    std::map<std::string, std::string> files;
    bool failOpen = false;
    std::string openPath;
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
    std::tuple<bool, FileHandle> openFile(const char* p, FileOpenMode, FileHandle*) override
    {
        if (failOpen)
        {
            return { false, nullptr };
        }
        openPath = p;
        files[p] = "";
        return { true, this };
    }
    int32_t readFile(void*, size_t, FileHandle) override { return 0; }
    int32_t writeFile(const void* d, size_t n, FileHandle) override
    {
        files[openPath].append((const char*)d, n);
        return int32_t(n);
    }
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
    void listDirContents(const char* dir, DirContentType, std::function<bool(const char*)> filter, char* buf, int bufSize, int maxLen,
                         int& count, char** list) override
    {
        const std::string prefix = std::string(dir) + "/";
        int n = 0, used = 0;
        for (auto& kv : files)
        {
            if (kv.first.compare(0, prefix.size(), prefix) != 0)
            {
                continue;
            }
            const std::string nm = kv.first.substr(prefix.size());
            if (!filter(nm.c_str()) || n >= count || used + int(nm.size()) + 1 > bufSize || int(nm.size()) > maxLen)
            {
                continue;
            }
            std::memcpy(buf + used, nm.c_str(), nm.size() + 1);
            list[n++] = buf + used;
            used += int(nm.size()) + 1;
        }
        count = n;
    }
    int readNbFiles(const char*) override { return 0; }
    bool nesDir_open(const char*) override { return false; }
    bool nesDir_readItem(char*, uint8_t*, uint8_t*, uint32_t*) override { return false; }
    void nesDir_close() override {}
};

// the RAM record of the platform: valid until acknowledged, like PlatformImpl::takeFaultRecord
struct Source : crashreport::RecordSource
{
    crashreport::Record rec{};
    bool valid = false;
    bool take(crashreport::Record& r) override
    {
        if (!valid)
        {
            return false;
        }
        r = rec;
        return true;
    }
    void ack() override { valid = false; }
};

static crashreport::Record sample(uint32_t cause)
{
    crashreport::Record r{};
    r.cause = cause;
    r.pc = 0x0001A2B4;
    r.lr = 0x0001A2A1;
    r.xpsr = 0x61000000;
    r.cfsr = 0x00000400;
    r.haveExtra = true;
    r.hfsr = 0x40000000;
    r.mmfar = 0xE000ED34;
    r.bfar = 0x20030004;
    r.r0 = 1; r.r1 = 2; r.r2 = 3; r.r3 = 4; r.r12 = 0xC0FFEE00;
    r.frame = 0x2002FF00;
    r.uptimeMs = 123456;
    for (int i = 0; i < crashreport::kStackWords; i++)
    {
        r.stack[i] = 0x20000000u + uint32_t(i) * 0x111u;
    }
    std::strcpy(r.project, "My Song 7");
    r.engine[0] = 3;
    r.engine[1] = 18;
    r.engine[2] = -1;
    return r;
}

int main()
{
    const crashreport::Build b{ "2.0.0 beta 4", "abc1234", "OG" };

    // content and size
    {
        char t[crashreport::kReportMax];
        const int n = crashreport::format(sample(crashreport::kCauseFault), b, t, sizeof t);
        CHECK(n > 0 && n < 1100 && int(std::strlen(t)) == n);
        CHECK(std::strstr(t, "firmware 2.0.0 beta 4\n"));
        CHECK(std::strstr(t, "build abc1234\n"));
        CHECK(std::strstr(t, "device OG\n"));
        CHECK(std::strstr(t, "cause 0xfa17c0de fault\n"));
        CHECK(std::strstr(t, "pc 0x0001a2b4\n"));
        CHECK(std::strstr(t, "lr 0x0001a2a1\n"));
        CHECK(std::strstr(t, "xpsr 0x61000000\n"));
        CHECK(std::strstr(t, "cfsr 0x00000400\n"));
        CHECK(std::strstr(t, "hfsr 0x40000000\n"));
        CHECK(std::strstr(t, "mmfar 0xe000ed34\n"));
        CHECK(std::strstr(t, "bfar 0x20030004\n"));
        CHECK(std::strstr(t, "r12 0xc0ffee00\n"));
        CHECK(std::strstr(t, "uptime_ms 123456\n"));
        CHECK(std::strstr(t, "project My Song 7\n"));
        CHECK(std::strstr(t, "part1 engine 3\n") && std::strstr(t, "part2 engine 18\n") && std::strstr(t, "part3 engine -1\n"));
        CHECK(std::strstr(t, "stack 0x20000000 0x20000111 0x20000222 0x20000333\n"));
        CHECK(!std::strstr(t, "%"));
        // too small a buffer reports 0 and never writes past it
        char small[64];
        CHECK(crashreport::format(sample(crashreport::kCauseFault), b, small, sizeof small) == 0);
        // the watchdog cause (the audio interrupt hang worker) and a cause this build has never seen
        CHECK(crashreport::format(sample(crashreport::kCauseWdog), b, t, sizeof t) > 0 && std::strstr(t, "cause 0xfa17d09e watchdog\n"));
        CHECK(crashreport::format(sample(0xFA17BEEF), b, t, sizeof t) > 0 && std::strstr(t, "cause 0xfa17beef unknown\n"));
        // a record without the extra part (the 24 B record of F1 alone)
        crashreport::Record r = sample(crashreport::kCauseFault);
        r.haveExtra = false;
        CHECK(crashreport::format(r, b, t, sizeof t) > 0 && std::strstr(t, "extra not kept\n") && std::strstr(t, "cfsr "));
    }

    // written once: the first boot writes crash-1.txt and the notice, the second boot finds the record acknowledged
    {
        MemFs fs;
        Source src;
        src.rec = sample(crashreport::kCauseFault);
        src.valid = true;
        CHECK(crashreport::bootReport(&fs, b, src));
        CHECK(fs.files.size() == 1 && fs.files.count("/Crash/crash-1.txt") == 1);
        CHECK(fs.files["/Crash/crash-1.txt"].find("project My Song 7\n") != std::string::npos);
        char l1[crashreport::kNoticeLen], l2[crashreport::kNoticeLen];
        CHECK(crashreport::takeNotice(l1, sizeof l1, l2, sizeof l2));
        CHECK(std::strcmp(l1, "Crash report saved") == 0 && std::strcmp(l2, "Crash/crash-1.txt") == 0);
        CHECK(!crashreport::takeNotice(l1, sizeof l1, l2, sizeof l2)); // once
        CHECK(!crashreport::dismissOnKey());                         // not shown yet
        crashreport::noticeShown();
        CHECK(crashreport::dismissOnKey() && !crashreport::dismissOnKey()); // any key, once
        CHECK(!crashreport::bootReport(&fs, b, src));                // the next boot: nothing again
        CHECK(fs.files.size() == 1);
    }

    // a card that cannot be written keeps the record, the next boot writes it
    {
        MemFs fs;
        Source src;
        src.rec = sample(crashreport::kCauseFault);
        src.valid = true;
        fs.failOpen = true;
        CHECK(!crashreport::bootReport(&fs, b, src) && src.valid && fs.files.empty());
        fs.failOpen = false;
        CHECK(crashreport::bootReport(&fs, b, src) && !src.valid && fs.files.size() == 1);
    }

    // the folder keeps 20 files: numbers go on counting, the oldest are removed, other files stay
    {
        MemFs fs;
        fs.files["/Crash/readme.txt"] = "keep";
        Source src;
        char name[24];
        for (int i = 1; i <= 25; i++)
        {
            src.rec = sample(crashreport::kCauseFault);
            src.rec.uptimeMs = uint32_t(i);
            src.valid = true;
            CHECK(crashreport::bootReport(&fs, b, src));
        }
        int crash = 0;
        for (auto& kv : fs.files)
        {
            crash += kv.first.find("/Crash/crash-") == 0;
        }
        CHECK(crash == crashreport::kMaxFiles);
        CHECK(fs.files.count("/Crash/readme.txt") == 1);
        CHECK(fs.files.count("/Crash/crash-25.txt") == 1 && fs.files.count("/Crash/crash-6.txt") == 1);
        CHECK(fs.files.count("/Crash/crash-5.txt") == 0 && fs.files.count("/Crash/crash-1.txt") == 0);
        CHECK(fs.files["/Crash/crash-25.txt"].find("uptime_ms 25\n") != std::string::npos);
        (void)name;
    }
    std::printf("crash_report_test: OK\n");
    return 0;
}
