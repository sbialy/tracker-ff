# test-only (Renode): prints the fault record (6 words + the restart marker word) at FS. Variables: FS, TAG.
from Antmicro.Renode.Logging import Logger, LogLevel
b = self.Bus
Logger.Log(LogLevel.Error, 'RECORD %s %s' % (TAG, ' '.join('%08x' % b.ReadDoubleWord(FS + 4 * i) for i in range(7))))
