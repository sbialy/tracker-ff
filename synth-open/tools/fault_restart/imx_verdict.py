#!/usr/bin/env python3
"""imx_verdict.py <rundir> [fault|wdog|warm] : the fault restart row of Tracker+ and Mini on one Renode run (imx_run_one.sh output dir).
Checks: the cause fired twice, exactly one restart (ResetISR twice, the stop handler twice), the output is silent after a trap (loud frames
of the WAV: a dead CPU replays its buffer for ever), audio is back after the restart, after the second cause the unit stays halted (no more
I2S samples, no third boot), the record in .noinit RAM holds the cause magic with its check word, and the restart marker was taken once
(Mini only: Plus never calls readForceStartUp, it is TRACKER_MINI only in core/source/Tracker.cpp, so Plus has no marker to take).
warm (review 2.1 finding 8): a warm reset between the restart's boot and the second trap, so the second trap restarts once more (ResetISR
4x) and audio comes back after it, where the old rule halted. The variant comes from <rundir>/variant (imx_run_one.sh writes it) or the optional third argument plus|mini."""
import os, re, struct, sys, wave
d = sys.argv[1]
mode = sys.argv[2] if len(sys.argv) > 2 else 'fault'
variant = sys.argv[3] if len(sys.argv) > 3 else (open(d + '/variant').read().strip() if os.path.exists(d + '/variant') else 'mini')
log = open(d + '/renode.log', errors='replace').read()
def count(pat): return len(re.findall(pat, log))
resets = count(r'IHIT ResetISR')
stops = count(r'IHIT ffImxFault') if mode != 'wdog' else count(r'IHIT ffImxWdogTrip')
traps = re.findall(r'TRAPHOOK (\w+)', log)
status = [int(x) for x in re.findall(r'sai tx samples=(\d+)', log)]
magic = 0xFA17D09E if mode == 'wdog' else 0xFA17C0DE
rec = re.findall(r'RECORD end ((?:[0-9a-f]{8} ?){7})', log)
w = wave.open(d + '/out.wav'); n = w.getnframes(); s = struct.unpack('<%dh' % (n * 2), w.readframes(n))
loud = sum(1 for i in range(0, len(s), 2) if abs(s[i]) >= 15000)
rows = []
def chk(name, ok, detail): rows.append((name, ok, detail))
chk('cause fired twice', len(traps) == 2 or mode == 'wdog' and count(r'TRAPHOOK') == 2, str(traps))
if mode == 'warm':
    chk('two restarts and the warm reset (ResetISR 4x)', resets == 4, 'ResetISR hits %d' % resets)
else:
    chk('one restart (ResetISR 2x)', resets == 2, 'ResetISR hits %d' % resets)
chk('stop handler entered twice, no loop', stops == 2, 'stop handler hits %d' % stops)
if mode == 'warm':
    print('skip  restart marker taken once (Mini): every boot of the warm row asks it')
elif variant != 'plus':
    chk('restart marker taken once (Mini)', count(r'IHIT ffFaultRestartTake') in (1, 2), 'ffFaultRestartTake hits %d' % count(r'IHIT ffFaultRestartTake'))
else:
    print('skip  restart marker taken once (Mini): Plus has no readForceStartUp')
chk('silent after a trap (loud frames <= 2048)', loud <= 2048, 'loud frames %d of %d' % (loud, n))
if mode == 'warm' and len(status) >= 6:
    chk('audio back after the first restart', status[2] > status[1] + 1000, 'tx samples %d -> %d' % (status[1], status[2]))
    chk('audio after the warm reset', status[3] > status[2] + 1000, 'tx samples %d -> %d' % (status[2], status[3]))
    chk('restarted after the second trap (finding 8: not halted)', status[5] > status[4] + 1000, 'tx samples %d -> %d' % (status[4], status[5]))
elif mode == 'warm':
    chk('status lines', False, 'only %d' % len(status))
elif len(status) >= 5:
    chk('audio back after the restart', status[2] > status[1] + 1000, 'tx samples %d -> %d' % (status[1], status[2]))
    chk('halted after the second cause (no I2S samples)', status[4] == status[3], 'tx samples %d -> %d' % (status[3], status[4]))
else:
    chk('status lines', False, 'only %d' % len(status))
if rec:
    w0 = [int(x, 16) for x in rec[-1].split()]
    chk('record holds the cause magic and its check word', w0[0] == magic and w0[5] == (~(w0[1] ^ magic)) & 0xFFFFFFFF, ' '.join('%08x' % x for x in w0))
else:
    chk('record read', False, 'no RECORD line')
ok = all(r[1] for r in rows)
for name, o, det in rows: print('%s  %s: %s' % ('ok  ' if o else 'FAIL', name, det))
print('%s %s' % ('PASS' if ok else 'FAIL', d))
sys.exit(0 if ok else 1)
