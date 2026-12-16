#!/bin/bash
# engine_switch_sim.sh [PLUS_BIN [OG_BIN]]   (engine switch: our open ACD FAT VAP WTFM PERC as plugins on Tracker+ and Mini, core/synth/synth_engineset.h)
# Host only, no device. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
#
# The five open engines are plugins under their own numbers (stored 30..34, type and patch id 0x20..0x24, plug/build_ours.py) next to the closed
# library's ACD FAT VAP WTFM PERC. A project that uses ours is saved with the STOCK numbers (project.mt, the project folder's .patch ids) and the
# per part choice goes into project.mtff (eng.ours, a bit per part), so the original and older firmware play the project with their own built in
# open engines. What this proves:
#   1  per engine, on the Tracker+ sim (closed libPolySynth under Unicorn, the Tracker+ and Mini firmware code): pick ours on part 0, save as a project:
#      the file carries the stock numbers (.patch id, project.mt byte identical to a save of the stock pick), eng.ours 1 is in project.mtff, the
#      Workspace keeps the ours id. A fresh run opens the project: the part is ours again (stored 30+i), the same sound is rendered.
#      Two parts at once (eng.ours 5), and a stock pick next to ours stays stock
#   2  the same project on the original's sim (MK66 configuration): the part plays the built in engine, eng.ours is kept by its save, and the render is
#      compared with the Tracker+ render of ours. NOT bit identical by construction (plus_plug_ab.sh: IMX rate 44,100 vs 44,117.6 Hz, the lib's voice
#      allocator and velocity rule): the band is |level| <= LEVEL_DB (3 dB) and the 10 ms RMS envelope correlation >= ENV_MIN (0.90) like there
#   3  BASE_PLUS / BASE_OG (sims of the base commit, build/base-src): a project of stock engines saves byte identical to the base (every file)
#   4  OLD_PLUS / OLD_OG (sims of release-2.0.0-int and tracker-ff-v1.4.0, build/fw200 build/fw140): a project with ours opens there with the stock engine,
#      a save there keeps the eng.ours line (older FF keeps unknown keys) and the newest firmware reads it back as ours
# A sim that is not built is SKIPPED with a line, never green by silence. OURS_DIR: folder of the five .plg and .plgi (default: built here with
# plug/build_ours.py, TOOLCHAIN default agt/12.3.rel1). KEEP=<dir> keeps the WAVs and logs.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
PLUS="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
OG="${2:-$ROOT/build/ui-shot/ui_shot}"
BASE_PLUS="${BASE_PLUS:-$ROOT/build/base-src/build/ui-shot-plus-console-bridge/ui_shot}"
BASE_OG="${BASE_OG:-$ROOT/build/base-src/build/ui-shot/ui_shot}"
OLD_PLUS="${OLD_PLUS:-$ROOT/build/fw200/build/ui-shot-plus-console-bridge/ui_shot}"
OLD_OG="${OLD_OG:-$ROOT/build/fw140/build/ui-shot/ui_shot}"
PY="${PY:-$HOME/prj/poly/build/pyenv/bin/python}"
LEVEL_DB="${LEVEL_DB:-3}"
ENV_MIN="${ENV_MIN:-0.90}"
for b in "$PLUS" "$OG"; do [ -x "$b" ] || { echo "engine_switch_sim: no $b (plus_smoke.sh and ui_shot.sh build them)" >&2; exit 2; }; done
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }   # the runs start in $WORK
PLUS="$(abs "$PLUS")"; OG="$(abs "$OG")"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/engine_switch_sim.XXXXXX")"
trap '[ -n "${KEEP:-}" ] && { mkdir -p "$KEEP"; cp "$WORK"/*.wav "$WORK"/*.log "$KEEP"/ 2>/dev/null; }; rm -rf "$WORK"' EXIT
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
skip() { printf 'SKIP  %s\n' "$1"; }
check() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "expected: $2
      got:      $3"; fi; }

# the five plugins
OURS_DIR="${OURS_DIR:-$ROOT/build/engine-switch-ours}"
if [ ! -s "$OURS_DIR/percff.plg" ]; then
    TOOLCHAIN="${TOOLCHAIN:-$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}" python3 "$ROOT/synth-open/plug/build_ours.py" "$OURS_DIR" >"$WORK/build_ours.log" 2>&1 \
        || { cat "$WORK/build_ours.log"; echo "engine_switch_sim: build_ours.py failed" >&2; exit 2; }
fi

ENG=(ACD FAT VAP WTFM PERC)
STOCK_PATCH=(1 2 4 5 6)    # .patch field 1 of the stock engines (synth_engineset.h kPatchStock)
IDS=(acdff fatff vapff wtfmff percff)

