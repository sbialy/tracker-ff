#!/usr/bin/env python3
"""ext_abi_check.py: the extras ABI is bumped when, and only when, what the extras file depends on changed.

    ext_abi_check.py [--root DIR] [--old-ref GITREF | --old-lock FILE] [--update] [--print]

The extras bundle (core/include/ext_abi.h EXTRAS_ABI_MAJOR.EXTRAS_ABI_MINOR) is loaded by every build of one ABI, so it must be exactly what the file was packed
against. What it depends on is recorded in synth-open/ext_abi.lock, rebuilt here from the sources:
  hooks    the fields of ext_hooks_t, in order, with their types (core/include/ext_abi.h)
  tenants  the sub-slot table layout: the EXT_SUB_* ids and count, EXT_REL_TABLE_VERSION, EXT_REL_BYTES (a bigger region later is fine, a smaller one is not)
  svc      the image services by index (synth-open/modit/ext_svc.def): every image function and object a tenant uses
  layout   the sizes of the image types the tenants read, and field: the byte offset of each member they touch (synth-open/modit/ext_layout.def)
  const    the value of each compile-time constant the tenants inline from the image headers (synth-open/modit/ext_consts.def, review 2.1 finding 18): a memory
           size, an array bound or a hook op number changed in the image would leave an extras file packed earlier with the old value
Checks (exit 1 and the reason on the first that fails):
  1. the recorded lock equals the one built from the sources, including the ABI number. A hook, tenant, service or layout edit without
     `ext_abi_check.py --update` fails here, and the message says whether the ABI number moved: that is the unbumped change.
  2. against the previous release (--old-ref REF reads synth-open/ext_abi.lock there, --old-lock FILE reads a file, none = nothing recorded to compare, said so):
     the same ABI number needs the same table. A higher minor (same major) needs a table that only GREW at the end: hooks appended, services appended,
     the same tenants and layout, a region that did not shrink. Anything else (a reordered, renamed, retyped or removed entry, a changed size) needs a higher major.
     A lower ABI number than the previous release is refused.
--update writes the lock (the commit that bumps the ABI does this). --print shows the table."""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")


def read(root, rel):
    return open(os.path.join(root, rel)).read()


def const_value(root, name, header):
    """The integer value of an #define or constexpr NAME in HEADER (a simple expression: integers, * + - << and parentheses). Exit when it is not found:
    a lock that silently skips a constant is the hole this closes."""
    text = read(root, header)
    m = re.search(r"^[ \t]*#define[ \t]+%s[ \t]+(.+?)[ \t]*(?://.*)?$" % re.escape(name), text, re.M) or \
        re.search(r"(?:constexpr|const)[ \t]+[A-Za-z_0-9: ]+?[ \t]%s[ \t]*=[ \t]*([^;]+);" % re.escape(name), text)
    if not m:
        sys.exit("ext_consts.def: %s is not an integer #define or constexpr in %s" % (name, header))
    expr = re.sub(r"(?<=[0-9a-fA-F])[uUlL]+\b", "", m.group(1).strip())
    if not re.fullmatch(r"[0-9a-fA-Fx()*+\-<\s]+", expr):
        sys.exit("ext_consts.def: %s = %s in %s is not a plain integer expression" % (name, m.group(1).strip(), header))
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))   # only digits, x, a-f, parentheses, * + - << (checked above)
    except Exception as e:
        sys.exit("ext_consts.def: cannot evaluate %s = %s in %s (%s)" % (name, expr, header, e))


def build(root):
    abi = read(root, "core/include/ext_abi.h")
    def num(name):
        m = re.search(r"#define %s \(?([0-9]+)u?(?: \* ([0-9]+)u)?\)?" % name, abi)
        return int(m.group(1)) * (int(m.group(2)) if m.group(2) else 1)
    lines = ["abi %d.%d" % (num("EXTRAS_ABI_MAJOR"), num("EXTRAS_ABI_MINOR"))]
    lines.append("rel_table_version %d" % num("EXT_REL_TABLE_VERSION"))
    lines.append("region_bytes %d" % num("EXT_REL_BYTES"))
    for n, v in re.findall(r"#define (EXT_SUB_[A-Z]+) ([0-9]+)u", abi):
        lines.append("tenant %s %s" % (n, v))
    m = re.search(r"typedef struct\s*\{\s*uint32_t struct_size;(.*?)\}\s*ext_hooks_t;", abi, re.S)
    if not m:
        sys.exit("ext_abi.h: no ext_hooks_t")
    lines.append("hook struct_size uint32_t")
    for raw in m.group(1).splitlines():
        t = re.sub(r"//.*", "", raw).strip()
        if t:
            lines.append("hook " + re.sub(r"\s+", " ", t.rstrip(";")))
    for n in re.findall(r'^EXT_SVC\("([^"]+)"\)', read(root, "synth-open/modit/ext_svc.def"), re.M):
        lines.append("svc " + n)
    for n, v in re.findall(r'^EXT_LAYOUT\("([^"]+)", *([0-9]+)\)', read(root, "synth-open/modit/ext_layout.def"), re.M):
        lines.append("layout %s %s" % (n, v))
    for n, m, v in re.findall(r'^EXT_FIELD\("([^"]+)", *"([^"]+)", *([0-9]+)\)', read(root, "synth-open/modit/ext_layout.def"), re.M):
        lines.append("field %s %s %s" % (n, m, v))
    for n, h in re.findall(r'^EXT_CONST\("([^"]+)", *"([^"]+)"\)', read(root, "synth-open/modit/ext_consts.def"), re.M):
        lines.append("const %s %d" % (n, const_value(root, n, h)))
    return lines


