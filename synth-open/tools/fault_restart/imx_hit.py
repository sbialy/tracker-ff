# test-only hook (Renode): logs one line per entry of the hooked function. Variable set by the resc line: NAME. Does not remove itself.
from Antmicro.Renode.Logging import Logger, LogLevel
Logger.Log(LogLevel.Error, 'IHIT %s' % NAME)
