#!/bin/bash
# drive.sh <base.axf> <fix.axf> <outdir>: the FAT M3 Renode rows (control, Sample and hold, Triangle on macro M3, FAT note 96, four voices) on two
# repro hook Mini images, one without and one with core/synth/Synth_auto_imx.inc kAutoDepthStep (653fd661). Then: python3 -I analyze.py <outdir>/*-*
# Build both images from the tree under test: git apply repro_hook.patch, make mini IMX_GCC12=1 (native 12.3). The hook is a test only
# (never on a release branch) and needs the patched Renode of poly-devtools tools/renode-gate and the card image run_row.sh names.
# Row names: <base|fix>-<ctl|sh|tri>. See README.md for what a pass looks like.
set -u
here=$(cd "$(dirname "$0")" && pwd)
B=$1; F=$2; O=$3; mkdir -p "$O"
# bytes (hex): arm a5, shape (04 Sample and hold, 02 Triangle), speed 14, LFO amount (64 = 100 %, 00 in the control row), voices FAT 4 ACD 1 VAP 1, FAT notes 2,
# restrike every 0x10 steps, notes 0x60 and 0x60 (96), [25] macro 3 (M3 Motion), [26] knob CC 0x40 (50 %), [27] FAT sustain params to 1
CFG='a5,%s,14,%s,04,01,01,02,00,00,00,10,00,00,00,00,00,00,00,00,60,60,00,00,00,03,40,01'
for r in ctl sh tri; do
  case $r in ctl) S=04; AMT=00;; sh) S=04; AMT=64;; tri) S=02; AMT=64;; esac
  for s in base fix; do
    [ $s = base ] && A=$B || A=$F
    GATE=${GATE:-40} GATE_TMO=${GATE_TMO:-1800} CFGSLICE=56 bash "$here/run_row.sh" "$A" "$O/$s-$r" 45 "$(printf "$CFG" $S $AMT)" "" > "$O/$s-$r.out" 2>&1
    echo "$s-$r rc=$?" >> "$O/drive.log"
  done
done
echo DRIVE_DONE >> "$O/drive.log"
