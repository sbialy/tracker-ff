#!/bin/bash
# patch_slots_sim.sh
#
# Patch step FX and the patch slots of a synth part, on the real sequencer, bank and project code of this tree (ui_shot, original Tracker
# flavour, FEATURE_SYNTH_OPEN). Host only. A bank of 3 filled slots (1, 2, 3, slot 0 is the base patch), the slot a poll sees is told
# from the values the part plays (poke rawvals) by comparing with one run per slot that plays it alone.
#   A  a Patch FX on a slot that holds no patch plays slot 0, it does not keep the last patch (step 0 slot 2, step 1 slot 9)
#   B  Patch 7 + Random FX Value 8 (the beta 4 report): the slots played over 3 x 24 polls, this tree and, when OLD_BIN is given, the build before
#   E  Random FX next to a Patch FX rolls among the FILLED slots only (seqPatchRoll.h): a) bank 0 1 2 (3 filled), full range, each slot a third,
#      b) 16 filled with 12 identical patches, the identical patch is 12 of 16 (75 %), c) a small amount stays inside its window counted in
#      filled slots, d) a deleted slot is never drawn
#   C  delete a slot: file gone in the Workspace, name gone from <P>.names, slot 0 refused, the open slot goes to slot 0, a slot the Patch FX
#      plays goes to slot 0 at once, the project save removes the project folder's copy, the project opened again has no slot, steps on it play slot 0
# UI_SHOT_BIN: the binary (default build/ui-shot/ui_shot). OLD_BIN: the same flavour built before the change (the B comparison, optional).
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
OLD_BIN="${OLD_BIN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/patch_slots.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
expect() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "expected: $2
      got:      $3"; fi; }
fresh() { rm -rf "$1"; mkdir -p "$1/Plugins/Master" "$1/Plugins/Synth"; }
RV=16; PATCH=46
# ui BIN SD "script": the answers of the pokes
ui() {
    local pk="$WORK/poke.$BASHPID.$RANDOM"
    rm -f "$pk" "$pk.out"
    UISHOT_POKE="$pk" ASAN_OPTIONS=detect_leaks=0 "$1" "$2" "$3" 2>"$pk.err" >/dev/null || { echo "ui_shot failed:"; tail -5 "$pk.err"; fails=$((fails+1)); }
    [ -f "$pk.out" ] && cat "$pk.out"
    rm -f "$pk" "$pk.out" "$pk.err"
}
# the setup: engine 64 on instrument 1, slots 1..3 filled with different values, slot 0 as it is
FILL="audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 1 20; poke slotfill 0 2 50; poke slotfill 0 3 80"
POLL() { local s=""; for i in $(seq 1 "$1"); do s="$s; poke rawvals 0; wait 115"; done; echo "${s#; }"; }
sigs() { grep '^rawvals' | awk '{print $NF}' | while read -r v; do printf '%s\n' "$v" | cksum | cut -d' ' -f1; done; }
# ---- which slot is which: one run per slot that plays it alone (slot 0: no FX). MAP: signature -> label
declare -A MAP
# buildmap "fill commands" label:slot ...   (slots that hold the same patch share a label)
buildmap() {
    local fill="$1"; shift; MAP=(); local spec lab s st out sg n=0 labels=""
    CUR_FILL="$fill"
    for spec in "$@"; do
        lab="${spec%%:*}"; s="${spec##*:}"
        sd="$WORK/map-$$-$RANDOM"; fresh "$sd"
        st="setstep 0 0 48 64 $PATCH $s 0 0"; [ "$s" = 0 ] && st="setstep 0 0 48 64 0 0 0 0"
        out="$(ui "$BIN" "$sd" "wait 500; $fill; tap Pattern; wait 1200; fx34on 1; patlen 1; $st; tap Play; wait 60; $(POLL 3); tap Play")"
        sg="$(sigs <<<"$out" | sort | uniq -c | sort -rn | head -1 | awk '{print $2}')"
        if [ -n "${MAP[$sg]:-}" ] && [ "${MAP[$sg]}" != "$lab" ]; then MAP[$sg]="${MAP[$sg]}=$lab"; else MAP[$sg]="$lab"; fi
        case " $labels " in *" $lab "*) ;; *) labels="$labels $lab"; n=$((n+1));; esac
        echo "map $lab (slot $s) signature $sg"
    done
    MAP_LABELS=$n
}
FILL="audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 1 20; poke slotfill 0 2 50; poke slotfill 0 3 80"
CUR_FILL="$FILL"
POLL() { local s=""; for i in $(seq 1 "$1"); do s="$s; poke rawvals 0; wait 115"; done; echo "${s#; }"; }
buildmap "$FILL" S0:0 S1:1 S2:2 S3:3
[ "$MAP_LABELS" = 4 ] && [ "${#MAP[@]}" = 4 ] && pass "0 the four slots play four different value sets" || fail "0 the four slots play four different value sets" "${#MAP[@]} signatures, $MAP_LABELS labels"
label() { while read -r g; do printf '%s ' "${MAP[$g]:-S?}"; done; }
# run BIN NAME SEED "steps" [POLLS]  -> the slot labels of the polls (the bank CUR_FILL builds)
run() {
    local sd="$WORK/run-$2-$$-$RANDOM"; fresh "$sd"
    local out; out="$(ui "$1" "$sd" "wait 500; $CUR_FILL; tap Pattern; wait 1200; fx34on 1; seed $3; patlen 4; $4; tap Play; wait 60; $(POLL "${5:-24}"); tap Play")"
    sigs <<<"$out" | label
}
counts() { tr ' ' '\n' | grep -v '^$' | sort | uniq -c | awk '{printf "%s=%s ", $2, $1}'; }

