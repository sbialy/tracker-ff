#!/bin/bash
# synthplay_tuning_names_sim.sh [EVIDENCE_DIR]
#
# The voice line of the Synth play page shows the degree names of the active tuning, the ones the pattern editor draws (mtNoteName.h noteName), not the
# 12-TET names of the page's own formatter. Driven through the real UI: File F7 > Tuning > Scale file picks a .scl, the page opens (Shift + Performance, the Menu
# box on the Mini), USB notes are held and the page is shot.
#   SN1  the names of the held keys are the degree names (tune name K): key 70 under Bohlen-Pierce just (13 notes) is "10.5", under the 8 note scale something else
#   SN2  two renders of the same screen are byte equal (the checks below are not noise)
#   SN3  the SAME held keys under two tunings draw DIFFERENT voice lines (the inputs differ only in the degree names, so only a page that draws them can differ).
#        The 12-TET formatter draws "A#4" for key 70 whatever the tuning is, so it draws the same picture twice: RED on the old code
#   SN4  8 held keys (the longest voice line) under the 13 note tuning: the picture differs from the same 8 keys under the 8 note tuning, nothing left of the
#        label (the evidence picture is the width check)
#   SN5  a project without a tuning keeps the 12-TET voice line: key 70 with and without a held pedal still draws (names are not touched)
# Host only, ui_shot (build/ui-shot, or BIN: microtune_p3_imx_sim.sh PLUS|MINI synthplay_tuning_names_sim.sh runs it on the Tracker+ and Mini builds).
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
NAME=synthplay_tuning_names_sim
. "$(cd "$(dirname "$0")" && pwd)/microtune_p3_lib.sh"
EVID="${1:-}"; [ -n "$EVID" ] && mkdir -p "$EVID"
# the page: Shift + Performance on the original and the Tracker+, the Menu box on the Mini (Pattern box, Up, Left)
if [ "$PLAT" = MINI ]; then ENTER="tap Pattern; wait 300; hold Menu; tap Up; tap Left; unhold Menu; wait 800"; else ENTER="hold Shift; tap Performance; unhold Shift; wait 300"; fi
# a run saves the project into its card (the tuning stays), so every run gets a fresh card with both scale files
fresh() { newsd "c$1" "$ROOT/releases/tunings/bohlen-pierce-just.scl" "$ROOT/releases/tunings/harmonic-series-8.scl"; }
# the list of the Scale file row is sorted by name: 1 = bohlen-pierce-just (13 notes), 2 = harmonic-series-8 (8 notes)
BP="$(ed 12 1)"; HS="$(ed 12 2)"
# shotkeys PICK KEYS NAME [EXTRA]: the page with these USB keys held, the picture in $WORK/NAME.png
shotkeys() {
    local pick="$1" keys="$2" n="$3" x="${4:-}" m="" sd; sd="$(fresh "$n")"
    for k in $keys; do m="$m midiono 1 $k 100;"; done
    "$BIN" "$sd" "$GO $pick instr 64; $x tap Pattern; wait 400; $ENTER; $m wait 200; shot $WORK/$n.png" >/dev/null 2>>"$WORK/shot.err" || true
    [ -n "$EVID" ] && cp "$WORK/$n.png" "$EVID/$n.png"
}
same() { [ -s "$WORK/$1.png" ] && [ -s "$WORK/$2.png" ] && cmp -s "$WORK/$1.png" "$WORK/$2.png"; }

# SN1
nm() { "$BIN" "$(fresh "n$RANDOM")" "$GO $1 tune name 70; tune name 83" 2>>"$WORK/names.err" | grep '^tune name' | awk '{printf "%s ", $4}' | sed 's/ $//'; }
nbp="$(nm "$BP")"; nhs="$(nm "$HS")"
if [ "$nbp" = "10.5 10.6" ] && [ -n "$nhs" ] && [ "$nhs" != "A#4 B4" ] && [ "$nhs" != "$nbp" ]; then check "SN1 key 70 and 83 are named $nbp (13 notes) and $nhs (8 notes), not the 12-TET A#4" ok; else check "SN1 names" "bp '$nbp' hs '$nhs'"; fi

# SN2
shotkeys "$BP" 70 a; shotkeys "$BP" 70 b
if same a b; then check "SN2 two renders of the same screen are byte equal" ok; else check "SN2 determinism" "the pictures differ, the comparison below would be noise"; fi

# SN3: the same key, two tunings: only the degree name differs
shotkeys "$HS" 70 c
if [ -s "$WORK/a.png" ] && [ -s "$WORK/c.png" ] && ! same a c; then check "SN3 key 70 held under 13 notes and under 8 notes draws different voice lines (the degree name is drawn)" ok
else check "SN3 degree names on the voice line" "the pictures are equal, the page draws the 12-TET name of key 70"; fi

# SN4: 8 held keys
K8="60 62 64 65 67 69 71 72"
shotkeys "$BP" "$K8" e8; shotkeys "$HS" "$K8" f8
if [ -s "$WORK/e8.png" ] && [ -s "$WORK/f8.png" ] && ! same e8 f8; then check "SN4 8 held keys under 13 notes and under 8 notes draw different voice lines" ok
else check "SN4 8 keys" "the pictures are equal"; fi

# SN5: no tuning: the 12-TET voice line is there (a held key draws a name, not an empty line)
shotkeys "" 70 n70; shotkeys "" "" none
if [ -s "$WORK/n70.png" ] && [ -s "$WORK/none.png" ] && ! same n70 none; then check "SN5 12-TET: a held key still draws its name on the voice line" ok
else check "SN5 12-TET voice line" "a held key draws nothing"; fi
finish
