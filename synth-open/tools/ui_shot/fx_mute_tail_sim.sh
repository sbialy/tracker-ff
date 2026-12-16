#!/bin/bash
# fx_mute_tail_sim.sh [UI_SHOT_BINARY [OUTDIR]]
# A muted reverb rings its tail like the Original (fx_mute_gate.h). One sample step with a full reverb send plays, then the sound stops and
# the Mixer's Mute is set on the reverb (Master > Global Mixer 3/3, F2). The master output is dumped from the mute on (wav) and cut into
# 250 ms RMS windows: while the gate rings (the first 3 s) the tail must still be there and fade out, after the 3 s ring and the 93 ms fade
# the output must be silent. On Tracker+ and Mini the stock reverb returns early on a missing input block, the gate must not let it.
# Host only, NOT firmware. Ends with RESULT: GREEN or RESULT: RED. The RMS table is written to OUTDIR/tail.txt for A/B between sims:
#   fx_mute_tail_sim.sh build/ui-shot/ui_shot out-og; fx_mute_tail_sim.sh build/ui-shot-plus/ui_shot out-plus; diff out-og/tail.txt out-plus/tail.txt
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
BIN=${1:-$ROOT/build/ui-shot/ui_shot}
O=${2:-$ROOT/build/fx-mute-tail-sim}
[ -x "$BIN" ] || { echo "RESULT: RED (no ui_shot $BIN)"; exit 1; }
rm -rf "$O"; mkdir -p "$O/sd"
REV=32
S="wait 500;samplecres 0 8820 330 0;tap Pattern;wait 300;tempo 120;plen 16;setstep 0 0 60 0 $REV 127 0 0;audio 1"
S="$S;tap Master;wait 400;tap Master;wait 400;tap Master;wait 400"          # Global Mixer 3/3
S="$S;tap Play;wait 900;tap Play;wait 600"                                   # the 0.2 s tone is over, the reverb tail is all that is left
S="$S;wav $O/tail.wav;tap F2;wait 4500;wav off"
timeout 600 "$BIN" "$O/sd" "$S" > "$O/log.txt" 2>&1
echo "ui_shot exit $?" >> "$O/log.txt"
python3 -I - "$O/tail.wav" "$O/tail.txt" <<'PY'
import struct, sys
b = open(sys.argv[1], "rb").read()
pos = 12; data = None; ch = 2
while pos + 8 <= len(b):
    tag, size = b[pos:pos+4], struct.unpack("<I", b[pos+4:pos+8])[0]
    if tag == b"fmt ": ch = struct.unpack("<H", b[pos+10:pos+12])[0]
    if tag == b"data": data = b[pos+8:pos+8+size]; break
    pos += 8 + size + (size & 1)
n = len(data) // 2
s = struct.unpack("<%dh" % n, data[:n*2])
win = 44100 // 4 * ch   # 250 ms
out = []
for i in range(0, n - win + 1, win):
    w = s[i:i+win]
    out.append((sum(x*x for x in w) / len(w)) ** 0.5)
open(sys.argv[2], "w").write("\n".join("%.1f" % r for r in out) + "\n")
PY
rc=0
grep -q "ui_shot exit 0" "$O/log.txt" || { echo "FAIL ui_shot did not exit 0"; rc=1; }
[ -s "$O/tail.txt" ] || { echo "FAIL no tail.txt"; echo "RESULT: RED"; exit 1; }
# windows 0..11 are the first 3 s (the ring), 14+ is after the 3 s plus the fade (3.1 s), asleep
first=$(sed -n 1p "$O/tail.txt"); mid=$(sed -n 8p "$O/tail.txt"); late=$(sed -n 16p "$O/tail.txt"); last=$(tail -1 "$O/tail.txt")
echo "RMS first window $first, window 8 (2 s) $mid, window 16 (4 s) $late, last $last"
awk -v f="$first" -v m="$mid" 'BEGIN{exit !(f>20 && m>1)}' && echo "PASS the tail rings through the ring phase" || { echo "FAIL the tail is gone inside the 3 s ring (first $first, 2 s $mid)"; rc=1; }
awk -v l="$late" -v la="$last" 'BEGIN{exit !(l<0.5 && la<0.5)}' && echo "PASS silent after ring and fade" || { echo "FAIL not silent after the fade (4 s $late, last $last)"; rc=1; }
[ $rc = 0 ] && echo "RESULT: GREEN" || echo "RESULT: RED"
exit $rc