# run BIN SD SCRIPT [TAG]: one ui_shot run, the pokes' answers in $WORK/poke.out (copied to $WORK/<TAG>.out)
run() {
    local bin="$1" sd="$2" script="$3" tag="${4:-run}" h="$(dirname "$1")/plus-synth/harness.elf" env=()
    [ -f "$h" ] && env=(UISHOT_PLUS_SYNTH="$h")
    rm -f "$WORK/poke" "$WORK/poke.out"
    (cd "$WORK" && env ${env[@]+"${env[@]}"} UISHOT_POKE="$WORK/poke" ASAN_OPTIONS=detect_leaks=0 timeout 400 "$bin" "$sd" "$script" >"$WORK/$tag.log" 2>&1) \
        || { echo "ui_shot failed ($tag):"; tail -4 "$WORK/$tag.log"; }
    [ -f "$WORK/poke.out" ] || : >"$WORK/poke.out"
    cp "$WORK/poke.out" "$WORK/$tag.out"
}
part() { grep "^part $1 " "$WORK/poke.out" | tail -1 | awk '{print $4}'; }       # stored number of part $1 (the last picker answer)
partname() { grep "^part $1 " "$WORK/poke.out" | tail -1 | awk '{print $6}'; }
card() { rm -rf "$1"; mkdir -p "$1/Plugins/Synth" "$1/Plugins/Master"; cp "$OURS_DIR"/*.plg "$OURS_DIR"/*.plgi "$1/Plugins/Synth/"; }
plugins_in() { mkdir -p "$1/Plugins/Synth" "$1/Plugins/Master"; cp "$OURS_DIR"/*.plg "$OURS_DIR"/*.plgi "$1/Plugins/Synth/"; }
bare() { rm -rf "$1"; mkdir -p "$1"; }
patchid() { xxd -l 2 -p "$1" 2>/dev/null; }                                       # "08xx": field 1 varint of a .patch file
# project.mt is not byte stable from run to run on its own (base against base too): bytes 14-15, 2068-2095 and the last five (the CRC and the byte before it) vary,
# the same offsets in every pair of runs of one tree. mtmask zeroes them, trees A B are compared with the masked project.mt and the mtff without its
# "mt" stamp line (the stamp is that CRC). A third argument also zeroes the project name and the 2 bytes at 272 that move between two saves of one session (also without the action)
mtmask() { "$PY" -I -c 'import sys,hashlib;d=bytearray(open(sys.argv[1],"rb").read());d[14:16]=bytes(2);d[2068:2096]=bytes(28);d[-5:]=bytes(5)
if len(sys.argv)>2:d[1990:1996]=bytes(6);d[2054:2060]=bytes(6)
if len(sys.argv)>3:d[2060:2068]=bytes(8);d[272:274]=bytes(2)
print(hashlib.sha256(d).hexdigest()[:16])' "$@"; }
trees() {   # trees A B -> the files that differ, empty when equal
    "$PY" -I - "$1" "$2" <<'PYX'
import os, sys
a, b = sys.argv[1], sys.argv[2]
def files(r):
    out = {}
    for d, _, fs in os.walk(r):
        for f in fs:
            out[os.path.relpath(os.path.join(d, f), r)] = os.path.join(d, f)
    return out
def norm(path, data):
    if path.endswith('project.mt'):
        d = bytearray(data); d[14:16] = bytes(2); d[2068:2096] = bytes(28); d[-5:] = bytes(5); return bytes(d)
    if path.endswith('project.mtff'):
        return b'\n'.join(l for l in data.split(b'\n') if not l.startswith(b'mt '))
    return data
fa, fb = files(a), files(b)
bad = [k for k in sorted(set(fa) | set(fb)) if k not in fa or k not in fb or norm(k, open(fa[k], 'rb').read()) != norm(k, open(fb[k], 'rb').read())]
print(' '.join(bad))
PYX
}
hasline() { grep -q -x "$2" "$1" 2>/dev/null && echo yes || echo no; }
RENDER='audio 1; wav WAVPATH; tap Play; wait 1500; tap Play; wait 1000; wav off'
render() { echo "${RENDER/WAVPATH/$1}"; }
STEP='tap Pattern; wait 300; setstep 0 0 60 64 0 0 0 0'
PICK0='wait 500; instr 64; tap Params; wait 1500'

band() {   # band A.wav B.wav -> "ok|OUT ... "
"$PY" -I - "$1" "$2" "$LEVEL_DB" "$ENV_MIN" <<'PY'
import sys, wave
import numpy as np
def load(p):
    w = wave.open(p); a = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float64) / 32768.0
    return a.reshape(-1, w.getnchannels()), w.getframerate()
(a, ra), (b, rb) = load(sys.argv[1]), load(sys.argv[2])
lim, emin = float(sys.argv[3]), float(sys.argv[4])
def onset(x):
    m = np.abs(x).max(axis=1); pk = m.max()
    return int(np.argmax(m > 0.01 * pk)) if pk > 0 else 0
def env(x, r, o):
    h = int(0.010 * r); n = int(1.5 * r) // h
    seg = x[o:o + n * h]
    n = len(seg) // h
    return np.sqrt((seg[:n * h].reshape(n, h, -1) ** 2).mean(axis=(1, 2)))
pa, pb = np.abs(a).max(), np.abs(b).max()
rms = lambda x: np.sqrt((x ** 2).mean())
level = 20 * np.log10(rms(a) / rms(b)) if rms(a) > 0 and rms(b) > 0 else float('nan')
ea, eb = env(a, ra, onset(a)), env(b, rb, onset(b))
n = min(len(ea), len(eb))
c = float(np.corrcoef(ea[:n], eb[:n])[0, 1]) if n > 2 else float('nan')
ok = abs(level) <= lim and c >= emin and pa > 0.001 and pb > 0.001
print('%s peak_plus %.4f peak_og %.4f level %+.2f dB env %.3f' % ('ok' if ok else 'OUT', pa, pb, level, c))
PY
}

echo "### 1+2: per engine, ours on part 0 (Tracker+ sim) then the same project on the original's sim"
for i in 0 1 2 3 4; do
    [ -n "${ONLY:-}" ] && break
    N="${ENG[$i]}"; sd="$WORK/p-$N"; pf="$sd/Eng$N"
    card "$sd"
    run "$PLUS" "$sd" "$PICK0; pickmodel $N-FF; wait 500; $STEP; poke picker; poke fmsave - Eng$N; wait 6000" "save-$N"
    check "$N: pick ours -> part 0 is stored $((30+i))" "$((30+i))" "$(part 0)"
    check "$N: Workspace patch keeps the ours id" "08$(printf '%02x' $((0x20+i)))" "$(patchid "$sd/Workspace/0.patch")"
    check "$N: project folder patch has the stock id" "08$(printf '%02x' "${STOCK_PATCH[$i]}")" "$(patchid "$pf/0.patch")"
    check "$N: project.mtff has eng.ours 1" "yes" "$(hasline "$pf/project.mtff" 'eng.ours 1')"
    check "$N: Workspace/project.mtff has eng.ours 1" "yes" "$(hasline "$sd/Workspace/project.mtff" 'eng.ours 1')"
    # the stock pick of the same engine: project.mt must be byte identical (the file carries the stock number)
    bare "$WORK/s-$N"; mkdir -p "$WORK/s-$N/Plugins/Synth"
    run "$PLUS" "$WORK/s-$N" "$PICK0; pickmodel $N; wait 500; $STEP; poke picker; poke fmsave - Eng$N; wait 6000" "stock-$N"
    check "$N: the stock pick is stored $i" "$i" "$(part 0)"
    check "$N: no eng.ours key for a stock pick" "no" "$(grep -c '^eng.ours' "$WORK/s-$N/Eng$N/project.mtff" | sed 's/^0$/no/;s/^[1-9].*/yes/')"
    # the original's own pick of the same engine: the same open engine and the same macro defaults (the closed library's ACD..PERC start with other
    # macro values, bytes 1926 and 1928 of project.mt), so project.mt of ours on Tracker+ is the one the original writes for its built in engine. The macro
    # values of parts 1 and 2 (stock ACD VAP, bytes 1990-1995 and 2054-2059) are the two sims' own defaults (0 on the lib, 63 on the open engine): masked
    bare "$WORK/g-$N"
    run "$OG" "$WORK/g-$N" "$PICK0; pickmodel $N; wait 500; $STEP; poke fmsave - Eng$N; wait 6000" "ogpick-$N"
    check "$N: project.mt of ours == project.mt of the original's own $N pick" "$(mtmask "$WORK/g-$N/Eng$N/project.mt" parts)" "$(mtmask "$pf/project.mt" parts)"
    check "$N: patch ids of the two project folders agree" "$(patchid "$WORK/s-$N/Eng$N/0.patch")" "$(patchid "$pf/0.patch")"
    # reopen in a fresh run (Workspace wiped), play
    rm -rf "$sd/Workspace"
    run "$PLUS" "$sd" "wait 500; poke fmopen - Eng$N; wait 8000; poke picker; $STEP; $(render "$WORK/plus-$N.wav")" "reopen-$N"
    check "$N: reopen on Tracker+ -> part 0 is ours again (stored $((30+i)))" "$((30+i))" "$(part 0)"
    check "$N: reopen puts the ours id back into the Workspace patch" "08$(printf '%02x' $((0x20+i)))" "$(patchid "$sd/Workspace/0.patch")"
    # the original
    bare "$WORK/o-$N"; cp -R "$pf" "$WORK/o-$N/"
    run "$OG" "$WORK/o-$N" "wait 500; poke fmopen - Eng$N; wait 8000; poke picker; $STEP; $(render "$WORK/og-$N.wav"); poke fmsave - Back$N; wait 6000" "og-$N"
    check "$N: the original opens it with the built in $N (stored $i)" "$i $N" "$(part 0) $(partname 0)"
    check "$N: the original's save keeps eng.ours 1 (the project goes back to Tracker+ as ours)" "yes" "$(hasline "$WORK/o-$N/Back$N/project.mtff" 'eng.ours 1')"
    check "$N: the original's save has the stock patch id" "08$(printf '%02x' "${STOCK_PATCH[$i]}")" "$(patchid "$WORK/o-$N/Back$N/0.patch")"
    if [ -s "$WORK/plus-$N.wav" ] && [ -s "$WORK/og-$N.wav" ]; then
        if cmp -s "$WORK/plus-$N.wav" "$WORK/og-$N.wav"; then pass "$N: render Tracker+ ours == original, byte identical"
        else
            out="$(band "$WORK/plus-$N.wav" "$WORK/og-$N.wav")"
            case "$out" in ok*) pass "$N: render not byte identical, inside the band: ${out#ok }";; *) fail "$N: render outside the band" "$out";; esac
        fi
    else fail "$N: a render is missing" "plus $(stat -f %z "$WORK/plus-$N.wav" 2>&1) og $(stat -f %z "$WORK/og-$N.wav" 2>&1)"; fi
