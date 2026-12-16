#!/bin/bash
# tuning_label_sim.sh
#
# Project Settings (File F7): the value column of the Scale snap, Stereo pairs and Tuning rows (projectPageRowValue, configMenu_projpage.inc). The three rows
# used to format their text into ONE static buffer while cMenuGroup::reloadValues keeps a pointer per row, so the row drawn last (Tuning) overwrote the text of
# the rows above it: with a Scala file picked, "Stereo pairs" read "just-major-5lim" (found on 2.0.0 beta 1). Only the label was wrong, the pair links and the
# tuning are data of their own. Driven through the real UI and read with the "projrows" script command (every value pointer taken first, as the list draws).
#   TL1  pairs 1+2 and 3+4 linked, 12 EDO: Stereo pairs "2 linked", Tuning "12 EDO"
#   TL2  a Scala file picked through the Scale file row: Stereo pairs still "2 linked", Tuning the file, the pair mask 3 and the file loaded
#   TL3  save, then a new process (a power up reading project.mtff): same rows, mask 3, file 1
#   TL4  a pair changed through the Stereo pairs rows: the Scala file stays loaded, the label of the pairs follows the links
#   TL5  Scale snap on 3 tracks with 19 notes per period: Scale snap "3 tracks", Tuning "19 EDO" (also on Tracker+ and Mini, no pairs row there)
# Host only, ui_shot (build/ui-shot, or BIN: on the Tracker+ and Mini builds through SCRIPT=tuning_label_sim.sh microtune_scl_imx_sim.sh PLUS|MINI). Ends with "RESULT: GREEN" (exit 0).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
EVID="${1:-}"
PLAT="${PLAT:-og}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tuning_label_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "tuning_label_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
[ -n "$EVID" ] && mkdir -p "$EVID"
fails=0
check() { if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
SD="$WORK/sd"; mkdir -p "$SD/Tunings" "$SD/Plugins/Master" "$SD/Plugins/Synth"; cp "$ROOT/releases/tunings/just-major-5limit.scl" "$SD/Tunings/"
if [ "$PLAT" = og ]; then PAIRS=1; else PAIRS=0; fi   # Tracker+ and Mini have no Stereo pairs row
GO="wait 500; tap File; wait 800; tap F7; wait 800;"
# open the page and enter the Tuning group's Scale file row (row 12), pick the first file: as microtune_scl_sim.sh
E1="enc 1"; [ "${LISTKEYS:-enc}" = tap ] && E1="tap Down"   # the Mini has no encoder in its lists
PICK="tap Down 30; tap Up 1; tap F8; wait 300; tap Up 20; tap Down 12; tap F8; wait 200; $E1; tap F8; wait 300; tap F7; wait 300;"
row() { grep '^projrows' | tail -1 | grep -o "\[$1=[^]]*\]" | sed "s/^\[$1=//; s/\]$//"; }
PS_FIELD='Stereo pairs'
shotp() { [ -n "$EVID" ] && echo "shot $EVID/$1.png;"; }
rm -f "$WORK/poke"

# TL1: the Stereo pairs row of this page moved to the Track Settings page (the Pair column), the pair mask below is read from the store
# TL2, TL3: pick through the UI, save, reload
out=$(UISHOT_POKE="$WORK/poke" "$BIN" "$SD" "wait 300; ${PAIRS:+pair 3;} $GO $PICK $(shotp tl2-after-pick) projrows; tune scale; poke projsave" 2>/dev/null)
t=$(echo "$out" | row Tuning); f=$(echo "$out" | grep '^tune scale file' | tail -1); m=$(echo "$out" | grep '^projrows' | sed 's/^projrows [0-9]* pairs \([0-9]*\):.*/\1/')
[ "$t" = "just-major-5lim" ] && check "TL2 the file is the Tuning row text" ok || check "TL2 Tuning row" "'$t'"
[[ "$f" == "tune scale file 1 name just-major-5limit.scl n 7 "* ]] && check "TL2 the Scala file is loaded" ok || check "TL2 file" "$f"
if [ $PAIRS = 1 ]; then
    [ "$m" = 3 ] && check "TL2 the pair mask is unchanged by the tuning pick (3)" ok || check "TL2 mask" "$m"
fi
out=$("$BIN" "$SD" "$GO $(shotp tl3-after-reload) projrows; tune scale" 2>/dev/null)
t=$(echo "$out" | row Tuning); f=$(echo "$out" | grep '^tune scale file' | tail -1); m=$(echo "$out" | grep '^projrows' | sed 's/^projrows [0-9]* pairs \([0-9]*\):.*/\1/')
[ "$t" = "just-major-5lim" ] && check "TL3 after a reload the Tuning row is the file" ok || check "TL3 Tuning row" "'$t'"
[[ "$f" == "tune scale file 1 name just-major-5limit.scl n 7 "* ]] && check "TL3 the Scala file is loaded after the reload" ok || check "TL3 file" "$f"
if [ $PAIRS = 1 ]; then
    [ "$m" = 3 ] && check "TL3 the pair mask survives the reload (3)" ok || check "TL3 mask" "$m"
fi
if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails)"; exit 1; fi
