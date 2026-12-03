#include "i2cBusControllerNXP.h"
#include "HwHealth.h"
#include "I2cBusRecovery.h"
#include "TimeControl.h"
#include "fsl_gpio.h"
#include "fsl_iomuxc.h"
#include "fsl_lpi2c.h"
#include "math.h"
#include "peripherals.h"

namespace
{
// Bus recovery (I2cBusRecovery.h) on a GPIO pair: pins to GPIO, output register 0, the direction bit pulls low or lets go, the pad
// pull up and a stretching slave decide the high level. The caller gives the pins back to the controller afterwards.
struct GpioBusIo
{
    GPIO_Type* gpio;
    uint32_t sclMask;
    uint32_t sdaMask;
    void sclLow() { gpio->GDIR |= sclMask; }
    void sclRelease() { gpio->GDIR &= ~sclMask; }
    void sdaLow() { gpio->GDIR |= sdaMask; }
    void sdaRelease() { gpio->GDIR &= ~sdaMask; }
    bool sclRead() { return (gpio->PSR & sclMask) != 0; }
    bool sdaRead() { return (gpio->PSR & sdaMask) != 0; }
    void delayHalf() { timeControl.delayMicroseconds(5); }
};

void recoverGpioPair(GPIO_Type* gpio, uint32_t sclPin, uint32_t sdaPin)
{
    GpioBusIo io = { gpio, 1u << sclPin, 1u << sdaPin };
    gpio->DR &= ~(io.sclMask | io.sdaMask);
    gpio->GDIR &= ~(io.sclMask | io.sdaMask);
    const I2cRecoveryResult r = i2cBusRecover(io);
    HwHealth& h = hwHealth();
    h.i2cUnblock = h.i2cUnblock + 1;
    if (!r.sdaReleased) h.i2cStuck = h.i2cStuck + 1;
}
} // namespace

void I2cBusControllerImplBase::setTimeout(uint32_t timeoutUs)
{
    this->timeoutUs = timeoutUs;

    // timeout is set by project definition I2C_RETRY_TIMES not to modify i2c library
}

bool I2cBusControllerImplBase::isBusIdle()
{
    assert(baseAddr != nullptr);
    return !(LPI2C_MasterGetStatusFlags((LPI2C_Type*)baseAddr) &
             _lpi2c_master_flags::kLPI2C_MasterBusBusyFlag);
}

I2cBusController::OperationResult I2cBusControllerImplBase::sendData(uint8_t slaveAddress,
                                                                     uint32_t reg,
                                                                     uint32_t regSize,
                                                                     void* data,
                                                                     uint32_t dataSize)
{
    lpi2c_master_transfer_t masterXfer;
    memset(&masterXfer, 0, sizeof(masterXfer));

    masterXfer.slaveAddress = slaveAddress;
    masterXfer.direction = kLPI2C_Write;
    masterXfer.subaddress = reg;
    masterXfer.subaddressSize = regSize;
    masterXfer.data = data;
    masterXfer.dataSize = dataSize;
    masterXfer.flags = kLPI2C_TransferDefaultFlag;

    assert(baseAddr != nullptr);

    OperationResult result =
      LPI2C_MasterTransferBlocking((LPI2C_Type*)baseAddr, &masterXfer) == kStatus_Success
        ? OperationResult::kOK
        : OperationResult::kError;

    return result;
}

I2cBusController::OperationResult I2cBusControllerImplBase::receiveData(uint8_t slaveAddress,
                                                                        uint32_t reg,
                                                                        uint32_t regSize,
                                                                        void* data,
                                                                        uint32_t dataSize)
{
    lpi2c_master_transfer_t masterXfer;
    memset(&masterXfer, 0, sizeof(masterXfer));
    masterXfer.slaveAddress = slaveAddress;
    masterXfer.direction = kLPI2C_Read;
    masterXfer.subaddress = reg;
    masterXfer.subaddressSize = regSize;
    masterXfer.data = data;
    masterXfer.dataSize = dataSize;
    masterXfer.flags = kLPI2C_TransferDefaultFlag;

    assert(baseAddr != nullptr);

    return LPI2C_MasterTransferBlocking((LPI2C_Type*)baseAddr, &masterXfer) == kStatus_Success
             ? OperationResult::kOK
             : OperationResult::kError;
}

void I2cBusControllerImpl4::init()
{
    baseAddr = (void*)LPI2C4;
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_12_LPI2C4_SCL, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_13_LPI2C4_SDA, 1U);

    LPI2C_MasterInit(LPI2C4_PERIPHERAL, &LPI2C4_masterConfig, LPI2C4_CLOCK_FREQ);

    LPI2C4_PERIPHERAL->MCCR0 = LPI2C_MCCR0_CLKHI(0x02) | LPI2C_MCCR0_CLKLO(0x0B) |
                               LPI2C_MCCR0_SETHOLD(0x04) | LPI2C_MCCR0_DATAVD(0x02);
}

void I2cBusControllerImpl4::unblockBus()
{
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_12_GPIO1_IO12, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_13_GPIO1_IO13, 1U);
    recoverGpioPair(GPIO1, 12, 13);
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_12_LPI2C4_SCL, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_AD_B0_13_LPI2C4_SDA, 1U);
}

void I2cBusControllerImpl2::init()
{
    baseAddr = (void*)LPI2C2;
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_04_LPI2C2_SCL, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_05_LPI2C2_SDA, 1U);

    LPI2C_MasterInit(LPI2C2_PERIPHERAL, &LPI2C2_masterConfig, LPI2C2_CLOCK_FREQ);

    // Values from reference manual IMXRT1050 - LPI2C Example Timing Configurations - for 8 MHz
    // input clock and 400 kbps baund rate. Values calculated by lpi2c library are different and it
    // doesn't work.

    LPI2C2_PERIPHERAL->MCCR0 = LPI2C_MCCR0_CLKHI(0x02) | LPI2C_MCCR0_CLKLO(0x0B) |
                               LPI2C_MCCR0_SETHOLD(0x04) | LPI2C_MCCR0_DATAVD(0x02);
}

void I2cBusControllerImpl2::unblockBus()
{
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_04_GPIO2_IO04, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_05_GPIO2_IO05, 1U);
    recoverGpioPair(GPIO2, 4, 5);
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_04_LPI2C2_SCL, 1U);
    IOMUXC_SetPinMux(IOMUXC_GPIO_B0_05_LPI2C2_SDA, 1U);
}

I2cBusControllerImpl4 i2cBusControllerNXP4;
I2cBusControllerImpl2 i2cBusControllerNXP2;
