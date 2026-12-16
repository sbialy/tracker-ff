#!/bin/bash
# master_djf_modfx_sim.sh [PNG_DIR]
#
# DJ Filter and ModFX on the Master: the page and the project state. Real UI, real file manager, real project.mtff load and save, plain ui_shot,
# host only, no device. Master > F4 is the Limiter screen, F7 on it opens the DJ Filter and ModFX page (the third page of the screen, F6 on it goes
# back to the limiter page). Places on the page: F1 DJ Filter, F2 DJ Res, F3 DJ Type (G13), F4 ModFX Type, F5 ModFX Send. The keys are project.mtff
# djf.knob, djf.res, djf.type, modfx.type and modfx.send, written only off their defaults (knob 128 = the centre, res 0, LP:HP, Chorus, send 0).
# One control per value: the DJ type and resonance live only on this page (and CC 90 / DJT), there is no second row for them.
#   M1  a project without the keys: the defaults, the page opens on them, the save writes no key
#   M2  edit the five values on the page, save: five lines in project.mtff, the live state is the base (save/load round trip with M3)
#   M3  the next power up reads them back and the page shows them
#   M4  a project saved before the keys (other keys only): the defaults, a save adds no key and keeps the other line
#   M5  the defaults typed in the file (knob 128, res 0, type 0, send 0) read as the defaults and the save drops them
#   M6  out of range lines (knob 300, res 0, type 9, send 101) read as the defaults
#   M7  a project load puts the base back over a live change (CC 89 moved the knob, projload brings the saved one)
#   M8  a DJF step FX in play does not touch the base (the knob stays the saved one while the pattern plays and after Stop)
#   M9  the values back to the defaults on the page: the five lines are gone again
#   M10 the keys walk all five columns (F4 selects ModFX Type), the Limiter page still skips the meter column
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
PNG_DIR="${1:-}"
[ -n "$PNG_DIR" ] && mkdir -p "$PNG_DIR"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/master_djf_modfx_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "master_djf_modfx_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
stage() { rm -rf "$1"; mkdir -p "$1"; "$BIN" "$1" "wait 100" >/dev/null 2>&1 || { echo "priming run failed"; exit 2; }; }   # a card with the Workspace of a first power up
run() {   # run SD SCRIPT -> $WORK/poke.out (the lines of the poke actions)
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" "$BIN" "$1" "$2" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; fails=$((fails+1)); }
    [ -f "$WORK/poke.out" ] || : >"$WORK/poke.out"
}
nth() { grep '^mfx ' "$WORK/poke.out" | sed -n "${1}p"; }
keys() { grep -E '^(djf|modfx)\.' "$1/Workspace/project.mtff" 2>/dev/null | tr '\n' ',' | sed 's/,$//'; [ -f "$1/Workspace/project.mtff" ] || true; }
png() { [ -n "$PNG_DIR" ] && echo "shot $PNG_DIR/master_djf_modfx_$1.png; "; }
OPEN='tap Master; wait 800; tap F4; wait 600'
PAGE="$OPEN; tap F7; wait 600"

echo "### M1 no keys: the defaults, the page, no key written"
sd="$WORK/m1"; stage "$sd"
run "$sd" "wait 300; poke mfx; $OPEN; poke mfx; tap F7; wait 600; poke mfx; $(png page_default)poke projsave"
check "M1 the defaults after the load" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 1)"
check "M1 the Limiter screen first" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=limiter place=0" "$(nth 2)"
check "M1 F7 opens the page" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=0" "$(nth 3)"
check "M1 the save writes no djf or modfx key" "" "$(keys "$sd")"

echo "### M2 edit the five values, save"
sd="$WORK/m2"; stage "$sd"
run "$sd" "$PAGE; tap F1; enc -20; tap F2; enc 51; tap F3; enc 1; tap F4; enc 2; tap F5; enc 30; wait 300; poke mfx; $(png page_edited)poke projsave"
check "M2 the base after the edits (knob 108 = low-pass, res 51, LP:BS, Flanger, send 30)" "mfx knob=108 res=51 dtype=1 type=2 send=30 live=2 page=mfx place=4" "$(nth 1)"
check "M2 project.mtff holds the five keys" "djf.knob 108,djf.res 51,djf.type 1,modfx.type 2,modfx.send 30" "$(keys "$sd")"

echo "### M3 the next power up"
run "$sd" "wait 300; poke mfx; $PAGE; poke mfx; $(png page_reloaded)wait 10"
check "M3 the base is back after the load" "mfx knob=108 res=51 dtype=1 type=2 send=30 live=2 page=none place=0" "$(nth 1)"
check "M3 and the page opens on it" "mfx knob=108 res=51 dtype=1 type=2 send=30 live=2 page=mfx place=0" "$(nth 2)"

