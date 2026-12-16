#!/bin/bash
# song_tap_sim.sh: the Song tap of the Song screen (2.1, CHANGELOG): a clean tap of Song on the Song screen switches Patterns <-> Parts.
#
#   BIN=build/ui-shot[-plus|-mini]/ui_shot PLAT=OG|PLUS|MINI bash synth-open/tools/ui_shot/song_tap_sim.sh [WORKDIR]
#   (run_tests: microtune_p3_imx_sim.sh PLUS|MINI song_tap_sim.sh builds and copies the IMX binaries, the OG run is section Y of parts_sim.sh)
#
# The Song key: OG and Tracker+ have one. The Mini has none: its Song is the shifted Fn1 by default, which is Shift + Song and switches the view
# (fnbind 1 4 binds Song to Fn2 as Config > Function keys can, Fn2 then is the plain Song key, the case this sim is about).
#   1  Pattern -> Song only enters (no switch), taps switch Parts, Patterns, Parts
#   2  Song held + encoder (Mini: Plus10) is the tempo and does not switch the view
#   3  Song held with hold events is the peek: back on the Pattern screen at the release, no switch
#   4  another key while Song is held, or a hold, spoils the tap
#   5  Shift + Song (Mini: Shift + Fn1) and Shift + F8 still switch, once, and the release of Shift + Song is no tap
#   6  a tap while a Part plays keeps the view
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failed)" (exit 1).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
PLAT="${PLAT:-OG}"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
W="${1:-${TMPDIR:-/tmp}/song_tap_sim.$$}"
rm -rf "$W"; mkdir -p "$W"
fail=0
bad() { echo "FAIL: $*"; fail=$((fail+1)); }
ok() { echo "ok: $*"; }
[ -x "$BIN" ] || { echo "no $BIN"; echo "RESULT: RED (no binary)"; exit 1; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"
case "$PLAT" in
    MINI) PRE='fnbind 1 4;'; SONG=Fn2; SHSONG=Fn1; PAT=Fn1; ENC='tap Plus10';;
    *)    PRE=''; SONG=Song; SHSONG=Song; PAT=Pattern; ENC='enc 3';;
esac
run() { timeout 600 "$BIN" "$W/sd$1" "$PRE$2" > "$W/$1.log" 2>&1 || { echo "ui_shot exit $? ($1)"; tail -5 "$W/$1.log"; }; }
views() { grep -a '^parts count' "$W/$1.log" | sed 's/.* view \([01]\) .* screen \([a-z]*\).*/\1\2/' | tr '\n' ' '; }
ENTER="wait 1500;tap $PAT;wait 300;parts;tap $SONG;wait 300;parts"
echo "### 1 taps"
run t1 "$ENTER;tap $SONG;wait 300;parts;tap $SONG;wait 300;parts;tap $SONG;wait 300;parts"
V=$(views t1)
echo "$V" | grep -qE '^[01]pattern 0song 1song 0song 1song $' && ok "1 Pattern -> Song enters in Patterns, taps switch Parts, Patterns, Parts ($V)" || bad "1 tap sequence: [$V]"
echo "### 2 Song + encoder"
run t2 "$ENTER;proj;hold $SONG;$ENC;unhold $SONG;wait 300;proj;parts;hold $SONG;$ENC;unhold $SONG;wait 300;proj;parts"
T=$(grep -a '^proj tempo' "$W/t2.log" | sed 's/proj tempo //' | tr '\n' ' '); V=$(views t2)
echo "$T" | awk '{exit !($2>$1 && $3>$2)}' && ok "2 the tempo moves with Song held ($T)" || bad "2 tempo: [$T]"
echo "$V" | awk '{exit !($2=="0song" && $3==$2 && $4==$2)}' && ok "2 no view switch ($V)" || bad "2 views: [$V]"
echo "### 3 peek"
run t3 "wait 1500;tap $PAT;wait 300;parts;hold $SONG;repeat $SONG 3;wait 200;parts;unhold $SONG;wait 300;parts"
V=$(views t3)
echo "$V" | awk '{exit !($1 ~ /pattern$/ && $2 ~ /song$/ && $3 ~ /pattern$/ && substr($1,1,1)==substr($3,1,1))}' && ok "3 hold-peek shows Song, the release goes back to Pattern, view unchanged ($V)" || bad "3 peek: [$V]"
echo "### 4 spoiled taps"
run t4 "$ENTER;hold $SONG;tap Left;unhold $SONG;wait 300;parts;hold $SONG;tap Rec;unhold $SONG;tap Rec;wait 300;parts;hold $SONG;repeat $SONG 2;unhold $SONG;wait 300;parts"
V=$(views t4)
echo "$V" | awk '{exit !($2=="0song" && $3==$2 && $4==$2 && $5==$2)}' && ok "4 another key or a hold spoils the tap ($V)" || bad "4 spoiled: [$V]"
echo "### 4b pad"
run t4b "$ENTER;hold $SONG;pad 3;unhold $SONG;wait 300;parts;hold $SONG;pad 3;wait 100;unhold $SONG;wait 300;parts;tap $SONG;wait 300;parts"
V=$(views t4b)
echo "$V" | awk '{exit !($2=="0song" && $3==$2 && $4==$2 && $5=="1song")}' && ok "4b a pad while Song is held spoils the tap, a clean tap after it still switches ($V)" || bad "4b pad: [$V]"
echo "### 5 Shift + Song, Shift + F8"
run t5 "$ENTER;hold Shift;tap $SHSONG;unhold Shift;wait 300;parts;hold Shift;tap F8;unhold Shift;wait 300;parts;hold Shift;tap $SHSONG;unhold Shift;wait 300;parts"
V=$(views t5)
echo "$V" | awk '{exit !($2=="0song" && $3=="1song" && $4=="0song" && $5=="1song")}' && ok "5 Shift + Song and Shift + F8 switch once each ($V)" || bad "5 shifted: [$V]"
echo "### 6 playing"
run t6 "$ENTER;audio 1;hold Shift;tap Play;unhold Shift;wait 500;parts;tap $SONG;wait 300;parts"
[ "$(views t6 | awk '{print $NF}')" = "$(views t6 | awk '{print $(NF-1)}')" ] && grep -a '^parts count' "$W/t6.log" | tail -1 | grep -q ' play 1 ' && ok "6 a tap while the pattern plays is refused (view kept, still playing)" || bad "6 playing tap: $(grep -a '^parts count' "$W/t6.log" | tail -1 | cut -c1-120)"
grep -l 'model errors\|signal ' "$W"/*.log && bad "ui_shot model errors or a crash" || ok "no model error, no crash"
[ $fail -eq 0 ] && { echo "RESULT: GREEN"; exit 0; }
echo "RESULT: RED ($fail failed)"; exit 1
