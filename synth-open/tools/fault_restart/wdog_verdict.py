#!/usr/bin/env python3
"""wdog_verdict.py <rundir> : the watchdog row on one Renode run (wdog_run_one.sh output dir). One line per check, then PASS or FAIL.
Checks: the hang hook fired twice, exactly one watchdog restart (ResetHandler twice), one fault_isr per trip, the fault record
after the first hang holds the watchdog cause (magic 0xFA17D09E, valid check word, a pc of the endless branch), the output is silent after a
hang (loud frames of the WAV, at most 0.9 s per hang), audio is back after the restart, and after the second hang the unit stays halted (no more I2S samples, no third boot)."""
import re, struct, sys, wave
d = sys.argv[1]
log = open(d + '/renode.log', errors='replace').read()
summ = open(d + '/summary.txt', errors='replace').read()
spin = int(re.search(r'spin=([0-9a-fA-F]+)', summ).group(1), 16)
resets = len(re.findall(r'HIT ResetHandler', log))
faults = len(re.findall(r'HIT fault_isr', log))
hooks = re.findall(r'HANGHOOK (\w+)', log)
status = [int(x) for x in re.findall(r'i2s tx samples=(\d+)', log)]
def record(tag):
    m = re.search(r'RECORD %s\s*\n((?:.*\n){0,12})' % tag, log)
    if not m: return None
    v = [int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{8})\b', m.group(1))]
    return v[:6] if len(v) >= 6 else None
w = wave.open(d + '/out.wav'); n = w.getnframes(); s = struct.unpack('<%dh' % (n * 2), w.readframes(n))
loud = sum(1 for i in range(0, len(s), 2) if abs(s[i]) >= 15000)
rows = []
def chk(name, ok, detail): rows.append((name, ok, detail))
chk('hang hook fired twice', hooks == ['hang1', 'hang2'], str(hooks))
chk('one restart (ResetHandler 2x)', resets == 2, 'ResetHandler hits %d' % resets)
# a trip hands its stop to the fault handler through a udf (record, mute, reset, or the halt of a second trip): fault_isr once per trip
chk('fault_isr once per trip (the udf of the watchdog)', faults == 2, 'fault_isr hits %d' % faults)
r = record('after-hang1')
if r:
    chk('record after the first hang: watchdog cause, valid check word, pc in the endless branch',
        r[0] == 0xFA17D09E and r[5] == (~(r[1] ^ r[0])) & 0xFFFFFFFF and abs((r[1] & ~1) - spin) <= 2,
        'magic %08X pc %08X lr %08X xpsr %08X cfsr %08X chk %08X (spin %08X)' % (r[0], r[1], r[2], r[3], r[4], r[5], spin))
else:
    chk('record after the first hang', False, 'not found')
# the hang is cut by the watchdog after kWdogAudioMs (500 ms of virtual time, about 0.75 s of WAV in Renode): per hang at most 0.9 s of loud
# frames, a hang that is never cut replays loud to the end of the run
r2 = record('after-hang2')
chk('record after the second hang is still the watchdog trip (the halt keeps it)', bool(r2) and r2[0] == 0xFA17D09E and r2[1] == (r[1] if r else -1), str(['%08X' % x for x in r2]) if r2 else 'not found')
chk('output cut by the watchdog (loud frames <= 2 x 0.9 s)', loud <= 2 * 39700, 'loud frames %d of %d (%.2f s)' % (loud, n, loud / 44117.0))
if len(status) >= 5:
    chk('audio back after the restart', status[2] > status[1] + 1000, 'tx samples %d -> %d' % (status[1], status[2]))
    chk('halted after the second hang (no I2S samples)', status[4] == status[3], 'tx samples %d -> %d' % (status[3], status[4]))
else:
    chk('status lines', False, 'only %d' % len(status))
ok = all(x[1] for x in rows)
for name, o, det in rows: print('%s  %s: %s' % ('ok  ' if o else 'FAIL', name, det))
print('%s %s' % ('PASS' if ok else 'FAIL', d))
sys.exit(0 if ok else 1)
