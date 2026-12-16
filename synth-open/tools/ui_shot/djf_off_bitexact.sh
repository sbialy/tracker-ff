#!/bin/bash
# djf_off_bitexact.sh [BASE_REF]   (UI_SHOT_BIN=<ui_shot of this tree>: use it, no make here, run_tests.sh passes its own build)
#
# m8g-djf: a project that never moves the DJ filter off the centre plays bit for bit what the tree before the DJ filter work played. The
# same script runs on the ui_shot host of this tree and of BASE_REF (default the merge-base of HEAD and the highest release-X.Y.Z-int branch (the current line, smoke_defaults.sh), the tree the
# branch left, checked out in a temporary worktree under build/, or BASE_BIN=<ui_shot> of a base tree built elsewhere), the master output
# of both (wav) must have the same sha256:
#   off     sample tracks (filter, panning, delay and reverb send, tune, glide, Random value, a roll, a volume FX, Chance FX), a MIDI Chord
#           with Strum and Arp, a synth part with Panning and Delay send FX, no FX 60
#   centre  the same plus FX 60 (DJF) at 128 (the centre) on two steps, CC 89 at 64 (the centre) and CC 90 (resonance) at 127: none of
#           them moves the knob off the centre, so the DJ filter stays out of the graph (AudioOutput::enableDjf)
# The host has no cycle driven note admission, so it proves the sample path only. That the image costs what the base costs at the centre
# is the Renode row (~/prj/poly/build/poly-m8g-djf-offgraph/REPORT.md). The filter sound is djf_sim.sh.
# Every ui_shot run must also exit 0 (a crash at exit once hid behind an equal wav). Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED".
# Host only.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
INT_REF="$(smoke_int_ref "$ROOT")"   # the current release line, not a hard-coded one
REF="${1:-$(git -C "$ROOT" merge-base HEAD "$INT_REF")}"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "djf_off_bitexact defaults: BASE_REF=$REF (merge-base of HEAD and $INT_REF)"; exit 0; }
WT="$ROOT/build/djf-bitexact-base"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/djf_off_bitexact.XXXXXX")"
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

PAN=31; DLY=30; REV=32; LP=27; HP=28; TUNE=40; GLIDE=19; VOL=18; ROLL=3; RV=16; COND=48; CHORD=14; STRUM=47; ARP=21; DJF=60
S="sampletone 0; sampletone 1; instr 0; audio 1; seed 5"
S="$S; setstep 0 0 60 0 $LP 40 $PAN 20; setstep 0 2 64 0 $DLY 70 $REV 30; setstep 0 4 -1 0 $HP 60 0 0; setstep 0 5 67 0 $TUNE 70 $GLIDE 60"
S="$S; setstep 0 8 60 0 $RV 20 $PAN 50; setstep 0 10 72 0 $COND 60 $LP 90; setstep 0 12 55 0 $VOL 50 $ROLL 5; setstep 0 14 -1 0 1 0 1 0"
S="$S; setstep 1 0 48 1 $PAN 70 0 0; setstep 1 4 52 1 $LP 30 $DLY 40; setstep 1 8 55 1 0 0 $REV 60; setstep 1 12 48 1 $TUNE 30 0 0"
S="$S; setstep 2 0 48 48 $CHORD 24 $STRUM 10; setstep 2 8 49 48 $CHORD 5 $ARP 3"
S="$S; setstep 3 0 60 64 $PAN 20 $DLY 50; setstep 3 6 64 64 $REV 40 0 0"
T="ccin 1 1; midicc 1 89 64; midicc 1 90 127; setstep 1 2 50 1 $DJF 128 0 0; setstep 3 4 -1 0 $DJF 128 0 0"   # every control at the centre
run() {   # run BIN NAME EXTRA: the wav of two passes of 16 steps
    local d="$WORK/sd-$2"; rm -rf "$d"; mkdir -p "$d"
    "$1" "$d" "wait 500; $S; $3; patlen 16; wav $WORK/$2.wav; tap Play; wait 2400; tap Play; wait 300; wav off" >"$WORK/$2.out" 2>"$WORK/$2.err"
    local r=$?
    [ $r = 0 ] || { echo "  RED: $2 ui_shot exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$2.err")"; rc=1; }
}
NEW="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
rc=0
run "$NEW" new-off "wait 1"
run "$BASE_BIN" base-off "wait 1"
run "$NEW" new-centre "$T"
run "$BASE_BIN" base-centre "$T"   # base: id 60 is no FX there and CC 89 / 90 are not mixer CCs
h() { shasum -a 256 "$WORK/$1.wav" | cut -c1-16; }
sz=$(stat -f %z "$WORK/new-off.wav" 2>/dev/null || echo 0)
for c in off centre; do
    a=$(h new-$c); b=$(h base-$c)
    # the line out reads the final mixer of the same block since a431324b: the new master blocks come one block (128 frames) earlier
    how=$(python3 -I "$HERE/wav_shift_cmp.py" "$WORK/new-$c.wav" "$WORK/base-$c.wav"); echo "$c: new $a base $b ($how)"
    [ "$how" = exact ] || [ "$how" = shift128 ] || { echo "  RED: $c differs from $REF"; rc=1; }
done
[ "$sz" -gt 100000 ] || { echo "  RED: wav only $sz bytes"; rc=1; }
if [ $rc = 0 ]; then echo "RESULT: GREEN (DJ filter at the centre: output == $REF up to the output order shift of one block, $sz bytes of audio)"; exit 0; fi
echo "RESULT: RED"; exit 1
