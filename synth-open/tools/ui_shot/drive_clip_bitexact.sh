#!/bin/bash
# drive_clip_bitexact.sh [BASE_REF]   (UI_SHOT_BIN=<ui_shot of this tree>, BASE_BIN=<ui_shot of the base tree built elsewhere>)
#
# G4 Drive modes: a project that stays on Clip plays bit for bit what the tree before the Drive modes played. The same script runs on the
# ui_shot host of this tree and of BASE_REF (default the merge-base of HEAD and the highest release-X.Y.Z-int branch, checked out in a
# temporary worktree under build/), the master output of both (wav) must have the same sha256 (up to the one block output order shift of
# wav_shift_cmp.py). The tracks overdrive by the Overdrive step FX (38) at several amounts on a 440 Hz sine and a second tone, so the Clip
# curve runs through its linear, knee and clipped parts, plus a note with the Overdrive of the instrument itself through the FX and the
# filter before it:
#   off     no mode anywhere
#   mtff    a project.mtff with instr.N.drive 0 / 4 / text / slot 49 (a mode that is none) must equal off
#   keys    the Drive row stepped to Wrap and back to Clip must equal a Delete on the row (both refresh the Overdrive, which resets what the step FX set)
# Every ui_shot run must also exit 0. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED". Host only.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
INT_REF="$(smoke_int_ref "$ROOT")"   # the current release line, not a hard-coded one
REF="${1:-$(git -C "$ROOT" merge-base HEAD "$INT_REF")}"
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "drive_clip_bitexact defaults: BASE_REF=$REF (merge-base of HEAD and $INT_REF)"; exit 0; }
WT="$ROOT/build/drive-bitexact-base"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/drive_clip_bitexact.XXXXXX")"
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
S="$S; setstep 0 0 60 0 $OV 5 $PAN 20; setstep 0 2 64 0 $OV 20 $REV 30; setstep 0 4 67 0 $OV 40 0 0; setstep 0 6 60 0 $OV 80 $LP 60"
S="$S; setstep 0 8 55 0 $OV 100 $DLY 40; setstep 0 10 72 0 $OV 0 $TUNE 70; setstep 0 12 60 0 $OV 60 $VOL 50; setstep 0 14 48 0 $OV 25 0 0"
S="$S; setstep 1 0 48 1 $OV 10 $PAN 70; setstep 1 4 52 1 $OV 50 $LP 30; setstep 1 8 55 1 $OV 90 $REV 60; setstep 1 12 60 1 $OV 100 0 0"
PAGE="tap Params; wait 500; tap F8; wait 500;"
run() {   # run BIN NAME EXTRA [MTFF]: the wav of two passes of 16 steps
    local d="$WORK/sd-$2"; rm -rf "$d"; mkdir -p "$d"
    if [ -n "${4:-}" ]; then "$1" "$d" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$4" >"$d/Workspace/project.mtff"; fi
    "$1" "$d" "wait 500; $S; $3; patlen 16; wav $WORK/$2.wav; tap Play; wait 2400; tap Play; wait 300; wav off" >"$WORK/$2.out" 2>"$WORK/$2.err"
    local r=$?
    [ $r = 0 ] || { echo "  RED: $2 ui_shot exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$2.err")"; rc=1; }
}
NEW="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"
rc=0
run "$NEW" new-off "wait 1"
run "$BASE_BIN" base-off "wait 1"
run "$NEW" new-keys "$PAGE tap F7; tap Up; tap Up; tap Up; tap Down; tap Down; tap Down; tap F8; wait 300"
run "$NEW" new-keysref "$PAGE tap F7; tap Delete; tap Delete; tap Delete; tap Delete; tap Delete; tap Delete; tap F8; wait 300"
run "$NEW" new-mtff "wait 1" 'tffproj 1\ninstr.1.drive 0\ninstr.2.drive 4\ninstr.3.drive x\ninstr.49.drive 2\n'
h() { shasum -a 256 "$WORK/$1.wav" | cut -c1-16; }
sz=$(stat -f %z "$WORK/new-off.wav" 2>/dev/null || echo 0)
b=$(h base-off)
for c in off mtff; do
    a=$(h new-$c)
    how=$(python3 -I "$HERE/wav_shift_cmp.py" "$WORK/new-$c.wav" "$WORK/base-off.wav"); echo "$c: new $a base $b ($how)"
    [ "$how" = exact ] || [ "$how" = shift128 ] || { echo "  RED: $c differs from $REF"; rc=1; }
done
# keys: any Overdrive refresh (this one is the Drive row's) resets the amounts the step FX set, so the base (it has no such key) cannot be the
# reference. The reference is this tree's own six refreshes that leave Clip alone (six Deletes on the Drive row, the same number of taps because the
# time before Play moves the phase of the engine's noise): Up x3 and Down x3 must end the same
how=$(python3 -I "$HERE/wav_shift_cmp.py" "$WORK/new-keys.wav" "$WORK/new-keysref.wav"); echo "keys: new $(h new-keys) keysref $(h new-keysref) ($how)"
[ "$how" = exact ] || [ "$how" = shift128 ] || { echo "  RED: Clip reached with the keys differs from Clip set by Delete"; rc=1; }
# the scenario has to drive the curve: a base render that is too quiet or never reaches the clipped part would prove nothing
pk=$(python3 -I - "$WORK/base-off.wav" <<'PY'
import sys, struct
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 4
x = struct.unpack('<%dh' % (n * 2), d[:n * 4])[0::2]
print(max(abs(v) for v in x))
PY
)
echo "info  base peak $pk, $sz bytes of audio"
[ "$sz" -gt 100000 ] || { echo "  RED: wav only $sz bytes"; rc=1; }
[ "${pk:-0}" -gt 20000 ] || { echo "  RED: the scenario never gets loud ($pk)"; rc=1; }
if [ $rc = 0 ]; then echo "RESULT: GREEN (Clip output == $REF up to the output order shift of one block, $sz bytes of audio)"; exit 0; fi
echo "RESULT: RED"; exit 1
