#!/usr/bin/env python3
"""Build the five open stock-set synth engines (ACD FAT VAP WTFM PERC) as .plg under their own numbers (engine switch).

    TOOLCHAIN=/path/arm-none-eabi- plug/build_ours.py OUTDIR [ids...]

Numbers (engines/engines.json group "ours"): stored 30..34, .patch and type id 0x20..0x24. The stock numbers 0..4 and 1 2 4 5 6 stay the
closed library's on Tracker+ and Mini (List::add refuses a taken stored number or type), the firmware maps them back when a project is
saved (core/synth/synth_engineset.h). Flags as the engines of tracker-engines-os (engines/engines.json there, flavour autof).
"""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SO = os.path.dirname(HERE)
FW = ("-std=gnu++20 -felide-constructors -include cstdint -fno-rtti -fno-exceptions -fno-common -ffunction-sections -fdata-sections "
      "-ffreestanding -fno-builtin -O2 -DNDEBUG -mfp16-format=ieee")
DSP = "-O2 -ffp-contract=off"
# The logo of ours is the FF logo bitmap of the same engine (core/libs/images/ff, the FF baked in as a suffix after the name
# (synth-open/tools/ff_logo/gen.py)). The stock logos of the closed Tracker+ and Mini image are not touched.
IMG = os.path.join(os.path.dirname(SO), "core", "libs", "images", "ff") + os.sep
# id, NAME, stored, type, definition source, dsp source
ENGINES = [("acdff", "ACD", 30, 0x20, "engine_acd.cpp", "ot/audio/engines/acd.cpp"),
           ("fatff", "FAT", 31, 0x21, "engine_fat.cpp", "ot/audio/engines/fat.cpp"),
           ("vapff", "VAP", 32, 0x22, "engine_vap.cpp", "ot/audio/engines/vap.cpp"),
           ("wtfmff", "WTFM", 33, 0x23, "engine_wtfm.cpp", "ot/audio/engines/wtfm.cpp"),
           ("percff", "PERC", 34, 0x24, "engine_perc.cpp", "ot/audio/engines/perc.cpp")]


def main():
    out = os.path.abspath(sys.argv[1])
    want = sys.argv[2:]
    os.makedirs(out, exist_ok=True)
    for i, n, stored, typ, d, dsp in ENGINES:
        if want and i not in want:
            continue
        # FAT VAP WTFM PERC share the wave, retrigger and glide name tables of engine_acd.cpp
        extra = [] if i == "acdff" else ["engine_acd.cpp"]
        cmd = [sys.executable, os.path.join(HERE, "build_plug.py"), "--id", "ff.ours." + i, "--kind", "synth", "--version", "1.0.0",
               "--opt", "-Os -fno-builtin", "--synth", "%d,0x%X,0x%X" % (stored, typ, typ), "--licence", "Apache-2.0",
               "--out", os.path.join(out, i + ".plg"), "-I", ".", "-I", "ot", "-I", "../synth/include"]
        for s in [d, dsp] + extra:
            cmd += ["--src-opt", "%s=%s %s -DSYNTH_ENGINE_%s" % (os.path.basename(s), FW, DSP if s == dsp else "", n if s != "engine_acd.cpp" or i == "acdff" else "ACD")]
        cmd += [os.path.join("plug", "ours", i[:-2] + "_plug.cpp"), d, dsp] + extra
        r = subprocess.run(cmd, cwd=SO, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if r.returncode:
            sys.exit("FAILED %s\n%s%s" % (i, r.stdout, r.stderr))
        r = subprocess.run([sys.executable, "-I", os.path.join(SO, "tools", "make_plgi.py"), "--from-h", IMG + n.lower() + "_mini_nomark_80x29_L2.h",
                            IMG + n.lower() + "_med_108x40_L2.h", "-o", os.path.join(out, i + ".plgi")],
                           cwd=SO, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if r.returncode:
            sys.exit("FAILED logo %s\n%s%s" % (i, r.stdout, r.stderr))
        print("%s: %d bytes" % (i, os.path.getsize(os.path.join(out, i + ".plg"))))


if __name__ == "__main__":
    main()
