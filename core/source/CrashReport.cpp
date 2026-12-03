#include "CrashReport.h"

#include "Platform.h"

#include <cstring>

#ifdef PLATFORM_IMX
#include "../synth/imx_scratch.h"
#endif

#ifdef CRASHREPORT_HOST
#define CR_SCRATCH
#else
#include "cr_section_macros.h"
#define CR_SCRATCH __NOINIT(EXTERNAL_RAM) // SDRAM, no static constructor: the work buffers of one boot step, not the stack (-Wstack-usage=512)
#endif

namespace crashreport
{
namespace
{
struct Out
{
    char* p;
    int cap;
    int n;
    bool over;
    void put(char c)
    {
        if (n + 1 < cap)
        {
            p[n++] = c;
        }
        else
        {
            over = true;
        }
    }
    void str(const char* s)
    {
        while (*s)
        {
            put(*s++);
        }
    }
    void dec(uint32_t v)
    {
        char t[10];
        int k = 0;
        do
        {
            t[k++] = char('0' + v % 10);
            v /= 10;
        } while (v);
        while (k)
        {
            put(t[--k]);
        }
    }
    void hex(uint32_t v)
    {
        put('0');
        put('x');
        for (int i = 28; i >= 0; i -= 4)
        {
            put("0123456789abcdef"[(v >> i) & 15]);
        }
    }
    void nl() { put('\n'); }
    void kv(const char* k, uint32_t v)
    {
        str(k);
        put(' ');
        hex(v);
        nl();
    }
};
} // namespace

const char* causeName(uint32_t cause)
{
    switch (cause)
    {
        case kCauseFault: return "fault";
        case kCauseWdog: return "watchdog";
        default: return nullptr;
    }
}

int format(const Record& r, const Build& b, char* out, int cap)
{
    Out o{ out, cap, 0, false };
    o.str("tracker-ff crash report 1\n");
    o.str("firmware ");
    o.str(b.version);
    o.nl();
    o.str("build ");
    o.str(b.tag);
    o.nl();
    o.str("device ");
    o.str(b.device);
    o.nl();
    o.str("cause ");
    o.hex(r.cause);
    if (const char* name = causeName(r.cause))
    {
        o.put(' ');
        o.str(name);
    }
    else
    {
        o.str(" unknown");
    }
    o.nl();
    o.kv("pc", r.pc);
    o.kv("lr", r.lr);
    o.kv("xpsr", r.xpsr);
    o.kv("cfsr", r.cfsr);
    if (r.haveExtra)
    {
        o.kv("hfsr", r.hfsr);
        o.kv("mmfar", r.mmfar);
        o.kv("bfar", r.bfar);
        o.kv("r0", r.r0);
        o.kv("r1", r.r1);
        o.kv("r2", r.r2);
        o.kv("r3", r.r3);
        o.kv("r12", r.r12);
        o.kv("frame", r.frame);
        o.str("uptime_ms ");
        o.dec(r.uptimeMs);
        o.nl();
        o.str("project ");
        for (int i = 0; i < kProjectLen && r.project[i]; i++)
        {
            const char c = r.project[i];
            o.put(c >= 32 && c < 127 ? c : '?');
        }
        o.nl();
        for (int i = 0; i < kParts; i++)
        {
            o.str("part");
            o.dec(uint32_t(i + 1));
            o.str(" engine ");
            if (r.engine[i] < 0)
            {
                o.put('-');
                o.dec(uint32_t(-r.engine[i]));
            }
            else
            {
                o.dec(uint32_t(r.engine[i]));
            }
            o.nl();
        }
        for (int i = 0; i < kStackWords; i++)
        {
            if (i % 4 == 0)
            {
                o.str(i == 0 ? "stack" : "\nstack");
            }
            o.put(' ');
            o.hex(r.stack[i]);
        }
        o.nl();
    }
    else
    {
        o.str("extra not kept\n");
    }
    if (o.over)
    {
        return 0;
    }
    out[o.n] = 0;
    return o.n;
}

namespace
{
// "crash-<n>.txt" -> n, 0 for any other name
uint32_t numberOf(const char* name)
{
    if (strncmp(name, "crash-", 6) != 0)
    {
        return 0;
    }
    uint32_t n = 0;
    const char* p = name + 6;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 9)
    {
        n = n * 10 + uint32_t(*p++ - '0');
        digits++;
    }
    return (digits > 0 && strcmp(p, ".txt") == 0) ? n : 0;
}

void pathOf(char* out, uint32_t n)
{
    Out o{ out, 40, 0, false };
    o.str("/Crash/crash-");
    o.dec(n);
    o.str(".txt");
    out[o.n] = 0;
}
} // namespace

