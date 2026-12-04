// Host test of the two OG hardening helpers, run against fake hardware: ft_boot_wait.h (FT812 bring-up waits) and I2cBusRecovery.h (I2C bus
// clear). Both headers are the firmware text, included as is. Time is virtual (a delay adds to a counter), so the old 22 minute wait is
// measured in milliseconds of virtual time and the test itself takes no real time. The "legacy" functions are the pre-change loops copied
// from platforms/mk66 (FT812 MCU_Layer.cpp REG_ID / REG_CPURESET polls, i2cBusControllerNXP.cpp unblockBus), og_hw_hardening_test.sh checks
// the BASE commit still has the text they copy. NOT firmware.
#include "ft_boot_wait.h"
#include "I2cBusRecovery.h"

#include <cstdint>
#include <cstdio>
#include <vector>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// ------------------------------------------------------------------ FT812
struct FakeChip
{
    // the chip answers REG_ID with 0x7C from `idAfterMs` after the last PD# rising edge, CPURESET reads 0 from `cpuAfterMs`; -1 = never.
    // `powerCyclesToLive` = number of PD# cycles before it comes alive at all (0 = alive from the first one)
    int64_t idAfterMs = 0, cpuAfterMs = 0;
    int deadCycles = 0;
    int64_t now = 0, lastPd = 0;
    int cycles = 0, wakes = 0, reads = 0, stepDelays = 0;
    bool alive() const { return cycles > deadCycles; }
    void powerCycle() { cycles++; now += 80; lastPd = now; }
    void wake() { wakes++; }
    uint8_t readId() { reads++; return (alive() && idAfterMs >= 0 && now - lastPd >= idAfterMs) ? 0x7C : 0x00; }
    uint8_t readCpuReset() { reads++; return (alive() && cpuAfterMs >= 0 && now - lastPd >= cpuAfterMs) ? 0x00 : 0x01; }
    void delayStep() { now += 20; stepDelays++; }
};

// the old code (MCU_Layer.cpp before this change): power cycle once, ACTIVE, then the two polls, 0xFFFF passes of 20 ms each
static int64_t legacyInit(FakeChip& c, bool* gaveUp)
{
    c.powerCycle();
    c.wake();
    uint32_t timeout = 0;
    uint8_t ftID = c.readId();
    while (ftID != 0x7C)
    {
        ftID = c.readId();
        timeout++;
        if (timeout >= 0xFFFF) break;
        c.delayStep();
    }
    *gaveUp = timeout >= 0xFFFF;
    timeout = 0;
    while (c.readCpuReset() != 0x00)
    {
        timeout++;
        if (timeout >= 0xFFFF) { *gaveUp = true; break; }
        c.delayStep();
    }
    return c.now;
}

