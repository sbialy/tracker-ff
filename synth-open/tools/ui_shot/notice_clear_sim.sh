#!/bin/bash
# notice_clear_sim.sh [BIN]
#
# Every "Stop the playback first" style notice clears itself (core/interface/core/interfacePopups.cpp: showInfoNotice, kNoticeMs = 1500 ms). The root
# cause of the stuck notices: they were showInfoPopup boxes, which are modal (no timer, only an owner screen or a module switch hides them) and nobody owned
# them. The check reads the show flag of the popup control (poke popupshown), not the timer, so a box that stays up is seen.
# For each refused action a run starts the sequencer, does the action, and reads the screen at about 0.2 s (up), 1.0 s (still up) and 2.0 s (gone):
#   N1  Track Settings > Pair (F6) during Play        "Stereo pairs"  (applyProjPair, the original Tracker only)
#   N2  Project Settings > 4 FX Slots during Play     "4 FX"
#   N3  Project Settings > Tuning > Notes per period during Play        "Tuning"
#   N4  Project Settings > Tuning > Scale file during Play              "Tuning"
#   N5  Project Settings > Tuning > Reset tuning during Play            "Tuning"
#   N6  Track Settings > EQ menu, a third band on (the cap is 2)        "Track EQ"
# and the negative control NC: a modal showInfoPopup (poke popupmodal) is still up after 2.5 s, so the 2.0 s check can fail.
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
[ -x "$BIN" ] || { echo "notice_clear_sim.sh: no $BIN (ui_shot.sh pattern builds it)" >&2; exit 2; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/notice_clear_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
TS='tap Master; wait 500; tap Master; wait 500; tap Master; wait 500; tap Master; wait 700;'   # Track Settings
PS='tap File; wait 800; tap F7; wait 800;'                                                      # Project Settings
TUN='tap Down 30; tap Up 1; tap F8; wait 300;'                                                  # its Tuning group (the row above the last)
PROBE='wait 100; popupshown; wait 800; popupshown; wait 1100; popupshown'
# probe NAME "commands": a card with a Scala file, the sequencer playing, the action, then the three reads. Prints the three popupshown lines
probe() {
    local sd="$WORK/$1"; rm -rf "$sd"; mkdir -p "$sd/Tunings"; cp "$ROOT/releases/tunings/just-major-5limit.scl" "$sd/Tunings/"
    "$BIN" "$sd" "wait 100" >/dev/null 2>&1
    "$BIN" "$sd" "wait 300; instr 0; setstep 0 0 60 0 0 0 0 0; tap Play; wait 400; $2 $PROBE" 2>/dev/null | grep -a '^popupshown'
}
# one scenario: the box is up right after, still up at about 1.0 s (under the 1.5 s of the notice), gone at about 2.0 s, and it was a timed notice (modal=0)
scenario() {   # ID TEXT "label" "commands"
    local out; out="$(probe "$1" "$4")"
    check "$1 $3: up right after the refusal ('$2')" "popupshown 1 modal=0 '$2'" "$(sed -n 1p <<<"$out" | cut -c1-$((23 + ${#2})))"
    check "$1 $3: still up at about 1 s" "1 modal=0" "$(sed -n 2p <<<"$out" | awk '{print $2, $3}')"
    check "$1 $3: gone at about 2 s" "popupshown 0 modal=0 ''" "$(sed -n 3p <<<"$out")"
}
scenario N1 "Stereo pairs" "Track Settings Pair during Play" "$TS tap Down 2; tap F6; wait 100; enc 1; wait 300;"
scenario N2 "4 FX" "Project Settings 4 FX Slots during Play" "$PS tap F8; wait 300; enc 1; tap F8; wait 100;"
scenario N3 "Tuning" "Tuning Notes per period during Play" "$PS $TUN tap F8; wait 200; enc 1; tap F8; wait 100;"
scenario N4 "Tuning" "Tuning Scale file during Play" "$PS $TUN tap Up 20; tap Down 12; tap F8; wait 200; enc 1; tap F8; wait 100;"
scenario N5 "Tuning" "Tuning Reset tuning during Play" "$PS $TUN tap Up 20; tap Down 14; tap F8; wait 100;"
scenario N6 "Track EQ" "Track EQ third band" "$TS tap Down 2; tap F7; wait 200; tap F7; wait 400; tap F4; enc 3; wait 200; tap Down; enc 3; wait 200; tap Down; enc 3; wait 100;"
# the negative control: a modal box is not cleared, and the read at 2.0 s sees it (so the checks above can fail)
out="$("$BIN" "$WORK/nc" "wait 300; popupmodal; wait 200; popupshown; wait 2500; popupshown" 2>/dev/null | grep -a '^popupshown')"
check "NC a modal showInfoPopup is up at the start" "popupshown 1 modal=1 'negative control'" "$(sed -n 1p <<<"$out")"
check "NC and still up after 2.5 s (what the stuck notices did)" "popupshown 1 modal=1 'negative control'" "$(sed -n 2p <<<"$out")"
# and a notice that has not run out is seen: the 1.0 s read of N1 above is the control for the 2.0 s one (same run, same poke)
echo "RESULT: $([ "$fails" = 0 ] && echo GREEN || echo "RED ($fails failing of $checks)")"
[ "$fails" = 0 ]
