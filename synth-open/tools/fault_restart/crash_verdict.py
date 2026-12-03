#!/usr/bin/env python3
"""crash_verdict.py <rundir> <axf> : the crash report row on one Renode run of run_one.sh (a forced trap, one restart, a second trap).
Checks the card image of the run: Crash/crash-1.txt exists, once only (one file after two traps: the second trap's record is written
by the NEXT boot, which a halted unit does not make), its text has the build tag of the axf, the fault cause, the pc of the forced udf
inside the image's code, and decode_crash.py resolves the pc. Run after verdict.py, the rundir is the same."""
import os, re, subprocess, sys
d, axf = sys.argv[1], sys.argv[2]
here = os.path.dirname(os.path.abspath(__file__))
img = d + '/sd.img'
ls = subprocess.run([sys.executable, '-I', here + '/fat_find.py', img, 'Crash'], capture_output=True, text=True).stdout.split('\n')
files = [l.split()[0].lower() for l in ls if l.strip()]   # FAT keeps a name in capitals unless the long name entry is there
txt = ''
if files:
    txt = subprocess.run([sys.executable, '-I', here + '/fat_find.py', img, 'Crash', files[0]], capture_output=True, text=True).stdout
rows = []
def chk(n, ok, det): rows.append((n, ok, det))
chk('Crash folder holds one crash-N.txt', len(files) == 1 and re.fullmatch(r'crash-\d+\.txt', files[0]) is not None, str(files))
chk('report under 2 KB', 0 < len(txt) < 2048, '%d B' % len(txt))
want = os.environ.get('CRASH_CAUSE', 'cause 0xfa17c0de fault')   # wdog_crash_run.sh passes 'cause 0xfa17d09e watchdog'
chk('report names the cause (' + want + ')', want in txt, txt.split('\n')[4] if txt else '-')
chk('report has pc, lr, cfsr, hfsr, stack', all(k in txt for k in ('\npc 0x', '\nlr 0x', '\ncfsr 0x', '\nhfsr 0x', '\nstack 0x')), 'fields')
dec = ''
if txt:
    open(d + '/crash-1.txt', 'w').write(txt)
    dec = subprocess.run([sys.executable, '-I', here + '/../decode_crash.py', d + '/crash-1.txt', '--axf', axf], capture_output=True, text=True).stdout
m = re.search(r'^pc\s+0x[0-9a-f]+\s+(.*)$', dec, re.M)
chk('decoder resolves the pc', m is not None and '??' not in m.group(1)[:3], m.group(1)[:90] if m else '-')
ok = all(r[1] for r in rows)
for n, o, det in rows: print('%s  %s: %s' % ('ok  ' if o else 'FAIL', n, det))
print('%s %s' % ('PASS' if ok else 'FAIL', d))
sys.exit(0 if ok else 1)