static void ftTests()
{
    // F1 healthy chip, answers at once: same time as before (80 ms of PD# cycling, no poll delay), 1 attempt
    { FakeChip a, b; bool gu; const int64_t old = legacyInit(a, &gu); const ft_boot::Result r = ft_boot::bringUp(b);
      CHECK(r.ready && r.tries == 1 && r.failed == 0, "F1 result");
      CHECK(b.now == old && b.now == 80, "F1 healthy boot time old %lld new %lld", (long long)old, (long long)b.now);
      std::printf("F1 healthy: old %lld ms, new %lld ms, attempts %d\n", (long long)old, (long long)b.now, r.tries); }
    // F2 chip that needs 100 ms after PD# (REG_ID) and 140 ms (CPURESET): same poll count as the old loops, no retry
    { FakeChip a, b; a.idAfterMs = b.idAfterMs = 100; a.cpuAfterMs = b.cpuAfterMs = 140; bool gu;
      const int64_t old = legacyInit(a, &gu); const ft_boot::Result r = ft_boot::bringUp(b);
      CHECK(r.ready && r.tries == 1, "F2 ready in one attempt");
      CHECK(b.now == old, "F2 slow chip: old %lld new %lld", (long long)old, (long long)b.now);
      std::printf("F2 late chip (100/140 ms): old %lld ms, new %lld ms, attempts %d\n", (long long)old, (long long)b.now, r.tries); }
    // F3 dead chip (REG_ID never 0x7C): THE HANG. old = 22 minutes virtual then continues, new = bounded
    { FakeChip a, b; a.idAfterMs = b.idAfterMs = -1; bool gu; const int64_t old = legacyInit(a, &gu);
      const ft_boot::Result r = ft_boot::bringUp(b);
      std::printf("F3 dead chip REG_ID: old %lld ms (%.1f min, gave up %d), new %lld ms, attempts %d failed %d err %d\n", (long long)old, old / 60000.0, gu,
                  (long long)b.now, r.tries, r.failed, (int)r.lastErr);
      CHECK(old > 20 * 60 * 1000, "F3 the old code should wait over 20 minutes, got %lld ms", (long long)old);
      CHECK(!r.ready && r.tries == 3 && r.failed == 3 && r.lastErr == ft_boot::kIdTimeout, "F3 result");
      CHECK(b.now < 1300, "F3 new boot time %lld ms must stay under 1.3 s", (long long)b.now);
      CHECK(b.cycles == 3 && b.wakes == 3, "F3 3 PD# cycles + ACTIVE"); }
    // F4 REG_ID fine but CPURESET stuck at 1
    { FakeChip b; b.cpuAfterMs = -1; const ft_boot::Result r = ft_boot::bringUp(b);
      CHECK(!r.ready && r.failed == 3 && r.lastErr == ft_boot::kCpuResetTimeout, "F4 result");
      CHECK(b.now < 1300, "F4 time %lld", (long long)b.now);
      std::printf("F4 CPURESET stuck: new %lld ms, attempts %d err %d\n", (long long)b.now, r.tries, (int)r.lastErr); }
    // F5 chip wakes only after the second PD# cycle: attempt 2 recovers it, failed counted once
    { FakeChip b; b.deadCycles = 1; const ft_boot::Result r = ft_boot::bringUp(b);
      CHECK(r.ready && r.tries == 2 && r.failed == 1 && r.lastErr == ft_boot::kIdTimeout, "F5 result tries %d failed %d", r.tries, r.failed);
      std::printf("F5 wakes on 2nd cycle: ready %d attempts %d failed %d, %lld ms\n", r.ready, r.tries, r.failed, (long long)b.now); }
    // F6 chip answering 300 ms late (the original comment's margin) is still inside one attempt
    { FakeChip b; b.idAfterMs = 320; b.cpuAfterMs = 320; const ft_boot::Result r = ft_boot::bringUp(b);
      CHECK(r.ready && r.tries == 1, "F6 320 ms late chip, one attempt");
      std::printf("F6 320 ms late: attempts %d, %lld ms\n", r.tries, (long long)b.now); }
}

// ------------------------------------------------------------------ I2C
// Fake bus. A "stuck slave" holds SDA low until it has seen `needClocks` valid SCL pulses (counted at the falling edge, high and low phases of at least 0.5 us, like the
// 50 ns glitch filter and the 0.6 us tHIGH / 1.3 us tLOW of a real part would demand). `stretch` keeps SCL low that many polls after release.
struct FakeBus
{
    int needClocks = 0;
    bool neverRelease = false;
    int stretchPolls = 0;
    // pin state
    bool masterSclLow = false, masterSdaLow = false;
    // time in ns
    int64_t t = 0;
    int64_t sclChange = 0;
    bool sclPrev = true;
    int validClocks = 0;
    int stretchLeft = 0;
    std::vector<int> events;   // 1 SCL rise, 2 SCL fall, 3 SDA rise, 4 SDA fall, with SCL level at the time encoded by tests
    bool sdaPrev = true;
    bool stopSeen = false;
    int sclReads = 0, sdaReads = 0;

    bool slaveHoldsSda() const { return neverRelease || validClocks < needClocks; }
    bool sclLevel() { return !masterSclLow && stretchLeft <= 0; }
    bool sdaLevel() { return !masterSdaLow && !slaveHoldsSda(); }
    void update()
    {
        const bool scl = sclLevel();
        if (scl != sclPrev)
        {
            const int64_t width = t - sclChange;   // how long the level that just ended lasted
            if (scl) lowOk = width >= 500;                                  // rising edge: the low phase was long enough
            else if (width >= 500 && lowOk) validClocks++;                  // falling edge: the slave counts a clock, after a long enough high phase
            sclChange = t;
            sclPrev = scl;
        }
        const bool sda = sdaLevel();
        if (sda != sdaPrev)
        {
            if (sda && scl && !slaveHoldsSda()) stopSeen = true;   // SDA rising while SCL high, driven by the master
            sdaPrev = sda;
        }
    }
    bool lowOk = true;
    // Io
    void sclLow() { masterSclLow = true; update(); }
    void sclRelease() { const bool was = masterSclLow; masterSclLow = false; if (was && stretchPolls) stretchLeft = stretchPolls; update(); }
    void sdaLow() { masterSdaLow = true; update(); }
    void sdaRelease() { masterSdaLow = false; update(); }
    bool sclRead() { sclReads++; if (stretchLeft > 0) stretchLeft--; update(); return sclLevel(); }
    bool sdaRead() { sdaReads++; update(); return sdaLevel(); }
    void delayHalf() { t += 5000; update(); }
};