echo "### A a slot with no patch plays slot 0"
A="$(run "$BIN" a 0 "setstep 0 0 48 64 $PATCH 2 0 0; setstep 0 1 48 64 $PATCH 9 0 0; setstep 0 2 48 64 $PATCH 2 0 0; setstep 0 3 48 64 $PATCH 15 0 0" 24)"
echo "new: $A"
expect "A1 steps on slots 2, 9, 2, 15 play slots 2 and 0 only, both of them" "S0 S2" "$(tr ' ' '\n' <<<"$A" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"
if [ -n "$OLD_BIN" ]; then
    Ao="$(run "$OLD_BIN" ao 0 "setstep 0 0 48 64 $PATCH 2 0 0; setstep 0 1 48 64 $PATCH 9 0 0; setstep 0 2 48 64 $PATCH 2 0 0; setstep 0 3 48 64 $PATCH 15 0 0" 24)"
    echo "old: $Ao"
    expect "A2 before the change the part kept slot 2 (control)" "S2" "$(tr ' ' '\n' <<<"$Ao" | grep -v '^$' | sort -u | grep -v '^S0$' | tr '\n' ' ' | sed 's/ $//')"
fi
Ad="$(run "$BIN" ad 0 "setstep 0 0 48 64 $PATCH 9 0 0; setstep 0 1 48 64 $PATCH 9 0 0; setstep 0 2 48 64 $PATCH 9 0 0; setstep 0 3 48 64 $PATCH 9 0 0" 12)"
expect "A3 Patch 9 alone: slot 0" "S0" "$(tr ' ' '\n' <<<"$Ad" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"

echo "### B Patch 7 + Random FX Value 8, bank slots 0 1 2 3, 24 polls per seed"
STEPS=""; for st in 0 1 2 3; do STEPS="$STEPS; setstep 0 $st 48 64 $RV 8 $PATCH 7"; done; STEPS="${STEPS#; }"
TOT=""; TOTO=""
for seed in 0 1 2; do
    n="$(run "$BIN" b$seed "$seed" "$STEPS" 24)"; TOT="$TOT $n"
    echo "new seed $seed: $(counts <<<"$n")"
    if [ -n "$OLD_BIN" ]; then o="$(run "$OLD_BIN" bo$seed "$seed" "$STEPS" 24)"; TOTO="$TOTO $o"; echo "old seed $seed: $(counts <<<"$o")"; fi
