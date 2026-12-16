#!/bin/bash
# track_settings_sim.sh [PNG_DIR]
#
# The Track Settings overview, the 4th stop of the Master button cycle (synth-open/track_ui.cpp): 16 tracks by 8 settings, edited in place. Real UI, real
# project.mtff save, plain ui_shot, host only, no device. PRODUCT: og (default), plus or mini (the IMX sim binaries, build/ui-shot-plus and
# build/ui-shot-mini, the Mini reaches Master with Fn4 and turns values with Plus1 / Minus1). BIN runs a given ui_shot.
# The page keeps what the setters keep: a value changes through the setting's own setter, so project.mtff is the check.
#   T1  Master taps from Pattern: Master values, Track Mixer, Global Mixer, then Track Settings (4/4 without plugins), the next tap wraps to Master
#   T2  a page opened and left with no edit writes no key (the project file is byte equal to a plain save)
#   T3  Snap (F2): the encoder steps Off, Nearest, Down, Up on the track row, Down moves the row, the save has track.N.snap
#   T4  Groove (F3) and Swing (F4): a preset and a signed swing (cell Sw25% / Ti40%), the save has track.N.grv and track.N.groove, Delete puts both back
#   T5  Vol (F1): the encoder moves the volume, a second F1 mutes (cell Mute), a third un-mutes, Delete is the default volume
#   T6  Follow (F5): the encoder turns the mode on, a second F5 edits the chord track, Delete turns it off
#   T7  EQ (F7): the encoder picks a bank (B1), Delete back to Own. Duck (F8): the encoder makes the track the ducking source (Src), Delete clears it. The header strip points at Master > Limiter F6 for the depth
#   T8  Pair (F6, original Tracker only): link 5+6, both rows show the link, the file manager status is idle after the reload, unlink. On the Tracker+ and Mini the column reads n/a
#   T9  rows 9-16 (MIDI): Vol, Pair, EQ and Duck read n/a and take no edit, Snap and Groove work
#   T11 EQ menu: F7 again on the EQ column opens the Track EQ menu, a table of 3 bands by Bank, Type, Freq, Gain, Q: F1..F5 pick the parameter, Up and Down the band,
#       Left and Right the parameter, the encoder edits, Delete is the default, F7 (Back) returns. Negative controls: no list walk, no edit without a picked key
#   T13 the page opens on the Pattern editor cursor track
#   T14 header strip: scale and root above the grid
#   T15 Shift + Master opens the page from anywhere (not the Mini)
#   T12 the grid control exists (the control pool had a free slot)
#   T10 leave to Pattern and press Master: the overview opens again, a hold on Master goes to Master values
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
PNG_DIR="${1:-}"
[ -n "$PNG_DIR" ] && mkdir -p "$PNG_DIR"
PRODUCT="${PRODUCT:-og}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/track_settings_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
case "$PRODUCT" in
    og) B="$ROOT/build/ui-shot"; P=() ;;
    plus) B="$ROOT/build/ui-shot-plus"; P=(PLATFORM=IMX) ;;
    mini) B="$ROOT/build/ui-shot-mini"; P=(PLATFORM=IMX PRODUCT=MINI) ;;
    *) echo "PRODUCT og, plus or mini" >&2; exit 2 ;;
esac
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$B/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${P[@]+"${P[@]}"} OUT="$B" >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "track_settings_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"
if [ "$PRODUCT" = mini ]; then KEY=Fn4; MASTER='tap Fn4'; PLUS='Plus1'; MINUS='Minus1'; else KEY=Master; MASTER='tap Master'; PLUS=''; MINUS=''; fi
# enc N: the encoder on the original Tracker and the Tracker+, Plus1 / Minus1 taps on the Mini
enc() { if [ "$PRODUCT" = mini ]; then local n="$1" k="Plus1"; [ "$n" -lt 0 ] && { k="Minus1"; n=$((-n)); }; echo "tap $k $n"; else echo "enc $1"; fi; }
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
stage() { rm -rf "$1"; mkdir -p "$1"; "$BIN" "$1" "wait 100" >/dev/null 2>&1 || { echo "priming run failed"; exit 2; }; }
run() { rm -f "$WORK/poke" "$WORK/poke.out"; UISHOT_POKE="$WORK/poke" "$BIN" "$1" "$2" >"$WORK/out.txt" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; fails=$((fails+1)); }; [ -f "$WORK/poke.out" ] || : >"$WORK/poke.out"; }
blk() { awk -v n="$1" '/^tracks /{k++} k==n' "$WORK/poke.out"; }
nth() { sed -n "${1}p" "$WORK/poke.out"; }
# the Nth "row R name=... |vol|snap|groove|amt|follow|pair|eq|duck|" line of the poke output, and its cell C (1 vol .. 8 duck)
rowl() { grep '^row ' "$WORK/poke.out" | sed -n "${1}p"; }
cellof() { rowl "$1" | awk -F'|' -v c="$(( $2 + 1 ))" '{print $c}'; }
acts() { grep '^tracks ' "$WORK/poke.out" | sed 's/tracks active=\([01]\).*/\1/' | tr -d '\n'; }
keys() { grep -E "$2" "$1/Workspace/project.mtff" 2>/dev/null | tr '\n' ',' | sed 's/,$//'; }
png() { [ -n "$PNG_DIR" ] && echo "shot $PNG_DIR/track_settings_${PRODUCT}_$1.png; "; }
TAPS="$MASTER; wait 500; $MASTER; wait 500; $MASTER; wait 500; $MASTER; wait 700"
PAGE="$TAPS"

