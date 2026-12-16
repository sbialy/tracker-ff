#!/bin/bash
# mods_free_bitexact.sh [BASE_REF]   (UI_SHOT_BIN=<ui_shot of this tree>, BASE_BIN=<ui_shot of the base tree built elsewhere>)
#
# G10 free routing modulators: a project without instr.N.mod.K lines plays bit for bit what the tree before G10 played, and its project.mtff saves
# byte for byte the same. The same script runs on the ui_shot host of this tree and of BASE_REF (default the merge-base of HEAD and the highest
# release-X.Y.Z-int branch, checked out in a temporary worktree under build/), the master output of both (wav) must have the same sha256 (up to the
# one block output order shift of wav_shift_cmp.py). The scenario plays two instruments with step FX on every send, pan, tune and volume and the
# round 1 tracking and G4 Drive lines of project.mtff, plus a second note of another instrument (the free voice path is never woken):
#   off     no project.mtff
#   old     a project.mtff of the G9 era (instr.N.mods, instr.N.drive, a foreign line): plays equal to the base, saves the same text
#   noslot  instr.N.mod.K lines that are all Off or malformed (type 0, type 7, slot 5): plays equal to the base with the same old file
# Every ui_shot run must also exit 0. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED". Host only.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
INT_REF="$(smoke_int_ref "$ROOT")"   # the current release line, not a hard-coded one
REF="${1:-$(git -C "$ROOT" merge-base HEAD "$INT_REF")}"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "mods_free_bitexact defaults: BASE_REF=$REF (merge-base of HEAD and $INT_REF)"; exit 0; }
WT="$ROOT/build/modsfree-bitexact-base"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/mods_free_bitexact.XXXXXX")"
OWN_BASE=$([ -z "${BASE_BIN:-}" ] && echo 1)   # read before BASE_BIN is set below: the temporary base worktree is ours to remove
trap 'rm -rf "$WORK"; [ -n "$OWN_BASE" ] && git -C "$ROOT" worktree remove --force "$WT" >/dev/null 2>&1' EXIT
if [ -z "${UI_SHOT_BIN:-}" ]; then
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" >"$WORK/make-new.log" 2>&1 || { tail -20 "$WORK/make-new.log"; exit 2; }
fi
if [ -z "${BASE_BIN:-}" ]; then
    git -C "$ROOT" worktree remove --force "$WT" >/dev/null 2>&1; rm -rf "$WT"
    git -C "$ROOT" worktree add -q --detach "$WT" "$REF" || exit 2
    make -s -C "$WT/synth-open/tools/ui_shot" -j"$(sh "$HERE/../jobs.sh" n)" >"$WORK/make-base.log" 2>&1 || { tail -20 "$WORK/make-base.log"; exit 2; }
    BASE_BIN="$WT/build/ui-shot/ui_shot"
fi


OV=38; LP=27; PAN=31; DLY=30; REV=32; TUNE=40; VOL=18
S="sampletonehz 0 440 12000; sampletonehz 1 660 20000; instr 0; audio 1; seed 5"
S="$S; setstep 0 0 60 0 $OV 5 $PAN 20; setstep 0 2 64 0 $OV 20 $REV 30; setstep 0 4 67 0 $LP 40 0 0; setstep 0 6 60 0 $OV 80 $LP 60"
S="$S; setstep 0 8 55 0 $DLY 40 0 0; setstep 0 10 72 0 $TUNE 70 0 0; setstep 0 12 60 0 $VOL 50 0 0; setstep 0 14 48 0 $PAN 80 0 0"
S="$S; setstep 1 0 48 1 $PAN 70 0 0; setstep 1 4 52 1 $LP 30 0 0; setstep 1 8 55 1 $REV 60 0 0; setstep 1 12 60 1 0 0 0 0"
# the velocity tracking amounts (the second four numbers of instr.N.mods) are 0 here: a step volume of 100 is full velocity since the Astra 25 fix
# (m8_modes_sim.sh vtrk), so a project with velocity tracking no longer plays what the tree before the fix played. The note tracking and the mask stay
OLD='tffproj 1\ninstr.1.mods 40 -20 0 10 0 0 0 0 3088\ninstr.2.drive 2\nzz.foreign.line 1 2 3\n'
NOSLOT='tffproj 1\ninstr.1.mods 40 -20 0 10 0 0 0 0 3088\ninstr.2.drive 2\nzz.foreign.line 1 2 3\ninstr.1.mod.1 0 1 50 0 0 0 0 0\ninstr.1.mod.2 7 1 50 0 0 0 0 0\ninstr.2.mod.5 4 1 50 0 1 100 0 0\n'
run() {   # run BIN NAME [MTFF]: the wav of two passes of 16 steps, then a save of the project (its project.mtff printed)
    local d="$WORK/sd-$2"; rm -rf "$d"; mkdir -p "$d"
    if [ -n "${3:-}" ]; then "$1" "$d" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$d/Workspace/project.mtff"; fi
    UISHOT_POKE="$WORK/poke-$2" "$1" "$d" "wait 500; $S; patlen 16; wav $WORK/$2.wav; tap Play; wait 2400; tap Play; wait 300; wav off; poke projsave; wait 300" >"$WORK/$2.out" 2>"$WORK/$2.err"
    local r=$?
    [ $r = 0 ] || { echo "  RED: $2 ui_shot exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$2.err")"; rc=1; }
    cp "$d/Workspace/project.mtff" "$WORK/$2.mtff" 2>/dev/null || : >"$WORK/$2.mtff"
}
NEW="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
rc=0
run "$NEW" new-off
run "$BASE_BIN" base-off
run "$NEW" new-old "$OLD"
run "$BASE_BIN" base-old "$OLD"
run "$NEW" new-noslot "$NOSLOT"
h() { shasum -a 256 "$WORK/$1.wav" | cut -c1-16; }
sz=$(stat -f %z "$WORK/new-off.wav" 2>/dev/null || echo 0)
for p in "off base-off" "old base-old" "noslot base-old"; do
    set -- $p
    how=$(python3 -I "$HERE/wav_shift_cmp.py" "$WORK/new-$1.wav" "$WORK/$2.wav"); echo "$1: new $(h new-$1) base $(h $2) ($how)"
    [ "$how" = exact ] || [ "$how" = shift128 ] || { echo "  RED: $1 differs from $REF"; rc=1; }
done
if cmp -s "$WORK/new-old.mtff" "$WORK/base-old.mtff" && [ -s "$WORK/new-old.mtff" ]; then echo "old: project.mtff saved byte identical ($(wc -c <"$WORK/new-old.mtff" | tr -d ' ') bytes)"
else echo "  RED: the old project.mtff saves differently"; diff "$WORK/base-old.mtff" "$WORK/new-old.mtff" | head -10; rc=1; fi
grep -qE '\.mod\.[1-4] ' "$WORK/new-noslot.mtff" && { echo "  RED: Off or malformed slot lines were written back as ours"; grep -E '\.mod\.[1-4] ' "$WORK/new-noslot.mtff"; rc=1; }
grep -q 'instr.2.mod.5' "$WORK/new-noslot.mtff" || { echo "  RED: the slot 5 line (not ours) was not kept"; rc=1; }
echo "info  $sz bytes of audio"
[ "$sz" -gt 100000 ] || { echo "  RED: wav only $sz bytes"; rc=1; }
if [ $rc = 0 ]; then echo "RESULT: GREEN (no free slot == $REF up to the output order shift of one block, old project.mtff saved the same, $sz bytes of audio)"; exit 0; fi
echo "RESULT: RED"; exit 1
