#!/bin/bash
# imx_midi_mutant.sh NAME...
#
# The mutation proof of the IMX MIDI sims (poly-sim-cleanup): the Tracker+ / Mini sims run the REAL IMX MIDI driver sources (platforms/imx/source/
# UsbMidiImpl.cpp, UartMidiImpl.cpp, usb_midi.c), so a sim that stays GREEN on a broken driver proves nothing. For each NAME this builds the plus sim
# from a COPY of the driver with ONE deliberate break (sed on the copy, the tree is never touched, Makefile knob IMXM_SRC) and runs the sim that owns
# the behaviour. A mutant passes only when that sim ends "RESULT: RED" AND the row that must catch it is among the FAIL lines, so a RED from another
# cause (a build error, a missing binary) does not count. The exit status is 0 when every named mutant passed. Mutants:
#   usb_in   UsbMidiImpl::read no longer hands the pitch bend to the receive action        imx_midi_mpe_sim.sh   FAIL I1
#   din_in   UartMidiImpl::read drops the byte instead of parsing it                         imx_midi_mpe_sim.sh   FAIL I5
#   usb_out  UsbMidiImpl::sendNoteOn sends nothing                                         mpe_out_sim.sh        FAIL O2
#   din_out  UartMidiImpl::sendNoteOn writes nothing to the LPUART                         imx_din_out_sim.sh    FAIL D1
#   none     the control: a copy without a break must end GREEN (the build of a copy itself is sound)
# One OUT (build/ui-shot-plus-mutant, IMX_MUT_OUT) is shared by all mutants of a run: only the two driver objects are rebuilt per mutant (removed before each build). Never run two of these at once on one OUT.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
[ "$#" -gt 0 ] || { echo "usage: imx_midi_mutant.sh usb_in|din_in|usb_out|din_out|none ..." >&2; exit 99; }
SRC="$ROOT/platforms/imx/source"
OUT_DIR="${IMX_MUT_OUT:-$ROOT/build/ui-shot-plus-mutant}"
M="$(mktemp -d "${TMPDIR:-/tmp}/imx_midi_mutant.XXXXXX")"
trap 'rm -rf "${M:?}"' EXIT
rc=0

one() {
    local NAME="$1" SIM WANT
    rm -rf "$M/src"; mkdir -p "$M/src"
    cp "$SRC/UsbMidiImpl.cpp" "$SRC/UartMidiImpl.cpp" "$M/src/"
    # mutate FILE SED-EXPR: the copy must differ afterwards, else the mutant did not apply and the proof is void
    mutate() { local f="$M/src/$1"; cp "$f" "$f.orig"; sed -i.bak "$2" "$f"; rm -f "$f.bak"; if cmp -s "$f" "$f.orig"; then echo "imx_midi_mutant.sh: mutant $NAME did not change $1" >&2; return 1; fi; rm -f "$f.orig"; }
    case "$NAME" in
        usb_in)  mutate UsbMidiImpl.cpp 's/midiReceiveActions\.pitchBend(/(void)(/' || return 98; SIM=in; WANT='^FAIL  I1 ' ;;
        din_in)  mutate UartMidiImpl.cpp 's/^    midiDriver\.read();/    midiUart.read();/' || return 98; SIM=in; WANT='^FAIL  I5 ' ;;
        usb_out) mutate UsbMidiImpl.cpp '/^void UsbMidiImpl::sendNoteOn/,/^}/s/^    send(0x90, channel, note, velocity);/    (void)note; (void)velocity; (void)channel;/' || return 98; SIM=out; WANT='^FAIL  O2 ' ;;
        din_out) mutate UartMidiImpl.cpp 's/^    midiDriver\.sendNoteOn(note, velocity, channel);/    (void)note; (void)velocity; (void)channel;/' || return 98; SIM=din; WANT='^FAIL  D1 ' ;;
        none)    SIM=din; WANT='' ;;
        *) echo "imx_midi_mutant.sh: unknown mutant $NAME" >&2; return 99 ;;
    esac
    # the .d files of the last run name its deleted temp copy: drop the two driver objects so make does not look for that path
    rm -f "$OUT_DIR"/obj/imxmidi/UsbMidiImpl.[od] "$OUT_DIR"/obj/imxmidi/UartMidiImpl.[od]
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX PRODUCT=PLUS OUT="$OUT_DIR" IMXM_SRC="$M/src" >"$M/make.log" 2>&1 || { tail -30 "$M/make.log"; echo "imx_midi_mutant.sh: the $NAME sim did not build" >&2; return 2; }
    [ -x "$OUT_DIR/ui_shot" ] || { echo "imx_midi_mutant.sh: no ui_shot at $OUT_DIR" >&2; return 2; }
    local o
    case "$SIM" in
        in)  o="$(IMX_MIDI_FLAVOURS=plus BIN_PLUS="$OUT_DIR/ui_shot" bash "$HERE/imx_midi_mpe_sim.sh" 2>&1)" ;;
        out) o="$(MPE_OUT_SKIP_UI=1 UI_SHOT_BIN="$OUT_DIR/ui_shot" bash "$HERE/mpe_out_sim.sh" 2>&1)" ;;
        din) o="$(IMX_DIN_FLAVOURS=plus BIN_PLUS="$OUT_DIR/ui_shot" bash "$HERE/imx_din_out_sim.sh" 2>&1)" ;;
    esac
    echo "mutant $NAME: $(echo "$o" | grep -E '^(FAIL|RESULT)' | head -4 | tr '\n' '|')"
    if [ "$NAME" = none ]; then echo "$o" | tail -1 | grep -q '^RESULT: GREEN'; return $?; fi
    echo "$o" | tail -1 | grep -q '^RESULT: RED' && echo "$o" | grep -q "$WANT"
}
for n in "$@"; do
    one "$n"; r=$?
    if [ "$r" = 0 ]; then echo "mutant $n: caught"; else echo "mutant $n: NOT CAUGHT (rc $r)"; rc=1; fi
done
exit $rc