echo "### T1 the cycle"
sd="$WORK/t1"; stage "$sd"
run "$sd" "wait 300; $MASTER; wait 500; poke tracks; $MASTER; wait 500; poke tracks; $MASTER; wait 500; poke tracks; $MASTER; wait 700; poke tracks; $(png page)$MASTER; wait 500; poke tracks"
grep '^tracks ' "$WORK/poke.out" | awk '{print $2}' | tr '\n' ' ' > "$WORK/act"
check "T1 active after taps 1..5 (the 4th stop is the page, the 5th wraps)" "active=0 active=0 active=0 active=1 active=0 " "$(cat "$WORK/act")"

echo "### T2 open and leave with no edit"
sd="$WORK/t2"; stage "$sd"
run "$sd" "wait 300; poke projsave"; cp "$sd/Workspace/project.mtff" "$WORK/t2.base" 2>/dev/null || : > "$WORK/t2.base"
run "$sd" "wait 300; $PAGE; tap F3; tap F3; tap F5; tap F5; $MASTER; wait 400; poke projsave"
check "T2 a page opened and left without an edit writes the same file" "$(md5 -q "$WORK/t2.base")" "$(md5 -q "$sd/Workspace/project.mtff" 2>/dev/null)"

echo "### T3 Snap (F2), Down moves the row"
sd="$WORK/t3"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap F2; tap Down 2; $(enc 1); poke tracks 2; $(enc 1); $(enc 1); poke tracks 2; $(enc 1); poke tracks 2; $(enc -9); poke tracks 2; $(png snap)tap Down; $(enc 1); poke tracks 3; poke projsave"
check "T3 row 3 Snap Nearest" "Near" "$(cellof 1 2)"
check "T3 row 3 Snap Up after three steps" "Up" "$(cellof 2 2)"
check "T3 the encoder stops at Up" "Up" "$(cellof 3 2)"
check "T3 back to Off by steps" "" "$(cellof 4 2)"
check "T3 row 4 Snap Nearest, row 3 not changed by it" "Near" "$(cellof 5 2)"
check "T3 the save has the snap of row 4" "track.4.snap 1" "$(keys "$sd" '^track\.[0-9]+\.snap')"

echo "### T4 Groove (F3) and Swing (F4), Delete"
sd="$WORK/t4"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap F3; $(enc 2); poke tracks 0; tap F4; $(enc 25); poke tracks 0; poke projsave; tap F3; tap Delete; poke tracks 0; tap F4; tap Delete; poke tracks 0; poke projsave; tap F4; $(enc -40); poke tracks 0"
check "T4 Groove 2 steps is Push" "Push" "$(cellof 1 3)"
check "T4 Swing +25 reads Sw25%" "Sw25%" "$(cellof 2 4)"
check "T4 Groove Delete" "" "$(cellof 3 3)"
check "T4 Swing Delete" "" "$(cellof 4 4)"
check "T4 Swing -40 reads Ti40%" "Ti40%" "$(cellof 5 4)"
check "T4 the save is clean after Delete" "" "$(keys "$sd" '^track\.[0-9]+\.(grv|groove)')"

echo "### T5 Vol (F1), mute on the second press"
sd="$WORK/t5"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap F1; $(enc -10); poke tracks 0; tap F1; poke tracks 0; tap F1; poke tracks 0; tap Delete; poke tracks 0"
check "T5 -10 steps is lower" "-4.1" "$(cellof 1 1)"
check "T5 the second F1 mutes" "Mute" "$(cellof 2 1)"
check "T5 the third F1 un-mutes" "-4.1" "$(cellof 3 1)"
check "T5 Delete is the default volume" "0.0" "$(cellof 4 1)"

