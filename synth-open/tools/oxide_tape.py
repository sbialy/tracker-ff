#!/usr/bin/env python3
"""The OXIDE tape files of the release zip: four short mono WAVs made by this script, in /System/Synths/Samples/OXIDE/ (CC0 1.0).

  oxide_tape.py build           render the files into releases/oxide-tape/System/Synths/Samples/OXIDE and write MANIFEST.txt
  oxide_tape.py check           re-render in memory and compare with the files and the manifest (byte for byte), no stray file
  oxide_tape.py stage CARD_DIR  copy System/ (the files and the readme) to CARD_DIR/System (package_release.sh calls this)

Why that folder: the Tape File row of OXIDE lists the WAVs of /Waves and then those of /System/Synths/Samples (CE's sample root, one subfolder
deep). /Waves is the flat single cycle set of ALCO (waves_curated.py, at most 2,048 frames per file), a tape sound of 0.6 s does not belong there.
The files are the ones of the OXIDE demo video (poly-devtools scenarios/rel210_fx_videos/make_oxide_card.py): a note in the name is the base
pitch of the file. They are our own sound, no upstream or CE file is used (the CE OXIDE WAVs are not licensed for redistribution, see
ref/upstream-1203-grade.md). Pure python, byte for byte reproducible. Run with python3 -I.
"""
import hashlib, math, os, random, shutil, struct, sys, wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "releases", "oxide-tape")
DIR = os.path.join(OUT, "System", "Synths", "Samples", "OXIDE")
MANIFEST = os.path.join(OUT, "MANIFEST.txt")
README = "README.txt"   # in the OXIDE folder next to the files, ignored by the host list (it takes .wav only)
README_TEXT = """/System/Synths/Samples/OXIDE: four tape files for the Tape File row of OXIDE (Bell_C4, Pad_C4, Pluck_C3, Thump_C2).

Pick them in Edit Patch > Osc > Tape File of an OXIDE part: the list shows /Waves first, then the files of this folder.
The note in a name is the base pitch of the file (C4 plays at its own pitch on C4), a file plays its first 0.74 s.
Copy your own mono or stereo .wav files here (or into /Waves) and they show up in the list too.
Made by synth-open/tools/oxide_tape.py of tracker-ff (our own sound, no sample of anyone else). CC0 1.0: no rights reserved.
"""
SR = 44100


def render(samples):
    return b"".join(struct.pack("<h", max(-32767, min(32767, int(v * 30000)))) for v in samples)


def wav_bytes(samples):
    import io
    b = io.BytesIO()
    w = wave.open(b, "wb")
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(SR)
    w.writeframes(render(samples))
    w.close()
    return b.getvalue()


def bell(f=261.63, dur=0.70):
    n = int(SR * dur)
    out = []
    for i in range(n):
        t = i / SR
        env = math.exp(-t * 5.0) * min(1.0, t * 400)
        mod = math.sin(2 * math.pi * f * 3.5 * t) * 2.2 * math.exp(-t * 7)
        out.append(0.8 * env * math.sin(2 * math.pi * f * t + mod))
    return out


def pluck(f=130.81, dur=0.70):
    random.seed(7)
    n = int(SR * dur)
    p = int(SR / f)
    buf = [random.uniform(-1, 1) for _ in range(p)]
    out = []
    for i in range(n):
        v = buf[i % p]
        buf[i % p] = 0.5 * (v + buf[(i + 1) % p]) * 0.996
        out.append(0.8 * v * min(1.0, 1.0 - i / n * 0.3))
    return out


def pad(f=261.63, dur=0.72):
    n = int(SR * dur)
    out = []
    for i in range(n):
        t = i / SR
        env = min(1.0, t * 12) * min(1.0, (dur - t) * 20)
        v = 0.0
        for d in (-0.004, 0.0, 0.004):
            ff = f * (1 + d)
            v += 2 * ((t * ff) % 1.0) - 1
        out.append(0.28 * env * v)
    return out


def thump(f0=130.0, f1=38.0, dur=0.60):
    n = int(SR * dur)
    out = []
    ph = 0.0
    for i in range(n):
        t = i / SR
        f = f1 + (f0 - f1) * math.exp(-t * 18)
        ph += 2 * math.pi * f / SR
        out.append(0.95 * math.exp(-t * 4.5) * math.sin(ph))
    return out



def files():
    return {n + ".wav": wav_bytes(f()) for n, f in (("Bell_C4", bell), ("Pad_C4", pad), ("Pluck_C3", pluck), ("Thump_C2", thump))}


def sha(b):
    return hashlib.sha256(b).hexdigest()


def manifest_text(fs):
    t = "# OXIDE tape files of the release zip (our own render, CC0 1.0), sha256  bytes  file. Regenerate: python3 -I synth-open/tools/oxide_tape.py build\n"
    for n in sorted(fs):
        t += "%s  %d  %s\n" % (sha(fs[n]), len(fs[n]), n)
    return t


def build():
    fs = files()
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(DIR)
    for n, b in fs.items():
        open(os.path.join(DIR, n), "wb").write(b)
    open(os.path.join(DIR, README), "w", newline="\n").write(README_TEXT)
    open(MANIFEST, "w", newline="\n").write(manifest_text(fs))
    print("wrote", len(fs), "files,", sum(len(b) for b in fs.values()), "bytes")


def check():
    fs = files()
    bad = 0
    if not os.path.isdir(DIR):
        print("FAIL no", DIR)
        return 1
    for n, b in fs.items():
        p = os.path.join(DIR, n)
        if not os.path.isfile(p) or open(p, "rb").read() != b:
            print("FAIL", n); bad += 1
    if not os.path.isfile(MANIFEST) or open(MANIFEST).read() != manifest_text(fs):
        print("FAIL manifest"); bad += 1
    if not os.path.isfile(os.path.join(DIR, README)) or open(os.path.join(DIR, README)).read() != README_TEXT:
        print("FAIL", README); bad += 1
    for f in sorted(set(os.listdir(DIR)) - set(fs) - {README}):
        print("FAIL stray", f); bad += 1
    for n in fs:
        if len(n) + len("OXIDE/") >= 48:   # PLUG_FILES_PATH
            print("FAIL name too long", n); bad += 1
        if len(fs[n]) > 44 + 2 * 32768 + 2 * SR:
            print("FAIL long file", n); bad += 1
    print("files %d, %s" % (len(fs), "GREEN" if not bad else "RED (%d)" % bad))
    return 1 if bad else 0


def stage(card):
    if check():
        return 1
    dst = os.path.join(card, "System", "Synths", "Samples", "OXIDE")
    os.makedirs(dst, exist_ok=True)
    for f in sorted(os.listdir(DIR)):
        shutil.copyfile(os.path.join(DIR, f), os.path.join(dst, f))
    print("staged", dst)
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["build"]:
        build()
    elif a == ["check"]:
        sys.exit(check())
    elif a[:1] == ["stage"] and len(a) == 2:
        sys.exit(stage(a[1]))
    else:
        sys.exit(__doc__)
