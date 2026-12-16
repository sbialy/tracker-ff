#!/bin/bash
# trig_env_sim.sh [EVIDENCE_DIR]   (env BIN = the ui_shot to run, default build/ui-shot/ui_shot, PLAT = OG|PLUS|MINI for the labels)
#
# G11 Trig env (core/source/instrMods.h type 6): an AHD free slot that fires on every note on of another track, the M8 sidechain duck. Track 1
# holds a looped 440 Hz tone (instrument 1), track 2 hits a quiet 660 Hz tone (instrument 2) on steps 5, 9 and 13. Instrument 1 has a Trig env
# on Volume at -100 % (attack 0, hold 0, decay 100 ms) with track 2 as its source. Runs on the real firmware code of this tree (ui_shot), the same
# script on the Tracker (default), the Tracker+ and the Mini simulator (microtune_p3_imx_sim.sh PLUS|MINI trig_env_sim.sh).
#   1  the engine: the track note on counts rise per hit, the Volume sum of voice 1 is 0 before the first hit, dips to about -1 right after each
#      hit of track 2 and comes back to 0 between the hits (one dip per hit)
#   2  the sound: the duck pulls the level of track 1 down after each hit and leaves it alone between the hits, a Trig env of amount 0 and one
#      whose source track plays nothing are bit exact to no slot, the own track as the source and a longer decay change the sound
#   3  project.mtff: the slot saves as instr.1.mod.1 6 1 -100 0 0 40 1 0 and the line plays the same duck after a reload
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLAT="${PLAT:-OG}"
[ -x "$BIN" ] || { echo "trig_env_sim.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
EVD="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/trig_env_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
run() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    if [ -n "${3:-}" ]; then UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; dirty; wait 3000" >/dev/null 2>&1; printf '%b' "$3" >"$sd/Workspace/project.mtff"; fi
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; $2" >"$WORK/$1.out" 2>"$WORK/$1.err"
    local r=$?; [ $r = 0 ] || { echo "  note: $1 exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$1.err")"; }
}
BASE="sampletonehz 0 440 20000; sampletonehz 1 660 300; playmode 0 1; instr 0"
ST="setstep 0 0 60 0 0 0 0 0; setstep 1 4 60 1 0 0 0 0; setstep 1 8 60 1 0 0 0 0; setstep 1 12 60 1 0 0 0 0; patlen 16; audio 1"
DUCK="modslot 0 1 6 1 -100 0 0 40 1 0"   # Trig env, Volume, -100 %, attack 0 hold 0 decay 40 (100 ms), source track 2

echo "### 1: the engine"
rm -f "$WORK/poke.out"
POLL=""; for i in $(seq 1 90); do POLL="$POLL poke freemods 0 0; wait 15;"; done
run eng "$BASE; $DUCK; $ST; poke trigcount; tap Play; $POLL poke trigcount; tap Play"
grep '^trigcount ' "$WORK/poke.out" > "$WORK/tc.txt"
t0=$(sed -n 1p "$WORK/tc.txt"); t1=$(sed -n 2p "$WORK/tc.txt")
c1a=$(echo "$t0" | awk '{print $2}'); c1b=$(echo "$t1" | awk '{print $2}'); c2a=$(echo "$t0" | awk '{print $3}'); c2b=$(echo "$t1" | awk '{print $3}')
check "the note on counts: track 1 one note, track 2 a count per hit ($t0 -> $t1)" "$([ $((c1b - c1a)) = 1 ] && [ $((c2b - c2a)) -ge 2 ] && echo ok || echo "got $t0 / $t1")"
# field 3 after the bar = the Volume sum
grep '^freemods ' "$WORK/poke.out" | sed 's/.*| //' | awk '{print $3}' > "$WORK/vol.txt"
read -r first vmin dips back <<<"$(python3 -I - "$WORK/vol.txt" <<'PY'
import sys
v = [float(x) for x in open(sys.argv[1]) if x.strip()]
dips = 0; low = False; back = 0
for x in v:
    if not low and x < -0.6: dips += 1; low = True
    elif low and x > -0.05: low = False; back += 1
