#!/bin/bash
# mutant_check.sh NAME...   (NAME = all: every mutant)   host only, writes nothing into the tree (the break goes into a copy of core/ in a temp tree)
#
# A sim that cannot fail proves nothing. Each mutant below breaks one firmware source the way a real edit would, builds a ui_shot of the
# broken copy and runs the sim that owns that code: it must end RED. The unbroken tree is the control (the sim must end GREEN, also on the
# way in). tape_fx_sim, tape_range_sim and synth_rec_sim stayed GREEN on tapeFx.h and synthPlayRec.cpp breaks before the checks this
# script proves (2026-11-24, poly-rt-changed2). Not a run_tests job (a build per mutant): run it by hand after changing one of those sims.
#   tape_len     core/source/tapeFx.h      lengthMs is 8 % too long        -> tape_range_sim RED
#   tape_len4    core/source/tapeFx.h      lengthMs is 4 % too long        -> tape_range_sim RED
#   tape_lenst   core/source/tapeFx.h      lengthMs is 12 % too long for a Start only -> tape_range_sim RED
#   tape_gain    core/source/tapeFx.h      gainFor fades from 0.5 to 0.25   -> tape_fx_sim RED (row 11)
#   tape_gain2   core/source/tapeFx.h      gainFor fade slope 1 instead of 2 -> tape_fx_sim RED
#   rec_mono     core/source/synthPlayRec.cpp  the mono mix uses the left channel twice -> synth_rec_sim RED
# Environment: TOOLCHAIN as everywhere (not used here), MUT_BUILD_DIR (default build/mutant of the tree). Prints "mutant NAME: RED (ok)" or "mutant NAME: GREEN (the sim is blind to it)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
MB="${MUT_BUILD_DIR:-$ROOT/build/mutant}"
spec() {   # NAME -> FILE|SED|SIM
    case $1 in
        tape_len)   echo 'core/source/tapeFx.h|s/return steps(v) \* stepMs;/return steps(v) * stepMs * 1.08f;/|tape_range_sim.sh';;
        tape_len4)  echo 'core/source/tapeFx.h|s/return steps(v) \* stepMs;/return steps(v) * stepMs * 1.04f;/|tape_range_sim.sh';;
        tape_lenst) echo 'core/source/tapeFx.h|s/return steps(v) \* stepMs;/return steps(v) * stepMs * (isStart(v) ? 1.12f : 1.0f);/|tape_range_sim.sh';;
        tape_gain)  echo 'core/source/tapeFx.h|s/r >= 0.5f ? 1.0f : (r <= 0.0f ? 0.0f : 2.0f \* r)/r >= 0.25f ? 1.0f : (r <= 0.0f ? 0.0f : 4.0f * r)/|tape_fx_sim.sh';;
        tape_gain2) echo 'core/source/tapeFx.h|s/: 2.0f \* r)/: r)/|tape_fx_sim.sh';;
        rec_mono)   echo 'core/source/synthPlayRec.cpp|s/int32_t(left\[i\]) + right\[i\]/int32_t(left[i]) + left[i]/|synth_rec_sim.sh';;
        *) return 1;;
    esac
}
names=("$@"); [ "${names[0]:-}" = all ] && names=(tape_len tape_len4 tape_lenst tape_gain tape_gain2 rec_mono)
[ "${#names[@]}" -gt 0 ] || { sed -n 2,14p "$0"; exit 2; }
rc=0
for n in "${names[@]}"; do
    s=$(spec "$n") || { echo "no mutant $n"; exit 2; }
    f=${s%%|*}; r=${s#*|}; ex=${r%%|*}; sim=${r#*|}
    W="$MB/$n"; rm -rf "$W"; mkdir -p "$W"
    # a copy of the tree sources the ui_shot build needs: the whole tree minus build output and the git dir (rsync), the break applied to the copy
    rsync -a --exclude build --exclude .git --exclude agt "$ROOT/" "$W/tree/" || exit 2
    sed -i.orig "$ex" "$W/tree/$f"
    if cmp -s "$W/tree/$f" "$W/tree/$f.orig"; then echo "mutant $n: the sed did not change $f (stale mutant)"; rc=1; continue; fi
    rm -f "$W/tree/$f.orig"
    make -s -C "$W/tree/synth-open/tools/ui_shot" -j"$(sh "$HERE/../jobs.sh" n)" > "$W/make.log" 2>&1 || { tail -20 "$W/make.log"; echo "mutant $n: build failed"; rc=1; continue; }
    out=$(UI_SHOT_BIN="$W/tree/build/ui-shot/ui_shot" SYNTH_REC_FLAVOURS=og bash "$HERE/$sim" 2>&1); tail -1 <<<"$out" | grep -q '^RESULT: RED' && red=1 || red=0
    printf '%s\n' "$out" > "$W/$sim.log"
    if [ "$red" = 1 ]; then echo "mutant $n: RED (ok), failing: $(grep -c '^FAIL' <<<"$out") rows, first: $(grep -m1 '^FAIL' <<<"$out")"
    else echo "mutant $n: GREEN (the sim is blind to it)"; rc=1; fi
done
exit $rc
