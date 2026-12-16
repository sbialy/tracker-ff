#!/bin/bash
# wdog_run_one.sh <axf> <outdir>   (axf and outdir absolute paths)
# Watchdog row (fix/audio-wdog), next to the F1 fault row (run_one.sh): boots the real MK66 release image under Renode, hangs the audio
# interrupt twice from a test-only hook (hang_hook.py: loud I2S ring + the interrupt jumps into an endless branch, no firmware test code)
# and prints the facts wdog_verdict.py judges: the watchdog reset (SysTick runs above the audio interrupt), the fault record with the
# watchdog cause and the pc of the hang, the silent output, one restart, then halted on the second hang. Expected: base FAIL (the
# interrupt hangs for ever, the ring replays loud, no reset), branch PASS.
# env: as run_one.sh (DEVTOOLS, SD_IMG, PH, TOOLCHAIN). Run it under heavy-slot.sh run test. Then: python3 -I wdog_verdict.py <outdir>
# Off StoreCI (review 2.1 round 8): set TOOLCHAIN to an internal 12.3 prefix (the default is agt/ on StoreCI) and SD_IMG to an internal card image, NM is exported from TOOLCHAIN for mkresc_imx.sh
# The row entry point is wdog_crash_run.sh, it adds the check of the crash file the watchdog restart writes to the card (crash_verdict.py).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
A=$1; W=$2; mkdir -p $W
H=${DEVTOOLS:-$HOME/prj/poly-devtools/.wt/main}/tools/renode-gate/speed
TC=${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}; export NM=${TC}nm; OD=${TC}objdump   # NM is exported: mkresc_imx.sh (poly-devtools renode-gate) defaults it to agt/ on StoreCI, a run without it hangs there
RENODE=$(ls $HOME/.cache/poly-renode/1.17.1/Renode.app/Contents/MacOS/renode 2>/dev/null || ls $HOME/.cache/poly-renode/1.17.1/renode_*/renode | head -1)
UPD=$($NM $A | awk '$3=="_Z13updateBuffersPvS_"{print $1; exit}')
RING=$($NM $A | awk '/ [bBdD] (_ZL8i2s_ring|i2s_ring)$/{print $1; exit}')
REC=$($NM $A | awk '/ [bBdD] _ZL11faultRecord$/{print $1; exit}')
SPIN=$($OD -d $A | awk '$2=="e7fe" && $3=="b.n" {a=$1; sub(":","",a); if (a==$4) {print a; exit}}')
echo "updateBuffers=$UPD ring=$RING spin=$SPIN record=$REC"
[ -n "$UPD" ] && [ -n "$RING" ] && [ -n "$SPIN" ] && [ -n "$REC" ]
export DELAYSKIP=1 WAV=$W/out.wav SD_IMG=${SD_IMG:-$HOME/prj/poly/build/poly-renode-speed-audio/card/sd.img}
bash $H/mkresc_mk66.sh $A $W 1 > $W/mkresc.log 2>&1
python3 - $W/run.resc $W/case.resc "$UPD" "$RING" "$SPIN" "$REC" "$here/hang_hook.py" <<'PY'
import sys, os
PH = os.environ.get('PH', '1.0')
src, dst, upd, ring, spin, rec, HOOKPY = sys.argv[1:8]
lines = open(src).read().split('\n')
cut = next(i for i, l in enumerate(lines) if 'Stamp "WALL_START"' in l)
head = lines[:cut]
def hook(tag):
    return 'cpu AddHook 0x%s "HA=0x%s; RING=0x%s; SPIN=0x%s; TAG=\'%s\'; execfile(\'%s\')"' % (upd, upd, ring, spin, tag, HOOKPY)
def record(tag):
    return ['echo "RECORD %s"' % tag] + ['sysbus ReadDoubleWord 0x%X' % (int(rec, 16) + 4 * i) for i in range(6)]
body = ['sysbus.dspi2 Stamp "WALL_START"',
        'emulation RunFor "%s"' % PH, 'sysbus.i2s0 Status', 'echo "PHASE hang1"', hook('hang1'),
        'emulation RunFor "0.8"', 'sysbus.i2s0 Status',
        'emulation RunFor "%s"' % PH, 'echo "PHASE after-restart-boot"', 'sysbus.i2s0 Status'] + record('after-hang1') + [hook('hang2'),
        'emulation RunFor "0.8"', 'sysbus.i2s0 Status',
        'emulation RunFor "%s"' % PH, 'echo "PHASE end"', 'sysbus.i2s0 Status'] + record('after-hang2') + ['sysbus.i2s0 WavClose', 'cpu PC', 'quit']
open(dst, 'w').write('\n'.join(head + body) + '\n')
PY
# stdin is an open FIFO, never /dev/null: with --console and stdin at EOF Renode spins in ConsoleIOSource and aborts after about 2^31 reads
# (SemaphoreFullException, 1400 to 2300 s of run time), see poly-devtools tools/renode-gate/renode_lib.sh. Renode's stderr stays in time.txt
cd $W && export POLY_SD_IMG=$W/sd.img && rm -f stdin.fifo && mkfifo stdin.fifo && exec 9<>stdin.fifo
/usr/bin/time -l "$RENODE" --console --plain --disable-gui case.resc < stdin.fifo > renode.log 2> time.txt && RC=0 || RC=$?
exec 9>&-; rm -f stdin.fifo; echo "$RC" > renode.rc
grep -E "HIT (ResetHandler|fault_isr|main)|HANGHOOK|PHASE|RECORD|0x[0-9A-F]{8}|i2s tx|PC" renode.log | cut -c1-260 > summary.txt
echo "spin=$SPIN record=$REC" >> summary.txt
cat summary.txt
