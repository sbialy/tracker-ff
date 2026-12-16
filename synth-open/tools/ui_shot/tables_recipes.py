"""Analysis of the table recipes T1-T6 (section 21 of tables_sim.sh, ref/tables-user-guide.md).

python3 -I tables_recipes.py DIR PREFIX
Reads DIR/PREFIX<name>.blk (audiostat tap / tapamp dump: "blk N rms R zc Z"), DIR/PREFIX<name>.lr (audiostat lrdump) and
DIR/PREFIX<name>.wav (the sim's wav output) and prints one line per check: "ok|FAIL|<name>|<numbers>".
Tempo 120: one uStep (1/192 beat... the sequencer's finest tick) is 0.8973 blocks of 128 frames, a row of tic T lasts T uSteps.
Pitch of a wav: interpolated rising zero crossings over the row window. Tolerances are tight but leave room for the block grid:
pitch 1.5 % from a wav (a semitone is 5.9 %), 4 to 7 % from the block zero crossings, levels 0.04 to 0.06 of the reference.
"""
import math
import struct
import sys
import wave

D, P = sys.argv[1], sys.argv[2]
FS = 44117.647
BLK = 128 / FS
USB = 0.8973
out = []


def rep(name, ok, text):
    out.append(("ok" if ok else "FAIL", name, text))


def near(a, b, t):
    return b > 0 and abs(a - b) <= b * t


def want(st, f=441.0):
    return f * 2 ** (st / 12)


def blk(n):
    rows = [l.split() for l in open("%s/%s%s.blk" % (D, P, n)) if l.startswith("blk ")]
    return [float(r[3]) for r in rows], [int(r[5]) for r in rows]


def lr(n):
    rows = [l.split() for l in open("%s/%s%s.lr" % (D, P, n)) if l.startswith("lr ")]
    return [(float(r[3]), float(r[5])) for r in rows]


def onset(rms, thr=500):
    return next(i for i, v in enumerate(rms) if v > thr)


def rowwin(k, tic, edge=3):
    r = tic * USB
    return math.ceil(k * r + edge), math.floor((k + 1) * r - edge)


def bhz(zc, a, b):
    w = range(a, b + 1)
    return sum(zc[i] for i in w) / 2 / (len(w) * BLK)


def mean(v, a, b):
    w = range(a, b + 1)
    return sum(v[i] for i in w) / len(w)


# ---- wav pitch
def wload(n):
    w = wave.open("%s/%s%s.wav" % (D, P, n))
    ch, sr, nf = w.getnchannels(), w.getframerate(), w.getnframes()
    d = struct.unpack("<%dh" % (nf * ch), w.readframes(nf))
    w.close()
    return [d[i * ch] for i in range(nf)], sr


def crossings(x):
    return [i - 1 + (-x[i - 1]) / (x[i] - x[i - 1]) for i in range(1, len(x)) if x[i - 1] < 0 <= x[i]]


def freq(c, sr, t0, t1):
    s = [v for v in c if t0 * sr <= v <= t1 * sr]
    return (len(s) - 1) / ((s[-1] - s[0]) / sr) if len(s) > 1 else 0


def wavrows(n, tic, seq, edge=0.006):
    x, sr = wload(n)
    on = next(i for i, v in enumerate(x) if abs(v) > 50)
    c = crossings(x)
    row = tic * 60 / 120 / 192
    t0 = on / sr
    got = [freq(c, sr, t0 + k * row + edge, t0 + (k + 1) * row - edge) for k in range(len(seq))]
    return got, row, (x, sr, on, c)


def chk_rows(name, n, tic, seq, edge=0.006, tol=0.015):
    got, row, ctx = wavrows(n, tic, seq, edge)
    w = [want(s) for s in seq]
    err = [100 * (g / s - 1) if g else 99 for g, s in zip(got, w)]
    rep(name, all(abs(e) < tol * 100 for e in err),
        "row %.2f ms, Hz %s want %s max err %.2f %%" % (row * 1000, [round(g, 1) for g in got], [round(s, 1) for s in w], max(abs(e) for e in err)))
    return ctx