done

echo "### 1a2: an EDITED patch, a filled Patch FX slot and the engine change backup survive save + reopen (finding 28, R2-10)"
# engine_switch_sim 1+2 saves unedited Init patches only, and initPatch writes the ours id itself: a reopen that loses the file and falls back to
# a fresh Init still passes there. Here the part 0 patch is varied and slot 3 is filled before the save, so a fallback Init differs in values.
# The answers of the pokes are compared one by one: poke.out holds them in order (patchvals before the edit, after it, then slotstate). The part plays
# engine N-FF first (edited), then M-FF: the project then holds the backup of the engine change (0-b.patch, the edited N-FF patch)
pvline() { grep "^patchvals part $2 " "$WORK/$1.out" | sed -n "$3p" | awk '{print $7}'; }   # pvline TAG PART N: the values of the N th patchvals answer
ssline() { grep "^slotstate part $2 " "$WORK/$1.out" | tail -1 | awk '{print $7}'; }         # the 16 slot flags of the last slotstate answer
bodysum() { tail -c +3 "$1" 2>/dev/null | cksum | awk '{print $1}'; }   # the patch body without the field 1 (the engine id differs between Workspace and project)
for i in 0 1 2 3 4; do
    [ -n "${ONLY:-}" ] && break
    N="${ENG[$i]}"; j=$(( (i+1) % 5 )); M="${ENG[$j]}"; sd="$WORK/p-ed-$N"; pf="$sd/Ed$N"
    card "$sd"
    run "$PLUS" "$sd" "$PICK0; pickmodel $N-FF; wait 500; poke picker; poke vary 0 40 3; wait 300; pickmodel $M-FF; wait 500; poke picker; poke patchvals 0; poke vary 0 90 7; wait 300; poke slotfill 0 3 70; wait 300; poke patchvals 0; poke slotstate 0; poke fmsave - Ed$N; wait 6000" "ed-save-$N"
    pv0="$(pvline "ed-save-$N" 0 1)"; pv1="$(pvline "ed-save-$N" 0 2)"; ss1="$(ssline "ed-save-$N" 0)"
    check "$N->$M edited: the setup works (part 0 is $M-FF, the edit changed the values, slot 3 is filled)" "$((30+j)) differs 1001" "$(part 0) $([ -n "$pv1" ] && [ "$pv0" != "$pv1" ] && echo differs || echo same) $(echo "$ss1" | cut -c1-4)"
    check "$N->$M edited: the project folder has the engine change backup 0-b.patch with the stock $N id" "yes 08$(printf '%02x' "${STOCK_PATCH[$i]}")" "$([ -s "$pf/0-b.patch" ] && echo yes || echo no) $(patchid "$pf/0-b.patch")"
    rm -rf "$sd/Workspace"
    run "$PLUS" "$sd" "wait 500; poke fmopen - Ed$N; wait 8000; poke picker; poke patchvals 0; poke slotstate 0" "ed-reopen-$N"
    check "$N->$M edited: reopen keeps part 0 ours (stored $((30+j)))" "$((30+j))" "$(part 0)"
    check "$N->$M edited: reopen keeps the edited values (not the Init)" "$pv1" "$(pvline "ed-reopen-$N" 0 1)"
    check "$N->$M edited: reopen keeps the filled Patch FX slot 3 (the slot flags)" "$ss1" "$(ssline "ed-reopen-$N" 0)"
    check "$N->$M edited: reopen puts the ours id into the Workspace patch" "08$(printf '%02x' $((0x20+j)))" "$(patchid "$sd/Workspace/0.patch")"
    check "$N->$M edited: reopen copies 0-b.patch into the Workspace with the ours $N id and the same body" "08$(printf '%02x' $((0x20+i))) $(bodysum "$pf/0-b.patch")" "$(patchid "$sd/Workspace/0-b.patch") $(bodysum "$sd/Workspace/0-b.patch")"
