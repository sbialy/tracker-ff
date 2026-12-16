# FAT M3 Renode row (Tracker+ and Mini)

Regression row for `fix/fat-macro-lfo` (653fd661, `core/synth/Synth_auto_imx.inc`: a driven or macro moved bipolar filter Env Amt or LFO Amt
of a built-in engine moves at most `kAutoDepthStep` 0.02 per audio block). Without the slew an LFO on the FAT macro M3 Motion (it reaches the
filter LFO Amt) makes the closed lib filter blow up and the limiter turns that into crackle.

The row boots the real Mini image under Renode (the patched Renode of poly-devtools `tools/renode-gate`, the DWTHONEST, DISPFAST and
EDMAFAST switches `run_row.sh` sets) and drives it through a test only hook, `repro_hook.patch` (`core/interface/instrumentEditor/sh_repro.cpp`,
never for a release branch: it adds 512 B of SDRAM and a call in `TrackerImpl::update`). The hook sets part 1 to FAT, holds two tracks on the high
notes and puts one Synth Automation LFO slot on macro M3 with the macro knob at 50 %. Bytes of `g_shRepro` are written by the resc.

1. Build two Mini hook images from the tree under test: `git apply repro_hook.patch`, then `make mini TOOLCHAIN=<agt/12.3.rel1>/bin/arm-none-eabi-`.
   The base image is the same tree with `core/synth/Synth_auto_imx.inc` taken from before 653fd661.
2. `bash drive.sh base.axf fix.axf OUTDIR` (6 rows, about 2 minutes each under load).
3. `python3 -I analyze.py OUTDIR/*-*` prints per row the window peaks of the recorded WAV.

Pass: the fix rows have as few windows at the limiter ceiling (`win>=LIM`) as the control row (2) while the base rows have 100 and more.
Measured on 2.1.0-int f3c3bc79 with the harness fix (Mini, GCC 12.3): control 2 and 2, Sample and hold base 111 against fix 2, Triangle base 150
against fix 2 (samples at the ceiling 254,782 and 360,552 against 280 and 130). The control row (LFO amount 0) is identical on both images.
Rerun on 2.1.0-int 3eca480f (base = `Synth_auto_imx.inc` from b33119e0^): control 2 and 2, Sample and hold base 105 against fix 2, Triangle base 150
against fix 2 (samples at the ceiling 254,782 and 360,552 against 280 and 130, 1,954,576 frames per row, 0 FAULTHOOK).
If the base rows show no window at the ceiling the row does not reproduce the fault and proves only that the image boots, plays and does not
fault (void for the regression).

The harness needs poly-devtools main with `usbfix.py` pointing `g_deviceAudioComposite` at scratch RAM (c067c04): without it every Mini image since
`ebd0ec31` faults at boot (INVSTATE, pc 0xf0, `USB_DeviceReset` zeroes ITCM through the NULL pointer) and all rows are void. `run_row.sh` takes `SP`
(default the `gtf-main` checkout of poly-devtools) and `NOPNG` (default empty, skips the end PNG) from the environment. `run_row.sh` stops with
exit 4 when `$SP/usbfix.py` lacks that entry, takes gnubin out of PATH itself and prints a `VOID:` line when the row log has a FAULTHOOK.
Run one Renode at a time (port 1234).