done
echo "new total (72 polls): $(counts <<<"$TOT")"
[ -n "$OLD_BIN" ] && echo "old total (72 polls): $(counts <<<"$TOTO")"
expect "B1 only the slots of the bank are played (no S?)" "0" "$(tr ' ' '\n' <<<"$TOT" | grep -c 'S?')"
expect "B2 the part plays slot 0 at least once (an empty roll goes there)" "1" "$(tr ' ' '\n' <<<"$TOT" | grep -c '^S0$' | awk '{print ($1>0)?1:0}')"

S0SHARE="$(tr ' ' '\n' <<<"$TOT" | grep -v '^$' | awk '/^S0$/{a++} END{printf "%d", (NR ? a * 100 / NR : 0)}')"
echo "slot 0 share in B: $S0SHARE %"
expect "B3 bank 0 1 2 3, Patch 7 + Random 8: slot 0 is about a quarter of the polls (was 76 %), not more than 40 %" "1" "$([ "$S0SHARE" -le 40 ] && echo 1 || echo 0)"

# ---- E the Random FX rolls among the FILLED slots. SEEDS x POLLS polls per bank, the share of every label in %
SEEDS="${SEEDS:-5}"; EPOLLS="${EPOLLS:-120}"
# share LIST LABEL -> whole percent of the polls that played LABEL
share() { tr ' ' '\n' <<<"$1" | grep -v '^$' | awk -v L="$2" '$0 == L {a++} END{printf "%d", (NR ? a * 100 / NR : 0)}'; }
within() { local v="$1" want="$2" tol="$3"; [ "$v" -ge $((want - tol)) ] && [ "$v" -le $((want + tol)) ]; }
# eall BIN NAME STEPS: SEEDS runs of EPOLLS polls, all labels in one line
# the seeds run side by side (every ui_shot has its own card dir and poke files), the polls are joined in seed order
eall() {
    local seed; for seed in $(seq 1 "$SEEDS"); do run "$1" "$2$seed" "$seed" "$3" "$EPOLLS" >"$WORK/eall.$2.$seed" & done
    wait
    local o=""; for seed in $(seq 1 "$SEEDS"); do o="$o $(cat "$WORK/eall.$2.$seed")"; done; echo "$o"
}
# steps_for PATCH_VALUE RANDOM_AMOUNT: 4 steps with Random FX (slot 1) + Patch FX (slot 2)
steps_for() { local st o=""; for st in 0 1 2 3; do o="$o; setstep 0 $st 48 64 $RV $2 $PATCH $1"; done; echo "${o#; }"; }
FULL="$(steps_for 1 255)"

echo "### E1 3 filled slots (0, 1, 2), Patch 1 + Random 255 (the whole range)"
FILL3="audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 1 20; poke slotfill 0 2 80"
buildmap "$FILL3" S0:0 S1:1 S2:2
[ "$MAP_LABELS" = 3 ] && [ "${#MAP[@]}" = 3 ] && pass "E0 the three slots play three different value sets" || fail "E0 three signatures" "${#MAP[@]} signatures"
EA="$(eall "$BIN" ea "$FULL")"
echo "E1 polls: $(tr ' ' '\n' <<<"$EA" | grep -vc '^$'), $(counts <<<"$EA")"
for L in S0 S1 S2; do
    v="$(share "$EA" $L)"; within "$v" 33 5 && pass "E1 $L $v % (33 +-5)" || fail "E1 $L share" "$v % is outside 28..38"
done

