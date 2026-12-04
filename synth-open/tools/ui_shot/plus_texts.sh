#!/bin/bash
# plus_texts.sh [SIM...]   (parity R1 rows 10, 21 and 30 text)  SIM FIGURES ONLY, no device
# The honest hint texts of Tracker+ and the Mini. The screen dump of a flow cuts a long description after about 60 characters, so the sentences of
# these three texts are looked up in the strings of the sim binary (the same sources as the image):
#   row 10  Tuning, Notes/period:  "synth tracks on plugin engines" present, "Applies to sample and synth tracks" gone
#   row 21  Morph FX:              "Shift + Left or Right" present, "else slot 1." gone
#   row 30  Tape FX:               "A part on a built-in engine plays the note and ignores the Tape." present, the old "A synth track" sentence gone
# Default SIMs: the Tracker+ and the Mini sim of this tree.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SIMS=("$@"); [ ${#SIMS[@]} -gt 0 ] || SIMS=("$ROOT/build/ui-shot-plus-console-bridge/ui_shot" "$ROOT/build/ui-shot-mini-console-bridge/ui_shot")
fails=0
for A in "${SIMS[@]}"; do
    [ -x "$A" ] || { echo "plus_texts: no $A" >&2; exit 2; }
    S="$(mktemp "${TMPDIR:-/tmp}/plus_texts.XXXXXX")"; strings -a "$A" > "$S"
    has() { grep -qF -- "$1" "$S"; }
    chk() { if eval "$2"; then echo "ok    $(basename "$(dirname "$A")") $1"; else echo "FAIL  $(basename "$(dirname "$A")") $1"; fails=$((fails+1)); fi; }
    chk "row 10 plugin engines"   'has "synth tracks on plugin engines" && ! has "Applies to sample and synth tracks"'
    chk "row 21 morph target"     'has "Shift + Left or Right, slot 1 until set" && ! has "the Patch FX in the other FX column, else slot 1."'
    chk "row 30 tape destination" 'has "A part on a built-in engine plays the note and ignores the Tape." && ! has "A synth track plays the note and ignores the Tape."'
    rm -f "$S"
done
[ "$fails" = 0 ] && echo "plus_texts: GREEN" || { echo "plus_texts: RED ($fails)"; exit 1; }
