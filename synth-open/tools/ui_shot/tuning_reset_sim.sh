#!/bin/bash
# tuning_reset_sim.sh
#
# Project Settings > Tuning > Reset tuning (tuningResetAction, connfigMenuActions.cpp): one press gives the tuning of a new project again, driven through the real UI
# and judged by the saved project.mtff of the Workspace and by a new process (a power up that reads it).
#   RS1  19 EDO as a loaded .scl (19 degrees) with the 1/1 key and Hz moved: saved, the project holds tune.n tune.root tune.hz tune.file tune.cents and Scale snap
#        reads "Off (tuned)". After the press: Tuning "12 EDO", Scale snap unlocked, 12 notes 1200 cents key 60 261.6256 Hz, no Scala file, no tune.* line after the
#        next save, the same after a reload
#   RS2  19 EDO with Ups+downs note names: tune.n and tune.names are saved, after the press names are Degrees again and nothing of tune.* is written
#   RS3  the default tuning: the press changes nothing and writes no tune line
#   RS4  the sequencer plays: the press is refused and the tuning stays
# Host only, ui_shot (build/ui-shot, or BIN: on the Tracker+ and Mini builds through SCRIPT=tuning_reset_sim.sh microtune_scl_imx_sim.sh PLUS|MINI). Ends with "RESULT: GREEN" (exit 0).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
EVID="${1:-}"
PLAT="${PLAT:-og}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tuning_reset_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "tuning_reset_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
[ -n "$EVID" ] && mkdir -p "$EVID"
fails=0
check() { if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
E1="enc 1"; [ "${LISTKEYS:-enc}" = tap ] && E1="tap Down"   # the Mini has no encoder in its lists
GO="wait 500; tap File; wait 800; tap F7; wait 800;"
# the Tuning group is entered from the end of the page (as tuning_label_sim.sh), its rows: 0 Notes/period .. 12 Scale file, 13 Note names, 14 Reset tuning
ENTER="tap Down 30; tap Up 1; tap F8; wait 300; tap Up 20;"
PICK="$ENTER tap Down 12; tap F8; wait 200; $E1; tap F8; wait 300; tap F7; wait 300;"
NAMES="$ENTER tap Down 13; tap F8; wait 200; $E1; tap F8; wait 300; tap F7; wait 300;"
RESET="$ENTER tap Down 14; tap F8; wait 300; tap F7; wait 300;"
shotp() { [ -n "$EVID" ] && echo "shot $EVID/$1.png;"; }
row() { grep '^projrows' | tail -1 | grep -o "\[$1=[^]]*\]" | sed "s/^\[$1=//; s/\]$//"; }
mtff() { grep '^tune\.' "$1/Workspace/project.mtff" 2>/dev/null | cut -d' ' -f1 | tr '\n' ' '; }
mksd() {   # NAME: a card with a 19 degree Scala file of equal steps
    local sd="$WORK/$1"; rm -rf "$sd"; mkdir -p "$sd/Tunings" "$sd/Plugins/Master" "$sd/Plugins/Synth"
    { echo "! 19edo.scl"; echo "19 equal steps"; echo " 19"; for i in $(seq 1 18); do awk -v i="$i" 'BEGIN {printf " %.5f\n", i * 1200 / 19}'; done; echo " 2/1"; } > "$sd/Tunings/19edo.scl"
    echo "$sd"; }
run() {   # SD "script": one process with the poke file of SD, the output on stdout
    UISHOT_POKE="$WORK/poke" "$BIN" "$1" "wait 300; $2" 2>/dev/null; }
rm -f "$WORK/poke"
want_state="tune n 12 period 1200000 root 60 hz 2616256"

# RS1: a 19 degree .scl, the 1/1 moved (tune keeps the file)
sd=$(mksd rs1)
run "$sd" "$GO $PICK tune 19 1200000 48 2640000; poke projsave" >/dev/null
before=$(mtff "$sd")
[ "$before" = "tune.n tune.root tune.hz tune.file tune.cents " ] && check "RS1 before: the project holds the Scala tuning (tune.n .root .hz .file .cents)" ok || check "RS1 before" "tune lines '$before'"
out=$(run "$sd" "$GO $ENTER $(shotp rs1-before-row) tap F7; wait 200; projrows; tune scale")
t=$(echo "$out" | row Tuning)   # the Scale snap row moved to the Track Settings page
[ "${t:0:5}" = "19edo" ] && check "RS1 before: Tuning '$t'" ok || check "RS1 before rows" "Tuning '$t'"
out=$(run "$sd" "$GO $RESET $(shotp rs1-after) projrows; tune; tune scale; tune names; poke projsave")
t=$(echo "$out" | row Tuning)
[ "$t" = "12 EDO" ] && check "RS1 the Tuning row reads '12 EDO' after the press" ok || check "RS1 Tuning row" "'$t'"
[ "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)" = "$want_state" ] && check "RS1 12 notes, 1200 cents, key 60, 261.6256 Hz" ok || check "RS1 tuning" "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)"
[ "$(echo "$out" | grep '^tune scale file' | tail -1)" = "tune scale file 0 name - n 12 period 1200000 deg" ] && check "RS1 the Scala file is dropped" ok || check "RS1 file" "$(echo "$out" | grep '^tune scale file' | tail -1)"
[ "$(mtff "$sd")" = "" ] && check "RS1 the saved project.mtff has no tune.* line" ok || check "RS1 after save" "tune lines '$(mtff "$sd")'"
out=$(run "$sd" "$GO projrows; tune; tune scale")
t=$(echo "$out" | row Tuning)
[ "$t" = "12 EDO" ] && [ "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)" = "$want_state" ] && [ "$(echo "$out" | grep '^tune scale file' | tail -1)" = "tune scale file 0 name - n 12 period 1200000 deg" ] && check "RS1 a new process (power up) reads 12 EDO, no file" ok || check "RS1 reload" "Tuning '$t' $(echo "$out" | grep -E '^tune (n|scale)' | tr '\n' '|')"

# RS2: 19 EDO with Ups+downs
sd=$(mksd rs2)
run "$sd" "tune 19; $GO $NAMES poke projsave" >/dev/null
[ "$(mtff "$sd")" = "tune.n tune.names " ] && check "RS2 before: tune.n and tune.names are saved" ok || check "RS2 before" "tune lines '$(mtff "$sd")'"
out=$(run "$sd" "$GO tune names")
[ "$(echo "$out" | grep '^tune names' | tail -1)" = "tune names 1 ok 1 active 1" ] && check "RS2 before: Ups+downs names are active" ok || check "RS2 before names" "$(echo "$out" | grep '^tune names' | tail -1)"
out=$(run "$sd" "$GO $RESET tune; tune names; poke projsave")
[ "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)" = "$want_state" ] && [ "$(echo "$out" | grep '^tune names' | tail -1 | cut -c1-12)" = "tune names 0" ] && check "RS2 after the press: 12 EDO, names Degrees" ok || check "RS2 after" "$(echo "$out" | grep -E '^tune (n|names)' | tr '\n' '|')"
[ "$(mtff "$sd")" = "" ] && check "RS2 the saved project.mtff has no tune.* line (tune.names gone too)" ok || check "RS2 after save" "tune lines '$(mtff "$sd")'"

# RS3: the default tuning, the press is a no-op
sd=$(mksd rs3)
out=$(run "$sd" "$GO $RESET tune; tune scale; poke projsave")
[ "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)" = "$want_state" ] && [ -z "$(mtff "$sd")" ] && check "RS3 the default tuning stays and writes no tune line" ok || check "RS3" "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1) lines '$(mtff "$sd")'"

# RS4: playing refuses
sd=$(mksd rs4)
out=$(run "$sd" "tune 19; $GO tap Play; wait 300; $RESET tune; tap Play; wait 200")
[ "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)" = "tune n 19 period 1200000 root 60 hz 2616256" ] && check "RS4 while the sequencer plays the tuning stays 19 EDO" ok || check "RS4" "$(echo "$out" | grep -E '^tune n [0-9]' | tail -1)"

if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails)"; exit 1; fi
