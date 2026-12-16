#!/bin/sh
# R2-14: the MK66 MIDI clock timer (priority 0) must not spin in usb_midi_write_packed when the host is not reading.
# The real usb_midi_write_packed (platforms/mk66/3rdparty/teensy_core/usb_midi.c) and the real onMidiClockTimer
# (platforms/mk66/source/TimerImpl.cpp) are cut out of the sources, the PRIMASK asm is dropped and the USB stack is
# stubbed (usb_midi_nowait_test.cpp). The test counts yield() calls and checks the timeout latch.
#   synth-open/tools/usb_midi_nowait/usb_midi_nowait_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/usbnw.XXXXXX"); trap 'rm -rf "$T"' EXIT
U="$ROOT/platforms/mk66/3rdparty/teensy_core/usb_midi.c"
M="$ROOT/platforms/mk66/source/TimerImpl.cpp"
# the globals and the writer, from "#define TX_PACKET_LIMIT" to the end of usb_midi_write_packed, minus the asm and the F_CPU table
awk '/^#define TX_PACKET_LIMIT/{on=1} on{print} on&&/^void usb_midi_write_packed/{fn=1} fn&&/^}/{exit}' "$U" \
  | grep -v '__asm__' | sed -e '/^#if F_CPU/,/^#endif/d' > "$T/write_packed.inc"
grep -q 'usb_midi_write_packed' "$T/write_packed.inc" || { echo "usb_midi_nowait_test: usb_midi_write_packed not found"; echo FAIL; exit 1; }
# the timer callback, from "void onMidiClockTimer()" to its closing brace
awk '/^void onMidiClockTimer\(\)/{on=1} on{print} on&&/^}/{exit}' "$M" > "$T/on_clock.inc"
grep -q 'cb();' "$T/on_clock.inc" || { echo "usb_midi_nowait_test: onMidiClockTimer not found"; echo FAIL; exit 1; }
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$(dirname "$0")/usb_midi_nowait_test.cpp" -o "$T/run"
"$T/run"