echo "### T6 Follow (F5), second press edits the chord track"
sd="$WORK/t6"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap Down 2; tap F5; $(enc 1); poke tracks 2; tap F5; $(enc 1); poke tracks 2; tap Delete; poke tracks 2"
check "T6 the mode on: a chord track and Snap" "Snap" "$(cellof 1 5 | awk '{print $2}')"
check "T6 the chord track moved" "1" "$([ "$(cellof 1 5)" != "$(cellof 2 5)" ] && echo 1 || echo 0)"
check "T6 Delete turns it off" "" "$(cellof 3 5)"

echo "### T7 EQ (F7) and Duck (F8)"
sd="$WORK/t7"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap Down 1; tap F7; $(enc 1); poke tracks 1; tap Delete; poke tracks 1; tap F8; $(enc 1); poke tracks 1; tap Down; poke tracks 2; tap Up; tap Delete; poke tracks 1"
check "T7 EQ bank 1" "B1" "$(cellof 1 7)"
check "T7 EQ Delete is Own" "" "$(cellof 2 7)"
check "T7 Duck source on row 2" "Src" "$(cellof 3 8)"
check "T7 not on row 3" "" "$(cellof 4 8)"
check "T7 Duck Delete clears it" "" "$(cellof 5 8)"
check "T7 the strip points at the Limiter page (Duck off)" "1" "$(blk 1 | grep '^ctx ' | grep -q 'Duck off - Limiter F6$' && echo 1 || echo 0)"
check "T7 the strip names the depth and the key (source set)" "1" "$(blk 3 | grep '^ctx ' | grep -q 'Duck 60% - Limiter F6$' && echo 1 || echo 0)"

echo "### T8 Pair (F6)"
sd="$WORK/t8"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap Down 4; tap F6; $(enc 1); poke tracks 4; poke tracks 5; wait 2500; poke tracks; tap Delete; poke tracks 4"
if [ "$PRODUCT" = og ]; then
    check "T8 the sample reload of the first link leaves no file manager status behind (console idle)" "fm=0" "$(grep '^tracks ' "$WORK/poke.out" | sed -n 3p | sed 's/.* \(fm=[0-9]*\)$/\1/')"
    check "T8 row 5 linked to 6" "=6" "$(cellof 1 6)"
    check "T8 row 6 linked to 5" "=5" "$(cellof 2 6)"
    check "T8 Delete unlinks" "" "$(cellof 3 6)"
else
    check "T8 the Pair column reads n/a on the Tracker+ and Mini" "n/a" "$(cellof 1 6)"
fi

echo "### T9 MIDI rows"
sd="$WORK/t9"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap Up; tap F1; $(enc -5); poke tracks 15; tap F7; $(enc 1); poke tracks 15; tap F2; $(enc 1); tap F3; $(enc 1); poke tracks 15"
check "T9 Vol n/a after an edit" "n/a" "$(cellof 1 1)"
check "T9 EQ n/a after an edit" "n/a" "$(cellof 2 7)"
check "T9 Snap works on row 16" "Near" "$(cellof 3 2)"
check "T9 Groove works on row 16" "Trip" "$(cellof 3 3)"

echo "### T10 leave and come back, hold"
sd="$WORK/t10"; stage "$sd"
run "$sd" "wait 300; $PAGE; poke tracks; hold $KEY; wait 100; repeat $KEY 2; wait 300; poke tracks; unhold $KEY; wait 400; poke tracks; tap Pattern; wait 400; poke tracks; $MASTER; wait 500; poke tracks"
check "T10 the page, a hold shows Master values, the release returns, away, back on the page" "10111" "$(acts)"