echo "### E2 16 filled slots, 12 of them the same patch (slots 1..12), 13 14 15 and 0 different"
FILL16="audio 1; instr 64; tap Params; wait 1500"
for sl in $(seq 1 12); do FILL16="$FILL16; poke slotfill 0 $sl 50"; done
FILL16="$FILL16; poke slotfill 0 13 20; poke slotfill 0 14 80; poke slotfill 0 15 100"
buildmap "$FILL16" S0:0 ID:1 ID:7 ID:12 S13:13 S14:14 S15:15
[ "$MAP_LABELS" = 5 ] && [ "${#MAP[@]}" = 5 ] && pass "E0b slots 1, 7 and 12 are one patch, 0 13 14 15 four others" || fail "E0b signatures" "${#MAP[@]} signatures, $MAP_LABELS labels"
EB="$(eall "$BIN" eb "$(steps_for 7 255)")"
echo "E2 polls: $(tr ' ' '\n' <<<"$EB" | grep -vc '^$'), $(counts <<<"$EB")"
v="$(share "$EB" ID)"; within "$v" 75 5 && pass "E2 the identical patch $v % (75 +-5)" || fail "E2 identical patch share" "$v % is outside 70..80"
for L in S0 S13 S14 S15; do
    v="$(share "$EB" $L)"; within "$v" 6 5 && pass "E2 $L $v % (6 +-5, 1 of 16)" || fail "E2 $L share" "$v %"
done

echo "### E3 a small amount stays in its window of filled slots (filled: 0 2 5 9 14)"
FILL5="audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 2 10; poke slotfill 0 5 30; poke slotfill 0 9 50; poke slotfill 0 14 90"
buildmap "$FILL5" S0:0 S2:2 S5:5 S9:9 S14:14
[ "$MAP_LABELS" = 5 ] && [ "${#MAP[@]}" = 5 ] && pass "E0c five different patches" || fail "E0c signatures" "${#MAP[@]}"
EC1="$(eall "$BIN" ec1 "$(steps_for 5 1)")"
echo "E3 Patch 5 + Random 1 (ranks 1..3): $(counts <<<"$EC1")"
expect "E3a Patch 5 + Random 1 plays only the filled neighbours 2 5 9 (rank counted in filled slots)" "S2 S5 S9" "$(tr ' ' '\n' <<<"$EC1" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"
EC0="$(eall "$BIN" ec0 "$(steps_for 5 0)")"
expect "E3b Patch 5 + Random 0 plays slot 5 only" "S5" "$(tr ' ' '\n' <<<"$EC0" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"
EC2="$(eall "$BIN" ec2 "$(steps_for 7 1)")"
echo "E3 Patch 7 (empty, nearest filled 5, tie to the lower) + Random 1: $(counts <<<"$EC2")"
expect "E3c Patch 7 (empty) + Random 1 is centred on slot 5: 2 5 9" "S2 S5 S9" "$(tr ' ' '\n' <<<"$EC2" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"
ECS="$(eall "$BIN" ecs "$(steps_for 0 1)")"
expect "E3d Patch 0 + Random 1 stays in ranks 0..1: slots 0 and 2" "S0 S2" "$(tr ' ' '\n' <<<"$ECS" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"

echo "### E4 a deleted slot is never drawn (bank 0 1 2 3, slot 2 deleted, Patch 1 + Random 255)"
buildmap "$FILL" S0:0 S1:1 S2:2 S3:3
CUR_FILL="$FILL; poke slotdel 0 2; wait 200"
ED="$(eall "$BIN" ed "$FULL")"
echo "E4: $(counts <<<"$ED")"
expect "E4a slot 2 is never played, 0 1 3 all are" "S0 S1 S3" "$(tr ' ' '\n' <<<"$ED" | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"
for L in S0 S1 S3; do
    v="$(share "$ED" $L)"; within "$v" 33 5 && pass "E4 $L $v % (33 +-5)" || fail "E4 $L share" "$v %"
done
CUR_FILL="$FILL"

