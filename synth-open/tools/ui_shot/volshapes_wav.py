#!/usr/bin/env python3
"""volshapes_wav.py CHECK FILE...: the audio rows of mods_free_sim_ui.sh section 4 (volume shapes and LFO Once, volshapes round).
Prints ok or the reason. A wav is the 16 bit stereo capture of the sim (44 byte header), the left channel is read. RMS windows are 25 ms, the
zero crossing rate windows 50 ms. The Amp path of the sim has a limiter, so the checks compare shapes (silent, constant, stepped, lower than the
stock shape), never absolute levels."""
import math, struct, sys, wave

def load(p):
    w = wave.open(p, 'rb')
    n, ch = w.getnframes(), w.getnchannels()
    s = struct.unpack('<%dh' % (n * ch), w.readframes(n))
    return [s[i * ch] for i in range(n)], w.getframerate()

def rms(p, ms=25):
    x, sr = load(p)
    n = int(sr * ms / 1000)
    return [math.sqrt(sum(v * v for v in x[i:i + n]) / n) for i in range(0, len(x) - n + 1, n)], ms

def zc(p, ms=50):   # the pitch per window from the interpolated rising zero crossings (a 440 Hz sine, 22 cycles per window)
    x, sr = load(p)
    n = int(sr * ms / 1000)
    out = []
    for i in range(0, len(x) - n + 1, n):
        t = [(j - 1 + (-x[j - 1]) / float(x[j] - x[j - 1])) / sr for j in range(i + 1, i + n) if x[j - 1] < 0 <= x[j]]
        out.append((len(t) - 1) / (t[-1] - t[0]) if len(t) > 2 and t[-1] > t[0] else 0.0)
    return out, ms

def win(v, ms, a, b):
    return v[int(a / ms):int(b / ms)]

def main():
    c, f = sys.argv[1], sys.argv[2:]
    if c == 'silent_after':   # FILE FROM_MS: the sound is over
        v, ms = rms(f[0]); pk = max(v)
        t = win(v, ms, float(f[1]), float(f[1]) + 600)
        return 'ok' if pk > 1000 and max(t) < 0.03 * pk else 'peak %d, tail max %d' % (pk, max(t))
    if c == 'sounding':       # FILE FROM_MS TO_MS: the sound goes on
        v, ms = rms(f[0]); pk = max(v)
        t = win(v, ms, float(f[1]), float(f[2]))
        return 'ok' if t and min(t) > 0.05 * pk else 'min %d of peak %d' % (min(t or [0]), pk)
    if c == 'peak_in':        # FILE FROM TO: the level comes back up to at least half of the peak
        v, ms = rms(f[0]); pk = max(v); t = win(v, ms, float(f[1]), float(f[2]))
        return 'ok' if t and max(t) > 0.5 * pk else 'max %d of peak %d' % (max(t or [0]), pk)
    if c == 'constant':       # FILE FROM TO TOL: sounding and flat (max/min <= 1 + TOL)
        v, ms = rms(f[0]); t = win(v, ms, float(f[1]), float(f[2]))
        return 'ok' if t and min(t) > 1000 and max(t) / min(t) <= 1 + float(f[3]) else 'min %d max %d' % (min(t or [0]), max(t or [0]))
    if c == 'mean_below':     # A B FROM TO RATIO: the mean level of A is below RATIO times the mean of B
        a, ms = rms(f[0]); b, _ = rms(f[1])
        ma = sum(win(a, ms, float(f[2]), float(f[3]))) / max(1, len(win(a, ms, float(f[2]), float(f[3]))))
        mb = sum(win(b, ms, float(f[2]), float(f[3]))) / max(1, len(win(b, ms, float(f[2]), float(f[3]))))
        return 'ok' if mb > 1000 and ma < float(f[4]) * mb else 'mean %d vs %d' % (ma, mb)
    if c == 'stepped':        # FILE FROM TO MINLEVELS: at least MINLEVELS plateaus (runs of equal level), no jump above 40 % of the peak
        v, ms = rms(f[0]); pk = max(v); t = win(v, ms, float(f[1]), float(f[2]))
        lv, run = [], []
        for x in t:
            if run and abs(x - run[-1]) <= 0.01 * pk: run.append(x)
            else:
                if len(run) >= 2: lv.append(sum(run) / len(run))
                run = [x]
        if len(run) >= 2: lv.append(sum(run) / len(run))
        jumps = [abs(a - b) for a, b in zip(lv, lv[1:])]
        return 'ok' if len(lv) >= int(f[3]) and max(jumps or [0]) <= 0.4 * pk else '%d plateaus, max jump %d of peak %d' % (len(lv), max(jumps or [0]), pk)
    if c == 'zc_constant':    # FILE FROM TO MAXRANGE: the pitch (zero crossing rate) holds
        v, ms = zc(f[0]); t = win(v, ms, float(f[1]), float(f[2]))
        return 'ok' if t and max(t) - min(t) <= float(f[3]) and min(t) > 100 else 'range %s' % (max(t or [0]) - min(t or [0]))
    if c == 'zc_moves':       # FILE FROM TO MINRANGE: the pitch moves
        v, ms = zc(f[0]); t = win(v, ms, float(f[1]), float(f[2]))
        return 'ok' if t and max(t) - min(t) >= float(f[3]) else 'range %s' % (max(t or [0]) - min(t or [0]))
    if c == 'zc_stepped':     # FILE FROM TO MINCHANGES: the pitch steps at least MINCHANGES times
        v, ms = zc(f[0]); t = win(v, ms, float(f[1]), float(f[2]))
        ch = sum(1 for a, b in zip(t, t[1:]) if abs(a - b) >= 4)
        return 'ok' if ch >= int(f[3]) else '%d changes' % ch
    return 'unknown check ' + c

print(main())
