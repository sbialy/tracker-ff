#pragma once
// I2C bus recovery (NXP UM10204 section 3.1.16 "bus clear"): a slave that lost a clock edge can hold SDA low for ever. The master
// clocks SCL until the slave lets go of SDA (at most 9 times, one per data bit plus the ack), then makes a STOP so every slave
// leaves its transfer state, and reports whether SDA is high at the end. Header only, so the host test drives the same text with a
// fake bus (synth-open/tools/og_hw_hardening). Io supplies the pins:
//   sclLow() sclRelease() sdaLow() sdaRelease()   open drain style: release lets the pull up (or the slave) decide
//   bool sclRead() bool sdaRead()                 level on the pin
//   delayHalf()                                   half a clock period (about 5 us)
#include <stdint.h>

struct I2cRecoveryResult
{
    uint8_t clocks;     // SCL pulses sent before SDA came free (0 when it was free on entry)
    bool sdaReleased;   // SDA read high after the STOP
};

constexpr int kI2cRecoveryMaxClocks = 9;
constexpr int kI2cRecoveryStretchPolls = 100;   // SCL held low by a stretching slave: 100 half periods, then clock on

template <class Io>
I2cRecoveryResult i2cBusRecover(Io& io)
{
    I2cRecoveryResult r = { 0, false };
    io.sdaRelease();
    io.sclRelease();
    io.delayHalf();
    while (r.clocks < kI2cRecoveryMaxClocks && !io.sdaRead())
    {
        io.sclLow();
        io.delayHalf();
        io.sclRelease();
        // a slave may stretch the clock: wait for SCL to rise, bounded
        for (int i = 0; i < kI2cRecoveryStretchPolls && !io.sclRead(); i++)
        {
            io.delayHalf();
        }
        io.delayHalf();
        r.clocks++;
    }
    // STOP: SDA rises while SCL is high
    io.sclLow();
    io.delayHalf();
    io.sdaLow();
    io.delayHalf();
    io.sclRelease();
    io.delayHalf();
    io.sdaRelease();
    io.delayHalf();
    r.sdaReleased = io.sdaRead();
    return r;
}
