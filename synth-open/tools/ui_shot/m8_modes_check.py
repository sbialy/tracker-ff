#!/usr/bin/env python3
"""m8_modes_check.py: measurements on the master.wav of the sample play mode sim (m8_modes_sim.sh). Left channel only.
  mirror FWD.wav REV.wav        the level envelope of REV is the time reverse of FWD (1 ms bins, correlation >= 0.97)
  startlevel WAV MIN MAX        the RMS of the first 10 ms after the onset as a fraction of the loudest 10 ms RMS, inside MIN..MAX
  freq WAV HZ TOL_PCT           the steady state frequency (zero crossings over the middle of the sound) and the autocorrelation at that period (>= 0.9)
  dur WAV SEC TOL_PCT           the audible length (first to last frame above 2 % of the peak) and
  silent WAV                    nothing above 1 % of full scale
  freqwin WAV T0 T1 HZ TOL_PCT  the frequency inside the window T0..T1 seconds after the onset
  levelrel WAV T0 T1 REF MIN MAX  the RMS of the window T0..T1 seconds after the onset as a fraction of the RMS of the middle half of the sound in REF.wav, inside MIN..MAX
  maxstep WAV T0 T1 MAX         the largest jump between two neighbouring samples of the signal after a 5 sample median (one sample spikes of the
                                seam interpolation of the loop modes drop out, a step does not) in the window T0..T1 seconds after the onset is at most MAX
  rawstep WAV T0 T1 MAX         the largest jump between two neighbouring samples of the raw signal (no median: a one sample spike counts) in the window T0..T1
                                seconds after the onset is at most MAX
  levelspread WAV T0 T1 MIN     the RMS of 50 ms bins over the window T0..T1 seconds after the onset: (largest - smallest) / largest is at least MIN
  jumpratio WAV T0 T1 MAX       the largest jump between two neighbouring samples of the raw signal in the window T0..T1 seconds after the onset is at most
                                MAX times the 95th percentile one (a smooth tone has a ratio near 1.1, a loop seam that does not close is a jump of several steps)
The environment variable M8CH=1 measures the right channel (default 0, the left).
Prints one line, exit 0 = pass."""
import array, math, os, sys, wave


def left(path):
    w = wave.open(path)
    a = array.array('h')
    a.frombytes(w.readframes(w.getnframes()))
    ch = w.getnchannels()
    side = int(os.environ.get('M8CH', '0'))
    return [a[i * ch + side] for i in range(w.getnframes())], w.getframerate()


def span(x, frac=0.02):
    pk = max(abs(v) for v in x) or 1
    thr = max(frac * pk, 60)
    idx = [i for i, v in enumerate(x) if abs(v) > thr]
    return (idx[0], idx[-1], pk) if idx else (None, None, pk)


def envelope(x, a, b, bin_=44):
    return [math.sqrt(sum(v * v for v in x[i:i + bin_]) / bin_) for i in range(a, b - bin_, bin_)]


def corr(p, q):
    n = min(len(p), len(q))
    p, q = p[:n], q[:n]
    mp, mq = sum(p) / n, sum(q) / n
    num = sum((u - mp) * (v - mq) for u, v in zip(p, q))
    den = math.sqrt(sum((u - mp) ** 2 for u in p) * sum((v - mq) ** 2 for v in q)) or 1
    return num / den


