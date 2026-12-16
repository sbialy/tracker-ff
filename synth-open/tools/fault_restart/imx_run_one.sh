#!/bin/bash
# imx_run_one.sh <axf> <plus|mini> <outdir> [fault|wdog|warm]   (axf and outdir absolute paths)
# Fault restart row of Tracker+ and Mini (the IMX twin of run_one.sh): boots the real IMX image under Renode (poly-devtools renode-gate, the
# imx platform with the SAI and eDMA models, AUDIO=1), forces a cause twice from a test-only hook and prints the facts imx_verdict.py judges.
#   fault: a loud I2S buffer + PC on a udf instruction (imx_trap_hook.py), the HardFault reaches ffImxFault through the start-up trampoline
#   wdog:  the WDOG1 interrupt line is raised (Renode has no WDOG1 counter, the Python stub takes the register writes, so the counter and the
#          reset 0.5 s later are NOT exercised, only the interrupt path ffImxWdogTrip and what it records)
#   warm:  the fault row with a warm reset (machine Reset, what a console reboot or firmware hand-over does) between the restart's boot
#          and the second trap (review 2.1 finding 8): the second trap is the first fault of a boot no fault restart began, so it restarts
#          once more and audio comes back. The old rule (a valid record and uptime < 60 s) halted it.
# Expected: base FAIL (no restart, the buffer replays loud), branch PASS. env: DEVTOOLS, SD_IMG (FAT32 card image), PH (virtual seconds per
# phase, default 0.6: the rows pass only at 0.6 under load), TOOLCHAIN. Run it under heavy-slot.sh run test. Then: python3 -I imx_verdict.py <outdir> <mode>
# Off StoreCI (review 2.1 round 8): set TOOLCHAIN to an internal 12.3 prefix (the default is agt/ on StoreCI) and SD_IMG to an internal card image, NM is exported from TOOLCHAIN for mkresc_imx.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
A=$1; M=$2; W=$3; MODE=${4:-fault}; mkdir -p $W; echo $M > $W/variant   # imx_verdict.py skips the Mini-only marker row on plus
H=${DEVTOOLS:-$HOME/prj/poly-devtools/.wt/main}/tools/renode-gate/speed
TC=${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}; export NM=${TC}nm; OD=${TC}objdump   # NM is exported: mkresc_imx.sh (poly-devtools renode-gate) defaults it to agt/ on StoreCI, a run without it hangs there
RENODE=$(ls $HOME/.cache/poly-renode/1.17.1/Renode.app/Contents/MacOS/renode 2>/dev/null || ls $HOME/.cache/poly-renode/1.17.1/renode_*/renode | head -1)
addr() { $NM -C $A | awk -v s="$1" '$3==s{print $1; exit}'; }
UPD=$(addr 'TrackerImpl::update()'); RES=$(addr ResetISR); FLT=$(addr ffImxFault); WDT=$(addr ffImxWdogTrip); TAKE=$(addr ffFaultRestartTake)
RING=$($NM $A | awk '/ [bBdD] _ZL13i2s_tx_buffer$/{print $1; exit}'); FS=$($NM $A | awk '/ [bBdD] _ZL10faultState$/{print $1; exit}')
UDFA=$($OD -d $A | awk '/^[ ]*[0-9a-f]+:.*\tudf\t/{sub(":","",$1); print $1; exit}')
echo "update=$UPD reset=$RES fault=$FLT wdog=$WDT ring=$RING state=$FS udf=$UDFA"
[ -n "$UPD" ] && [ -n "$RES" ] && [ -n "$FS" ]
case $M in plus) VT=0x60030000;; mini) VT=0x60020000;; esac; export VT
# the start the boot ROM of the real chip takes from the vector table: initial SP and reset vector (the first two words at VTOR)
read -r BSP BPC < <($OD -s --start-address=$VT --stop-address=$((VT+8)) $A | awk 'NR==5{printf "0x%s%s%s%s 0x%s%s%s%s\n",substr($2,7,2),substr($2,5,2),substr($2,3,2),substr($2,1,2),substr($3,7,2),substr($3,5,2),substr($3,3,2),substr($3,1,2)}'); export BSP BPC
export WAV=$W/out.wav SD_IMG=${SD_IMG:-$HOME/prj/poly/build/poly-renode-speed-audio/card/sd.img} AUDIO=1 NOMAINHIT=1
bash $H/mkresc_imx.sh $A $M $W 1 > $W/mkresc.log 2>&1
python3 - $W/run.resc $W/case.resc "$MODE" "$UPD" "$RING" "$UDFA" "$FS" "$RES" "$FLT" "$WDT" "$TAKE" "$here" <<'PY'
import sys, os
PH = os.environ.get('PH', '0.6')
src, dst, mode, upd, ring, udf, fs, res, flt, wdt, take, here = sys.argv[1:13]
lines = open(src).read().split('\n')
cut = next(i for i, l in enumerate(lines) if 'WALL_START' in l)
head = lines[:cut]
def hit(a, name):
    return 'cpu AddHook 0x%x "NAME=\'%s\'; execfile(\'%s/imx_hit.py\')"' % (int(a, 16) & ~1, name, here) if a else None