def first_change(ctx, hi):
    x, sr, on, c = ctx
    for a, b in zip(c, c[1:]):
        if a > on and sr / (b - a) > hi:
            return (b - on) / sr * 1000
    return -1


# T1 pitch walk 0 +4 +7 +12 (two cycles), tic 24 = 62.5 ms
ctx = chk_rows("T1 pitch walk 0 +4 +7 +12, two cycles", "w1", 24, [0, 4, 7, 12, 0, 4, 7, 12])
# row spacing from the 882 Hz rows: row 3 and row 7 start 4 rows apart (the first interval above 770 Hz after each low stretch)
x, sr, on0, c0 = ctx
hi = [(b2 - on0) / sr * 1000 for a2, b2 in zip(c0, c0[1:]) if a2 > on0 and sr / (b2 - a2) > 770]
t3 = hi[0]
t7 = next(v for v in hi if v > t3 + 150)
rep("T1 row spacing 62.5 ms (row 3 to row 7 is 250 ms, +-1 ms)", abs((t7 - t3) / 4 - 62.5) <= 0.25, "row 3 starts %.2f ms, row 7 %.2f ms after the onset, %.2f ms per row" % (t3, t7, (t7 - t3) / 4))
rep("T1 row 1 starts 62.5 ms after the note (+-4 ms, the first crossing after the change)", abs(first_change(ctx, 498) - 62.5) <= 4, "change at %.2f ms" % first_change(ctx, 498))

# T2 volume decay V 100 70 50 35 25 15 8 0 (tapamp, linear), Once holds the last row
b, zc = blk("t2")
on = onset(b)
vs = [100, 70, 50, 35, 25, 15, 8, 0]
lv = [mean(b, on + rowwin(k, 24)[0], on + rowwin(k, 24)[1]) for k in range(8)]
rat = [x / lv[0] for x in lv]
rep("T2 volume stairs 100 70 50 35 25 15 8 0 (linear)", all(abs(r - v / 100) <= 0.04 for r, v in zip(rat, vs)), "ratios %s" % [round(r, 3) for r in rat])
a, z = on + int(8 * 24 * USB) + 3, on + int(11 * 24 * USB)
held = sum(b[a:z]) / max(1, z - a)
rep("T2 Once holds V 0 (silent) after the 8th row", held < 0.02 * lv[0], "level after row 8 %.1f vs row 0 %.1f" % (held, lv[0]))
# T2b tremolo 100 / 30 at tic 6
b, zc = blk("t2b")
on = onset(b)
lv = []
for k in range(8):
    r = 6 * USB
    lv.append(mean(b, on + math.ceil(k * r + 0.6), on + math.floor((k + 1) * r - 0.4)))
hi, lo = lv[0::2], lv[1::2]
rep("T2 tremolo V 100 / 30 at tic 6: every low row is 0.30 of the high row before it (+-0.10)", all(abs(l / h - 0.3) < 0.1 for l, h in zip(lo, hi)),
    "levels %s, ratios %s" % ([round(x) for x in lv], [round(l / h, 3) for l, h in zip(lo, hi)]))

# T3 pan 0 50 100 50 (tapped left and right bus, sampletonehz amplitude 1000)
d = lr("t3")
on = onset([l + r for l, r in d])
rows = []
for k in range(8):
    a, z = rowwin(k, 48)
    rows.append((round(mean([x[0] for x in d], on + a, on + z)), round(mean([x[1] for x in d], on + a, on + z))))
ref = max(max(r) for r in rows)
exp = [(1, 0), (1, 1), (0, 1), (1, 1)] * 2
rep("T3 pan 0 50 100 50: L only, both, R only, both", all(abs(L / ref - eL) < 0.06 and abs(R / ref - eR) < 0.06 for (L, R), (eL, eR) in zip(rows, exp)),
    "rows (L, R) %s of ref %d" % (rows, ref))
# T3b pan law 0 25 50 75 100: balance, the louder side stays
d = lr("t3b")
on = onset([l + r for l, r in d])
o = []
for k in range(5):
    a, z = rowwin(k, 48)
    o.append((mean([x[0] for x in d], on + a, on + z), mean([x[1] for x in d], on + a, on + z)))
