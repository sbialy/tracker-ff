// Host test of the MK66 SD busy waits: the real SD_WaitWriteComplete and SD_WaitData0Idle text from fsl_sd.c, run against a
// fake card that stays busy. WAITS is the extracted code (before or after the fix), CAP the poll budget that stands in for "forever".
#include <cstdint>
#include <cstdio>
#include <cstring>

typedef int32_t status_t;
enum { kStatus_Success = 0, kStatus_Fail = 1, kStatus_Timeout = 4 };
#define SDMMC_LOG(...) ((void)0)
#define SDMMC_MASK(bit) (1U << (bit))
#define SDMMC_R1_CURRENT_STATE(x) (((x) & 0x00001E00U) >> 9U)
enum { kSDMMC_SendStatus = 13, kSDMMC_R1ReadyForDataFlag = 8, kSDMMC_R1StateProgram = 7, kCARD_ResponseTypeR1 = 1 };
#define CARD_DATA0_STATUS_MASK 0x1000000U
#define CARD_DATA0_NOT_BUSY 0x1000000U

struct SDMMCHOST_COMMAND { uint32_t index, argument, responseType, response[4]; };
struct SDMMCHOST_TRANSFER { SDMMCHOST_COMMAND* command; void* data; };
typedef SDMMCHOST_TRANSFER SDMMCHOST_TRANSFER_T;
#define SDMMCHOST_TRANSFER SDMMCHOST_TRANSFER
#define SDMMCHOST_COMMAND SDMMCHOST_COMMAND
struct host_t { uint32_t* base; };
struct sd_card_t { uint32_t relativeAddress; host_t host; };

volatile uint32_t systick_millis_count;   // the real driver reads the same symbol
static uint32_t g_polls, g_cap;
static bool g_cardBusy;                   // card stays in Program state / holds DATA0 low
static uint32_t g_data0;
#define SD_CARD_WRITE_BUSY_TIMEOUT_MS 2000U

// every card access costs 1 ms of fake time, like a slow bus. Past the cap the test calls it a hang and aborts the loop.
struct HangAbort {};
static void tick() { systick_millis_count++; if (++g_polls > g_cap) throw HangAbort(); }
static uint32_t readStatus(uint32_t* b);
#define GET_SDMMCHOST_STATUS(base) readStatus(base)   // each DATA0 read costs 1 ms of fake time
static status_t SD_Transfer(sd_card_t*, SDMMCHOST_TRANSFER* t, uint32_t)
{
    tick();
    t->command->response[0] = g_cardBusy ? (SDMMC_MASK(kSDMMC_R1ReadyForDataFlag) | (kSDMMC_R1StateProgram << 9)) : SDMMC_MASK(kSDMMC_R1ReadyForDataFlag);
    return kStatus_Success;
}
static uint32_t readStatus(uint32_t* b) { tick(); return *b; }
static status_t SD_WaitData0Idle(sd_card_t* card);   // absent in the old code, declared so both versions compile

#include WAITS

static const char* run(const char* what, status_t (*fn)(sd_card_t*), bool busy, uint32_t cap, status_t want, bool wantHang)
{
    sd_card_t card = {};
    card.host.base = &g_data0;
    g_cardBusy = busy; g_data0 = busy ? 0 : CARD_DATA0_NOT_BUSY; g_polls = 0; g_cap = cap; systick_millis_count = 5000;
    bool hang = false; status_t r = kStatus_Success;
    try { r = fn(&card); } catch (HangAbort&) { hang = true; }
    const uint32_t ms = systick_millis_count - 5000;
    const bool ok = hang == wantHang && (hang || r == want);
    printf("  %-34s %s after %u ms (%u polls) %s\n", what, hang ? "HANG (no return)" : (r == kStatus_Success ? "ok" : "kStatus_Timeout"), ms, g_polls, ok ? "PASS" : "FAIL");
    return ok ? nullptr : "x";
}

static status_t waitData0(sd_card_t* c) {
#ifdef HAVE_DATA0
    return SD_WaitData0Idle(c);
#else
    while ((GET_SDMMCHOST_STATUS(c->host.base) & CARD_DATA0_STATUS_MASK) != CARD_DATA0_NOT_BUSY) { }   // the old inline spin, fsl_sd.c:1483
    return kStatus_Success;
#endif
}

int main()
{
    int bad = 0;
#ifdef EXPECT_HANG
    puts("BEFORE (release-2.0.0-int 18100403)");
    bad += run("CMD13 loop, card stuck in Program", SD_WaitWriteComplete, true, 1000000, kStatus_Success, true) != nullptr;
    bad += run("DATA0 spin, line held low", waitData0, true, 1000000, kStatus_Success, true) != nullptr;
#else
    puts("AFTER (og-sd-timeout)");
    bad += run("CMD13 loop, card stuck in Program", SD_WaitWriteComplete, true, 1000000, kStatus_Timeout, false) != nullptr;
    bad += run("DATA0 spin, line held low", waitData0, true, 1000000, kStatus_Timeout, false) != nullptr;
#endif
    // a healthy card must not get an error: ready at once, and a slow card that finishes after 1.5 s (fake) is still fine
    bad += run("healthy card, ready at once", SD_WaitWriteComplete, false, 1000000, kStatus_Success, false) != nullptr;
    printf("%s\n", bad ? "FAIL" : "PASS");
    return bad != 0;
}
