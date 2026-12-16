#!/usr/bin/env python3
"""Source rows of review 2.1 round 6 (plugin loaders) for the fixes that live in firmware only code no host test compiles.

  python3 -I synth-open/tools/loader_src_check.py      (from the tree root, exit 0 GREEN, 1 RED)

Each row reads the function the fix is in and fails on the code before the round:
  - finding 5: core/synth/Synth.cpp attachCardEngine calls attachFile with the audio interrupt on (only detach sits between
    DISABLE_AUDIO_INTERRUPTS and ENABLE_AUDIO_INTERRUPTS), hands attachFile the manifest's type and a guard, and writes the crash
    marker (plug::loadingMark) before it and removes it (plug::loadingUnmark) after it
  - R2-2: synth-open/plug_host.cpp synthBoot of the IMX clears the SDRAM noinit wave list (imxWavesBoot) and imxWavesBoot clears it
  - R2-4: synth-open/plug_synth.cpp loadEngine refuses an engine while safeStart() says Shift was held at power on
The behaviour behind them is a device row (REPORT.md of poly-rev210-r6-loaders), these rows keep the code from sliding back.
"""
import re
import sys

fails = 0


def row(ok, what):
    global fails
    print("%s  %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        fails += 1


def body(path, head):
    """The text of the function whose definition line starts with head, up to its closing brace at column 0."""
    src = open(path, encoding="utf-8", errors="replace").read().splitlines()
    for i, line in enumerate(src):
        if line.startswith(head) and not line.rstrip().endswith(";"):
            out = []
            for l in src[i:]:
                out.append(l)
                if l.startswith("}"):
                    return out
    return []


def code(lines):
    """Lines without their // comments."""
    return [re.sub(r"//.*", "", l) for l in lines]


# ---- finding 5
f = code(body("core/synth/Synth.cpp", "bool Synth::attachCardEngine("))
row(len(f) > 20, "5: attachCardEngine found in core/synth/Synth.cpp")
masked, bad, calls = False, [], []
for n, l in enumerate(f):
    if "DISABLE_AUDIO_INTERRUPTS()" in l and "[]" not in l:
        masked = True
    if "attachFile(" in l:
        calls.append(n)
        if masked:
            bad.append(n)
    if "ENABLE_AUDIO_INTERRUPTS()" in l and "DISABLE" not in l:
        masked = False
row(len(calls) == 1 and not bad, "5: attachFile (CRC, copy, rebase, entry, init) runs with the audio interrupt on")
lock_spans, cur = [], None
for n, l in enumerate(f):
    if re.search(r"^\s*DISABLE_AUDIO_INTERRUPTS\(\);", l):
        cur = []
    elif re.search(r"^\s*ENABLE_AUDIO_INTERRUPTS\(\);", l) and cur is not None:
        lock_spans.append(" ".join(x.strip() for x in cur if x.strip()))
        cur = None
    elif cur is not None:
        cur.append(l)
row(any(s == "polysynth::plugimx::detach(slot);" for s in lock_spans), "5: the slot is detached under the audio lock before the load")
mark = [n for n, l in enumerate(f) if "plug::loadingMark(" in l]
unmark = [n for n, l in enumerate(f) if "plug::loadingUnmark(" in l]
row(calls and mark and unmark and mark[0] < calls[0] < unmark[0], "5: the crash marker is written before attachFile and removed after it")
call = " ".join(f[calls[0]:calls[0] + 3]) if calls else ""
row(re.search(r"attachFile\(slot, buf, uint32_t\(n\), type, ", call) is not None, "5 / R2-17: attachFile gets the manifest's type and the audio guard")

# ---- R2-2
f = code(body("synth-open/plug_host.cpp", "void synthBoot(FileSystem* fs)"))
row(any("imxWavesBoot();" in l for l in f), "R2-2: the IMX synthBoot clears the wave list")
f = code(body("synth-open/plug_host.cpp", "void imxWavesBoot()"))
row(any("s_imxWaves.clear();" in l for l in f), "R2-2: imxWavesBoot clears s_imxWaves")

# ---- R2-4
f = code(body("synth-open/plug_synth.cpp", "bool loadEngine("))
first_if = next((l for l in f if l.strip().startswith("if (")), "")
row("safeStart()" in first_if and "s_safe" in first_if, "R2-4: loadEngine refuses while the crash marker or Shift at power on says safe")
src = open("synth-open/plug_host.h", encoding="utf-8").read()
m = re.search(r"#ifdef PLATFORM_IMX\s*\nbool safeStart\(\);", src)
row(m is None and "bool safeStart();" in src, "R2-4: safeStart is declared for the original too (not IMX only)")

print("%s  %d failed" % ("PASSED" if not fails else "FAILED", fails))
sys.exit(1 if fails else 0)