done

echo "### 1b: two parts of ours, one stock part between"
sd="$WORK/p-two"; card "$sd"
run "$PLUS" "$sd" "$PICK0; pickmodel FAT-FF; wait 500; tap Pattern; wait 500; instr 66; tap Params; wait 1500; pickmodel PERC-FF; wait 500; poke picker; poke fmsave - EngTwo; wait 6000" "two-save"
check "two: stored numbers of the three parts" "31 0 34" "$(part 0) $(part 1) $(part 2)"
check "two: project.mtff has eng.ours 5" "yes" "$(hasline "$sd/EngTwo/project.mtff" 'eng.ours 5')"
check "two: part 2 patch has the PERC stock id" "08$(printf '%02x' "${STOCK_PATCH[4]}")" "$(patchid "$sd/EngTwo/2.patch")"
check "two: part 1 patch (stock ACD) is unchanged" "08$(printf '%02x' "${STOCK_PATCH[0]}")" "$(patchid "$sd/EngTwo/1.patch")"
rm -rf "$sd/Workspace"
run "$PLUS" "$sd" "wait 500; poke fmopen - EngTwo; wait 8000; poke picker" "two-reopen"
check "two: reopen keeps the three engines" "31 0 34" "$(part 0) $(part 1) $(part 2)"
bare "$WORK/o-two"; cp -R "$sd/EngTwo" "$WORK/o-two/"
run "$OG" "$WORK/o-two" "wait 500; poke fmopen - EngTwo; wait 8000; poke picker" "og-two"
check "two: the original plays FAT ACD PERC" "1 0 4" "$(part 0) $(part 1) $(part 2)"

