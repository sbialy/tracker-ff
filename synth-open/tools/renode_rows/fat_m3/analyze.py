"""analyze.py ROWDIR [ROWDIR...]: FAT M3 Renode row, per row the loudest 2048 frame (46 ms) window of out.wav after the first sound.
Prints: row | wav frames | windows with sound | peak | windows >= LIM | clipped samples | jumps > 0.5 | worst window after the first 3 of each note on.
One sounding FAT part with a sustained high chord sits at the limiter ceiling of about 0.76, LIM defaults to 0.74. A burst of the closed lib FAT
filter shows as 100 and more windows at the ceiling (the control row has 1).
usage: python3 -I analyze.py [-lim 0.74] rowdir..."""
import sys, os, wave, struct
args = sys.argv[1:]; LIM = 0.74
if args[:1] == ['-lim']:
    LIM = float(args[1]); args = args[2:]
print('row | frames | sound windows | peak | win>=LIM | samples>=LIM | jumps>0.5 | tail peak (windows after the first 3 of a note on) | median window peak')
for d in args:
    if not os.path.isdir(d): continue  # OUTDIR/*-* also matches drive.sh's <row>.out logs
    w = wave.open(os.path.join(d, 'out.wav')); nf = w.getnframes()
    x = struct.unpack('<%dh' % (2 * nf), w.readframes(nf))
    L = [v / 32768.0 for v in x[0::2]]; R = [v / 32768.0 for v in x[1::2]]
    wins = [max(max(abs(v) for v in L[i:i + 2048]), max(abs(v) for v in R[i:i + 2048])) for i in range(0, nf - 2047, 2048)]
    snd = [p for p in wins if p > 0.02]
    first = next((i for i, p in enumerate(wins) if p > 0.02), len(wins))
    on = []; q = 99
    for i, p in enumerate(wins):
        if p > 0.05:
            if q >= 6: on.append(i)
            q = 0
        else: q += 1
    skip = set(j for o in on for j in (o, o + 1, o + 2))
    tail = max([p for i, p in enumerate(wins) if i >= first and i not in skip] or [0.0])
    jumps = sum(1 for i in range(1, nf) if abs(L[i] - L[i - 1]) > 0.5)
    nclip = sum(1 for v in L + R if abs(v) >= LIM)
    med = sorted(snd)[len(snd) // 2] if snd else 0.0
    print('%s | %d | %d | %.3f | %d | %d | %d | %.3f | %.3f' % (os.path.basename(d.rstrip('/')), nf, len(snd), max(wins), sum(1 for p in wins if p >= LIM), nclip, jumps, tail, med))