c = o[2]
ex = [(1, 0), (1, 0.5), (1, 1), (0.5, 1), (0, 1)]
rel = [(round(L / c[0], 3), round(R / c[1], 3)) for L, R in o]
rep("T3 pan law at 0 25 50 75 100 (balance, the louder side stays)", all(abs(a - e0) < 0.06 and abs(b2 - e1) < 0.06 for (a, b2), (e0, e1) in zip(rel, ex)), "L, R relative to the centre %s" % rel)
# T3c TBL 0 restores the instrument pan
d, dc = lr("t3c"), lr("t3d")
on = onset([l + r for l, r in d])
a0, z0, a1, z1 = on + 3, on + 80, on + 92, on + 120
before = (mean([x[0] for x in d], a0, z0 - 1), mean([x[1] for x in d], a0, z0 - 1))
after = (mean([x[0] for x in d], a1, z1 - 1), mean([x[1] for x in d], a1, z1 - 1))
onc = onset([l + r for l, r in dc])
cl, cr = mean([x[0] for x in dc], onc + 3, onc + 39), mean([x[1] for x in dc], onc + 3, onc + 39)
rep("T3 TBL 0 on an empty step puts the instrument pan back (centre)", before[1] < 0.05 * before[0] and near(after[0], cl, 0.08) and near(after[1], cr, 0.08),
    "before L %.0f R %.0f, after L %.0f R %.0f, plain note L %.0f R %.0f" % (before + after + (cl, cr)))

# T4 pitch drop 12 7 4 2 0 -2 -5 then holds -12 at tic 4 and tic 8
for n, tic in (("w4", 4), ("w4b", 8)):
    seq = [12, 7, 4, 2, 0, -2, -5]
    got, row, (x, sr, on, c) = wavrows(n, tic, seq, 0.0015)
    hold = freq(c, sr, on / sr + 8 * row + 0.005, on / sr + 8 * row + 0.3)
    err = [100 * (g / want(s) - 1) if g else 99 for g, s in zip(got, seq)]
    rep("T4 pitch drop at tic %d: rows 12 7 4 2 0 -2 -5, then -12 holds (220.5 Hz)" % tic,
        all(abs(e) < 4 for e in err) and abs(hold / want(-12) - 1) < 0.01,
        "row %.2f ms, Hz %s want %s, hold %.1f Hz" % (row * 1000, [round(g) for g in got], [round(want(s)) for s in seq], hold))

# T5 hop value 1 (x0>2: rows 1..3 for ever) and 33 (x2>2: twice, then on to row 0)
chk_rows("T5 hop 1 (row 3 hops to row 1 for ever)", "w5", 24, [0, 4, 7, 12, 4, 7, 12, 4, 7, 12, 4, 7])
chk_rows("T5 hop 33 (row 3 hops to row 1 twice, then the table goes on to row 0)", "w5b", 24, [0, 4, 7, 12, 4, 7, 12, 4, 7, 12, 0, 4, 7, 12])

# T6 arp 12 (0x0C: 0 0 +12) and 55 (0x37: 0 +3 +7), one note every 8 uSteps = 41.67 ... 20.83 ms
for n, ph, tag in (("w6", [0, 0, 12], "0x0C"), ("w6b", [0, 3, 7], "0x37")):
    x, sr = wload(n)
    on = next(i for i, v in enumerate(x) if abs(v) > 50)
    c = crossings(x)
    note = 8 * 60 / 120 / 192
    got = [freq(c, sr, on / sr + k * note + 0.003, on / sr + (k + 1) * note - 0.003) for k in range(9)]
    w = [want(ph[k % 3]) for k in range(9)]
    rep("T6 arp %s plays %s every 8 uSteps (%.2f ms)" % (tag, ph, note * 1000), all(abs(g / s - 1) < 0.03 for g, s in zip(got, w)),
        "Hz %s want %s" % ([round(g) for g in got], [round(s) for s in w]))

for st, name, text in out:
    print("%s|%s|%s" % (st, name, text))