def main(argv):
    cmd = argv[1]
    if cmd == 'mirror':
        f, _ = left(argv[2]); r, _ = left(argv[3])
        fa, fb, _ = span(f); ra, rb, _ = span(r)
        ef = envelope(f, fa, fb); er = envelope(r, ra, rb)
        n = min(len(ef), len(er))
        c = corr(ef[:n][::-1] if len(ef) == n else ef[-n:][::-1], er[:n])
        print('mirror: fwd %d..%d rev %d..%d bins %d corr %.4f' % (fa, fb, ra, rb, n, c))
        return 0 if c >= 0.97 and abs((fb - fa) - (rb - ra)) < 600 else 1
    if cmd == 'startlevel':
        x, _ = left(argv[2]); lo, hi = float(argv[3]), float(argv[4])
        a, b, pk = span(x)
        if a is None:
            print('startlevel: silent'); return 1
        rms = lambda i: math.sqrt(sum(v * v for v in x[i:i + 441]) / 441)
        lvl = rms(a) / (max(rms(i) for i in range(a, b - 441, 441)) or 1)
        print('startlevel: onset %d RMS of the first 10 ms %.3f of the loudest 10 ms (want %.2f..%.2f)' % (a, lvl, lo, hi))
        return 0 if lo <= lvl <= hi else 1
    if cmd == 'freq':
        x, sr = left(argv[2]); want = float(argv[3]); tol = float(argv[4])
        a, b, pk = span(x)
        if a is None:
            print('freq: silent'); return 1
        m0 = a + (b - a) // 4; m1 = a + 3 * (b - a) // 4
        seg = x[m0:m1]
        zc = [i for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i]]
        if len(zc) < 4:
            print('freq: %d crossings' % len(zc)); return 1
        hz = sr * (len(zc) - 1) / (zc[-1] - zc[0])
        lag = int(round(sr / hz))
        n = len(seg) - lag
        ac = sum(seg[i] * seg[i + lag] for i in range(n)) / (math.sqrt(sum(v * v for v in seg[:n]) * sum(v * v for v in seg[lag:lag + n])) or 1)
        err = abs(hz - want) / want * 100
        print('freq: %.2f Hz want %.2f err %.2f %% autocorr %.3f' % (hz, want, err, ac))
        return 0 if err <= tol and ac >= 0.9 else 1
    if cmd == 'freqwin':
        x, sr = left(argv[2]); t0, t1, want, tol = (float(v) for v in argv[3:7])
        a, b, pk = span(x)
        if a is None:
            print('freqwin: silent'); return 1
        seg = x[a + int(t0 * sr):a + int(t1 * sr)]
        zc = [i for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i]]
        if len(zc) < 4:
            print('freqwin: %d crossings' % len(zc)); return 1
        hz = sr * (len(zc) - 1) / (zc[-1] - zc[0])
        err = abs(hz - want) / want * 100
        print('freqwin: %.2f..%.2f s after the onset %.2f Hz want %.2f err %.2f %%' % (t0, t1, hz, want, err))
        return 0 if err <= tol else 1
    if cmd == 'levelrel':
        x, sr = left(argv[2]); t0, t1 = float(argv[3]), float(argv[4]); r, _ = left(argv[5]); lo, hi = float(argv[6]), float(argv[7])
        a, b, pk = span(x); ra, rb, rpk = span(r)
        if a is None or ra is None:
            print('levelrel: silent'); return 1
        seg = x[a + int(t0 * sr):a + int(t1 * sr)]
        ref = r[ra + (rb - ra) // 4:ra + 3 * (rb - ra) // 4]
        if not seg or not ref:
            print('levelrel: the window is past the end'); return 1
        rms = lambda v: math.sqrt(sum(u * u for u in v) / len(v))
        lvl = rms(seg) / (rms(ref) or 1)
        print('levelrel: %.2f..%.2f s after the onset RMS %.0f = %.3f of the reference %.0f (want %.2f..%.2f)' % (t0, t1, rms(seg), lvl, rms(ref), lo, hi))
        return 0 if lo <= lvl <= hi else 1
    if cmd == 'maxstep':
        x, sr = left(argv[2]); t0, t1, mx = (float(v) for v in argv[3:6])
        a, b, pk = span(x)
        if a is None:
            print('maxstep: silent'); return 1
        seg = x[a + int(t0 * sr):a + int(t1 * sr)]
        med = [sorted(seg[i - 2:i + 3])[2] for i in range(2, len(seg) - 2)]
        st = max(abs(med[i + 1] - med[i]) for i in range(len(med) - 1))
        print('maxstep: %.2f..%.2f s after the onset largest jump %d after the median (want <= %d)' % (t0, t1, st, mx))
        return 0 if st <= mx else 1
    if cmd == 'rawstep':
        x, sr = left(argv[2]); t0, t1, mx = (float(v) for v in argv[3:6])
        a, b, pk = span(x)
        if a is None:
            print('rawstep: silent'); return 1
        seg = x[a + int(t0 * sr):a + int(t1 * sr)]
        st = max(abs(seg[i + 1] - seg[i]) for i in range(len(seg) - 1))
        print('rawstep: %.2f..%.2f s after the onset largest raw jump %d (want <= %d)' % (t0, t1, st, mx))
        return 0 if st <= mx else 1
    if cmd == 'jumpratio':
        x, sr = left(argv[2])
        a, b, pk = span(x)
        if a is None:
            print('jumpratio: silent'); return 1
        t0, t1, mx = float(argv[3]), float(argv[4]), float(argv[5])
        seg = x[a + int(t0 * sr):a + int(t1 * sr)]
        d = sorted(abs(seg[i + 1] - seg[i]) for i in range(len(seg) - 1))
        r = d[-1] / max(d[int(len(d) * 0.95)], 1)
        print('jumpratio: %.2f..%.2f s after the onset the largest raw jump is %.2f x the 95th percentile one (want <= %.2f)' % (t0, t1, r, mx))
        return 0 if r <= mx else 1
    if cmd == 'levelspread':
        x, sr = left(argv[2]); t0, t1, mn = (float(v) for v in argv[3:6])
        a, b, pk = span(x)
        if a is None:
            print('levelspread: silent'); return 1
        i0 = a + int(t0 * sr); i1 = a + int(t1 * sr); n = int(0.05 * sr)
        r = [math.sqrt(sum(v * v for v in x[i:i + n]) / n) for i in range(i0, i1 - n, n)]
        sp = (max(r) - min(r)) / (max(r) or 1)
        print('levelspread: %d bins %.2f..%.2f s after the onset RMS %.0f..%.0f spread %.3f (want >= %.2f)' % (len(r), t0, t1, min(r), max(r), sp, mn))
        return 0 if sp >= mn else 1
    if cmd == 'centroid':
        # centroid WAV SPACING NOTES EARLY0 EARLY1 LATE0 LATE1 [HZ]: the spectral centroid (in harmonics of HZ, 1/n weights read back as K / H_K) of an
        # early and a late window of every one of NOTES notes SPACING seconds apart (times after the note onset). Every note must sweep (late over 1.5
        # x early) and start where the first one did (early within 20 % of the first note's early)
        x, sr = left(argv[2]); sp, nn = float(argv[3]), int(argv[4]); e0, e1, l0, l1 = (float(v) for v in argv[5:9])
        hz = float(argv[9]) if len(argv) > 9 else 523.25
        a, b, pk = span(x)
        if a is None:
            print('centroid: silent'); return 1

        def cen(i0, i1):
            seg = x[i0:i1]
            n = len(seg)
            amp = []
            for h in range(1, 25):
                w = 2 * math.pi * h * hz / sr
                c = 2 * math.cos(w); s1 = s2 = 0.0
                for v in seg:
                    s1, s2 = v + c * s1 - s2, s1
                amp.append(math.sqrt(s1 * s1 + s2 * s2 - c * s1 * s2))
            tot = sum(amp) or 1
            return sum((h + 1) * m for h, m in enumerate(amp)) / tot
        rows = []
        for k in range(nn):
            o = a + int(k * sp * sr)
            rows.append((cen(o + int(e0 * sr), o + int(e1 * sr)), cen(o + int(l0 * sr), o + int(l1 * sr))))
        ok = True
        for k, (e, l) in enumerate(rows):
            sw = l >= 1.5 * e
            st = abs(e - rows[0][0]) <= 0.2 * rows[0][0]
            ok = ok and sw and st
        print('centroid: ' + ', '.join('note %d early %.2f late %.2f' % (k + 1, e, l) for k, (e, l) in enumerate(rows)) + ' (want late >= 1.5 x early, early within 20 % of note 1)')
        return 0 if ok else 1
    if cmd == 'dur':
        x, sr = left(argv[2]); want = float(argv[3]); tol = float(argv[4])
        a, b, pk = span(x)
        if a is None:
            print('dur: silent'); return 1
        d = (b - a + 1) / sr
        err = abs(d - want) / want * 100
        print('dur: %.4f s want %.4f err %.2f %%' % (d, want, err))
        return 0 if err <= tol else 1
    if cmd == 'silent':
        x, _ = left(argv[2]); pk = max(abs(v) for v in x)
        print('silent: peak %d' % pk)
        return 0 if pk <= 330 else 1
    print(__doc__); return 2


sys.exit(main(sys.argv))