echo "### 1d: stock and ours of the SAME family in one project (separate synths, part 0 stock, part 1 ours)"
for i in 0 1; do
    N="${ENG[$i]}"; sd="$WORK/p-both-$N"; card "$sd"
    run "$PLUS" "$sd" "$PICK0; pickmodel $N; wait 500; tap Pattern; wait 500; instr 65; tap Params; wait 1500; pickmodel $N-FF; wait 500; $STEP; poke picker; poke fmsave - Both$N; wait 6000" "both-save-$N"
    check "both $N: part 0 stock $i, part 1 ours $((30+i))" "$i $((30+i))" "$(part 0) $(part 1)"
    check "both $N: project.mtff has eng.ours 2 (part 1 only)" "yes" "$(hasline "$sd/Both$N/project.mtff" 'eng.ours 2')"
    check "both $N: both patch files carry the stock id" "08$(printf '%02x' "${STOCK_PATCH[$i]}") 08$(printf '%02x' "${STOCK_PATCH[$i]}")" "$(patchid "$sd/Both$N/0.patch") $(patchid "$sd/Both$N/1.patch")"
    rm -rf "$sd/Workspace"
    run "$PLUS" "$sd" "wait 500; poke fmopen - Both$N; wait 8000; poke picker; tap Pattern; wait 300; setstep 0 0 60 64 0 0 0 0; setstep 1 0 64 64 0 0 0 0; $(render "$WORK/both-$N.wav")" "both-reopen-$N"
    check "both $N: reopen keeps both ($i and $((30+i)))" "$i $((30+i))" "$(part 0) $(part 1)"
    [ "$(stat -f %z "$WORK/both-$N.wav" 2>/dev/null || echo 0)" -gt 1000 ] && pass "both $N: renders" || fail "both $N: no render" ""
    bare "$WORK/o-both-$N"; cp -R "$sd/Both$N" "$WORK/o-both-$N/"
    run "$OG" "$WORK/o-both-$N" "wait 500; poke fmopen - Both$N; wait 8000; poke picker" "og-both-$N"
    check "both $N: the original plays the built in $N on both parts" "$i $i" "$(part 0) $(part 1)"
done

echo "### 1e: the original asks once about an old project (bare project.mt or a project.mtff of a build before the engine switch)"
askstate() { grep "^engask " "$WORK/poke.out" | tail -1 | awk '{print $2}'; }
OPEN_ASK="wait 500; poke fmopen - OldQ; wait 8000; poke engask"
# a project that uses FAT on part 0, saved on the original, then made bare (as stock/CE or pre 1.4 would leave it)
mk_bare() {   # mk_bare DIR
    bare "$1"
    run "$OG" "$1" "$PICK0; pickmodel FAT; wait 500; $STEP; poke fmsave - OldQ; wait 6000" "askmk"
    rm -f "$1/OldQ/project.mtff"; rm -rf "$1/Workspace"
}
sd="$WORK/ask-yes"; mk_bare "$sd"; rm -rf "$WORK/ask-bare-src"; mkdir -p "$WORK/ask-bare-src"; cp -R "$sd/OldQ" "$WORK/ask-bare-src/"
run "$OG" "$sd" "$OPEN_ASK; tap Insert; wait 500; poke engask; poke fmsave - OldQ; wait 6000" "ask-yes"
check "bare project.mt with a FAT part: the question is on screen after the user open" "2" "$(grep '^engask ' "$WORK/ask-yes.out" | head -1 | awk '{print $2}')"
check "Insert (Yes) answers it" "0" "$(askstate)"
check "Yes: project.mtff has eng.ours 1 and eng.done 1" "yes yes" "$(hasline "$sd/OldQ/project.mtff" 'eng.ours 1') $(hasline "$sd/OldQ/project.mtff" 'eng.done 1')"
YES_MT="$(mtmask "$sd/OldQ/project.mt" parts)"
run "$OG" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke engask" "ask-yes2"
check "Yes: the next open does not ask again" "0" "$(askstate)"
# Plus opens it as ours, saves, the original opens that without a question (round trip keeps the choice)
plugins_in "$sd"; rm -rf "$sd/Workspace"
run "$PLUS" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke picker; poke fmsave - OldQ2; wait 6000" "ask-plus"
check "Yes: Tracker+ opens the project with FAT-FF (stored 31)" "31" "$(part 0)"
bare "$WORK/ask-back"; cp -R "$sd/OldQ2" "$WORK/ask-back/OldQ"
run "$OG" "$WORK/ask-back" "$OPEN_ASK; poke picker; poke fmsave - OldQ3; wait 6000" "ask-back"
check "Plus -> original: no question, built in FAT (stored 1), choice kept in the next save" "0 1 yes" "$(askstate) $(part 0) $(hasline "$WORK/ask-back/OldQ3/project.mtff" 'eng.ours 1')"

sd="$WORK/ask-no"; mk_bare "$sd"
run "$OG" "$sd" "$OPEN_ASK; tap Delete; wait 500; poke engask; poke fmsave - OldQ; wait 6000" "ask-no"
check "Delete (No) answers it" "0" "$(askstate)"
check "No: only eng.done 1 is recorded (no eng.ours)" "yes no" "$(hasline "$sd/OldQ/project.mtff" 'eng.done 1') $(hasline "$sd/OldQ/project.mtff" 'eng.ours 1')"
rm -rf "$sd/Workspace"
run "$OG" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke engask" "ask-no2"
check "No: the next open does not ask" "0" "$(askstate)"
check "Yes and No leave project.mt equal (masked): the answer lives in project.mtff only" "$(mtmask "$sd/OldQ/project.mt" parts)" "$YES_MT"
if [ -x "$BASE_OG" ]; then   # the base original's own reopen and save of the same bare project (a reopen changes bytes 273 and 793 on the base too)
    bare "$WORK/ask-base"; cp -R "$WORK/ask-bare-src/OldQ" "$WORK/ask-base/"
    run "$BASE_OG" "$WORK/ask-base" "wait 500; poke fmopen - OldQ; wait 8000; poke fmsave - OldQ; wait 6000" "ask-base"
    check "project.mt after the question equals the base original's reopen and save of the bare project (masked)" "$(mtmask "$WORK/ask-base/OldQ/project.mt" parts)" "$YES_MT"
else skip "1e: no base original sim for the project.mt comparison"; fi
plugins_in "$sd"; rm -rf "$sd/Workspace"
run "$PLUS" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke picker" "ask-no-plus"
check "No: Tracker+ plays the stock FAT (stored 1)" "1" "$(part 0)"