namespace
{
constexpr int kList = 48;
struct Scratch
{
    char text[1024]; // a report is about 700 B, the 2 KB promise (kReportMax) is the upper bound
    char names[kList * 20];
    char* list[kList];
    uint32_t nums[kList];
};
#ifndef PLATFORM_IMX
CR_SCRATCH Scratch scratch;
#endif
} // namespace

int writeReport(::FileSystem* fs, const Record& r, const Build& b, char* name, int cap)
{
#ifdef PLATFORM_IMX
    // Tracker+ and Mini: the SDRAM is full to the last byte, so the work buffer is the list region of the SDRAM scratch (imx_scratch.h), held
    // for this call only (a boot step, the main loop). A refused lease keeps the record, the next boot tries again.
    static_assert(sizeof(Scratch) <= imxscratch::kListBytes, "the work buffer fits the list region");
    imxscratch::Lease lease(imxscratch::kList);
    if (lease.get() == nullptr)
    {
        return 0;
    }
    Scratch& scratch = *reinterpret_cast<Scratch*>(lease.get());
#endif
    char* const text = scratch.text;
    const int len = format(r, b, text, int(sizeof scratch.text));
    if (fs == nullptr || len <= 0)
    {
        return 0;
    }
    fs->mkdir(0, "/Crash");
    // what the folder holds: the highest number, and the oldest while it is over the cap
    char* const names = scratch.names;
    char** const list = scratch.list;
    int count = kList;
    fs->listDirContents(
      "/Crash", ::FileSystem::kFiles, [](const char* nm) { return numberOf(nm) != 0; }, names, int(sizeof scratch.names), 19, count, list);
    if (count < 0 || count > kList)
    {
        count = 0;
    }
    uint32_t* const nums = scratch.nums;
    uint32_t top = 0;
    for (int i = 0; i < count; i++)
    {
        nums[i] = numberOf(list[i]);
        if (nums[i] > top)
        {
            top = nums[i];
        }
    }
    // remove the oldest (smallest numbers) until the new file makes kMaxFiles
    while (count >= kMaxFiles)
    {
        int lo = 0;
        for (int i = 1; i < count; i++)
        {
            if (nums[i] < nums[lo])
            {
                lo = i;
            }
        }
        char path[40];
        pathOf(path, nums[lo]);
        fs->remove(path);
        nums[lo] = nums[--count];
    }
    const uint32_t n = top + 1;
    char path[40];
    pathOf(path, n);
    auto [ok, fh] = fs->openFile(path, ::FileSystem::kWriteCreateNew);
    if (!ok)
    {
        return 0;
    }
    const bool wrote = fs->writeFile(text, size_t(len), fh) == len;
    fs->closeFile(fh);
    if (!wrote)
    {
        return 0;
    }
    Out o{ name, cap, 0, false };
    o.str("crash-");
    o.dec(n);
    o.str(".txt");
    name[o.n] = 0;
    return int(n);
}

namespace
{
char noticeName[24];
bool noticePending = false;
bool noticeOnScreen = false;
} // namespace

__attribute__((noinline)) bool bootReport(::FileSystem* fs, const Build& b, RecordSource& src)
{
    Record rec;
    if (!src.take(rec))
    {
        return false;
    }
    const int n = writeReport(fs, rec, b, noticeName, int(sizeof noticeName));
    if (n == 0)
    {
        return false; // the record stays, the next boot tries again
    }
    src.ack(); // written once
    noticePending = true;
    return true;
}

bool takeNotice(char* line1, int cap1, char* line2, int cap2)
{
    if (!noticePending)
    {
        return false;
    }
    noticePending = false;
    Out a{ line1, cap1, 0, false };
    a.str("Crash report saved");
    line1[a.n] = 0;
    Out c{ line2, cap2, 0, false };
    c.str("Crash/");
    c.str(noticeName);
    line2[c.n] = 0;
    return true;
}

void noticeShown()
{
    noticeOnScreen = true;
}

bool dismissOnKey()
{
    if (!noticeOnScreen)
    {
        return false;
    }
    noticeOnScreen = false;
    return true;
}
} // namespace crashreport
