#pragma once
// FT812 bring-up waits with a deadline. The chip answers REG_ID with 0x7C and REG_CPURESET with 0 once its internal boot is done. The
// old code polled both up to 0xFFFF times with a 20 ms delay (22 minutes each) and then went on with a dead chip. Here every wait is
// 17 reads over 320 ms. The number is not from a measurement: the original code comment in MCU_Layer.cpp asks for "at least
// 300 ms" after the ACTIVE command, 320 ms is the first multiple of the 20 ms poll step above it, and the moth firmware bounds the
// same wait at 1 s per attempt. The datasheet is not in this tree, so the figure has to be checked on a real unit (a unit that
// answers late shows ftFailed > 0 on the /.develop page). A unit that answers at the first read costs no extra time, the same as
// before. A failed attempt cycles PD# and starts again, kAttempts times. Worst case with a dead panel: 3 x (80 + 320) ms =
// 1.2 s (a wait that passes costs nothing, so only one of the two can run out), the old code sat for 22 minutes per wait. Header only, the host test (synth-open/tools/og_hw_hardening) runs this text
// against a fake chip. Chip supplies:
//   void powerCycle()  PD# low/high with the settle delays, then
//   void wake()        the ACTIVE command
//   uint8_t readId()   REG_ID,  uint8_t readCpuReset()  REG_CPURESET,  void delayStep()  kStepMs
#include <stdint.h>

namespace ft_boot
{
constexpr int kStepMs = 20;
constexpr int kPolls = 17;    // 17 reads with 16 x 20 ms = 320 ms between them, per wait
constexpr int kAttempts = 3;
constexpr uint8_t kIdOk = 0x7C;

enum Err : uint8_t
{
    kOk = 0,
    kIdTimeout = 1,
    kCpuResetTimeout = 2,
};

// one wait, 0 ok. The first read happens before any delay.
template <class Chip>
Err waitReady(Chip& chip)
{
    int n = 0;
    while (chip.readId() != kIdOk)
    {
        if (++n >= kPolls) return kIdTimeout;
        chip.delayStep();
    }
    n = 0;
    while (chip.readCpuReset() != 0x00)
    {
        if (++n >= kPolls) return kCpuResetTimeout;
        chip.delayStep();
    }
    return kOk;
}

struct Result
{
    uint8_t tries;     // attempts made
    uint8_t failed;    // attempts that did not get ready
    Err lastErr;       // of the last failed attempt, kOk when none failed
    bool ready;        // the last attempt got ready
};

template <class Chip>
Result bringUp(Chip& chip)
{
    Result r = { 0, 0, kOk, false };
    while (r.tries < kAttempts && !r.ready)
    {
        r.tries++;
        chip.powerCycle();
        chip.wake();
        const Err e = waitReady(chip);
        if (e == kOk)
        {
            r.ready = true;
        }
        else
        {
            r.failed++;
            r.lastErr = e;
        }
    }
    return r;
}
} // namespace ft_boot
