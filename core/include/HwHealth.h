#pragma once
// Hardware fault counters shown on the /.develop info page (Config screen, devMode): things the drivers used to swallow.
// Plain counters, no locks: every field has one writer context and the page only reads them. All start at 0 on power on.
//   ftTries    FT812 bring-up attempts of this boot (1 on a healthy unit), ftFailed attempts that never got REG_ID 0x7C or CPURESET 0
//   ftLastErr  0 ok, 1 REG_ID timeout, 2 CPURESET timeout (of the last failed attempt)
//   i2cUnblock bus recoveries run, i2cStuck of them that left SDA low (the slave still holds the bus)
//   codecWrFail SGTL5000 register writes that got no ack (any time), codecEnFail the same inside the enable sequence
//   i2sFef, i2sFwf  transmit FIFO error (underrun) and FIFO empty warning seen at a DMA interrupt (MK66 I2S0, platforms/mk66 output_i2s.cpp)
#include <stdint.h>

struct HwHealth
{
    volatile uint32_t ftTries;
    volatile uint32_t ftFailed;
    volatile uint32_t ftLastErr;
    volatile uint32_t i2cUnblock;
    volatile uint32_t i2cStuck;
    volatile uint32_t codecWrFail;
    volatile uint32_t codecEnFail;
    volatile uint32_t i2sFef;
    volatile uint32_t i2sFwf;
};

// zero initialised in .bss (no constructor, no guard)
inline HwHealth& hwHealth()
{
    static HwHealth h;
    return h;
}
