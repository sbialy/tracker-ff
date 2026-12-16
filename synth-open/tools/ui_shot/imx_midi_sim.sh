#!/bin/bash
# imx_midi_sim.sh in|out|din
#
# Runs the MIDI sims of the Tracker+ and Mini simulators, whose MIDI is the REAL IMX driver over the byte level stub (host_imxmidi.cpp, imx_stub/):
#   in   imx_midi_mpe_sim.sh: the same raw byte MPE in scenario on the original (decoder), the Tracker+ and the Mini sim, voices and parity
#   out  mpe_out_sim.sh on the Tracker+ and on the Mini sim: the MIDI out byte stream of the real sequencer through the real UsbMidiImpl::send,
#        usb_midi.c midiUsbSend / midiUsbTx and the USB IN packet sink (O8, the Project Settings row through the UI, takes the Mini's Menu box / F7 / F8 walk there)
#   din  imx_din_out_sim.sh: the DIN out bytes (the capture sink behind MidiUart::write) of the real UartMidiImpl against the USB stream, plus and mini
# build/ui-shot-plus and build/ui-shot-mini are made here (host simulator only, never the firmware targets), the original's build/ui-shot comes
# from UI_SHOT_BIN or is made as well. Ends with the RESULT line of the sim (exit 0 GREEN).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
MODE="${1:?usage: imx_midi_sim.sh in|out|din}"
J="$(sh "$HERE/../jobs.sh" n)"
mk() {   # mk LOG [make args]
    local log="$1"; shift
    make -s -C "$HERE" -j"$J" "$@" >"$log" 2>&1 || { tail -30 "$log"; exit 2; }
}
mkdir -p "$ROOT/build"
# in and out (run_tests jobs imx_midi_mpe_sim and imx_midi_mpe_out_sim) share build/ui-shot-plus, build/ui-shot-mini and their make logs. Under the per job lanes
# of run_tests (rt_lane.sh) the two start in any order and overlap, so whichever came second saw the other one's build output (imx_midi_mpe_sim RED in two
# lane runs, GREEN alone). The two modes take turns: one lock for the build AND the run (both take under a minute once built), the holder's pid in it,
# a dead holder is reaped (rt_make_lock.sh, the lock of run_tests). The make shim of run_tests is a different lock, held only for one make, so no deadlock.
. "$HERE/../rt_make_lock.sh"
IMX_LOCK="$ROOT/build/imx_midi_sim.lock"
rt_lock_acquire "$IMX_LOCK"
trap 'rt_lock_release "$IMX_LOCK"' EXIT
FL=" ${IMX_MIDI_FLAVOURS:-og plus mini} "
case "$MODE" in out|din) FL=" plus mini ";; esac
case "$FL" in *" plus "*) mk "$ROOT/build/ui-shot-plus.make.log" PLATFORM=IMX PRODUCT=PLUS;; esac
case "$FL" in *" mini "*) mk "$ROOT/build/ui-shot-mini.make.log" PLATFORM=IMX PRODUCT=MINI;; esac
case "$MODE" in
    in)
        case "$FL" in *" og "*) [ -n "${UI_SHOT_BIN:-}" ] || mk "$ROOT/build/ui-shot.make.log";; esac
        bash "$HERE/imx_midi_mpe_sim.sh"; exit $? ;;
    out)
        rc=0
        for f in plus mini; do
            echo "---- mpe_out_sim on the $f sim"
            ui=plus; [ "$f" = mini ] && ui=mini
            MPE_OUT_UI="$ui" UI_SHOT_BIN="$ROOT/build/ui-shot-$f/ui_shot" bash "$HERE/mpe_out_sim.sh" || rc=1
        done
        exit $rc ;;
    din) bash "$HERE/imx_din_out_sim.sh"; exit $? ;;
    *) echo "imx_midi_sim.sh: in, out or din" >&2; exit 99 ;;
esac
