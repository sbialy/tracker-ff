#!/bin/bash
# volume_recover_sim.sh [EVIDENCE_DIR]   (env BIN = the ui_shot to run, default build/ui-shot/ui_shot, PLAT = OG|PLUS|MINI for the labels)
#
# gapfill-modsfix: the audible recovery of a Volume duck follows the slot curve. G11 saw a 400 ms AHD decay on Volume back at 95 % RMS after about
# 200 ms. The Volume apply path is linear (gain * (1 + sum), core/AudioEngine/mtAudioUpdateHandle.cpp, volMul) and so is the slot (instrMods.h envOut),
# the bend comes from the output stage: a hot tone (20000 peak) runs into the master saturation, which flattens the loud part of the ramp. The sim
# measures 20 ms RMS windows over time:
#   1  a quiet looped tone (no saturation): an AHD on Volume at -100 % (attack 0, hold 0, decay 400 ms) is a straight ramp 0 -> 1, the duck/plain RMS
#      ratio sits on the linear curve at 100, 200 and 300 ms (within 0.06) and is 1 after the decay. Also a Trig env (source track 2, hit at the first step)
#   2  the cause: the same slot on a hot tone is above the linear curve at 200 ms (the saturation, not the Volume path), and the plain levels show it
#      (the hot tone is far less than 12x the quiet one)
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)". Same script on the Tracker (default), Tracker+ and Mini
# (microtune_p3_imx_sim.sh PLUS|MINI volume_recover_sim.sh).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${BIN:-${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}}"
PLAT="${PLAT:-OG}"
[ -x "$BIN" ] || { echo "volume_recover_sim.sh: no $BIN (make -C synth-open/tools/ui_shot builds it)" >&2; exit 2; }
EVD="${1:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/volume_recover_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = "ok" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
export ASAN_OPTIONS=detect_leaks=0
# run NAME AMP SLOT: a looped 440 Hz tone of peak AMP on track 1, one note at step 1, track 2 plays a quiet tone at step 1 too (the Trig source)
run() {
    local sd="$WORK/sd_$1"; rm -rf "$sd"
    UISHOT_POKE="$WORK/poke" "$BIN" "$sd" "wait 500; sampletonehz 0 440 $2; sampletonehz 1 660 300; playmode 0 1; instr 0; $3; setstep 0 0 60 0 0 0 0 0; setstep 1 0 60 1 0 0 0 0; patlen 16; audio 1; wav $WORK/$1.wav; tap Play; wait 1500; tap Play; wait 300; wav off" >"$WORK/$1.out" 2>"$WORK/$1.err"
    local r=$?; [ $r = 0 ] || { echo "  note: $1 exit $r: $(grep -m1 -E 'signal|ERROR' "$WORK/$1.err")"; }
}
AHD="modslot 0 1 1 1 -100 0 0 80 0 0"     # AHD on Volume, -100 %, attack 0 hold 0 decay 80 (400 ms)
TRIG="modslot 0 1 6 1 -100 0 0 80 1 0"    # Trig env on Volume, -100 %, decay 400 ms, source track 2
NONE="modslot 0 1 0 0 0 0 0 0 0 0"
Q=1500; H=20000
for a in $Q $H; do run plain_$a $a "$NONE"; run ahd_$a $a "$AHD"; done
run trig_$Q $Q "$TRIG"
# ratio of the duck RMS over the plain RMS in the 20 ms window centred at T ms of the file (the tap starts the note: the first window is the note start)
ratios() { python3 -I - "$WORK/$1.wav" "$WORK/$2.wav" "$3" <<'PY'
import struct, sys
def rms(p):
    d = open(p, 'rb').read()[44:]
    n = len(d) // 2
    s = struct.unpack('<%dh' % n, d[:n * 2])
    w = 1764; return [(sum(x * x for x in s[i:i + w]) / w) ** 0.5 for i in range(0, n - w, w)]
a = rms(sys.argv[1]); b = rms(sys.argv[2])
# the note on shows as the first window of a that sounds, the ratios are read from there
i0 = next((i for i, x in enumerate(a) if x > 100), None)
if i0 is None: print('none'); sys.exit()
out = []
for t in sys.argv[3].split(','):
    k = i0 + int(t) // 20
    out.append('%.3f' % (b[k] / a[k] if k < len(a) and a[k] > 100 else -1))
print(' '.join(out))
PY
}
near() { awk -v v="$1" -v e="$2" -v tol="$3" 'BEGIN{d = v - e; if (d < 0) d = -d; exit !(d <= tol)}'; }
echo "### 1: the quiet tone follows the slot"
read -r r100 r200 r300 r500 <<<"$(ratios plain_$Q ahd_$Q 90,190,290,490)"
echo "  AHD 400 ms at 100/200/300/500 ms: $r100 $r200 $r300 $r500"
check "AHD on Volume: 0.25 at 100 ms ($r100)" "$(near "$r100" 0.25 0.06 && echo ok || echo "got $r100")"
check "AHD on Volume: 0.50 at 200 ms ($r200)" "$(near "$r200" 0.50 0.06 && echo ok || echo "got $r200")"
check "AHD on Volume: 0.75 at 300 ms ($r300)" "$(near "$r300" 0.75 0.06 && echo ok || echo "got $r300")"
check "AHD on Volume: back to full after the decay ($r500)" "$(near "$r500" 1.0 0.02 && echo ok || echo "got $r500")"
read -r t100 t200 t300 t500 <<<"$(ratios plain_$Q trig_$Q 90,190,290,490)"
echo "  Trig 400 ms at 100/200/300/500 ms: $t100 $t200 $t300 $t500"
check "Trig env on Volume: 0.50 at 200 ms ($t200)" "$(near "$t200" 0.50 0.06 && echo ok || echo "got $t200")"
check "Trig env on Volume: 0.75 at 300 ms ($t300)" "$(near "$t300" 0.75 0.06 && echo ok || echo "got $t300")"
check "Trig env on Volume: back to full after the decay ($t500)" "$(near "$t500" 1.0 0.02 && echo ok || echo "got $t500")"
echo "### 2: the hot tone bends at the output stage"
read -r h100 h200 h300 <<<"$(ratios plain_$H ahd_$H 90,190,290)"
echo "  hot AHD at 100/200/300 ms: $h100 $h200 $h300"
check "the hot tone is above the linear 0.50 at 200 ms ($h200, the master saturation, not the Volume path)" "$(awk -v v="$h200" 'BEGIN{exit !(v > 0.60)}' && echo ok || echo "got $h200")"
pq=$(python3 -I - "$WORK/plain_$Q.wav" "$WORK/plain_$H.wav" <<'PY'
import struct, sys
def peak(p):
    d = open(p, 'rb').read()[44:]; n = len(d) // 2
    return max(abs(x) for x in struct.unpack('<%dh' % n, d[:n * 2]))
print('%.2f' % (peak(sys.argv[2]) / max(1, peak(sys.argv[1]))))
PY
)
check "the hot plain level is saturated: peak ratio hot/quiet $pq of an input ratio 13.3" "$(awk -v v="$pq" 'BEGIN{exit !(v > 1 && v < 11)}' && echo ok || echo "got $pq")"
[ -z "$EVD" ] || for f in plain_$Q ahd_$Q trig_$Q plain_$H ahd_$H; do cp "$WORK/$f.wav" "$EVD/volrec_${PLAT}_$f.wav"; done
echo
if [ $fails = 0 ]; then echo "RESULT: GREEN ($checks checks, $PLAT)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks, $PLAT)"; exit 1
