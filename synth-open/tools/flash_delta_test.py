#!/usr/bin/env python3
"""Host test of flash_delta.py with a fake toolchain (a `nm` and a `size` that print fixtures), no ARM compiler needed.
Checks the delta, the ranking, the per-directory sums, the LTO suffix merge, checkout-prefix independence and the CLI exit codes.
  python3 -I synth-open/tools/flash_delta_test.py     last line: flash_delta_test: all passed"""
import os
import stat
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import flash_delta as fd  # noqa: E402

BASE_NM = """\
00000400 00000100 T audioKernel\t/w/base/core/AudioEngine/k.cpp:10
00000500 00000200 T uiDraw(int)\t/w/base/core/source/ui.cpp:44
00000700 00000040 t helper.lto_priv.3\t/w/base/core/source/ui.cpp:90
00000710 00000030 t cl(int) [clone .lto_priv.4] [clone .constprop.0]\t/w/base/core/source/ui.cpp:95
00000800 00000300 R fontTable\t/w/base/core/libs/NewDisplay/font.cpp:5
00000b00 00000010 d initData\t/w/base/synth-open/x.cpp:1
00000c00 00000100 T oldGone\t/w/base/synth-open/gone.cpp:7
20000000 00001000 B ramBuffer\t/w/base/core/source/ram.cpp:3
00000d00 00000020 T libc_thing\t/opt/agt/lib/libc.a
00000e00 00000008 T nolocSym
00000f00 t not_sized
"""
NEW_NM = """\
00000400 00000180 T audioKernel\t/w/new-longer-path/core/AudioEngine/k.cpp:12
00000580 00000200 T uiDraw(int)\t/w/new-longer-path/core/source/ui.cpp:44
00000780 00000050 t helper.lto_priv.9\t/w/new-longer-path/core/source/ui.cpp:90
00000790 00000030 t cl(int) [clone .lto_priv.10]\t/w/new-longer-path/core/source/../source/ui.cpp:95
00000800 00000100 R fontTable\t/w/new-longer-path/core/libs/NewDisplay/font.cpp:5
00000b00 00000010 d initData\t/w/new-longer-path/synth-open/x.cpp:1
00000c00 00000300 T newFeature\t/w/new-longer-path/synth-open/newf.cpp:7
20000000 00002000 B ramBuffer\t/w/new-longer-path/core/source/ram.cpp:3
00000d00 00000020 T libc_thing\t/opt/agt/lib/libc.a
00000e00 00000008 T nolocSym
"""
bad = 0


def check(cond, label):
    global bad
    print(("ok   " if cond else "FAIL ") + label)
    if not cond:
        bad += 1


b, n = fd.parse_nm(BASE_NM), fd.parse_nm(NEW_NM)
check(("audioKernel", "core/AudioEngine/k.cpp") in b, "checkout prefix dropped from the file")
check(("helper", "core/source/ui.cpp") in b and ("helper", "core/source/ui.cpp") in n, ".lto_priv.N suffix dropped (base 3, new 9 are one symbol)")
check(not any(k[0] == "ramBuffer" for k in b), "RAM symbols (bss above 1 MB) are not flash")
check(not any(k[0] == "not_sized" for k in b), "a line without a size is skipped")
check(("libc_thing", "(toolchain lib)") in b and ("nolocSym", "(no loc)") in b, "toolchain lib and no loc buckets")
sym, dirs = fd.diff(b, n)
check(sym[("audioKernel", "core/AudioEngine/k.cpp")] == 0x80, "grown symbol +128")
check(sym[("fontTable", "core/libs/NewDisplay/font.cpp")] == -0x200, "shrunk symbol -512")
check(sym[("newFeature", "synth-open/newf.cpp")] == 0x300 and sym[("oldGone", "synth-open/gone.cpp")] == -0x100, "added and removed symbols")
check(("uiDraw(int)", "core/source/ui.cpp") not in sym, "unchanged symbol (moved address only) is not a row")
check(dirs["core/AudioEngine"] == 0x80 and dirs["core/libs/NewDisplay"] == -0x200 and dirs["synth-open"] == 0x200, "per directory sums: %s" % dirs)
check(dirs.get("core/source") == 0x10, "per directory core/source +16 (helper), the demangled [clone ...] copies and a ../ path are one symbol")
txt = fd.report(1000, 1032, b, n, top=2)
check("+32 B" in txt and "Top 2 grown" in txt and txt.index("newFeature") < txt.index("audioKernel"), "text report ranks the biggest growth first and honours --top")
md = fd.report(1000, 1032, b, n, top=15, markdown=True)
check("| **delta** | **+32** |" in md and "| bytes | symbol | file |" in md, "markdown report has the tables")

# CLI with a fake toolchain: PREFIXnm prints the fixture of the axf name, PREFIXsize prints a size table
with tempfile.TemporaryDirectory() as t:
    for name, nm, text in (("base", BASE_NM, 5000), ("new", NEW_NM, 5400)):
        open(os.path.join(t, name + ".nm"), "w").write(nm)
        open(os.path.join(t, name + ".axf"), "w").write("x")
        open(os.path.join(t, name + ".size"), "w").write("   text\t   data\t    bss\t    dec\t    hex\tfilename\n %d\t 100\t 0\t 0\t 0\t%s\n" % (text, name))
    for tool, body in (("nm", 'f="${@: -1}"; cat "${f%.axf}.nm"'),
                       ("size", 'cat "$(echo "$1" | sed "s/axf$/size/")"')):
        p = os.path.join(t, "fake-" + tool)
        open(p, "w").write("#!/bin/bash\n" + body + "\n")
        os.chmod(p, os.stat(p).st_mode | stat.S_IXUSR)
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "flash_delta.py"), "--base", t + "/base.axf", "--new", t + "/new.axf",
                        "--toolchain", t + "/fake-", "--top", "3"], capture_output=True, text=True)
    check(r.returncode == 0 and "+400 B" in r.stdout and "newFeature" in r.stdout, "CLI end to end, image delta +400 (rc %d)" % r.returncode)
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "flash_delta.py"), "--base", t + "/nope.axf", "--new", t + "/new.axf",
                        "--toolchain", t + "/fake-"], capture_output=True, text=True)
    check(r.returncode == 2, "CLI exit 2 for an unreadable axf (rc %d)" % r.returncode)

print("flash_delta_test: " + ("all passed" if not bad else "%d failed" % bad))
sys.exit(1 if bad else 0)