echo "### T11 EQ menu: F7 on the EQ column opens it, the F-keys pick the parameter (Bank, Type, Freq, Gain, Q), Up and Down the band, the encoder edits, F7 returns"
# block N of the poke output: the lines of the Nth "poke tracks" (tracks, ctx, grid, eqmenu, eqhead, eqrow x3, eqctx, row)
eqm() { blk "$1" | grep '^eqmenu '; }
eqcell() { blk "$1" | grep -a "^eqrow $2 " | awk -F'|' -v c="$(( $3 + 2 ))" '{print $c}'; }   # block, band 0..2, column 0 Bank .. 4 Q
sd="$WORK/t11"; stage "$sd"
run "$sd" "wait 300; $PAGE; tap Down 2; tap F7; wait 200; poke tracks 2; tap F7; wait 600; $(png eqmenu)poke tracks 2; $(enc 1); poke tracks 2; tap F1; $(enc 1); $(png eqbank)poke tracks 2; tap Delete; poke tracks 2; tap F2; $(enc 1); tap F3; $(enc 2); tap F4; $(enc 1); tap F5; $(enc 2); $(png eqedit)poke tracks 2; tap F6; tap F8; poke tracks 2; tap Down; tap F4; $(enc 3); poke tracks 2; tap F3; tap Down 4; $(enc 1); poke tracks 2; tap Left; poke tracks 2; tap Right 2; poke tracks 2; tap F5; tap Up 2; tap Delete; poke tracks 2; tap F4; tap Down 2; $(enc 3); wait 100; $(png eqrefused)poke tracks 2; tap F7; wait 600; $(png eqback)poke tracks 2; tap F7; wait 600; poke tracks 2; tap Left; poke tracks 2; tap F7; wait 600; poke tracks 2"
check "T11 the first F7 only picks the EQ column, the menu is closed" "open=0" "$(eqm 1 | awk '{print $2}')"
check "T11 the second F7 opens the menu on band 1, no column picked" "open=1 band=0 col=8" "$(eqm 2 | cut -d' ' -f2-)"
check "T11 the column heads name the F-keys F1..F5" "|Bank|Type|Freq|Gain|Q|" "$(blk 2 | grep '^eqhead' | cut -d' ' -f2)"
check "T11 the table is 3 bands by 5 parameters (3 rows, the defaults Own Bell 80 Hz 0 dB 1.0)" "3 Own/Bell/80 Hz/0 dB/1.0" "$(blk 2 | grep -c '^eqrow') $(for c in 0 1 2 3 4; do eqcell 2 0 $c; done | paste -sd/ -)"
check "T11 the three bands carry 80 Hz, 800 Hz and 12 kHz" "80 Hz/800 Hz/12 kHz" "$(for b in 0 1 2; do eqcell 2 $b 2; done | paste -sd/ -)"
check "T11 the strip names the bank and the bands on" "Own EQ  -  0 of 2 bands on" "$(blk 2 | grep '^eqctx' | cut -d' ' -f2-)"
check "T11 negative: the encoder with no F-key picked edits nothing" "Own/Bell/80 Hz/0 dB/1.0" "$(for c in 0 1 2 3 4; do eqcell 3 0 $c; done | paste -sd/ -)"
check "T11 F1 then the encoder picks Bank 1 (column 0)" "col=0 Bank 1" "$(eqm 4 | awk '{print $4}') $(eqcell 4 0 0)"
check "T11 the strip names Bank 1" "Bank 1  -  0 of 2 bands on" "$(blk 4 | grep '^eqctx' | cut -d' ' -f2-)"
check "T11 Delete on the Bank column is Own" "Own" "$(eqcell 5 0 0)"
check "T11 F2 encoder: band 1 Type moved off Bell" "1" "$([ "$(eqcell 6 0 1)" != Bell ] && echo 1 || echo 0)"
check "T11 F3 encoder x2: band 1 Freq moved off 80 Hz" "1" "$([ "$(eqcell 6 0 2)" != '80 Hz' ] && echo 1 || echo 0)"
check "T11 F4 encoder: band 1 Gain reads with a sign and a unit" "+1 dB" "$(eqcell 6 0 3)"
check "T11 F5 encoder x2: band 1 Q moved off 1.0" "1" "$([ "$(eqcell 6 0 4)" != 1.0 ] && echo 1 || echo 0)"
check "T11 the other bands stay on their defaults" "Bell/800 Hz/0 dB/1.0 Bell/12 kHz/0 dB/1.0" "$(for b in 1 2; do for c in 1 2 3 4; do eqcell 6 $b $c; done | paste -sd/ -; done | paste -sd' ' -)"
check "T11 the strip counts the band on" "Own EQ  -  1 of 2 bands on" "$(blk 6 | grep '^eqctx' | cut -d' ' -f2-)"
check "T11 F6 and F8 pick no parameter (the cursor stays on Q)" "band=0 col=4" "$(eqm 7 | awk '{print $3, $4}')"
check "T11 Up and Down pick the band and keep the parameter: Down, F4, encoder edits band 2 Gain" "band=1 col=3 +3 dB" "$(eqm 8 | awk '{print $3, $4}') $(eqcell 8 1 3)"
# the negative control: in the old list Down 4 from a cell walked 4 rows on and the encoder edited that row. Now Down wraps the bands (1 + 4 mod 3 = 2), the column stays Freq
check "T11 negative: Down 4 walks bands (wraps to band 3), the column stays Freq, the encoder edits Band 3 Freq" "band=2 col=2 14 kHz" "$(eqm 9 | awk '{print $3, $4}') $(eqcell 9 2 2)"
check "T11 negative: that edit left band 2 (+3 dB, Q 1.0) and band 1 untouched" "+3 dB/1.0 +1 dB" "$(eqcell 9 1 3)/$(eqcell 9 1 4) $(eqcell 9 0 3)"
check "T11 Left moves the parameter one back (Freq to Type)" "col=1" "$(eqm 10 | awk '{print $4}')"
check "T11 Right x2 moves it on (Type to Gain)" "col=3" "$(eqm 11 | awk '{print $4}')"
check "T11 F5, Up x2 (band 3 to band 1), Delete: band 1 Q is back to 1.0" "band=0 col=4 1.0" "$(eqm 12 | awk '{print $3, $4}') $(eqcell 12 0 4)"
check "T11 a third band on is refused (the cap is 2): band 3 Gain stays 0 dB" "0 dB" "$(eqcell 13 2 3)"
check "T11 F7 returns to the overview (menu closed, still the page, EQ column, 2 bd)" "open=0 active=1 col=6 2 bd" "$(eqm 14 | awk '{print $2}') $(blk 14 | grep '^tracks ' | awk '{print $2, $4}') $(cellof 14 7)"
check "T11 F7 again reopens, Left does not return (it moves the column)" "open=1 open=1" "$(eqm 15 | awk '{print $2}') $(eqm 16 | awk '{print $2}')"
check "T11 F7 returns again" "open=0" "$(eqm 17 | awk '{print $2}')"
check "T11 the overview keeps the Track Settings page through all of it" "1" "$(grep '^tracks ' "$WORK/poke.out" | awk '{print $2}' | sort -u | tr -d '\n' | grep -c '^active=1$')"