# a fresh default project has no used part: no question. A project.mtff of an older build asks, one of this build (ff 2.1.0) does not
sd="$WORK/ask-fresh"; bare "$sd"
run "$OG" "$sd" "wait 500; poke fmsave - OldQ; wait 6000" "ask-fresh-mk"; rm -f "$sd/OldQ/project.mtff"; rm -rf "$sd/Workspace"
run "$OG" "$sd" "$OPEN_ASK" "ask-fresh"
check "a bare project of fresh default parts: no question" "0" "$(askstate)"
sd="$WORK/ask-old"; mk_bare "$sd"; cp "$sd/OldQ/project.mt" "$WORK/ask-old.mt"
printf 'tffproj 1 ff=2.0.0 build=abc1234 cap=40960\nstrum.ramp 50\n' >"$sd/OldQ/project.mtff"
run "$OG" "$sd" "$OPEN_ASK; tap Delete; wait 500; poke fmsave - OldQ; wait 6000" "ask-oldff"
check "a project.mtff of FF 2.0.0 (no eng key): the question is asked" "2" "$(grep '^engask ' "$WORK/ask-oldff.out" | head -1 | awk '{print $2}')"
check "its other keys are kept, eng.done is added" "yes yes" "$(hasline "$sd/OldQ/project.mtff" 'strum.ramp 50') $(hasline "$sd/OldQ/project.mtff" 'eng.done 1')"
mk_bare "$sd"; printf 'tffproj 1 ff=2.1.0 build=abc1234 cap=40960\nstrum.ramp 50\n' >"$sd/OldQ/project.mtff"
run "$OG" "$sd" "$OPEN_ASK" "ask-newff"
check "a project.mtff of FF 2.1.0 without eng keys: no question (it was written by a build that knows the choice)" "0" "$(askstate)"

echo "### 1e2: the original writes the answer into the PROJECT FOLDER at once (no Save, USER DECISION 2026-12-01), project.mt untouched"
stampok() {   # stampok PROJECT_DIR: the "mt <crc> <size>" line of its project.mtff is the stamp of the project.mt next to it (the crc is the last 4 bytes, little endian)
    "$PY" -I - "$1" <<'PYX'
import os, struct, sys
d = sys.argv[1]
mt = open(os.path.join(d, 'project.mt'), 'rb').read()
want = 'mt %08x %d' % (struct.unpack('<I', mt[-4:])[0], len(mt))
have = [l.strip() for l in open(os.path.join(d, 'project.mtff')).read().split('\n') if l.startswith('mt ')]
print('yes' if want in have else 'no, want %s, file has %s' % (want, have))
PYX
}
sd="$WORK/ask-now"; mk_bare "$sd"; cp "$sd/OldQ/project.mt" "$WORK/ask-now.mt"
run "$OG" "$sd" "$OPEN_ASK; tap Insert; wait 500; poke engask; wait 1500" "ask-now-yes"
check "Yes without a Save: the project folder has eng.ours 1 and eng.done 1" "yes yes" "$(hasline "$sd/OldQ/project.mtff" 'eng.ours 1') $(hasline "$sd/OldQ/project.mtff" 'eng.done 1')"
check "Yes without a Save: project.mt of the folder is byte for byte as it was" "same" "$(cmp -s "$sd/OldQ/project.mt" "$WORK/ask-now.mt" && echo same || echo changed)"
check "Yes without a Save: the file carries the stamp of that project.mt (not the Workspace copy's)" "yes" "$(stampok "$sd/OldQ")"
rm -rf "$sd/Workspace"
run "$OG" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke engask" "ask-now-yes2"
check "Yes without a Save, power off, open again: no question" "0" "$(askstate)"
plugins_in "$sd"; rm -rf "$sd/Workspace"
run "$PLUS" "$sd" "wait 500; poke fmopen - OldQ; wait 8000; poke picker" "ask-now-plus"
check "Yes without a Save: Tracker+ opens the folder with FAT-FF (stored 31)" "31" "$(part 0)"
sd="$WORK/ask-now-no"; mk_bare "$sd"; cp "$sd/OldQ/project.mt" "$WORK/ask-now-no.mt"
run "$OG" "$sd" "$OPEN_ASK; tap Delete; wait 500; poke engask; wait 1500" "ask-now-no"
check "No without a Save: the folder has only eng.done 1, project.mt as it was, stamp right" "yes no same yes" "$(hasline "$sd/OldQ/project.mtff" 'eng.done 1') $(hasline "$sd/OldQ/project.mtff" 'eng.ours 1') $(cmp -s "$sd/OldQ/project.mt" "$WORK/ask-now-no.mt" && echo same || echo changed) $(stampok "$sd/OldQ")"
# a project folder that already has an old project.mtff (FF 2.0.0) keeps its other keys and its own stamp line
sd="$WORK/ask-now-old"; mk_bare "$sd"
"$PY" -I - "$sd/OldQ" <<'PYX'
import os, struct, sys
d = sys.argv[1]
mt = open(os.path.join(d, 'project.mt'), 'rb').read()
open(os.path.join(d, 'project.mtff'), 'w').write('tffproj 1 ff=2.0.0 build=abc1234 cap=40960\nmt %08x %d\nstrum.ramp 50\n' % (struct.unpack('<I', mt[-4:])[0], len(mt)))
PYX
run "$OG" "$sd" "$OPEN_ASK; tap Insert; wait 500; poke engask; wait 1500" "ask-now-old"
check "an FF 2.0.0 project.mtff in the folder: Yes at once keeps strum.ramp 50, adds eng.ours 1 and eng.done 1, stamp still right" "yes yes yes yes" "$(hasline "$sd/OldQ/project.mtff" 'strum.ramp 50') $(hasline "$sd/OldQ/project.mtff" 'eng.ours 1') $(hasline "$sd/OldQ/project.mtff" 'eng.done 1') $(stampok "$sd/OldQ")"

