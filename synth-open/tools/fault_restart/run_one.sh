#!/bin/bash
# run_one.sh <axf> <outdir>   (axf and outdir absolute paths)
# Fault restart row (F1, fix/alco-fault-restart): boots the real MK66 release image under Renode (poly-devtools tools/renode-gate, Renode 1.17.1),
# forces a trap twice from a test-only Renode hook (trap_hook.py: loud I2S ring + PC on a udf instruction, no firmware test code) and prints the
# facts verdict.py judges. Expected: base FAIL (no restart, the ring replays loud for ever), branch PASS (silent, one restart, then halted).
# env: DEVTOOLS (poly-devtools checkout, default ~/prj/poly-devtools/.wt/main), SD_IMG (FAT32 card image, default the speed-audio card), PH (virtual
# seconds per phase, default 1.0), TOOLCHAIN (arm-none-eabi- prefix of the 12.3 toolchain). Takes 4 to 8 minutes of wall time, run it under
# Off StoreCI (review 2.1 round 8): set TOOLCHAIN to an internal 12.3 prefix (the default is agt/ on StoreCI) and SD_IMG to an internal card image, NM is exported from TOOLCHAIN for mkresc_imx.sh
# heavy-slot.sh run test. Then: python3 -I verdict.py <outdir>
set -eu
here=$(cd "$(dirname "$0")" && pwd)
A=$1; W=$2; mkdir -p $W
H=${DEVTOOLS:-$HOME/prj/poly-devtools/.wt/main}/tools/renode-gate/speed
TC=${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}; export NM=${TC}nm; OD=${TC}objdump   # NM is exported: mkresc_imx.sh (poly-devtools renode-gate) defaults it to agt/ on StoreCI, a run without it hangs there
RENODE=$(ls $HOME/.cache/poly-renode/1.17.1/Renode.app/Contents/MacOS/renode 2>/dev/null || ls $HOME/.cache/poly-renode/1.17.1/renode_*/renode | head -1)
UPD=$($NM -C $A | awk '$3=="TrackerImpl::update()"||$3=="TrackerImpl::update"{print $1; exit}')
[ -n "$UPD" ] || UPD=$($NM -C $A | awk '/ T TrackerImpl::update/{print $1; exit}')
RING=$($NM $A | awk '/ [bBdD] (_ZL8i2s_ring|i2s_ring)$/{print $1; exit}')
UDFA=$($OD -d $A | awk '/^[ ]*[0-9a-f]+:.*\tudf\t/{sub(":","",$1); print $1; exit}')
echo "update=$UPD ring=$RING udf=$UDFA"
[ -n "$UPD" ] && [ -n "$RING" ] && [ -n "$UDFA" ]
export DELAYSKIP=1 WAV=$W/out.wav SD_IMG=${SD_IMG:-$HOME/prj/poly/build/poly-renode-speed-audio/card/sd.img}
bash $H/mkresc_mk66.sh $A $W 1 > $W/mkresc.log 2>&1
python3 - $W/run.resc $W/case.resc "$UPD" "$RING" "$UDFA" "$here/trap_hook.py" <<'PY'
import sys, os
PH = os.environ.get('PH', '1.0')
src, dst, upd, ring, udf, HOOKPY = sys.argv[1:7]
lines = open(src).read().split('\n')
cut = next(i for i, l in enumerate(lines) if 'Stamp "WALL_START"' in l)
head = lines[:cut]
def hook(tag):
    return 'cpu AddHook 0x%s "HA=0x%s; RING=0x%s; UDF=0x%s; TAG=\'%s\'; execfile(\'%s\')"' % (upd, upd, ring, udf, tag, HOOKPY)
body = ['sysbus.dspi2 Stamp "WALL_START"',
        'emulation RunFor "%s"' % PH, 'sysbus.i2s0 Status', 'echo "PHASE trap1"', hook('trap1'),
        'emulation RunFor "0.3"', 'sysbus.i2s0 Status',
        'emulation RunFor "%s"' % PH, 'echo "PHASE after-restart-boot"', 'sysbus.i2s0 Status', hook('trap2'),
        'emulation RunFor "0.3"', 'sysbus.i2s0 Status',
        'emulation RunFor "%s"' % PH, 'echo "PHASE end"', 'sysbus.i2s0 Status', 'sysbus.i2s0 WavClose', 'cpu PC', 'quit']
open(dst, 'w').write('\n'.join(head + body) + '\n')
PY
# stdin is an open FIFO, never /dev/null: with --console and stdin at EOF Renode spins in ConsoleIOSource and aborts after about 2^31 reads
# (SemaphoreFullException, 1400 to 2300 s of run time), see poly-devtools tools/renode-gate/renode_lib.sh. Renode's stderr stays in time.txt
cd $W && export POLY_SD_IMG=$W/sd.img && rm -f stdin.fifo && mkfifo stdin.fifo && exec 9<>stdin.fifo
/usr/bin/time -l "$RENODE" --console --plain --disable-gui case.resc < stdin.fifo > renode.log 2> time.txt && RC=0 || RC=$?
exec 9>&-; rm -f stdin.fifo; echo "$RC" > renode.rc
grep -E "HIT (ResetHandler|fault_isr|main)|TRAPHOOK|PHASE|i2s tx|PC" renode.log | cut -c1-260 > summary.txt
cat summary.txt