// the old unblockBus: SCL push pull, 16 writes bit & 1 back to back, SDA never read, no STOP, no delay
struct LegacyResult { int edges; bool readSda; };
static void legacyUnblock(FakeBus& b)
{
    for (int bit = 0; bit < 16; bit++)
    {
        if (bit & 1) { b.masterSclLow = false; } else { b.masterSclLow = true; }
        b.t += 20;   // two GPIO register writes in a row, about 20 ns apart at 180 MHz
        b.update();
    }
}

static void i2cTests()
{
    // I1 the old 16 edges, 20 ns apart: a slave that needs 3 clocks stays stuck
    { FakeBus b; b.needClocks = 3; legacyUnblock(b);
      CHECK(b.validClocks == 0 && b.slaveHoldsSda(), "I1 old code: valid clocks %d (expected 0, edges are 20 ns wide)", b.validClocks);
      std::printf("I1 old unblock vs slave needing 3 clocks: valid clocks %d, SDA still low %d\n", b.validClocks, b.slaveHoldsSda()); }
    // I2 new routine against slaves needing 0..9 clocks
    for (int need = 0; need <= 9; need++)
    {
        FakeBus b; b.needClocks = need; const I2cRecoveryResult r = i2cBusRecover(b);
        CHECK(r.sdaReleased, "I2 need %d: SDA not released", need);
        CHECK(r.clocks == need, "I2 need %d: sent %d clocks, must stop once SDA is high", need, r.clocks);
        CHECK(b.stopSeen, "I2 need %d: no STOP seen", need);
        CHECK(b.validClocks >= need, "I2 need %d: the slave saw %d valid clocks", need, b.validClocks);
    }
    std::printf("I2 slaves needing 0..9 clocks: released, clocks == needed, STOP after each\n");
    // I3 a slave that never lets go: 9 clocks, then reports stuck
    { FakeBus b; b.neverRelease = true; const I2cRecoveryResult r = i2cBusRecover(b);
      CHECK(!r.sdaReleased && r.clocks == 9, "I3 stuck: released %d clocks %d", r.sdaReleased, r.clocks);
      std::printf("I3 hard stuck slave: clocks %d, sdaReleased %d, virtual time %lld us\n", r.clocks, r.sdaReleased, (long long)(b.t / 1000)); }
    // I4 clock stretching (SCL held low 7 polls after each release) does not break it
    { FakeBus b; b.needClocks = 4; b.stretchPolls = 7; const I2cRecoveryResult r = i2cBusRecover(b);
      CHECK(r.sdaReleased && r.clocks == 4, "I4 stretch: released %d clocks %d", r.sdaReleased, r.clocks); }
    // I5 free bus: no clock, one STOP, cheap (5 half periods = 25 us)
    { FakeBus b; const I2cRecoveryResult r = i2cBusRecover(b);
      CHECK(r.sdaReleased && r.clocks == 0 && b.t <= 40000, "I5 free bus: clocks %d time %lld ns", r.clocks, (long long)b.t);
      std::printf("I5 free bus: clocks %d, %lld us\n", r.clocks, (long long)(b.t / 1000)); }
    // I6 a slave that stretches the clock for ever: bounded (100 polls per clock, 9 clocks)
    { FakeBus b; b.neverRelease = true; b.stretchPolls = 1000000; const I2cRecoveryResult r = i2cBusRecover(b);
      CHECK(!r.sdaReleased && b.t < 20000000, "I6 stuck stretch: time %lld us", (long long)(b.t / 1000));
      std::printf("I6 slave stretching for ever: gives up after %lld us virtual\n", (long long)(b.t / 1000)); }
}

int main()
{
    ftTests();
    i2cTests();
    std::printf(fails ? "RED %d failures\n" : "GREEN og_hw_hardening_test\n", fails);
    return fails ? 1 : 0;
}