case "$PLUS" in *mini*) PROD=mini;; *) PROD=plus;; esac
echo "### 1f: Tracker+ and Mini, Project Settings > Use our synths (one time, live switch of the used stock parts), $PROD"
GOLD="$HERE/goldens/engine_switch"
golden() {   # golden NAME SHOT: byte equal to goldens/engine_switch/NAME.png (ENGSW_UPDATE=1 writes it, ENGSW_PNG_DIR=DIR also copies every shot)
    local name="$1" shot="$2"
    [ -s "$shot" ] || { fail "golden $name" "no screenshot taken"; return; }
    [ -z "${ENGSW_PNG_DIR:-}" ] || { mkdir -p "$ENGSW_PNG_DIR"; cp "$shot" "$ENGSW_PNG_DIR/$name.png"; }
    if [ -n "${ENGSW_UPDATE:-}" ]; then mkdir -p "$GOLD"; cp "$shot" "$GOLD/$name.png"; pass "golden $name written"; return; fi
    if cmp -s "$shot" "$GOLD/$name.png"; then pass "golden $name: byte equal to goldens/engine_switch/$name.png"
    else fail "golden $name" "differs from goldens/engine_switch/$name.png (ENGSW_UPDATE=1 rewrites it)"; fi
}
nth() { grep "^part $2 " "$WORK/poke.out" | sed -n "$1p" | awk '{print $4}'; }   # the stored number of part $2 in the $1 th picker answer
SH="$WORK/shots"; mkdir -p "$SH"
USE='tap File; wait 800; tap F7; wait 800; tap Down 11; wait 300'
MKSTOCK="$PICK0; pickmodel FAT; wait 500; tap Pattern; wait 500; instr 66; tap Params; wait 1500; pickmodel PERC; wait 500; $STEP"
sd="$WORK/p-use"; card "$sd"
run "$PLUS" "$sd" "$MKSTOCK; poke picker; poke fmsave - Before; wait 6000; $USE; shot $SH/$PROD-row-use-ours.png; tap F8; wait 300; shot $SH/$PROD-use-ours-done.png; wait 2500; poke picker; \
poke fmsave - After; wait 6000; tap F8; wait 800; poke picker; $STEP; $(render "$WORK/use.wav")" "use-ours"
check "use ours: before the action FAT 1, ACD 0 (default, not used), PERC 4" "1 0 4" "$(nth 1 0) $(nth 1 1) $(nth 1 2)"
check "use ours: after it FAT-FF 31, the unused default part stays ACD 0, PERC-FF 34" "31 0 34" "$(nth 2 0) $(nth 2 1) $(nth 2 2)"
check "use ours: a second press changes nothing" "31 0 34" "$(nth 3 0) $(nth 3 1) $(nth 3 2)"
check "use ours: the saved project has eng.ours 5 and eng.done 1" "yes yes" "$(hasline "$sd/After/project.mtff" 'eng.ours 5') $(hasline "$sd/After/project.mtff" 'eng.done 1')"
check "use ours: the saved patch files carry the stock ids (FAT 02, ACD 01, PERC 06) as before the action" "0802 0801 0806" "$(patchid "$sd/After/0.patch") $(patchid "$sd/After/1.patch") $(patchid "$sd/After/2.patch")"
check "use ours: the Workspace holds the ids of ours (FAT-FF 21, PERC-FF 24)" "0821 0801 0824" "$(patchid "$sd/Workspace/0.patch") $(patchid "$sd/Workspace/1.patch") $(patchid "$sd/Workspace/2.patch")"
check "use ours: the patch files of the project are byte for byte those of the save before the action" "same same same" "$(for k in 0 1 2; do cmp -s "$sd/Before/$k.patch" "$sd/After/$k.patch" && printf 'same ' || printf 'differs '; done | sed 's/ $//')"
check "use ours: project.mt is that of the save before the action (masked)" "$(mtmask "$sd/Before/project.mt" parts name)" "$(mtmask "$sd/After/project.mt" parts name)"
[ "$(stat -f %z "$WORK/use.wav" 2>/dev/null || echo 0)" -gt 1000 ] && pass "use ours: the switched part plays (renders)" || fail "use ours: no render" ""
golden "$PROD-row-use-ours" "$SH/$PROD-row-use-ours.png"
golden "$PROD-use-ours-done" "$SH/$PROD-use-ours-done.png"
rm -rf "$sd/Workspace"
run "$PLUS" "$sd" "wait 500; poke fmopen - After; wait 8000; poke picker" "use-ours-reopen"
check "use ours: a fresh open of the saved project plays ours again (31 0 34)" "31 0 34" "$(part 0) $(part 1) $(part 2)"
bare "$WORK/o-use"; cp -R "$sd/After" "$WORK/o-use/"
run "$OG" "$WORK/o-use" "wait 500; poke fmopen - After; wait 8000; poke engask; poke picker; poke fmsave - Back; wait 6000" "og-use"
check "use ours: the original plays the built in FAT ACD PERC (1 0 4), never asks, its save keeps eng.ours 5" "1 0 4 0 yes" "$(part 0) $(part 1) $(part 2) $(askstate) $(hasline "$WORK/o-use/Back/project.mtff" 'eng.ours 5')"
# no engines of ours on the card: nothing is switched, nothing is recorded
sd="$WORK/p-use-none"; bare "$sd"; mkdir -p "$sd/Plugins/Synth" "$sd/Plugins/Master"
run "$PLUS" "$sd" "$MKSTOCK; $USE; tap F8; wait 300; shot $SH/$PROD-use-ours-missing.png; poke picker; wait 2500; poke picker; poke fmsave - After; wait 6000" "use-ours-none"
check "use ours: ours not on the card, the used parts stay FAT 1 and PERC 4" "1 0 4" "$(part 0) $(part 1) $(part 2)"
check "use ours: and no eng.done is recorded" "no no" "$(hasline "$sd/After/project.mtff" 'eng.done 1') $(hasline "$sd/After/project.mtff" 'eng.ours 5')"
golden "$PROD-use-ours-missing" "$SH/$PROD-use-ours-missing.png"
# a project of fresh default parts has nothing to switch
sd="$WORK/p-use-fresh"; card "$sd"
run "$PLUS" "$sd" "wait 500; $USE; tap F8; wait 2500; poke picker; poke fmsave - After; wait 6000" "use-ours-fresh"
check "use ours: three default parts (WTFM ACD VAP, Init) are not used, nothing is switched or recorded" "3 0 2 no" "$(part 0) $(part 1) $(part 2) $(hasline "$sd/After/project.mtff" 'eng.done 1')"

