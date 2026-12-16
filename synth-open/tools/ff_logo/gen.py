#!/usr/bin/env python3
"""FF baked into the five engine logos (ACD FAT VAP WTFM PERC): variant C, the FF as a suffix after the name inside the pill.

python3 gen.py OUT_DIR     writes the ten L2 headers (same names, sizes and format as core/libs/images) and a .txt preview of each.
Input is core/libs/images (the stock logos without FF, never changed), so the run is repeatable. Result goes to core/libs/images/ff
(python3 gen.py core/libs/images/ff, then synth-open/tools/icons_deflate.py core/libs/images). Only the name block is resampled, horizontally, the FF is hand drawn pixel art.
The FF stands on one baseline per size for every engine (BASE), not on the last row of the name block: ACD and VAP are taller letters
that reach below it, FAT WTFM and PERC end on it.
"""
import sys, os
from l2 import *

# hand drawn F, '#' dark, '+' 3/4 dark, '-' 1/4 dark, '.' pill white. Heavy stem, bars two rows, the bar ends softened so the glyph is not a box.
F = {"p": ["#####",
           "####+",
           "##...",
           "##...",
           "####.",
           "###+.",
           "##...",
           "##...",
           "##..."],
     "e": ["#######",
           "######+",
           "###....",
           "###....",
           "###....",
           "#####+.",
           "####+..",
           "###....",
           "###....",
           "###....",
           "###....",
           "###...."]}
VAL = {"#": 0, "+": 1, "-": 2}
# per size: baseline row (the last row of FAT PERC WTFM letters), gap name to FF, gap F to F, margin pill edge to the group
P = {"p": dict(base=19, gap=4, ff=1, margin=5),
     "e": dict(base=26, gap=6, ff=2, margin=7)}
MIN_SCALE = 0.85


def silhouette_row(px, y):
    xs = [x for x in range(len(px[0])) if px[y][x] >= 2]
    return min(xs), max(xs)


def name_block(px, size):
    h = len(px); w = len(px[0])
    xl, xr, ya, yb = (10, w - 10, 4, h - 4) if size == "p" else (18, w - 18, 9, h - 9)
    cols = [x for x in range(xl, xr) if any(px[y][x] < 3 for y in range(ya, yb))]
    c0, c1 = min(cols), max(cols)
    rows = [y for y in range(ya, yb) if any(px[y][x] < 3 for x in range(c0, c1 + 1))]
    return c0 - 1, c1 + 1, min(rows) - 1, max(rows) + 1


def resample(px, c0, c1, r0, r1, wn):
    w0 = c1 - c0 + 1; out = []
    for y in range(r0, r1 + 1):
        row = []
        for i in range(wn):
            a = i * w0 / wn; b = (i + 1) * w0 / wn; s = 0; x = int(a)
            while x < b and x < w0:
                s += (min(b, x + 1) - max(a, x)) * px[y][c0 + x]; x += 1
            row.append(s / (b - a))
        out.append(row)
    return out


def build(e, s):
    px = get(e, s); h = len(px); w = len(px[0]); pr = P[s]; g = F[s]
    gh, gw = len(g), len(g[0]); ffw = 2 * gw + pr["ff"]
    f = [[float(v) for v in r] for r in px]
    c0, c1, r0, r1 = name_block(px, s)
    nw = c1 - c0 + 1
    gy = pr["base"] - gh + 1
    L, R = silhouette_row(px, gy + gh // 2)
    avail = (R - L + 1) - 2 * pr["margin"] - pr["gap"] - ffw
    wn = min(nw, avail); scale = wn / nw
    assert scale >= MIN_SCALE, (e, s, scale)
    total = wn + pr["gap"] + ffw
    x0 = (L + R + 1 - total) // 2
    blk = resample(px, c0, c1, r0, r1, wn)
    for y in range(r0, r1 + 1):
        for x in range(c0, c1 + 1): f[y][x] = 3.0
    for j, y in enumerate(range(r0, r1 + 1)):
        for i in range(wn): f[y][x0 + i] = blk[j][i]
    fx = x0 + wn + pr["gap"]
    for k in range(2):
        for j, row in enumerate(g):
            for i, ch in enumerate(row):
                if ch in VAL: f[gy + j][fx + k * (gw + pr["ff"]) + i] = float(VAL[ch])
    return [[max(0, min(3, int(round(v)))) for v in r] for r in f], scale


def hdr(e, s, px):
    name = e + ("_mini_nomark_80x29_L2" if s == "p" else "_med_108x40_L2")
    first = open(IMG + name + ".h").read().split("\n")[0] + "\n"
    b = pack(px)
    lines = [",".join(str(v) for v in b[i:i + 8]) for i in range(0, len(b), 8)]
    return name, first + "const uint8_t %s[] = {\n%s};\n" % (name, ",\n".join(lines))


if __name__ == "__main__":
    out = sys.argv[1]; os.makedirs(out, exist_ok=True)
    for e in ENG:
        for s in "pe":
            px, scale = build(e, s)
            n, t = hdr(e, s, px)
            open(os.path.join(out, n + ".h"), "w").write(t)
            open(os.path.join(out, n + ".txt"), "w").write("\n".join("".join(" .+#"[v] for v in r) for r in px) + "\n")
            print("%-5s %s name scale %.0f %%" % (e, s, 100 * scale))