echo "### C delete a slot"
sd="$WORK/c"; fresh "$sd"
ST3="setstep 0 0 48 64 $PATCH 3 0 0"
out="$(ui "$BIN" "$sd" "wait 500; $FILL; poke slotname 0 1 One; poke slotname 0 2 Two; poke slotname 0 3 Three; poke slotstate 0; tap Pattern; wait 1200; fx34on 1; patlen 1; $ST3; projsave Projects Song1; wait 500")"
grep -E '^(slotname|slotstate)' <<<"$out"
expect "C1 slots 0..3 have a patch before" "0123" "$(ls "$sd/Workspace" | grep -E '^0(-[0-9]+)?\.patch$' | sed -E 's/^0-?//; s/\.patch//' | tr -d '\n' | sed 's/^/0/;s/^00/0/' | head -c 4)"
echo "names file: $(tr '\n' '|' <"$sd/Workspace/0.names")"
expect "C2 slot 2 and 3 are named in <P>.names" "2=Two 3=Three" "$(grep -E '^[23]=' "$sd/Workspace/0.names" | tr '\n' ' ' | sed 's/ $//')"
expect "C3 the project folder has the slot files" "0-1 0-2 0-3" "$(ls "$sd/Projects/Song1" | grep -E '^0-[0-9]\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"
sdB="$WORK/cB"; rm -rf "$sdB"; cp -R "$sd" "$sdB"   # the same card for the delete + save in one run (the pending delete is RAM state of one run)
# play the slot 3 step, delete slot 3 while it plays, the polls after it show slot 0
out="$(ui "$BIN" "$sd" "wait 500; audio 1; instr 64; tap Params; wait 1500; poke slotstate 0; tap Pattern; wait 1200; fx34on 1; patlen 1; $ST3; tap Play; wait 60; $(POLL 4); poke slotdel 0 3; $(POLL 4); tap Play; poke slotstate 0; poke slotdel 0 0; poke slotdel 0 9")"
echo "$(grep -E '^(slotdel|slotstate)' <<<"$out")"
L="$(sigs <<<"$out" | label)"; echo "polls around the delete of the slot the FX plays: $L"
expect "C4 the polls before the delete play slot 3, after it slot 0" "S3 S3 S3 S3 S0 S0 S0 S0" "$(echo "$L" | sed 's/ $//')"
expect "C5 slot 3 file is gone from the Workspace, 1 and 2 stay" "0-1 0-2" "$(ls "$sd/Workspace" | grep -E '^0-[0-9]+\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"
expect "C6 the name of slot 3 is gone from <P>.names, slots 1 and 2 stay" "1=One 2=Two" "$(grep -E '^[0-9]+=' "$sd/Workspace/0.names" | tr '\n' ' ' | sed 's/ $//')"
expect "C7 slot 0 is refused" "rc 0" "$(grep '^slotdel' <<<"$out" | tail -2 | head -1 | sed -E 's/.* (rc [01]) .*/\1/')"
expect "C8 the bank no longer has slot 3, has 1 and 2" "1110" "$(grep '^slotstate' <<<"$out" | tail -1 | sed -E 's/.* has ([01]{4}).*/\1/')"
expect "C9 the project folder still has the slot files until a save" "0-1 0-2 0-3" "$(ls "$sd/Projects/Song1" | grep -E '^0-[0-9]\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"
# one run: slot 3 deleted, slot 2 opened and deleted (the open slot), the save
sd="$sdB"
out="$(ui "$BIN" "$sd" "wait 500; poke slotdel 0 3; poke slotopen 0 2; poke slotdel 0 2; poke slotstate 0; projsave Projects Song1; wait 500")"
echo "$(grep -E '^(slotopen|slotdel|slotstate)' <<<"$out")"
expect "C10 deleting the open slot opens slot 0" "open 0" "$(grep '^slotdel' <<<"$out" | tail -1 | sed -E 's/.* (open [0-9]+) .*/\1/')"
expect "C11 the save removed the deleted files from the project folder, slot 1 stays" "0-1" "$(ls "$sd/Projects/Song1" | grep -E '^0-[0-9]\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"
expect "C12 and the names of the deleted slots from the project's <P>.names" "1=One" "$(grep -E '^[0-9]+=' "$sd/Projects/Song1/0.names" | tr '\n' ' ' | sed 's/ $//')"
# the project opened again on a card that has only the project folder
sd2="$WORK/c2"; fresh "$sd2"; mkdir -p "$sd2/Projects"; cp -R "$sd/Projects/Song1" "$sd2/Projects/Song1"
out="$(ui "$BIN" "$sd2" "wait 500; audio 1; projopen Projects Song1; wait 800; poke slotstate 0; tap Pattern; wait 1200; fx34on 1; patlen 2; setstep 0 0 48 64 $PATCH 1 0 0; setstep 0 1 48 64 $PATCH 2 0 0; tap Play; wait 60; $(POLL 8); tap Play")"
expect "C13 the opened project has slot 1 only (with slot 0)" "1100" "$(grep '^slotstate' <<<"$out" | sed -E 's/.* has ([01]{4}).*/\1/')"
expect "C14 the Workspace has no file of the deleted slots" "0-1" "$(ls "$sd2/Workspace" | grep -E '^0-[0-9]+\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"
echo "steps on slots 1 and 2 after the reopen: $(sigs <<<"$out" | label)"
expect "C15 after the reopen a step on slot 1 plays slot 1, one on the deleted slot 2 plays slot 0" "S0 S1" "$(sigs <<<"$out" | label | tr ' ' '\n' | grep -v '^$' | sort -u | tr '\n' ' ' | sed 's/ $//')"

