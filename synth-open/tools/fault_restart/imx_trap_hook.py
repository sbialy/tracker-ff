# test-only hook (Renode), Tracker+ and Mini: one shot at the entry of TrackerImpl::update(). Fills the I2S output buffer with a loud square
# wave (the two blocks a dead CPU would replay), then forces a trap: PC = a udf instruction of the image. UsageFault is not enabled, so it
# escalates to the HardFault. Variables set by the resc line: HA, RING (i2s_tx_buffer), RINGWORDS, UDF, TAG.
from Antmicro.Renode.Logging import Logger, LogLevel
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Peripherals.CPU import RegisterValue
vt = EmulationManager.Instance.CurrentEmulation.MasterTimeSource.ElapsedVirtualTime.TotalSeconds
self.RemoveHooksAt(HA)
b = self.Bus
for i in range(RINGWORDS):
    b.WriteDoubleWord(RING + 4 * i, 0x4E20B1E0 if (i // 16) % 2 == 0 else 0xB1E04E20)   # +-20000 / -+20000 halfwords
self.PC = RegisterValue.Create(UDF | 1, 32)
Logger.Log(LogLevel.Error, 'TRAPHOOK %s virt=%f' % (TAG, vt))
