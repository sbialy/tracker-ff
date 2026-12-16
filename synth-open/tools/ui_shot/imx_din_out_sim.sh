#!/bin/bash
# imx_din_out_sim.sh
#
# MIDI DIN out on the Tracker+ and Mini sims (poly-sim-cleanup). MidiUart::write of host_imxmidi.cpp is a capture sink: every byte the real
# UartMidiImpl / Arduino MIDI library writes to the LPUART is kept until the script command "dinout" prints it as one line "dinout 90 54 64 ..."
# (hex) and clears it. "notesout usb|jack|both" is Config > MIDI > Notes out. Before this the DIN out bytes went nowhere and no sim could assert on them.
# Rows (each on both flavours):
#   D1  Notes out jack: a C E G chord on two instruments (the MIDI out channels 1 and 2) puts the bytes of three note ons and three note offs on the
#       DIN, and decoded (running status aware) they are the same notes, velocities and channels, in the same order, as the USB stream of the same
#       scenario ("midilog" lines of the real UsbMidiImpl / usb_midi.c path)
#   D2  Notes out usb (control): the DIN sink stays empty while the USB stream has the notes
#   D3  Notes out both: the DIN gets the same decoded stream as the USB
#   D4  "dinout" clears the sink: a second dinout straight after is empty
# A DIN driver that writes nothing goes RED on D1 and D3 (imx_midi_mutant.sh din_out, run_tests job imx_midi_mutants).
# BIN_PLUS / BIN_MINI pick the binaries, IMX_DIN_FLAVOURS="plus mini" (default) the flavours. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN_PLUS="${BIN_PLUS:-$ROOT/build/ui-shot-plus/ui_shot}"
BIN_MINI="${BIN_MINI:-$ROOT/build/ui-shot-mini/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/imx_din_out_sim.XXXXXX")"
trap 'rm -rf "${WORK:?}"' EXIT
FLAVOURS="${IMX_DIN_FLAVOURS:-plus mini}"
bin_of() { case "$1" in plus) echo "$BIN_PLUS";; mini) echo "$BIN_MINI";; esac; }
for f in $FLAVOURS; do [ -x "$(bin_of "$f")" ] || { echo "imx_din_out_sim.sh: no ui_shot for $f at $(bin_of "$f")" >&2; exit 99; }; done

fails=0
expect() { if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
differs() { if [ "$2" != "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      the control gave the same: %s\n' "$1" "$3"; fi; }

# run FLAVOUR NAME "script": the project is empty, MIDI instruments 48 and 49 (channel 1 and 2), the chord C E G, one pass of the pattern, Stop
CH3="setstep 0 0 60 48 0 0 0 0; setstep 1 0 64 48 0 0 0 0; setstep 2 0 67 49 0 0 0 0"
PLAY="tap Play; wait 300; tap Play; wait 200"
run() {
    local f="$1" n="$2" b; b="$(bin_of "$1")"
    mkdir -p "$WORK/$f"; rm -rf "${WORK:?}/$f/$n"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$b" "$WORK/$f/$n" "wait 500; instr 48; patlen 4; audio 1; midilog 1; $3" >"$WORK/$f/$n.raw" 2>"$WORK/$f/$n.err"
}
# the USB stream as "on NOTE VEL chCH" / "off NOTE chCH" lines, time dropped
usbs() { awk '/^midi on/ {print "on " $3 " " $4 " ch" $6} /^midi off/ {print "off " $3 " ch" $5}' "$WORK/$1/$2.raw" | paste -sd'|' -; }
# the DIN bytes of every "dinout" line of the run (K picks the Kth line), decoded with running status: "on NOTE VEL chCH" / "off NOTE chCH". A note on
# with velocity 0 is an off. Bytes that are not channel note messages are left out of the decoding
dins() { grep '^dinout' "$WORK/$1/$2.raw" | sed -n "$3p" | cut -d' ' -f2- | tr ' ' '\n' | awk '
    function hex(h,   i, c, r) { r = 0; h = tolower(h); for (i = 1; i <= length(h); i++) { c = index("0123456789abcdef", substr(h, i, 1)) - 1; r = r * 16 + c } return r }
    function emit() { ch = (st % 16) + 1; k = int(st / 16)
        if (k == 9 && d2 > 0) printf "%son %d %d ch%d", (n++ ? "|" : ""), d1, d2, ch
        else if (k == 8 || k == 9) printf "%soff %d ch%d", (n++ ? "|" : ""), d1, ch }
    NF == 0 { next }
    { v = hex($1) }
    v >= 248 { next }
    v >= 128 { st = v; have = 0; next }
    st >= 128 && int(st / 16) >= 8 && int(st / 16) <= 14 { if (!have) { d1 = v; have = 1; if (int(st / 16) == 12 || int(st / 16) == 13) have = 0 } else { d2 = v; have = 0; emit() } }
    END { printf "\n" }' | tr -d '\n'; }
nbytes() { grep '^dinout' "$WORK/$1/$2.raw" | sed -n "$3p" | awk '{print NF - 1}'; }

for F in $FLAVOURS; do
    echo "---- flavour $F ($(bin_of "$F"))"
    run "$F" usb "notesout usb; $CH3; dinout; $PLAY; dinout; dinout"
    run "$F" jack "notesout jack; $CH3; dinout; $PLAY; dinout; dinout"
    run "$F" both "notesout both; $CH3; dinout; $PLAY; dinout; dinout"
    want="$(usbs "$F" usb)"
    expect "D0 $F the USB stream of the chord has three note ons and three offs (the reference of the rows below)" "6 0" "$(echo "$want" | tr '|' '\n' | grep -c .) $(echo "$want" | tr '|' '\n' | grep -c '^on .* ch[^12]')"
    expect "D1 $F Notes out jack: the DIN bytes decode to the notes of the USB stream, same order" "$want" "$(dins "$F" jack 2)"
    expect "D1 $F ... six messages of at least two bytes each reached the sink (the raw bytes, not a count of calls)" "ok" "$([ "$(nbytes "$F" jack 2)" -ge 12 ] && echo ok || echo "$(nbytes "$F" jack 2) bytes")"
    expect "D1 $F ... nothing was on the sink before the Play (the first dinout is empty)" "0" "$(nbytes "$F" jack 1)"
    expect "D2 $F Notes out usb (control): the DIN sink stays empty" "0" "$(nbytes "$F" usb 2)"
    differs "D2 $F ... while the USB stream of the same run has the notes" "" "$(usbs "$F" usb)"
    expect "D3 $F Notes out both: the DIN decodes to the same stream as the USB" "$want" "$(dins "$F" both 2)"
    expect "D3 $F ... and the USB stream of that run is unchanged" "$want" "$(usbs "$F" both)"
    expect "D4 $F dinout cleared the sink: the next dinout is empty" "0" "$(nbytes "$F" jack 3)"
done
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
