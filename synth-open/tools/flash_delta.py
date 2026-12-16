#!/usr/bin/env python3
"""flash_delta.py: what grew in the flash image between two axf files (the OG flash budget report, PLAN.md 4.1 of og-flash-plan).

  flash_delta.py --base <old.axf> --new <new.axf> [--toolchain PREFIX] [--top 15] [--markdown]

Prints the text+data delta of the two images (the budget currency, `size` of the axf, tail pad included), the delta of the symbol
bytes that live in flash (nm -S -l, no link map needed, so it works on LTO images too), the top N grown and shrunk symbols and the
delta per source directory. Report only: the exit code is 0 unless an axf cannot be read (2).

  --toolchain PREFIX  default: $TOOLCHAIN, else arm-none-eabi-. The tool runs PREFIXnm and PREFIXsize
  --markdown          GitHub flavoured tables (the CI job summary), default is plain text
  --top N             rows per list, default 15

What counts as a flash symbol: nm types T t R r W V v (below 0x100000, the MK66 flash) and D d (.data has a flash load image), sized.
Symbols are matched by name plus source file. LTO and the optimiser rename copies (`.lto_priv.N`, `.isra.N`, `.constprop.N`, `.part.N`,
`.cold`, nm -C shows them as ` [clone .lto_priv.N]`): the suffix is dropped so one function stays one row. A symbol without debug info is listed under "(no loc)", the objects of the
toolchain libraries under "(toolchain lib)". The symbol sum is lower than the image delta by what nm cannot size (vector table, padding
alignment, the tail pad): the line "not in symbols" shows that remainder.

How to add a ledger row: see `flash_ledger.py --help` (the row of a merge into a release-*-int branch).
"""
import argparse
import os
import posixpath
import re
import subprocess
import sys

FLASH_LIMIT = 0x100000
FLASH_TYPES = set("TtRrWVvDd")
SUFFIX = re.compile(r"((\.(lto_priv|isra|constprop|part)\.\d+|\.cold)|( \[clone [^\]]*\]))+$")
ROOTS = ("core", "platforms", "synth-open", "engines", "util", "synth", "editor-fx-sdk", "config")


def norm_loc(loc):
    """file part of an nm -l location (`path:line`), made repository relative; '' when there is none."""
    loc = re.sub(r":\d+(\s*\(discriminator \d+\))?$", "", loc.strip())
    if not loc:
        return ""
    loc = posixpath.normpath(loc.replace("\\", "/"))
    parts = [p for p in loc.split("/") if p not in ("", ".")]
    for i, p in enumerate(parts):
        if p in ROOTS and i + 1 < len(parts):   # a checkout prefix before the repository root is dropped
            return "/".join(parts[i:])
    if loc.startswith("/"):
        return "(toolchain lib)"
    return "/".join(parts)


def directory(f):
    if not f:
        return "(no loc)"
    if f.startswith("("):
        return f
    parts = f.split("/")[:-1]
    n = 3 if parts and parts[0] in ("core", "platforms") else 2
    return "/".join(parts[:n]) or parts[0] if parts else "(top)"


def parse_nm(text):
    """{(name, file): bytes} of the flash symbols of `nm -S -l` output."""
    syms = {}
    for line in text.splitlines():
        head, _, loc = line.partition("\t")
        p = head.split(None, 3)
        if len(p) < 4 or p[2] not in FLASH_TYPES:
            continue
        try:
            addr, size = int(p[0], 16), int(p[1], 16)
        except ValueError:
            continue
        if size == 0 or (addr >= FLASH_LIMIT and p[2] not in "Dd"):
            continue
        key = (SUFFIX.sub("", p[3].strip()), norm_loc(loc) or "(no loc)")
        syms[key] = syms.get(key, 0) + size
    return syms


def image_size(toolchain, axf):
    out = subprocess.run([toolchain + "size", axf], check=True, capture_output=True, text=True).stdout.split("\n")
    text, data = (int(x) for x in out[1].split()[:2])
    return text + data


