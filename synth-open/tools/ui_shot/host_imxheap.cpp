// Tracker+ / Mini heap model for ui_shot PLATFORM=IMX (the plus and mini sims and the pins built from them). Host only, NOT firmware.
//
// The unit: one newlib-nano heap in the DTCM, _pvHeapStart .. _pvHeapLimit (platforms/imx/linker/linkerScript.ld `_HeapSize`, 138,752 B
// on the 2.0.0 Plus and Mini images), shared by the core (operator new and malloc of core/ and synth-open/) and the closed libPolySynth.
// The image's malloc (platforms/imx/source/PlatformTrackerIMX.cpp) is a wrapper over _malloc_r that spins in while(1) when _malloc_r
// returns null once enableMallocCheck is set (right after Tracker::init), so `new (std::nothrow)` never returns null on the unit: a heap
// that has no block large enough is a silent freeze (Round 4 of poly-engine-scroll-freeze, Synth::attachCardEngine).
//
// This file serves both sides from ONE model of that heap:
//  - the core's allocations (host_heapmodel.cpp classifies the caller, host stand-ins stay on the system heap uncounted), charged at the
//    unit's size (see charge() below) and backed by a host shadow block,
//  - the closed lib's allocations: host_plusproxy.cpp hooks _malloc_r, _free_r, _realloc_r and _malloc_usable_size_r of the guest and
//    serves them here, the model's addresses ARE the guest addresses (the region sits at the guest's `end`).
// The allocator is the GCC 10.3 (newlib 4.1) nano-mallocr the image links (-specs=nano.specs, checked by disassembly of
// thumb/v7e-m+dp/hard/libc_nano.a): request align4(n) + 8, at least 12; first fit over an address ordered free list, a split hands out the
// LOWER part and keeps the rest free; no fit -> sbrk at the break (a new chunk, no merge with a free tail); sbrk refused -> the last free
// chunk is grown if it ends at the break (and stays on the free list, as 4.1 does); free inserts in address order and merges both
// neighbours; realloc keeps the block when it still fits; the user pointer is align8(chunk + 4).
//
// Environment (all optional):
//   UISHOT_HEAP=host            the model off (the system heap, the old behaviour). Off with SAN= builds too.
//   UISHOT_IMX_HEAP_MAP=FILE    the image's map (imx.map of make mini or plus): _pvHeapStart and _pvHeapLimit from it. Without it the size
//                               is the linker script's _HeapSize (Makefile -DUISHOT_IMX_HEAP_BYTES) and the start is 8 byte aligned
//                               (both 2.0.0 images: 0x20030a20 Mini, 0x200308a0 Plus).
//   UISHOT_IMX_HEAP_SCALE=P     percent charged for a host block below UISHOT_IMX_HEAP_EXACT bytes (the host is 64 bit: pointers,
//                               std::string, std::function are wider). Default 40: with Profiler::init modelled
//                               (host_heapmodel.cpp) 40 puts the idle free bytes of the Mini within 0.5 KB of the Renode probe (74,384 vs 73,936 B,
//                               largest 62,964 vs 62,372 B), 70 over-charged the live bytes by 8.4 KB (REPORT of poly-sim-imx-heap, Round 2).
//   UISHOT_IMX_HEAP_EXACT=N     blocks of N bytes and more are charged exactly (byte buffers: the 53,248 B .plg buffer). Default 512.
//   UISHOT_IMX_HEAP_TRACE=1     a `imxheap:` stats line on stderr every sim second the heap changed (free total, pieces, largest)
//   UISHOT_FREEZE_SECS=N        the stall watchdog: the main loop made no sim time progress for N wall seconds while the main thread kept
//                               the CPU busy (a spin, not a wait for the console): FREEZE verdict. Default 5, 0 = off. N is stretched by the
//                               machine load like the job timeout floor of run_tests.sh: max(1, load1 / cores), at most JOB_TIMEOUT_LOAD_CAP (6),
//                               taken again at every check. JOB_TIMEOUT_LOAD=0 keeps N as given.
// A FREEZE prints one verdict line on stderr and stdout and ends the process with exit code 86:
//   FREEZE: malloc guard, size N, free F, pieces P, largest L, caller A < B < C
//   FREEZE: main loop stopped for N s, backtrace A < B < C
//   FREEZE: heap corrupt, malloc N grew the last free chunk ...   (nano 4.1 hands a chunk out that stays on the free list)
//   FREEZE: heap free list broken (op N reads chunk X) ...        (a walk left the heap)
#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <mach/mach.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <new>
#include <vector>

