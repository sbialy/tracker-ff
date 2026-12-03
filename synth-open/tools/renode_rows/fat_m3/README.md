# FAT M3 Renode row (Tracker+ and Mini)

Regression row for `fix/fat-macro-lfo` (653fd661, `core/synth/Synth_auto_imx.inc`: a driven or macro moved bipolar filter Env Amt or LFO Amt
of a built-in engine moves at most `kAutoDepthStep` 0.02 per audio block). Without the slew an LFO on the FAT macro M3 Motion (it reaches the
filter LFO Amt) makes the closed lib filter blow up and the limiter turns that into crackle.

The row boots the real Mini image under Renode (the patched Renode of poly-devtools `tools/renode-gate`, the DWTHONEST, DISPFAST and
EDMAFAST switches `run_row.sh` sets) and drives it through a test only hook, `repro_hook.patch` (`core/interface/instrumentEditor/sh_repro.cpp`,
never for a release branch: it adds 512 B of SDRAM and a call in `TrackerImpl::update`). The hook sets part 1 to FAT, holds two tracks on the high
notes and puts one Synth Automation LFO slot on macro M3 with the macro knob at 50 %. Bytes of `g_shRepro` are written by the resc.

1. Build two Mini hook images from the tree under test: `git apply repro_hook.patch`, then `make mini IMX_GCC12=1 TOOLCHAIN=<agt/12.3.rel1>/bin/arm-none-eabi-`.
   The base image is the same tree with `core/synth/Synth_auto_imx.inc` taken from before 653fd661.
2. `bash drive.sh base.axf fix.axf OUTDIR` (6 rows, about 2 minutes each under load).
3. `python3 -I analyze.py OUTDIR/*-*` prints per row the window peaks of the recorded WAV.

Pass: the fix rows have as few windows at the limiter ceiling (`win>=LIM`) as the control row (1) while the base rows have 100 and more.
Measured on 2.0.0-int with 653fd661 (Mini, GCC 12.3, IMX_GCC12=1): control 1 and 1, Sample and hold base 107 against fix 1, Triangle base 150
against fix 1 (samples at the ceiling 254,782 and 360,552 against 280 and 130). The control row (LFO amount 0) is identical on both images.
If the base rows show no window at the ceiling the row does not reproduce the fault and proves only that the image boots, plays and does not
fault (void for the regression).