def load(toolchain, axf):
    nm = subprocess.run([toolchain + "nm", "-S", "-l", "-C", axf], check=True, capture_output=True, text=True).stdout
    return image_size(toolchain, axf), parse_nm(nm)


def diff(base, new):
    """(per symbol {key: delta}, per directory {dir: delta}) with the zero rows left out."""
    sym = {}
    for k in set(base) | set(new):
        d = new.get(k, 0) - base.get(k, 0)
        if d:
            sym[k] = d
    dirs = {}
    for (name, f), d in sym.items():
        dirs[directory(f)] = dirs.get(directory(f), 0) + d
    return sym, {k: v for k, v in dirs.items() if v}


def report(base_img, new_img, base_syms, new_syms, top=15, markdown=False):
    sym, dirs = diff(base_syms, new_syms)
    sym_delta = sum(new_syms.values()) - sum(base_syms.values())
    img_delta = new_img - base_img
    grown = sorted((kv for kv in sym.items() if kv[1] > 0), key=lambda kv: (-kv[1], kv[0]))[:top]
    shrunk = sorted((kv for kv in sym.items() if kv[1] < 0), key=lambda kv: (kv[1], kv[0]))[:top]
    dl = sorted(dirs.items(), key=lambda kv: (-abs(kv[1]), kv[0]))
    out = []
    w = out.append

    def table(title, rows, cols):
        if markdown:
            w("\n#### %s\n" % title)
            w("| " + " | ".join(cols) + " |")
            w("|" + "|".join("---:" if i == 0 else "---" for i in range(len(cols))) + "|")
            for r in rows:
                w("| " + " | ".join(str(c).replace("|", "\\|") for c in r) + " |")
            if not rows:
                w("| none |" + " |" * (len(cols) - 1))
        else:
            w("")
            w(title)
            for r in rows:
                w("  %+8d  %s" % (r[0], "  ".join(str(c) for c in r[1:])))
            if not rows:
                w("  none")

    if markdown:
        w("### Flash delta (text+data of the axf)\n")
        w("| | bytes |\n|---|---:|")
        w("| base image | %d |" % base_img)
        w("| new image | %d |" % new_img)
        w("| **delta** | **%+d** |" % img_delta)
        w("| symbols in flash, delta | %+d |" % sym_delta)
        w("| not in symbols (padding, tail pad, vectors) | %+d |" % (img_delta - sym_delta))
    else:
        w("flash delta: base %d B, new %d B, %+d B (text+data of the axf)" % (base_img, new_img, img_delta))
        w("symbols in flash: %+d B, not in symbols (padding, tail pad, vectors): %+d B" % (sym_delta, img_delta - sym_delta))
    table("Top %d grown symbols" % top, [(d, n, f) for (n, f), d in grown], ["bytes", "symbol", "file"] if markdown else [])
    table("Top %d shrunk symbols" % top, [(d, n, f) for (n, f), d in shrunk], ["bytes", "symbol", "file"] if markdown else [])
    table("Delta per directory", [(d, k) for k, d in dl], ["bytes", "directory"] if markdown else [])
    return "\n".join(out) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--base", required=True, help="axf of the base (merge base, previous ledger row)")
    ap.add_argument("--new", required=True, help="axf of the new image")
    ap.add_argument("--toolchain", default=os.environ.get("TOOLCHAIN", "arm-none-eabi-"))
    ap.add_argument("--top", type=int, default=15)
    ap.add_argument("--markdown", action="store_true")
    a = ap.parse_args(argv)
    try:
        bi, bs = load(a.toolchain, a.base)
        ni, ns = load(a.toolchain, a.new)
    except (OSError, subprocess.CalledProcessError, ValueError, IndexError) as e:
        print("flash_delta: cannot read the axf files: %s" % e, file=sys.stderr)
        return 2
    sys.stdout.write(report(bi, ni, bs, ns, a.top, a.markdown))
    return 0


if __name__ == "__main__":
    sys.exit(main())
