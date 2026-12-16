#!/usr/bin/env python3
"""tape_curve_check.py stop|start BLK_FILE [RUN_MS]    the level curve of one Tape run on the sample voice (tape_fx_sim.sh row 11, tape_range_sim.sh)
BLK_FILE = the "blk N rms R zc Z" lines of audiostat tapdump (a 441 Hz sine: its level is the gain, whatever the speed). The gain of the run is
tapeFx.h gainFor of the tape speed: the speed is linear in time (Stop 1 -> 0, Start 0 -> 1), the level is full from half speed up and 2 x speed
below. So a Stop reads 0.8 / 0.5 / 0.2 of the full level at 60 / 75 / 90 % of the run (the run ends where the level is gone: edge E) and a Start
0.25 / 0.5 / 0.75 at 25 / 50 / 75 % of its first half (edge F = the block the level is full again). The expected values are this spec, the
measured ones the voice's own blocks, +-0.12. A gainFor that fades from the wrong speed or with the wrong slope reads 0.2 to 0.5 off.
RUN_MS (the run length the FX value asks for): the edge must lie at 0.8 to 1.0 of it (Stop: the level is gone near the end of the run) or of half of it
(Start: the level is full at half speed). Without it a fade whose knee sits at the wrong speed only rescales the curve of a Start and goes unseen.
Prints "ok" or what is off (a line the sims hand to their check)."""
import sys

mode, fn = sys.argv[1], sys.argv[2]
rms = [float(l.split()[3]) for l in open(fn) if l.startswith("blk ")]
n = len(rms)


def m(a, b):
    a = max(0, int(round(a)))
    b = min(n, max(a + 1, int(round(b))))
    return sum(rms[a:b]) / max(1, b - a)


ref = max((m(i, i + 20) for i in range(0, max(1, n - 20))), default=0.0)
if ref < 1000 or n < 40:
    print("no usable blocks (%d blocks, full level %.0f)" % (n, ref))
    sys.exit(0)
if mode == "stop":
    edge = next((b for b in range(6, n - 4) if m(b, b + 4) < 0.03 * ref), None)
    pts, half = ((0.6, 0.8), (0.75, 0.5), (0.9, 0.2)), 0.04
else:
    edge = next((b for b in range(0, n - 4) if m(b, b + 4) >= 0.97 * ref), None)
    pts, half = ((0.25, 0.25), (0.5, 0.5), (0.75, 0.75)), 0.06
if edge is None or edge < 20:
    print("no run edge found (edge %s, full level %.0f)" % (edge, ref))
    sys.exit(0)
bad = []
if len(sys.argv) > 3:
    want_blocks = float(sys.argv[3]) * 44.1176470588 / 128.0 * (1.0 if mode == "stop" else 0.5)
    if not 0.8 * want_blocks <= edge <= 1.02 * want_blocks:
        bad.append("run edge at block %d, expected %.0f (0.80 to 1.02 of it)" % (edge, want_blocks))
bad += ["%d%% of the run: %.2f, want %.2f" % (f * 100, m(f * edge - half * edge, f * edge + half * edge) / ref, want)
       for f, want in pts if abs(m(f * edge - half * edge, f * edge + half * edge) / ref - want) > 0.12]
print("ok" if not bad else "level off: " + "; ".join(bad) + " (run edge block %d)" % edge)
