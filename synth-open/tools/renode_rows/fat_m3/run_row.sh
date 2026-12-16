#!/bin/bash
# run_row.sh <axf> <rowdir> <secs> <cfg bytes "a5,4,24,..."> [key events "slice:key ..."]
# Mini under the patched Renode all14, hkdswqe switches (DWTHONEST CPI 1.0, DISPFAST, SDBUSYFAST, IDLEWFI, QUANTUM 0.001, EVEASYNC, EDMAFAST),
# AUDIO + WAV, Play through playhook.py at PLAYSLICE (default 60 = 30 s). g_shRepro is written at CFGSLICE (default 50 = 25 s), the
# firmware sets the parts up in the main loop (sh_repro.cpp). The per-block Profiler times (s_shBlk) are dumped as BLK lines at the end.
# Load gate: 1-min load < GATE (20) and no other renode, polled every 30 s, up to GATE_TMO.
set -u
A=$1; D=$2; SECS=$3; CFG=$4; KEYS=${5:-}
# SP defaults to the poly-devtools main checkout (needs c067c04, usbfix.py g_deviceAudioComposite). NOPNG= (empty) skips EveSavePng, which hangs
# at row end under load, WITHPNG=1 brings the end PNG back.
SP=${SP:-$HOME/prj/poly-devtools/.wt/gtf-main/tools/renode-gate/speed}
NOPNG=${NOPNG-}; [ -n "${WITHPNG:-}" ] && unset NOPNG
# Guards against the two harness faults that made every row void: an SP checkout without the g_deviceAudioComposite entry in usbfix.py
# (every Mini image since ebd0ec31 faults at boot, INVSTATE pc 0xf0) and gnu-sed first in PATH (mkresc_imx.sh uses BSD sed -i '').
grep -q g_deviceAudioComposite $SP/usbfix.py 2>/dev/null || { echo "SP $SP: usbfix.py has no g_deviceAudioComposite (needs poly-devtools c067c04), rows would be void"; exit 4; }
PATH=$(echo "$PATH" | tr ':' '\n' | grep -v gnubin | paste -sd: -)
NM=$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-nm
source $HOME/prj/poly/build/poly-renode-tlib/envs.sh 2>/dev/null; eval "$(grep -E '^(TF=|A4=|A7=|export ENV_all1[1-4])' $SP/queue_cpi.sh)"
RB=$HOME/prj/poly/build/poly-renode-display/prefix/all14.app/Contents/MacOS/renode
rm -rf $D; mkdir -p $D; t0=$(date +%s)
while :; do
  l=$(sysctl -n vm.loadavg | awk '{print $2}'); n=$(pgrep -f "MacOS/renode --plain" | wc -l | tr -d ' ')
  awk -v l=$l 'BEGIN{exit !(l < '${GATE:-20}')}' && [ "$n" = 0 ] && break
  echo "$(date +%T) wait load $l renode $n" >> $D/gate.txt; sleep 30
  [ $(( $(date +%s) - t0 )) -gt ${GATE_TMO:-3600} ] && { echo GATE_TIMEOUT >> $D/gate.txt; exit 3; }
done
echo "$(date +%T) start load $(sysctl -n vm.loadavg)" >> $D/gate.txt
env SD_IMG=${SD_IMG:-$HOME/prj/poly/build/poly-renode-speed-audio/card/sd.img} AUDIO=1 VARIANT=" csstubs spifast " WAV=$D/out.wav EVEPNG=${NOPNG-$D/end.png} SLICE=0.5 \
  PLAYSLICE=${PLAYSLICE:-60} DWTHONEST=1 DWTCPI=1.0 DISPFAST=1 SDBUSYFAST=1 IDLEWFI=1 QUANTUM=0.001 EVEASYNC=1 EDMAFAST=1 NOMAINHIT=1 FAULTHOOK=1 \
  bash $SP/mkresc_imx.sh $A mini $D $SECS > $D/mkresc.log 2>&1 || { echo "mkresc failed"; exit 2; }