def abi_of(lines):
    m = re.match(r"abi ([0-9]+)\.([0-9]+)$", lines[0]) if lines else None
    if not m:
        sys.exit("a lock without the abi line")
    return int(m.group(1)), int(m.group(2))


def kinds(lines, k):
    return [l for l in lines if l.startswith(k + " ")]


def diff(a, b):
    """The lines that differ (the abi line left out: the number is said on its own), at most 12."""
    a, b = [l for l in a if not l.startswith("abi ")], [l for l in b if not l.startswith("abi ")]
    out = []
    sa, sb = set(a), set(b)
    for l in a:
        if l not in sb:
            out.append("- " + l)
    for l in b:
        if l not in sa:
            out.append("+ " + l)
    return out[:12]


def grew_only(old, new):
    """None when new only appended to old (hooks, services), else what is not an append."""
    for k in ("hook", "svc"):
        o, n = kinds(old, k), kinds(new, k)
        if n[:len(o)] != o:
            return "%s entries were removed, reordered or changed" % k
    for k in ("tenant", "layout", "field", "const"):
        if kinds(old, k) != kinds(new, k):
            return "%s entries changed" % k
    if kinds(old, "rel_table_version") != kinds(new, "rel_table_version"):
        return "the sub-slot table version changed"
    ro, rn = int(kinds(old, "region_bytes")[0].split()[1]), int(kinds(new, "region_bytes")[0].split()[1])
    if rn < ro:
        return "the region shrank from %d to %d B" % (ro, rn)
    return None


def main():
    argv = sys.argv[1:]
    opt = {"--root": ROOT}
    flags = {"--update", "--print"}
    i = 0
    while i < len(argv):
        if argv[i] in flags:
            opt[argv[i]] = True
            i += 1
        elif argv[i] in ("--root", "--old-ref", "--old-lock") and i + 1 < len(argv):
            opt[argv[i]] = argv[i + 1]
            i += 2
        else:
            sys.exit(__doc__)
    root = opt["--root"]
    cur = build(root)
    lock_path = os.path.join(root, "synth-open", "ext_abi.lock")
    if "--print" in opt:
        print("\n".join(cur))
        return 0
    if "--update" in opt:
        open(lock_path, "w").write("# extras ABI lock: written by synth-open/tools/ext_abi_check.py --update, checked by the release gate. Do not edit by hand.\n" + "\n".join(cur) + "\n")
        print("wrote %s (extras ABI %d.%d, %d lines)" % (lock_path, *abi_of(cur), len(cur)))
        return 0
    if not os.path.exists(lock_path):
        print("no synth-open/ext_abi.lock: run ext_abi_check.py --update and commit it"); return 1
    lock = [l for l in open(lock_path).read().splitlines() if l and not l.startswith("#")]
    cur_abi, lock_abi = abi_of(cur), abi_of(lock)
    if cur != lock:
        what = sorted({l[2:].split()[0] for l in diff(lock, cur) if l[2:].split()[0] != "abi"})
        if cur_abi == lock_abi:
            print("the extras ABI is still %d.%d but %s changed against synth-open/ext_abi.lock (%s): bump EXTRAS_ABI_MAJOR or EXTRAS_ABI_MINOR in core/include/ext_abi.h "
                  "and run ext_abi_check.py --update" % (cur_abi[0], cur_abi[1], "/".join(what) or "the table", "; ".join(diff(lock, cur)[:4])))
        else:
            print("the extras ABI moved %d.%d -> %d.%d but synth-open/ext_abi.lock was not updated: run ext_abi_check.py --update (%s)" % (
                lock_abi + cur_abi + ("; ".join(diff(lock, cur)[:4]),)))
        return 1
    old = None
    if "--old-lock" in opt:
        old = open(opt["--old-lock"]).read()
        src = opt["--old-lock"]
    elif "--old-ref" in opt:
        p = subprocess.run(["git", "-C", root, "show", "%s:synth-open/ext_abi.lock" % opt["--old-ref"]], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        old = p.stdout.decode() if p.returncode == 0 else None
        src = opt["--old-ref"]
    if old is None:
        print("extras ABI %d.%d, lock equals the sources (%d lines: %d hooks, %d tenants, %d services, %d layouts, %d fields, %d constants), no previous lock to compare%s" % (
            cur_abi + (len(cur), len(kinds(cur, "hook")), len(kinds(cur, "tenant")), len(kinds(cur, "svc")), len(kinds(cur, "layout")), len(kinds(cur, "field")), len(kinds(cur, "const")),
                       " (%s has none)" % opt["--old-ref"] if "--old-ref" in opt else "")))
        return 0
    prev = [l for l in old.splitlines() if l and not l.startswith("#")]
    prev_abi = abi_of(prev)
    if cur_abi < prev_abi:
        print("the extras ABI %d.%d is lower than %d.%d of %s" % (cur_abi + prev_abi + (src,))); return 1
    if cur == prev:
        print("extras ABI %d.%d, nothing changed against %s (%d lines)" % (cur_abi + (src, len(cur)))); return 0
    if cur_abi == prev_abi:
        print("the extras ABI is still %d.%d against %s but the table changed: %s" % (cur_abi + (src, "; ".join(diff(prev, cur)[:6])))); return 1
    if cur_abi[0] == prev_abi[0]:
        bad = grew_only(prev, cur)
        if bad:
            print("the extras ABI minor went %d.%d -> %d.%d against %s but %s: that needs a major bump (%s)" % (prev_abi + cur_abi + (src, bad, "; ".join(diff(prev, cur)[:4])))); return 1
    print("extras ABI %d.%d against %s %d.%d: the change is covered by the bump (%d lines differ)" % (cur_abi + (src,) + prev_abi + (len(diff(prev, cur)),)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
