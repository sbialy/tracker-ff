#!/bin/bash
# plus_duck_stereo.sh [SIM]   (parity R1 row 27)  SIM FIGURES ONLY, no device
# Send ducking listens to BOTH chains of a Tracker+ / Mini track. The detector took the left chain only, so a stereo sample that sounds on the
# right channel only (the left block silent) did not duck the returns, as it does on the original Tracker (one mono chain). Project: instrument 1 a
# 330 Hz sine with the delay and reverb send at 100 on track 2 step 0 (the returns), instrument 2 a steady 60 Hz STEREO sample, loud on one channel and
# silent on the other, on track 1 step 0 (the duck source), 120 BPM, 16 steps, live capture of the master for 6 s from Play. Per source (RIGHT only,
# LEFT only): DRY (no sends), WET (sends, ducking off), DUCK (sends, ducking on: source track 1, depth 80, release 50, threshold 50 by the Master >
# Limiter > ducking page, plus_duck_ab.sh). g = <DUCK - DRY, WET - DRY> / <WET - DRY, WET - DRY> is the mean gain the ducking put on the returns,
# the depth is 1 - g. GREEN: both depths above 0.2 (before the change RIGHT was 0) and equal within BAND (0.05), the mono mix is the same loudness.
# Variables: BAND, KEEP (a folder for the WAVs).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
A="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
BAND="${BAND:-0.05}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_duck_stereo.XXXXXX")"
trap '[ -n "${KEEP:-}" ] && { mkdir -p "$KEEP"; cp "$WORK"/*.wav "$WORK"/*.txt "$KEEP"/ 2>/dev/null; }; rm -rf "$WORK"' EXIT
[ -x "$A" ] || { echo "plus_duck_stereo: no $A" >&2; exit 2; }

KICKS='setstep 0 0 60 1 -1 0 -1 0'
TONE_DRY='setstep 1 0 60 0 -1 0 -1 0'
TONE_WET='setstep 1 0 60 0 30 100 32 100'
DUCKSET='tap Master; wait 800; tap F4; wait 600; tap F6; wait 600; tap F5; tap F5; tap F1; enc 20; wait 300; poke duck; tap Pattern; wait 300'

render() {   # render SIM NAME BODY SOURCE: one card, one capture. SOURCE: the samplestereo words (HZL HZR AMP ampr=N) of instrument 2
    local sim="$1" name="$2" body="$3" src="$4"
    local sd="$WORK/sd-$name"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" UI_SHOT_FATFS_REOPEN=1 "$sim" "$sd" "wait 500; sampletonehz 0 330 6000; samplestereo 1 $src; tap Pattern; wait 300; tempo 120; plen 16; $KICKS; $body; audio 1; wav $WORK/$name.wav; tap Play; wait 6000; tap Play; wav off" > "$WORK/$name.log" 2>&1 || { echo "ui_shot failed ($name)"; tail -3 "$WORK/$name.log"; return 1; }
    cp "$WORK/poke.out" "$WORK/$name.poke.txt" 2>/dev/null
    [ -s "$WORK/$name.wav" ] || { echo "no WAV ($name)"; return 1; }
}

analyse() {   # analyse DRY WET WET2 DUCK -> "g_all g_w1 g_w2 g_w3 g_w4 repeat_residual"
    python3 -I - "$@" <<'PY'
import sys, wave, array
def load(p):
    w = wave.open(p); n = w.getnframes(); ch = w.getnchannels(); a = array.array('h'); a.frombytes(w.readframes(n))
    return ch, a
dry, wet, wet2, duck = [load(p) for p in sys.argv[1:5]]
ch = dry[0]
n = min(len(x[1]) for x in (dry, wet, wet2, duck)) // ch
start = int(0.3 * 44100)
def g(lo, hi):
    num = den = 0.0
    for i in range(lo * ch, hi * ch):
        r = wet[1][i] - dry[1][i]; d = duck[1][i] - dry[1][i]
        num += d * r; den += r * r
    return num / den if den else float('nan')
span = n - start
ws = [g(start + k * span // 4, start + (k + 1) * span // 4) for k in range(4)]
allg = g(start, n)
# determinism: the residual of two identical WET renders relative to the return
res = sum((wet[1][i] - wet2[1][i]) ** 2 for i in range(start * ch, n * ch))
ret = sum((wet[1][i] - dry[1][i]) ** 2 for i in range(start * ch, n * ch))
print("%.4f %.4f %.4f %.4f %.4f %.3e %.1f" % (allg, ws[0], ws[1], ws[2], ws[3], res / ret if ret else float('nan'), (ret / (n - start) / ch) ** 0.5))
PY
}

echo "plus $A"
depth() {   # depth SOURCE_NAME SOURCE_WORDS -> prints the depth, 1 - g
    local tag="$1" src="$2"
    render "$A" "$tag-dry"  "$TONE_DRY" "$src" || exit 2
    render "$A" "$tag-wet"  "$TONE_WET" "$src" || exit 2
    render "$A" "$tag-duck" "$TONE_WET; $DUCKSET" "$src" || exit 2
    out=$(analyse "$WORK/$tag-dry.wav" "$WORK/$tag-wet.wav" "$WORK/$tag-wet.wav" "$WORK/$tag-duck.wav")
    echo "  $tag g(all) g(w1..w4) repeat-residual return-rms: $out" >&2
    python3 -I -c "import sys; print('%.4f' % (1 - float(sys.argv[1].split()[0])))" "$out"
}
D_R=$(depth right "60 60 0 ampr=20000")
D_L=$(depth left "60 60 20000 ampr=0")
echo "--- send ducking from a stereo source that sounds on one channel only"
python3 -I - "$D_R" "$D_L" "$BAND" <<'PY'
import sys
r, l, band = float(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3])
print("depth right only %.3f  left only %.3f  difference %.3f  band %.3f" % (r, l, abs(r - l), band))
ok = r == r and l == l and r > 0.2 and l > 0.2 and abs(r - l) <= band
print("RESULT: GREEN" if ok else "RESULT: RED")
sys.exit(0 if ok else 1)
PY
