#!/bin/bash
# tuning_degree_label_sim.sh [EVIDENCE_DIR]
#
# The pattern editor note column draws the whole name of a tuned key. The column was 3 characters wide (param_length[0] of trackerControl.h) while a tuned name is
# up to 4 ("10.5": two digit degree, a dot, the period counter), so 13 notes per period (Bohlen-Pierce just, releases/tunings/bohlen-pierce-just.scl) showed
# degrees 10..12 as "10.", "11.", "12." and the period counter never reached the screen. Only the drawing was short, the names are right (tune name K).
# Driven through the real UI: File F7 > Tuning > Scale file picks the .scl, then one step on track 1 holds key K and the pattern editor is shot.
#   DL1  the names of keys 70..72 and 83..85 are the 4 character "10.5" .. "12.6" (the formatter was never the bug)
#   DL2  the picture of two renders of the same screen is byte equal (the check below is not noise)
#   DL3  4 track layout: degree 10, 11 and 12 in period 5 and in period 6 draw DIFFERENT pictures (they differ only in the 4th character)
#   DL4  3 track layout with the V and m columns (vmcols 1): the same pairs differ
#   DL5  8 track layout with the note column alone (hold Pattern, tap Note: setPatternViewMode(1), the Mini and Tracker+ 8 track view): the same pairs differ
# Host only, ui_shot (build/ui-shot, or BIN: microtune_p3_imx_sim.sh PLUS|MINI tuning_degree_label_sim.sh runs it on the Tracker+ and Mini builds).
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
NAME=tuning_degree_label_sim
. "$(cd "$(dirname "$0")" && pwd)/microtune_p3_lib.sh"
EVID="${1:-}"; [ -n "$EVID" ] && mkdir -p "$EVID"
SD="$(newsd card "$ROOT/releases/tunings/bohlen-pierce-just.scl")"
PICK="$(ed 12 1)"
# shotkey KEY EXTRA NAME [AFTER]: one step with key KEY on track 1 step 1, the pattern editor, the picture in $WORK/NAME.png
shotkey() {
    "$BIN" "$SD" "$GO $PICK setstep 0 0 $1 0 0 0 0 0; $2 tap Pattern; wait 600; ${4:-} shot $WORK/$3.png" >/dev/null 2>>"$WORK/shot.err" || true
    [ -n "$EVID" ] && cp "$WORK/$3.png" "$EVID/$3.png"
}
same() { [ -s "$WORK/$1.png" ] && [ -s "$WORK/$2.png" ] && cmp -s "$WORK/$1.png" "$WORK/$2.png"; }

# DL1
names=$("$BIN" "$SD" "$GO $PICK tune name 70; tune name 71; tune name 72; tune name 83; tune name 84; tune name 85" 2>>"$WORK/names.err" | grep '^tune name' | awk '{printf "%s ", $4}' | sed 's/ $//')
if [ "$names" = "10.5 11.5 12.5 10.6 11.6 12.6" ]; then check "DL1 keys 70..72 and 83..85 are named 10.5 11.5 12.5 10.6 11.6 12.6" ok; else check "DL1 names" "got '$names'"; fi

# DL2: the same screen twice
shotkey 70 "" a; shotkey 70 "" b
if same a b; then check "DL2 two renders of the same screen are byte equal" ok; else check "DL2 determinism" "the pictures differ, the comparison below would be noise"; fi

# DL3, DL4: degree D in period 5 (key K) and period 6 (key K + 13) must not draw the same picture
for lay in 4 3; do
    if [ $lay = 3 ]; then X="vmcols 1;"; L="DL4 3 track V/m layout"; else X=""; L="DL3 4 track layout"; fi
    for k in 70 71 72; do
        shotkey "$k" "$X" "l$lay-$k"; shotkey "$((k + 13))" "$X" "l$lay-$((k + 13))"
        d=$((k - 60)); [ -s "$WORK/l$lay-$k.png" ] && [ -s "$WORK/l$lay-$((k + 13)).png" ] || { check "$L degree $d" "no picture"; continue; }
        if same "l$lay-$k" "l$lay-$((k + 13))"; then check "$L: degree $d period 5 and period 6 draw different pictures" "the 4th character of the name is not on the screen"
        else check "$L: degree $d period 5 and period 6 draw different pictures (the whole name is drawn)" ok; fi
    done
done
# DL5: the 8 track view of the note column (displayMode 1, tracksWidth 93): hold Pattern, tap Note
for k in 70 71 72; do
    V8="hold Pattern; tap Note; wait 400;"; shotkey "$k" "" "l8-$k" "$V8"; shotkey "$((k + 13))" "" "l8-$((k + 13))" "$V8"
    d=$((k - 60)); [ -s "$WORK/l8-$k.png" ] && [ -s "$WORK/l8-$((k + 13)).png" ] || { check "DL5 8 track layout degree $d" "no picture"; continue; }
    if same "l8-$k" "l8-$((k + 13))"; then check "DL5 8 track layout: degree $d period 5 and period 6 draw different pictures" "the 4th character of the name is not on the screen"
    else check "DL5 8 track layout: degree $d period 5 and period 6 draw different pictures (the whole name is drawn)" ok; fi
done
finish