echo "### D the Delete key on the slot selector (7th place of the Synth screen)"
sd="$WORK/d"; fresh "$sd"
out="$(ui "$BIN" "$sd" "wait 500; audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 1 20; poke slotfill 0 2 50; tap Right 6; wait 300; tap Delete; wait 400; poke popup; enc 1; wait 300; enc 1; wait 300; poke heading; tap Delete; wait 500; tap F7; wait 500; poke heading; poke slotstate 0; tap Delete; wait 500; tap F8; wait 800; poke heading; poke slotstate 0; poke popup")"
P="$(grep -E '^(popup|heading|slotstate)' <<<"$out" | sed -E 's/^heading label //; s/^slotstate part 0 open ([0-9]+) has ([01]{4}).*/open \1 \2/' | tr '\n' '|')"
echo "$P"
expect "D1 Delete on slot 0 is refused, Cancel keeps slot 2, Delete confirms: slot 0 open, slot 2 gone, popup" "popup 'Slot 0 can't be deleted'|Slot 2:|Init|Slot 2:|Init|open 2 1110|Slot 0:|Init|open 0 1100|popup 'Slot 2 deleted'|" "$P"
expect "D2 the Workspace file of slot 2 is gone" "0-1" "$(ls "$sd/Workspace" | grep -E '^0-[0-9]+\.patch$' | sed 's/\.patch//' | tr '\n' ' ' | sed 's/ $//')"

echo "### E2 cancel the patch Load browser with slot 2 open keeps slot 2 (original Tracker, and Tracker+ / Mini when PLUS_BIN / MINI_BIN name a ui_shot of that flavour)"
cancel_row() {  # NAME BIN SELECT-SLOT-2-KEYS
    local sd="$WORK/cancel-$1"; fresh "$sd"
    local out; out="$(ui "$2" "$sd" "wait 500; audio 1; instr 64; tap Params; wait 1500; poke slotfill 0 1 20; poke slotfill 0 2 50; $3; wait 300; poke heading; tap F7; wait 700; tap F7; wait 700; poke heading")"
    expect "E2 $1: Load then Cancel on slot 2 stays on slot 2" "Slot 2:|Init|Slot 2:|Init|" "$(grep '^heading' <<<"$out" | sed 's/^heading label //' | tr '\n' '|')"
}
cancel_row og "$BIN" "tap Right 6; tap Up 2"
[ -n "${PLUS_BIN:-}" ] && cancel_row plus "$PLUS_BIN" "tap Right 6; tap Up 2"
[ -n "${MINI_BIN:-}" ] && cancel_row mini "$MINI_BIN" "tap Right 6; tap Up 2"
# the same with slot 2 picked by Shift + Up (the shortcut works on the build before the slot place too), so this row isolates the Cancel from the place
[ -n "${PLUS_BIN:-}" ] && cancel_row plus-shift "$PLUS_BIN" "hold Shift; tap Up 2; unhold Shift"
[ -n "${MINI_BIN:-}" ] && cancel_row mini-shift "$MINI_BIN" "hold Shift; tap Up 2; unhold Shift"

if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
