#!/bin/bash
# oxide_tapefile_sim.sh [--update]
#
# OXIDE's Tape File row on the real UI code of this tree (BRIDGE=1 ui_shot, the real oxide.plg under Unicorn). Host only.
# The row is listed only while the card has a .wav in /Waves or /System/Synths/Samples (open_load.h waveFileRowHidden), so an original Tracker
# user who copied only Plugins/Synth/ of the zip sees no Tape File at all (the report of 2.1.0, poly-oxide-tapefile-og-1214). Rows:
#   T1  card with Plugins/Synth only: no Tape File row (t1-no-waves, the behaviour the documents must warn about)
#   T2  the same card plus Waves/ staged the way package_release.sh does it (waves_curated.py stage): the row is there, None (t2-zip-waves)
#   T3  Tape File turned to a file of the zip: the row names it (t3-named)
#   T3b Tape File 144, the first entry after the 143 /Waves files: Bell_C4 of System/Synths/Samples/OXIDE (oxide_tape.py stage), the tape files of the zip (t3b-tape)
#   T4  UPGRADING.md tells an original Tracker user that OXIDE needs Waves/ (the sentence that says what to copy)
#   T5  the README-RELEASE.txt text of package_release.sh names OXIDE Tape File next to Waves/ (both copies of the text)
#   T6  CHANGELOG.md 2.1.0 says the Tape File row needs Waves/
# Each shot is byte equal to goldens/oxide_tapefile/ (--update writes them). Variables: PLG_DIR (default build/tests/modules), UI_SHOT_BIN.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/bridge_env.sh"
bridge_env "$ROOT" || exit 2
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot-bridge/ui_shot}"
G="$HERE/goldens/oxide_tapefile"; mkdir -p "$G"
UPD=0; [ "${1:-}" = "--update" ] && UPD=1
plg="${PLG_DIR:-$ROOT/build/tests/modules}"
[ -f "$plg/oxide.plg" ] || { echo "oxide_tapefile_sim.sh: no oxide.plg in $plg (set PLG_DIR)" >&2; exit 2; }
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" "${BRIDGE_ARGS[@]}" OUT="$(dirname "$BIN")" >"$(dirname "$BIN").make.log" 2>&1 || { tail -30 "$(dirname "$BIN").make.log"; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/oxide_tapefile_sim.XXXXXX")"; trap 'rm -rf "$WORK"' EXIT
fails=0
chk() { # name shot: byte equal to the golden
    if [ "$UPD" = 1 ]; then cp "$2" "$G/$1.png"; echo "updated $1"
    elif cmp -s "$2" "$G/$1.png"; then echo "ok    $1"
    else echo "FAIL  $1 differs from goldens/oxide_tapefile/$1.png"; fails=$((fails+1)); fi
}
has() { # name file pattern: the file holds the pattern
    if grep -Eq "$3" "$2"; then echo "ok    $1"; else echo "FAIL  $1 ($2 lacks /$3/)"; fails=$((fails+1)); fi
}
stage() { # DIR zip: Plugins/Synth only, or with Waves/ as the release package stages it
    rm -rf "$1"; mkdir -p "$1/Plugins/Synth"
    cp "$plg/oxide.plg" "$plg/oxide.plgi" "$1/Plugins/Synth/"
    [ "$2" = zip ] && { python3 -I "$HERE/../waves_curated.py" stage "$1" >/dev/null && python3 -I "$HERE/../oxide_tape.py" stage "$1" >/dev/null; }
}
OX='instr 64; tap Params; wait 1200; pickmodel OXIDE; wait 800; tap F8; wait 2500'
run() { (cd "$WORK" && "$BIN" "$1" "$2" >"$WORK/out.txt" 2>&1) || { echo "ui_shot failed:"; tail -3 "$WORK/out.txt"; fails=$((fails+1)); }; }

stage "$WORK/none" none; run "$WORK/none" "$OX; shot $WORK/t1.png";                         chk t1-no-waves "$WORK/t1.png"
stage "$WORK/zip" zip;   run "$WORK/zip" "$OX; shot $WORK/t2.png; enc 3; wait 1500; shot $WORK/t3.png; enc 141; wait 1500; shot $WORK/t3b.png"
chk t2-zip-waves "$WORK/t2.png"; chk t3-named "$WORK/t3.png"; chk t3b-tape "$WORK/t3b.png"
has "T4 UPGRADING.md: OXIDE needs the Waves/ folder" "$ROOT/UPGRADING.md" 'OXIDE.*`Waves/`'
has "T5 package_release.sh README text names OXIDE Tape File" "$ROOT/synth-open/tools/package_release.sh" 'Waves/ holds.*OXIDE Tape File'
has "T6 CHANGELOG.md: Tape File needs Waves/" "$ROOT/CHANGELOG.md" 'Tape File[^.]*row[^.]*(is not listed|is not shown|needs)[^.]*Waves'
has "T7 UPGRADING.md names the tape folder" "$ROOT/UPGRADING.md" 'System/Synths/Samples/OXIDE'
has "T8 CHANGELOG.md names the tape folder" "$ROOT/CHANGELOG.md" '(Bell_C4|tape files).*System/Synths/Samples/OXIDE'
has "T9 package_release.sh stages the tape files" "$ROOT/synth-open/tools/package_release.sh" 'oxide_tape.py" stage'
[ "$fails" = 0 ] && echo "oxide_tapefile_sim: all ok" || echo "oxide_tapefile_sim: $fails FAIL"
exit $((fails > 0))