echo "### M4 a project from before the keys"
sd="$WORK/m4"; stage "$sd"
printf 'tffproj 1\ntsp.project -3\n' > "$sd/Workspace/project.mtff"
run "$sd" "wait 300; poke mfx; poke projsave"
check "M4 the defaults" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 1)"
check "M4 the save adds no djf or modfx key" "" "$(keys "$sd")"
check "M4 and keeps the transpose line" "tsp.project -3" "$(grep '^tsp.project' "$sd/Workspace/project.mtff")"

echo "### M5 the default values typed in the file"
sd="$WORK/m5"; stage "$sd"
printf 'tffproj 1\ndjf.knob 128\ndjf.res 0\ndjf.type 0\nmodfx.type 0\nmodfx.send 0\n' > "$sd/Workspace/project.mtff"
run "$sd" "wait 300; poke mfx; poke projsave"
check "M5 the defaults" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 1)"
check "M5 the save drops the lines" "" "$(keys "$sd")"

echo "### M6 out of range lines"
sd="$WORK/m6"; stage "$sd"
printf 'tffproj 1\ndjf.knob 300\ndjf.res 0\ndjf.type 7\nmodfx.type 9\nmodfx.send 101\n' > "$sd/Workspace/project.mtff"
run "$sd" "wait 300; poke mfx"
check "M6 the defaults" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 1)"

echo "### M7 a project load over a live change"
sd="$WORK/m7"; stage "$sd"
printf 'tffproj 1\ndjf.knob 40\ndjf.res 90\ndjf.type 2\nmodfx.type 3\nmodfx.send 25\n' > "$sd/Workspace/project.mtff"
run "$sd" "wait 300; poke mfx; ccin 1 1; midicc 1 89 100; midicc 1 90 5; poke mfx; poke projload; poke mfx"
check "M7 the saved base" "mfx knob=40 res=90 dtype=2 type=3 send=25 live=3 page=none place=0" "$(nth 1)"
check "M7 CC 89 and CC 90 move the knob and the resonance" "mfx knob=201 res=10 dtype=2 type=3 send=25 live=3 page=none place=0" "$(nth 2)"
check "M7 the project load brings the base back" "mfx knob=40 res=90 dtype=2 type=3 send=25 live=3 page=none place=0" "$(nth 3)"

echo "### M8 a DJF step FX in play leaves the base alone"
sd="$WORK/m8"; stage "$sd"
printf 'tffproj 1\ndjf.knob 40\n' > "$sd/Workspace/project.mtff"
S="sampletone 0; instr 0; audio 1; seed 5; setstep 0 0 60 0 60 200 0 0; setstep 0 4 -1 0 60 20 0 0; patlen 16"
run "$sd" "wait 300; $S; tap Play; wait 900; poke mfx; tap Play; wait 300; poke mfx"
check "M8 while the pattern plays" "mfx knob=40 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 1)"
check "M8 after Stop" "mfx knob=40 res=0 dtype=0 type=0 send=0 live=0 page=none place=0" "$(nth 2)"

echo "### M9 the defaults back on the page"
sd="$WORK/m9"; stage "$sd"
printf 'tffproj 1\ndjf.knob 40\ndjf.res 90\ndjf.type 2\nmodfx.type 3\nmodfx.send 25\n' > "$sd/Workspace/project.mtff"
run "$sd" "wait 300; $PAGE; tap F1; enc 88; tap F2; enc -90; tap F3; enc -3; tap F4; enc -3; tap F5; enc -25; wait 300; poke mfx; poke projsave"
check "M9 the defaults" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=4" "$(nth 1)"
check "M9 the five lines are gone" "" "$(keys "$sd")"

echo "### M10 the keys walk all five columns, the Limiter page still skips the meter column"
sd="$WORK/m10"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap F3; tap Right; poke mfx; tap Right; poke mfx; tap Right; poke mfx; tap Left; poke mfx; tap Left; tap Left; poke mfx; tap F4; poke mfx; tap F6; poke mfx; tap F3; tap Right; poke mfx"
check "M10 Right from DJ Type is ModFX Type" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=3" "$(nth 1)"
check "M10 Right again is ModFX Send" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=4" "$(nth 2)"
check "M10 Right at the last column stays" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=4" "$(nth 3)"
check "M10 Left from ModFX Send is ModFX Type" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=3" "$(nth 4)"
check "M10 Left twice more is DJ Res" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=1" "$(nth 5)"
check "M10 F4 selects ModFX Type" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=mfx place=3" "$(nth 6)"
check "M10 F6 goes back to the Limiter page" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=limiter place=0" "$(nth 7)"
check "M10 the Limiter page skips the meter column (Threshold, Right, Sidechain)" "mfx knob=128 res=0 dtype=0 type=0 send=0 live=0 page=limiter place=4" "$(nth 8)"

errs=$(cat "$WORK"/*.txt 2>/dev/null | grep -c "AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report" 0 "$errs"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
