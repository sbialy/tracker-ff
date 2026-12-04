#!/usr/bin/env python3
"""decode_crash.py CRASH.txt [--axf FILE | --axf-dir DIR ...] [--addr2line PATH]

Reads a tester's Crash/crash-<n>.txt (core/include/CrashReport.h) and prints the symbolised PC and LR plus a stack walk: every word of the
stack dump that points into the image's code (an odd, thumb return address in the flash range) is resolved with addr2line, so a return
chain shows up in the order the stack holds it. The axf is found by the build tag of the report: --axf names it, else every --axf-dir (default
build/ and ~/prj/poly/build) is searched for a *.axf that carries the tag as its baked in build id (BUILD_TAG=<tag>, newest first). The tag in the file and the axf must be the same build: a tag that is not found stops with an error, never a guess.
Needs arm-none-eabi-addr2line (the 12.3.rel1 toolchain of agt/, or --addr2line, or the one on PATH).
Exit 0 decoded, 2 usage or input error, 3 no axf for the tag."""
import argparse, os, re, subprocess, sys

FLASH_END = 0x00100000   # MK66 flash (1 MB). A word outside [0x100, FLASH_END) is data, not a return address
CAUSES = {0xFA17C0DE: 'fault', 0xFA17D09E: 'watchdog'}


def parse(path):
    kv, stack = {}, []
    for line in open(path, errors='replace'):
        p = line.split()
        if not p:
            continue
        if p[0] == 'stack':
            stack += [int(x, 16) for x in p[1:]]
        elif p[0] in ('firmware', 'project'):
            kv[p[0]] = line.split(None, 1)[1].strip() if len(p) > 1 else ''
        elif len(p) >= 2:
            kv[p[0]] = p[1] if len(p) == 2 else ' '.join(p[1:])
    return kv, stack


def num(kv, k):
    v = kv.get(k)
    try:
        return int(v.split()[0], 0) if v else None
    except ValueError:
        return None


def find_axf(tag, dirs):
    """axf files of the build tag: the tag is baked into the image as its build id, so the file must carry it (the path alone proves nothing)"""
    import mmap
    cand = []
    for d in dirs:
        d = os.path.expanduser(d)
        for root, dn, files in os.walk(d):
            if root[len(d):].count(os.sep) > 6:
                dn[:] = []
            cand += [os.path.join(root, f) for f in files if f.endswith('.axf')]
    cand.sort(key=lambda p: os.path.getmtime(p), reverse=True)
    needle = b'\0' + tag.encode() + b'\0'
    hits = []
    for p in cand[:300]:
        try:
            with open(p, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
                if m.find(needle) >= 0:
                    hits.append(p)
        except (OSError, ValueError):
            pass
    return hits


def sym(a2l, axf, addrs):
    """addr2line for a list of code addresses: [(function, file:line)]"""
    if not addrs:
        return []
    out = subprocess.run([a2l, '-f', '-C', '-e', axf] + ['0x%x' % (a & ~1) for a in addrs], capture_output=True, text=True, check=True).stdout.split('\n')
    return [(out[2 * i], out[2 * i + 1]) for i in range(len(addrs))]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('report')
    ap.add_argument('--axf')
    ap.add_argument('--axf-dir', action='append')
    ap.add_argument('--addr2line')
    a = ap.parse_args()
    try:
        kv, stack = parse(a.report)
    except OSError as e:
        print('decode_crash: %s' % e, file=sys.stderr)
        return 2
    if 'build' not in kv or num(kv, 'pc') is None:
        print('decode_crash: %s is not a crash report (no build or pc line)' % a.report, file=sys.stderr)
        return 2
    tag = kv['build']
    axf = a.axf
    if not axf:
        dirs = a.axf_dir or ['build', '~/prj/poly/build', '/Volumes/StoreCI/prj/poly/build']
        hits = find_axf(tag, dirs)
        if not hits:
            print('decode_crash: no axf with the build tag %s under %s (pass --axf)' % (tag, ', '.join(dirs)), file=sys.stderr)
            return 3
        axf = hits[0]
    a2l = a.addr2line or os.path.expanduser('~/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-addr2line')
    if not os.path.exists(a2l):
        a2l = 'arm-none-eabi-addr2line'
    cause = num(kv, 'cause')
    print('report   %s' % a.report)
    print('firmware %s  build %s  device %s' % (kv.get('firmware', '?'), tag, kv.get('device', '?')))
    print('axf      %s' % axf)
    print('cause    0x%08x %s' % (cause or 0, CAUSES.get(cause, 'unknown (not in this decoder, the number is the cause)')))
    print('project  %s' % kv.get('project', '(not kept)'))
    for k in ('cfsr', 'hfsr', 'mmfar', 'bfar', 'xpsr', 'uptime_ms'):
        if k in kv:
            print('%-8s %s' % (k, kv[k]))
    regs = [(k, num(kv, k)) for k in ('pc', 'lr')]
    res = sym(a2l, axf, [v for _, v in regs])
    for (k, v), (fn, loc) in zip(regs, res):
        print('%-3s 0x%08x  %s  %s' % (k, v, fn, loc))
    print('stack walk (code addresses found in the stack dump, nearest the fault first):')
    cand = [(i, w) for i, w in enumerate(stack) if (w & 1) and 0x100 <= (w & ~1) < FLASH_END]
    for (i, w), (fn, loc) in zip(cand, sym(a2l, axf, [w for _, w in cand])):
        if fn != '??':
            print('  +%02d  0x%08x  %s  %s' % (i * 4, w, fn, loc))
    if not cand:
        print('  (none)')
    return 0


sys.exit(main())