mv $D/run.resc $D/base.resc
G=$($NM $A | awk '$3=="g_shRepro"{print $1}'); N=$($NM $A | awk '$3=="g_shBlkN"{print $1}'); B=$($NM $A | awk '$3=="s_shBlk"{print $1}')
MAINA=$($NM -C $A | awk '/ T TrackerImpl::update\(\)$/{print $1}'); KINST=$($NM -C $A | awk '/ B ButtonsImpl::instance$/{print $1}'); KRD=$($NM -C $A | awk '/ T I2cBusControllerImplBase::receiveData/{print $1}')
python3 -I - $D/base.resc $D/run.resc "$CFG" "$KEYS" $G $N $B $MAINA $KINST $KRD ${KOFF:-16} $SP ${CFGSLICE:-50} <<'PY'
import sys, re
base, out, cfg, keys, G, N, B, MA, KI, KR, KOFF, SP, CS = sys.argv[1:]
G, N, B, MA, KI, KR, KOFF, CS = int(G, 16), int(N, 16), int(B, 16), int(MA, 16) & ~1, int(KI, 16), int(KR, 16), int(KOFF), int(CS)
cb = [int(x, 16) for x in cfg.split(',')]
ins = {}
# bytes 1.. first, byte 0 (arm) last
ins.setdefault(CS, []).extend(['sysbus WriteByte 0x%x 0x%x' % (G + i, v) for i, v in list(enumerate(cb))[1:]] + ['sysbus WriteByte 0x%x 0x%x' % (G, cb[0])])
for e in keys.split():
    t, k = e.split(':'); t = int(t); k = int(k)
    for tt, ev in ((t, 0x80 | k), (t + 1, k)):
        ins.setdefault(tt, []).append('cpu AddHook 0x%x "ha=0x%x; KM=\'arm\'; INST=0x%x; KOFF=%d; EV=%d; IMX=True; execfile(\'%s/keyhook.py\')"' % (MA, MA, KI, KOFF, ev, SP))
        ins.setdefault(tt, []).append('cpu AddHook 0x%x "ha=0x%x; KM=\'rd\'; INST=0x%x; KOFF=%d; EV=%d; IMX=True; execfile(\'%s/keyhook.py\')"' % (KR, KR, KI, KOFF, ev, SP))
pre = 'python "from Antmicro.Renode.Core import EmulationManager; from Antmicro.Renode.Logging import Logger, LogLevel; m=list(EmulationManager.Instance.CurrentEmulation.Machines)[0]; b=m.SystemBus; '
probe = pre + "Logger.Log(LogLevel.Error, 'SHCFG SLICE %d ' % {i} + ' '.join('%02x' % b.ReadByte(" + hex(G) + " + j) for j in range(20)) + ' blkN %d' % b.ReadDoubleWord(" + hex(N) + "))\""
dump = pre + "n=b.ReadDoubleWord(" + hex(N) + "); v=[b.ReadWord(" + hex(B) + " + 2 * j) for j in range(n)]; Logger.Log(LogLevel.Error, 'BLKN %d' % n); [Logger.Log(LogLevel.Error, 'BLK %d ' % j + ','.join(str(x) for x in v[j:j + 256])) for j in range(0, n, 256)]\""
o = []; i = 0
for l in open(base).read().split('\n'):
    if l.startswith('emulation RunFor "'):
        i += 1; o.extend(ins.get(i, [])); o.append(l)
        if i in (CS + 2, CS + 10) or i % 20 == 0: o.append(probe.replace('{i}', str(i)))
        continue
    if l.startswith('python "import time; print(\'WALL_END'): o.append(dump)
    o.append(l)
open(out, 'w').write('\n'.join(o)); print('slices', i)
PY
echo "$CFG | $KEYS | axf $(shasum $A | cut -c1-8)" > $D/build.txt
( env $ENV_all14 RENODE=$RB TMO=${TMO:-2400} bash $SP/run1.sh $D < /dev/null ) &
RP=$!
while kill -0 $RP 2>/dev/null; do
  sleep 5
  if [ -f $D/renode.log ]; then age=$(( $(date +%s) - $(stat -f %m $D/renode.log) )); [ $age -gt ${WD_AGE:-900} ] && { echo "WD kill age $age" >> $D/wd.txt; pkill -f "MacOS/renode --plain.*$D/run.resc"; }; fi
done
wait $RP
grep -E "rc=|real" $D/time.txt | tail -2
nf=$(grep -c FAULTHOOK $D/renode.log 2>/dev/null); [ "${nf:-0}" != 0 ] && { echo "VOID: $nf FAULTHOOK lines in $D/renode.log"; grep -m1 FAULTHOOK $D/renode.log; }
echo ROW_DONE >> $D/gate.txt