echo "### T12 the grid control"
sd="$WORK/t12"; stage "$sd"
run "$sd" "wait 300; $PAGE; poke tracks; $(png page)tap F1"
check "T12 the grid control was created (a full control pool gives handle -1 and a black page)" "1" "$(grep '^grid handle ' "$WORK/poke.out" | head -1 | awk '{print ($3 >= 0) ? 1 : 0}')"

echo "### T13 the page opens on the Pattern editor cursor track"
sd="$WORK/t12"; stage "$sd"
run "$sd" "wait 300; tap Pattern; wait 400; tap Right 6; cursor; $TAPS; poke tracks"
cur="$(grep -a '^cursor track' "$WORK/out.txt" | head -1 | awk '{print $3}')"
check "T13 the overview row is the cursor track" "row=${cur:-?}" "$(grep '^tracks ' "$WORK/poke.out" | tail -1 | awk '{print $3}')"
check "T13 the cursor was moved off track 0" "1" "$([ "${cur:-0}" -gt 0 ] && echo 1 || echo 0)"

echo "### T14 header strip: scale and root"
sd="$WORK/t14"; stage "$sd"
run "$sd" "wait 300; $PAGE; poke tracks"
check "T14 the strip names the pad scale and root note" "1" "$(grep '^ctx ' "$WORK/poke.out" | head -1 | grep -Eq '^ctx [A-Za-z].* [A-G]#?[0-9]( |$)' && echo 1 || echo 0)"

if [ "$PRODUCT" != mini ]; then
echo "### T15 Shift + Master opens the page from anywhere (original Tracker and Tracker+)"
sd="$WORK/t15"; stage "$sd"
run "$sd" "wait 300; tap Pattern; wait 400; hold Shift; wait 50; tap Master; wait 700; unhold Shift; wait 300; poke tracks; tap Pattern; wait 400; tap Master; wait 500; tap Master; wait 500; hold Shift; wait 50; tap Master; wait 700; unhold Shift; wait 300; poke tracks; tap Pattern; wait 400; tap Master; wait 500; poke tracks"
check "T15 from Pattern, from Track mixer, and a plain Master tap reopens the page it was left on" "111" "$(acts)"
fi

echo "RESULT: $([ "$fails" = 0 ] && echo GREEN || echo "RED ($fails failing)") ($checks checks)"
[ "$fails" = 0 ]