print(v[0] if v else 9, min(v) if v else 9, dips, back)
PY
)"
check "the Volume sum is 0 before the first hit of track 2 ($first)" "$(awk -v f="$first" 'BEGIN{exit !(f == 0)}' && echo ok || echo "got $first")"
check "each hit of track 2 dips it to about -1 (min $vmin, $dips dips) and it comes back to 0 between them ($back)" \
    "$(awk -v m="$vmin" -v d="$dips" -v b="$back" -v n="$((c2b - c2a))" 'BEGIN{exit !(m < -0.9 && d == n && b >= n - 1)}' && echo ok || echo "min $vmin dips $dips back $back hits $((c2b - c2a))")"

echo "### 2: the sound"
play() { echo "wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wait 300; wav off"; }
run none "$BASE; $ST; $(play none)"
run duck "$BASE; $DUCK; $ST; $(play duck)"
run zero "$BASE; modslot 0 1 6 1 0 0 0 40 1 0; $ST; $(play zero)"
run other "$BASE; modslot 0 1 6 1 -100 0 0 40 2 0; $ST; $(play other)"
run own "$BASE; modslot 0 1 6 1 -100 0 0 40 0 0; $ST; $(play own)"
run long "$BASE; modslot 0 1 6 1 -100 0 0 80 1 0; $ST; $(play long)"
h() { tail -c +45 "$WORK/$1.wav" | head -c 229320 | shasum -a 256 | cut -c1-16; }
same() { if [ -s "$WORK/$1.wav" ] && [ "$(h $1)" = "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav differ"; fi; }
diff2() { if [ -s "$WORK/$1.wav" ] && [ -s "$WORK/$2.wav" ] && [ "$(h $1)" != "$(h $2)" ]; then echo ok; else echo "$1.wav and $2.wav are equal or empty"; fi; }
sz=$(stat -f %z "$WORK/none.wav" 2>/dev/null || echo 0)
check "the plain tracks sound ($sz bytes)" "$([ "$sz" -gt 100000 ] && echo ok || echo "only $sz bytes")"
# 5 ms RMS windows of the duck run over the plain run: the duck goes deep after the hits and most windows are untouched
read -r rmin rmed <<<"$(python3 -I - "$WORK/none.wav" "$WORK/duck.wav" <<'PY'
import struct, sys
def rms(p):
    d = open(p, 'rb').read()[44:]
    n = len(d) // 2
    s = struct.unpack('<%dh' % n, d[:n * 2])
    ch = 2; w = 220 * ch; out = []
    for i in range(0, n - w, w):
        seg = s[i:i + w]; out.append((sum(x * x for x in seg) / len(seg)) ** 0.5)
    return out
a = rms(sys.argv[1]); b = rms(sys.argv[2]); r = []
for x, y in zip(a, b):
    if x > 500: r.append(y / x)
r.sort()
print('%.3f %.3f' % (r[0], r[len(r) // 2]) if r else '9 0')
PY
)"
check "the duck pulls track 1 down after the hits (lowest 5 ms window $rmin of the plain level)" "$(awk -v m="$rmin" 'BEGIN{exit !(m < 0.3)}' && echo ok || echo "lowest ratio $rmin")"
check "and leaves it alone between the hits (median window $rmed)" "$(awk -v m="$rmed" 'BEGIN{exit !(m > 0.9 && m < 1.1)}' && echo ok || echo "median ratio $rmed")"
check "a Trig env of amount 0 plays exactly the sound of no slot" "$(same none zero)"
check "a Trig env whose source track (3) plays nothing plays exactly the sound of no slot" "$(same none other)"
check "the own track as the source fires on its own note" "$(diff2 none own)"
check "a longer decay is a different duck" "$(diff2 duck long)"

echo "### 3: project.mtff"
rm -f "$WORK/poke.out"
run save "$BASE; $DUCK; wait 100; poke projsave; cat Workspace/project.mtff"
check "a save writes the Trig env as instr.1.mod.1 6 1 -100 0 0 40 1 0" "$(grep -q '^instr\.1\.mod\.1 6 1 -100 0 0 40 1 0$' "$WORK/save.out" && echo ok || echo "$(grep 'mod' "$WORK/save.out" | tr '\n' ' ')")"
run mtduck "$BASE; $ST; $(play mtduck)" 'tffproj 1\ninstr.1.mod.1 6 1 -100 0 0 40 1 0\n'
check "the line from the file plays the same duck" "$(same mtduck duck)"
if [ -n "$EVD" ]; then for f in none duck own long; do cp "$WORK/$f.wav" "$EVD/trigenv_${PLAT}_$f.wav"; done; fi
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks, $PLAT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks, $PLAT)"; exit 1