#ifndef UISHOT_IMX_HEAP_BYTES
#define UISHOT_IMX_HEAP_BYTES 0
#endif

int hostHeapSites(char* out, size_t n);   // host_heapmodel.cpp

namespace imxheap
{
std::string firmwareBacktrace(int skip);   // host_heapmodel.cpp: the firmware frames of the current stack, demangled

namespace
{
constexpr uint32_t kNone = 0;   // a null chunk address (the heap never starts at 0)

struct Heap
{
    bool ready = false, on = false;
    uint32_t start = 0, limit = 0, brk = 0;   // brk: the sbrk break, start .. limit
    uint32_t freeHead = kNone;
    std::vector<uint32_t> meta;   // per 4 byte word of the region: the chunk words nano keeps in band (size at chunk, next at chunk + 4)
    size_t allocs = 0, frees = 0, nulls = 0, tailGrows = 0;
    int64_t guestLive = 0, guestPeak = 0;   // chunk bytes of the closed lib's live blocks
    int scalePct = 40;
    size_t exact = 512;
    bool trace = false;
};
// first use state: the firmware's static constructors allocate before this file's globals would be built
Heap& heapRef()
{
    static Heap* h = new (malloc(sizeof(Heap))) Heap();
    return *h;
}
#define g_h (heapRef())
std::vector<uint8_t>& liveRef()
{
    static std::vector<uint8_t>* v = new (malloc(sizeof(std::vector<uint8_t>))) std::vector<uint8_t>();
    return *v;
}
#define g_live (liveRef())   // a bit per 4 byte word: the user pointers handed out, a free of anything else is reported, not applied
// the audio thread renders the guest (its malloc hooks) while the main thread allocates
pthread_mutex_t g_mu = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
struct Lock
{
    Lock() { pthread_mutex_lock(&g_mu); }
    ~Lock() { pthread_mutex_unlock(&g_mu); }
};
bool liveTest(uint32_t p) { const uint32_t i = (p - g_h.start) >> 2; return (g_live[i >> 3] >> (i & 7)) & 1; }
void liveSet(uint32_t p, bool v) { const uint32_t i = (p - g_h.start) >> 2; if (v) g_live[i >> 3] |= uint8_t(1u << (i & 7)); else g_live[i >> 3] &= uint8_t(~(1u << (i & 7))); }
std::atomic<bool> g_armed { false };
std::atomic<uint64_t> g_beat { 0 };
pthread_t g_main;
uint32_t g_lastTraceKey = 0;

uint32_t& word(uint32_t a) { return g_h.meta[(a - g_h.start) >> 2]; }
uint32_t& csize(uint32_t c) { return word(c); }
uint32_t& cnext(uint32_t c) { return word(c + 4); }

bool readMap(const char* path, uint32_t* start, uint32_t* limit)
{
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[512];
    uint32_t s = 0, l = 0;
    while (fgets(line, sizeof line, f))
    {
        unsigned long long a;
        char name[128];
        if (sscanf(line, " 0x%llx %127s", &a, name) == 2)
        {
            if (!strcmp(name, "_pvHeapStart")) s = uint32_t(a);
            else if (!strcmp(name, "_pvHeapLimit")) l = uint32_t(a);
        }
    }
    fclose(f);
    if (!s || l <= s) return false;
    *start = s;
    *limit = l;
    return true;
}

void setup()
{
    if (g_h.ready) return;
    g_h.ready = true;
    const char* e = getenv("UISHOT_HEAP");
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
    e = "host";
#endif
#endif
    g_h.on = !(e && !strcmp(e, "host")) && UISHOT_IMX_HEAP_BYTES > 0;
    if (!g_h.on) return;
    uint32_t start = 0x20030a20u, limit = start + uint32_t(UISHOT_IMX_HEAP_BYTES);   // the start only sets the alignment (8)
    if (const char* m = getenv("UISHOT_IMX_HEAP_MAP"))
        if (!readMap(m, &start, &limit)) fprintf(stderr, "imxheap: no _pvHeapStart/_pvHeapLimit in %s, the linker script size is used\n", m);
    g_h.start = start;
    g_h.limit = limit;
    g_h.brk = start;
    g_h.meta.assign(((limit - start) >> 2) + 4, 0);
    g_live.assign((((limit - start) >> 2) + 8) / 8 + 1, 0);
    if (const char* s = getenv("UISHOT_IMX_HEAP_SCALE")) g_h.scalePct = atoi(s);
    if (const char* s = getenv("UISHOT_IMX_HEAP_EXACT")) g_h.exact = size_t(atol(s));
    g_h.trace = getenv("UISHOT_IMX_HEAP_TRACE") != nullptr;
}

[[noreturn]] void brokenList(const char* op, uint32_t at, uint32_t n);
[[noreturn]] void corruptTail(uint32_t n, uint32_t last, uint32_t more);
// a chunk address the walk may follow: inside the break, 4 aligned (the unit reads whatever the word says, a wild one bus faults)
bool okChunk(uint32_t r) { return r >= g_h.start && r + 12 <= g_h.brk && !(r & 3); }

uint32_t ptrOf(uint32_t c) { return (c + 4 + 7) & ~7u; }
uint32_t chunkOf(uint32_t p)
{
    // nano writes the negative pad at p - 4 when p != c + 4: the model knows it, pads are 0 or 4
    const uint32_t c = p - 4;
    return (word(c) & 0x80000000u) ? c + word(c) : c;
}

int32_t sbrk(uint32_t incr)
{
    if (g_h.brk + incr > g_h.limit) return -1;
    const uint32_t old = g_h.brk;
    g_h.brk += incr;
    return int32_t(old);
}

uint32_t place(uint32_t c)
{
    const uint32_t p = ptrOf(c);
    if (p != c + 4) word(p - 4) = uint32_t(int32_t(c) - int32_t(p - 4));   // the pad marker, negative
    else if (p - 4 != c) word(p - 4) = 0;
    return p;
}

uint32_t nanoMalloc(uint32_t n)
{
    uint32_t need = ((n + 3) & ~3u) + 8;
    if (need < 12) need = 12;
    if (need < n) return kNone;
    uint32_t prev = kNone;
    for (uint32_t r = g_h.freeHead; r != kNone; prev = r, r = cnext(r))
    {
        if (!okChunk(r)) brokenList("malloc", r, n);
        const int32_t rem = int32_t(csize(r)) - int32_t(need);
        if (rem < 0) continue;
        if (rem >= 12)
        {
            const uint32_t rest = r + need;
            csize(r) = need;
            csize(rest) = uint32_t(rem);
            cnext(rest) = cnext(r);
            if (prev == kNone) g_h.freeHead = rest;
            else cnext(prev) = rest;
        }
        else
        {
            if (prev == kNone) g_h.freeHead = cnext(r);
            else cnext(prev) = cnext(r);
        }
        return place(r);
    }
    const int32_t b = sbrk(need);   // the break is kept 4 aligned, as sbrk_aligned does
    if (b != -1)
    {
        csize(uint32_t(b)) = need;
        return place(uint32_t(b));
    }
    // sbrk refused: grow the last free chunk when it ends at the break (nano 4.1: it stays on the free list)
    uint32_t last = g_h.freeHead;
    if (last == kNone) return kNone;
    while (cnext(last) != kNone) last = cnext(last);
    if (last + csize(last) != g_h.brk) return kNone;
    uint32_t more = ((need + 3 - csize(last)) & ~3u) + 8;
    if (more < 12) more = 12;
    if (sbrk(more) == -1) return kNone;
    csize(last) += more;
    g_h.tailGrows++;
    const uint32_t p = place(last);
    fprintf(stderr, "imxheap: NOTE malloc(%u): sbrk refused, the last free chunk 0x%08x grew by %u and is handed out while it stays on the free list "
                    "(newlib 4.1 nano)%s\n", n, last, more, p != last + 4 ? ", its pointer pad overwrote the list's next word" : "");
    // on the unit the caller's data now covers the free list words of that chunk (the next word at chunk + 4 is the pad or the first user
    // word): the next walk follows a wild next (bus fault) or hands the same bytes out twice. The host shadow keeps the model's words
    // intact, so the model cannot follow the unit past this point: once the guard is armed it is the verdict
    if (g_armed.load()) corruptTail(n, last, more);
    return p;
}

void nanoFree(uint32_t p)
{
    if (!p) return;
    uint32_t c = chunkOf(p);
    uint32_t head = g_h.freeHead;
    if (head == kNone)
    {
        cnext(c) = kNone;
        g_h.freeHead = c;
        return;
    }
    if (head > c)
    {
        uint32_t nx = head;
        if (c + csize(c) == head)
        {
            csize(c) += csize(head);
            nx = cnext(head);
        }
        cnext(c) = nx;
        g_h.freeHead = c;
        return;
    }
    uint32_t q = head, nx = cnext(q);
    while (nx != kNone && nx <= c)
    {
        if (!okChunk(nx)) brokenList("free", nx, 0);
        q = nx;
        nx = cnext(nx);
    }
    if (q + csize(q) == c)
    {
        csize(q) += csize(c);
        if (nx != kNone && q + csize(q) == nx)
        {
            csize(q) += csize(nx);
            cnext(q) = cnext(nx);
        }
        return;
    }
    if (q + csize(q) > c) return;   // nano: a double free sets errno and returns
    if (nx != kNone && c + csize(c) == nx)
    {
        csize(c) += csize(nx);
        nx = cnext(nx);
    }
    cnext(c) = nx;
    cnext(q) = c;
}

// UISHOT_IMX_HEAP_CHECK=1: the free list is walked after every operation (ascending, inside the break, no overlap, no neighbours left
// unmerged), the first operation that breaks it is reported and the run aborts
bool checkOn()
{
    static const int c = getenv("UISHOT_IMX_HEAP_CHECK") ? 1 : 0;
    return c;
}
void check(const char* op, uint32_t a, uint32_t n)
{
    if (!checkOn()) return;
    uint32_t prevEnd = g_h.start, cnt = 0;
    for (uint32_t r = g_h.freeHead; r != kNone; r = cnext(r))
    {
        const bool bad = r < prevEnd || r < g_h.start || r + 12 > g_h.brk || csize(r) < 12 || r + csize(r) > g_h.brk || (r & 3) || (cnt && r == prevEnd) || ++cnt > 1000000;
        if (bad)
        {
            fprintf(stderr, "imxheap: CHECK failed after %s 0x%08x %u: chunk 0x%08x size %u prevEnd 0x%08x brk 0x%08x\n", op, a, n, r, csize(r), prevEnd, g_h.brk);
            abort();
        }
        prevEnd = r + csize(r);
    }
}

uint32_t usable(uint32_t p)
{
    const uint32_t c = chunkOf(p);
    return csize(c) - (p - c);
}
} // namespace

// ---- the public face ----------------------------------------------------------------------------------------------------------------
bool on()
{
    setup();
    return g_h.on;
}

uint32_t freeBytes()
{
    Lock lk;
    uint32_t f = 0;
    for (uint32_t r = g_h.freeHead; r != kNone && okChunk(r); r = cnext(r)) f += csize(r);
    return f;
}
uint32_t pieces()
{
    Lock lk;
    uint32_t n = 0;
    for (uint32_t r = g_h.freeHead; r != kNone && okChunk(r); r = cnext(r)) n++;
    return n;
}
uint32_t largest()
{
    Lock lk;
    uint32_t b = 0;
    for (uint32_t r = g_h.freeHead; r != kNone && okChunk(r); r = cnext(r)) b = csize(r) > b ? csize(r) : b;
    return b;
}
uint32_t sbrkUsed() { return g_h.brk - g_h.start; }
uint32_t room() { return g_h.limit - g_h.brk; }
uint32_t start() { return g_h.start; }
uint32_t limit() { return g_h.limit; }
bool armed() { return g_armed.load(); }

// what the unit's heap is charged for a host block of `size` bytes (the core is compiled 64 bit on the host)
size_t charge(size_t size)
{
    if (size >= g_h.exact) return size;
    const size_t c = size * size_t(g_h.scalePct) / 100;
    return c ? c : 1;
}

int report(char* out, size_t n)
{
    Lock lk;
    if (!on()) return snprintf(out, n, "model=off");
    return snprintf(out, n, "model=imx start=0x%08x size=%u sbrk=%u room=%u free=%u pieces=%u largest=%u allocs=%zu frees=%zu nulls=%zu armed=%d scale=%d exact=%zu",
                    g_h.start, g_h.limit - g_h.start, sbrkUsed(), room(), freeBytes(), pieces(), largest(), g_h.allocs, g_h.frees, g_h.nulls,
                    armed() ? 1 : 0, g_h.scalePct, g_h.exact);
}

[[noreturn]] void freeze(const std::string& line)
{
    fprintf(stderr, "%s\n", line.c_str());
    printf("%s\n", line.c_str());
    fflush(stderr);
    fflush(stdout);
    _exit(86);
}

// a free list word that points outside the heap: the unit's next malloc or free reads a wild address (bus fault, the unit stops)
namespace
{
[[noreturn]] void brokenList(const char* op, uint32_t at, uint32_t n)
{
    char b[256];
    snprintf(b, sizeof b, "FREEZE: heap free list broken (%s %u reads chunk 0x%08x), tail grows %zu, caller ", op, n, at, g_h.tailGrows);
    freeze(std::string(b) + firmwareBacktrace(2));
}
[[noreturn]] void corruptTail(uint32_t n, uint32_t last, uint32_t more)
{
    char b[320];
    snprintf(b, sizeof b, "FREEZE: heap corrupt, malloc %u grew the last free chunk 0x%08x by %u and handed it out while it stays on the free list "
                          "(newlib 4.1 nano), sbrk %u, caller ", n, last, more, g_h.brk - g_h.start);
    freeze(std::string(b) + firmwareBacktrace(3));
}
} // namespace

// the guard of the image's malloc: a null from _malloc_r with enableMallocCheck set spins for good
void onNull(size_t size, const std::string& caller)
{
    g_h.nulls++;
    if (!armed())
    {
        fprintf(stderr, "imxheap: malloc(%zu) returns null before the guard is armed: free %u, pieces %u, largest %u, caller %s\n", size,
                freeBytes(), pieces(), largest(), caller.c_str());
        return;
    }
    char b[256];
    snprintf(b, sizeof b, "FREEZE: malloc guard, size %zu, free %u, pieces %u, largest %u, sbrk %u, caller ", size, freeBytes(), pieces(), largest(),
             sbrkUsed());
    freeze(std::string(b) + caller);
}

uint32_t chunkBytes(uint32_t p) { return p ? csize(chunkOf(p)) : 0; }

uint32_t alloc(size_t size, bool guest)
{
    Lock lk;
    if (!on()) return kNone;
    g_h.allocs++;
    const uint32_t p = size > 0xfffffff0u ? kNone : nanoMalloc(uint32_t(size));
    if (p) liveSet(p, true);
    check("alloc", p, uint32_t(size));
    static const long logMin = getenv("UISHOT_IMX_HEAP_LOG") ? atol(getenv("UISHOT_IMX_HEAP_LOG")) : -1;
    if (logMin >= 0 && long(size) >= logMin)
        fprintf(stderr, "imxheap: %s alloc %zu at 0x%08x sbrk %u%s%s\n", guest ? "guest" : "core", size, p, sbrkUsed(), guest ? "" : " from ",
                guest ? "" : firmwareBacktrace(3).c_str());
    if (p && guest)
    {
        g_h.guestLive += chunkBytes(p);
        g_h.guestPeak = std::max(g_h.guestPeak, g_h.guestLive);
    }
    return p;
}

void release(uint32_t p, bool guest)
{
    Lock lk;
    if (!p || !on()) return;
    if (p < g_h.start || p >= g_h.limit || !liveTest(p))
    {
        static int bad;
        if (bad++ < 20) fprintf(stderr, "imxheap: %s free of 0x%08x, not a live block (ignored)%s%s\n", guest ? "guest" : "core", p, guest ? "" : ", caller ",
                                guest ? "" : firmwareBacktrace(2).c_str());
        return;
    }
    liveSet(p, false);
    g_h.frees++;
    if (guest) g_h.guestLive -= chunkBytes(p);
    const uint32_t cb = chunkBytes(p);
    nanoFree(p);
    check(guest ? "guest free" : "core free", p, cb);
}

// nano _realloc_r: null -> malloc, 0 -> free, still fits -> the same block, else malloc, copy (the caller does it) and free
uint32_t realloc(uint32_t p, size_t size, uint32_t* copyBytes)
{
    Lock lk;
    *copyBytes = 0;
    if (!p) return alloc(size, true);
    if (size == 0)
    {
        release(p, true);
        return kNone;
    }
    const uint32_t u = usable(p);
    if (u >= size) return p;
    const uint32_t q = alloc(size, true);
    if (!q) return kNone;
    *copyBytes = u < size ? u : uint32_t(size);
    return q;
}
uint32_t usableSize(uint32_t p)
{
    Lock lk;
    return p ? usable(p) : 0;
}

// ---- the guard's arming, the heartbeat and the stall watchdog --------------------------------------------------------------------------
namespace
{
uint64_t threadCpuUs(pthread_t t)
{
    thread_basic_info_data_t info;
    mach_msg_type_number_t cnt = THREAD_BASIC_INFO_COUNT;
    if (thread_info(pthread_mach_thread_np(t), THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &cnt) != KERN_SUCCESS) return 0;
    return uint64_t(info.user_time.seconds + info.system_time.seconds) * 1000000u + uint64_t(info.user_time.microseconds + info.system_time.microseconds);
}

// The factor of run_tests.sh job_timeout_load: max(1, load1 / cores), at most JOB_TIMEOUT_LOAD_CAP (default 6), JOB_TIMEOUT_LOAD=0 or an unreadable load: 1
double loadFactor()
{
    const char* off = getenv("JOB_TIMEOUT_LOAD");
    if (off && strcmp(off, "0") == 0) return 1.0;
    double cap = 6.0;
    if (const char* c = getenv("JOB_TIMEOUT_LOAD_CAP"))
    {
        char* end = nullptr;
        const double v = strtod(c, &end);
        cap = (end != c && *end == '\0' && v >= 1.0) ? v : 1.0;
    }
    double l[1];
    int ncpu = 0;
    size_t len = sizeof ncpu;
    if (getloadavg(l, 1) != 1 || sysctlbyname("hw.ncpu", &ncpu, &len, nullptr, 0) != 0 || ncpu <= 0) return 1.0;
    return std::max(1.0, std::min(cap, l[0] / ncpu));
}

std::atomic<int> g_stallSecs { 0 };
void onStallSignal(int)
{
    char b[128];
    snprintf(b, sizeof b, "FREEZE: main loop stopped for %d s (the main thread spins), backtrace ", g_stallSecs.load());
    freeze(std::string(b) + firmwareBacktrace(2));
}

void watchdog(int secs)
{
    uint64_t lastBeat = g_beat.load(), cpu0 = threadCpuUs(g_main);
    auto since = std::chrono::steady_clock::now();
    for (;;)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        const uint64_t b = g_beat.load();
        const auto now = std::chrono::steady_clock::now();
        if (b != lastBeat)
        {
            lastBeat = b;
            since = now;
            cpu0 = threadCpuUs(g_main);
            continue;
        }
        const double wall = std::chrono::duration<double>(now - since).count();
        if (wall < secs * loadFactor()) continue;
        const double cpu = double(threadCpuUs(g_main) - cpu0) / 1e6;
        if (cpu > 0.6 * wall)   // busy, not blocked in a read of the console
        {
            g_stallSecs = int(wall + 0.5);
            pthread_kill(g_main, SIGUSR2);
            std::this_thread::sleep_for(std::chrono::seconds(2));
            char b2[96];
            snprintf(b2, sizeof b2, "FREEZE: main loop stopped for %d s (the main thread spins), backtrace unavailable", int(wall + 0.5));
            freeze(b2);
        }
        since = now;   // blocked, idle: start over
        cpu0 = threadCpuUs(g_main);
    }
}
} // namespace