echo "### 1c: a card without the plugin: the part is Missing and keeps its number"
sd="$WORK/p-miss"; bare "$sd"; cp -R "$WORK/p-FAT/EngFAT" "$sd/"; mkdir -p "$sd/Plugins/Synth"
run "$PLUS" "$sd" "wait 500; poke fmopen - EngFAT; wait 8000; poke picker; poke fmsave - EngFAT2; wait 6000" "miss"
check "missing: the part keeps stored 31" "31" "$(part 0)"
check "missing: a save keeps eng.ours 1 and the stock patch id" "yes 0802" "$(hasline "$sd/EngFAT2/project.mtff" 'eng.ours 1') $(patchid "$sd/EngFAT2/0.patch")"

echo "### 3: stock engines save byte identical to the base"
same_tree() {   # same_tree LABEL BIN_NEW BIN_BASE PICK
    local lab="$1" a="$WORK/n-$1" b="$WORK/b-$1"
    bare "$a"; bare "$b"
    local s="$PICK0; pickmodel $4; wait 500; $STEP; poke fmsave - Stk; wait 6000"
    case "$2" in */ui-shot-plus-*) ;; *) s="wait 500; instr 64; tap Params; wait 1500; pickmodel $4; wait 500; $STEP; poke fmsave - Stk; wait 6000";; esac
    run "$2" "$a" "$s" "n-$1"; run "$3" "$b" "$s" "b-$1"
    local d; d="$(trees "$a" "$b")"
    [ -d "$a/Stk" ] && [ -f "$a/Workspace/project.mt" ] && [ -z "$d" ] && pass "$lab: every file of Workspace and project folder is identical to the base" || fail "$lab: differs from the base" "$d"
}
if [ -x "$BASE_PLUS" ]; then
    for n in VAP DIRT; do same_tree "plus-$n" "$PLUS" "$BASE_PLUS" "$n"; done
else skip "3: no base Tracker+ sim $BASE_PLUS"; fi
if [ -x "$BASE_OG" ]; then same_tree "og-PERC" "$OG" "$BASE_OG" PERC; else skip "3: no base original sim $BASE_OG"; fi

echo "### 4: older firmware opens a project that uses ours"
pf="$WORK/p-FAT/EngFAT"
if [ -x "$OLD_PLUS" ]; then
    bare "$WORK/old-plus"; cp -R "$pf" "$WORK/old-plus/"
    run "$OLD_PLUS" "$WORK/old-plus" "wait 500; poke fmopen - EngFAT; wait 8000; poke picker; poke fmsave - Re; wait 6000" "old-plus"
    check "2.0.0 Tracker+: the project plays the stock FAT (stored 1)" "1" "$(part 0)"
    check "2.0.0 Tracker+: its save keeps the eng.ours line (unknown key)" "yes" "$(hasline "$WORK/old-plus/Re/project.mtff" 'eng.ours 1')"
    rm -rf "$WORK/old-plus/Workspace"
    run "$PLUS" "$WORK/old-plus" "wait 500; poke fmopen - Re; wait 8000; poke picker" "old-plus-back"
    check "2.0.0 save read back by this firmware: part 0 is ours again" "31" "$(part 0)"
else skip "4: no 2.0.0 Tracker+ sim $OLD_PLUS (git archive release-2.0.0-int, make PLATFORM=IMX CONSOLE=1 BRIDGE=1)"; fi
if [ -x "$OLD_OG" ]; then
    bare "$WORK/old-og"; cp -R "$pf" "$WORK/old-og/"
    run "$OLD_OG" "$WORK/old-og" "wait 500; poke fmopen - EngFAT; wait 8000; poke picker; poke fmsave - Re; wait 6000" "old-og"
    check "1.4.0 original: the project plays the built in FAT (stored 1)" "1" "$(part 0)"
    check "1.4.0 original: its save keeps the eng.ours line (unknown key)" "yes" "$(hasline "$WORK/old-og/Re/project.mtff" 'eng.ours 1')"
else skip "4: no 1.4.0 original sim $OLD_OG (git archive tracker-ff-v1.4.0, make in synth-open/tools/ui_shot)"; fi

[ "$fails" = 0 ] && { echo "RESULT: GREEN ($checks checks)"; exit 0; } || { echo "RESULT: RED ($fails failing of $checks)"; exit 1; }
