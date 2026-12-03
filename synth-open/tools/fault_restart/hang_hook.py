# test-only hook (Renode): one shot at the entry of updateBuffers(), which the audio interrupt calls. Fills the I2S output ring with a loud
# square wave (what a hung interrupt leaves the DMA to replay), then jumps into an endless `b .` of the image: the interrupt never returns.
# Variables set by the resc line: HA, RING, SPIN, TAG.
from Antmicro.Renode.Logging import Logger, LogLevel
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Peripherals.CPU import RegisterValue
vt = EmulationManager.Instance.CurrentEmulation.MasterTimeSource.ElapsedVirtualTime.TotalSeconds
self.RemoveHooksAt(HA)
b = self.Bus
for i in range(1024):
    b.WriteDoubleWord(RING + 4 * i, 0x4E20B1E0 if (i // 16) % 2 == 0 else 0xB1E04E20)
self.PC = RegisterValue.Create(SPIN | 1, 32)
Logger.Log(LogLevel.Error, 'HANGHOOK %s virt=%f' % (TAG, vt))