# a restart is a machine reset in Renode (SYSRESETREQ): the core then reads its start from VTOR 0, where there is no vector table (the boot ROM
# of the real chip loads the image, Renode does not), so it locks up. The reset macro takes the start from the image's vector table, as the boot ROM does. A second LoadELF here would zero .noinit (the fault record)
head += ['macro reset', '"""', 'cpu VectorTableOffset %s' % os.environ['VT'], 'cpu SP %s' % os.environ['BSP'], 'cpu PC %s' % os.environ['BPC']] + [l for l in head if l.startswith('sysbus.gpio')] + ['"""']
for a, n in ((res, 'ResetISR'), (flt, 'ffImxFault'), (wdt, 'ffImxWdogTrip'), (take, 'ffFaultRestartTake')):
    h = hit(a, n)
    if h: head.append(h)
def trap(tag):
    if mode == 'wdog':
        return ['echo "TRAPHOOK %s"' % tag, 'nvic OnGPIO 92 true', 'emulation RunFor "0.01"', 'nvic OnGPIO 92 false']
    return ['cpu AddHook 0x%x "HA=0x%x; RING=0x%s; RINGWORDS=256; UDF=0x%s; TAG=\'%s\'; execfile(\'%s/imx_trap_hook.py\')"' % (int(upd, 16) & ~1, int(upd, 16) & ~1, ring, udf, tag, here)]
body = ['python "import time; print(\'WALL_START %f\' % time.time())"',
        'emulation RunFor "%s"' % PH, 'sysbus.sai1 Status', 'echo "PHASE trap1"'] + trap('trap1') + \
       ['emulation RunFor "0.3"', 'sysbus.sai1 Status', 'emulation RunFor "%s"' % PH, 'echo "PHASE after-restart-boot"', 'sysbus.sai1 Status'] + \
       (['echo "PHASE warm-reset"', 'machine Reset', 'emulation RunFor "%s"' % PH, 'sysbus.sai1 Status'] if mode == 'warm' else []) + \
       trap('trap2') + ['emulation RunFor "0.3"', 'sysbus.sai1 Status', 'emulation RunFor "%s"' % PH, 'echo "PHASE end"', 'sysbus.sai1 Status',
        'python "from Antmicro.Renode.Core import EmulationManager; from Antmicro.Renode.Logging import Logger, LogLevel; m=list(EmulationManager.Instance.CurrentEmulation.Machines)[0]; b=m.SystemBus; Logger.Log(LogLevel.Error, \'RECORD end %%s\' %% \' \'.join(\'%%08x\' %% b.ReadDoubleWord(0x%s + 4*i) for i in range(7)))"' % fs,
        'sysbus.sai1 WavClose', 'cpu PC', 'quit']
open(dst, 'w').write('\n'.join(head + body) + '\n')
PY
# stdin is an open FIFO held read-write on fd 9 (never /dev/null, never a timed `sleep` holder): with --console and stdin at EOF Renode spins
# in ConsoleIOSource and aborts after about 2^31 reads (SemaphoreFullException, 1400 to 2300 s), see poly-devtools tools/renode-gate/renode_lib.sh.
# Renode's stderr is kept in renode.stderr (time -l output in time.txt), a crash prints RENODE ABORT and exits 3 (the row is void, rerun it)
cd $W && export POLY_SD_IMG=$W/sd.img && rm -f in.fifo && mkfifo in.fifo && exec 9<>in.fifo
/usr/bin/time -l -o time.txt "$RENODE" --console --plain --disable-gui case.resc < in.fifo > renode.log 2> renode.stderr && RC=0 || RC=$?
exec 9>&-; rm -f in.fifo; echo "$RC" > renode.rc
grep -E "IHIT|TRAPHOOK|PHASE|sai tx|RECORD|PC" renode.log | cut -c1-260 > summary.txt
cat summary.txt
if [ "$RC" -ge 128 ] || grep -q "Unhandled exception" renode.stderr; then echo "RENODE ABORT: rc=$RC $(grep -m1 'Unhandled exception' renode.stderr | cut -c1-160) (row void, rerun it)"; exit 3; fi