// hostp::advance (host_platform.cpp): every sim millisecond step of the main loop. The first one comes after Tracker::init returned (both
// drivers call init, then run the loop), where the image sets enableMallocCheck
void onAdvance(uint32_t nowMs, bool mainLoop)
{
    g_beat.fetch_add(1, std::memory_order_relaxed);
    if (!g_armed.load() && mainLoop)
    {
        g_armed = true;
        g_main = pthread_self();
        const char* s = getenv("UISHOT_FREEZE_SECS");
        const int secs = s ? atoi(s) : 5;
        if (secs > 0)
        {
            signal(SIGUSR2, onStallSignal);
            std::thread(watchdog, secs).detach();
        }
        if (on() && g_h.trace)
        {
            fprintf(stderr, "imxheap: guard armed at %u ms, sbrk %u free %u pieces %u largest %u\n", nowMs, sbrkUsed(), freeBytes(), pieces(), largest());
            static char sites[4096];
            hostHeapSites(sites, sizeof sites);
            fprintf(stderr, "imxheap: live core blocks by caller (charged B): %s\n", sites);
        }
    }
    if (g_h.trace && on() && nowMs % 100 == 0)
    {
        Lock lk;
        const uint32_t k = freeBytes() * 31u + pieces() * 7u + largest() + sbrkUsed();
        if (k != g_lastTraceKey)
        {
            g_lastTraceKey = k;
            fprintf(stderr, "imxheap: t %u ms sbrk %u free %u pieces %u largest %u guest %lld (peak %lld) core %lld allocs %zu\n", nowMs, sbrkUsed(), freeBytes(), pieces(),
                    largest(), (long long)g_h.guestLive, (long long)g_h.guestPeak, (long long)(sbrkUsed() - freeBytes() - g_h.guestLive), g_h.allocs);
        }
    }
}
} // namespace imxheap
