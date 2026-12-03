#!/usr/bin/env python3
"""verdict.py <rundir> : the fault restart row on one Renode run (run_one.sh output dir). Prints one line per check and PASS or FAIL.
Checks: the trap hook fired twice, exactly one restart (ResetHandler twice, fault_isr twice), the output is silent after a trap
(loud frames of the WAV, a dead CPU replays its ring for ever), audio is back after the restart, and after the second trap the
unit stays halted (no more I2S samples, no third boot)."""
import re, struct, sys, wave
d = sys.argv[1]
log = open(d + '/renode.log', errors='replace').read()
def count(pat): return len(re.findall(pat, log))
resets = count(r'HIT ResetHandler')
faults = count(r'HIT fault_isr')
traps = re.findall(r'TRAPHOOK (\w+)', log)
status = [int(x) for x in re.findall(r'i2s tx samples=(\d+)', log)]
w = wave.open(d + '/out.wav'); n = w.getnframes(); s = struct.unpack('<%dh' % (n * 2), w.readframes(n))
loud = sum(1 for i in range(0, len(s), 2) if abs(s[i]) >= 15000)
rows = []
def chk(name, ok, detail): rows.append((name, ok, detail))
chk('trap hook fired twice', traps == ['trap1', 'trap2'], str(traps))
chk('one restart (ResetHandler 2x)', resets == 2, 'ResetHandler hits %d' % resets)
chk('fault_isr entered twice, no loop', faults == 2, 'fault_isr hits %d' % faults)
chk('silent after a trap (loud frames <= 2048)', loud <= 2048, 'loud frames %d of %d' % (loud, n))
if len(status) >= 5:
    chk('audio back after the restart', status[2] > status[1] + 1000, 'tx samples %d -> %d' % (status[1], status[2]))
    chk('halted after the second trap (no I2S samples)', status[4] == status[3], 'tx samples %d -> %d' % (status[3], status[4]))
else:
    chk('status lines', False, 'only %d' % len(status))
ok = all(r[1] for r in rows)
for name, o, det in rows: print('%s  %s: %s' % ('ok  ' if o else 'FAIL', name, det))
print('%s %s' % ('PASS' if ok else 'FAIL', d))
sys.exit(0 if ok else 1)
