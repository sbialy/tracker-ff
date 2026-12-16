#!/usr/bin/env python3
"""imx_gcc_pass.py CORE CMDS JOBS [CACHE_DIR]: the gcc passes of imx_check.sh steps 3 and 4.

Runs every compile line of CMDS (one per line, cwd CORE) on JOBS threads, prints the output of each line that printed something and exits 1 when one failed.

The result cache (CACHE_DIR, empty or 'off' = none): a line that passed with no output is remembered under two keys, both over the line (the checkout path
made relative) and the toolchain version. The tree key adds the sha256 of every file under core/ synth/ util/ synth-open/ (tools, build, docs, ref and tests
folders and the build outputs .su .o .d .a .elf .map left out, they are never included): one hash of the tree per run (about 1 s), a hit costs nothing else. The source key adds the sha256 of the line's
own preprocessed source (the same line run with -E -P, about a quarter of the compile) and is tried when the tree key misses, so one edited file recompiles
only the lines it reaches. The compile of a line is a pure function of the line, the toolchain and the preprocessed source, so a hit is the same pass. A
failure or a line that printed anything is never stored, so it is compiled again every run.

The tree key guard: the tree hash leaves tools, build, docs, ref and tests out, so a line may use the tree key only when every header it resolves (the
-MD list of the same preprocessor run as the source key) is under core, synth, util or synth-open outside those folders, or under the toolchain. A line that
resolves anything else (a header in a skipped folder, a file outside the roots) never stores a tree entry, so there is none to hit, and it is decided by the
source key alone. The tree entries are written under 'tree2' so the entries of the unguarded version are never read. IMX_GCC_STATS=1 prints the counts."""
import hashlib, os, re, shlex, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

core, cmds, jobs = sys.argv[1], sys.argv[2], int(sys.argv[3])
cache = sys.argv[4] if len(sys.argv) > 4 else ""
if cache in ("", "off"):
    cache = ""
else:
    os.makedirs(cache, exist_ok=True)
root = os.path.dirname(os.path.realpath(core))
ver = {}


SKIP = {"tools", "build", ".git", "docs", "ref", "tests", "test"}
OUTPUTS = (".su", ".o", ".d", ".a", ".elf", ".map")   # build outputs the compile lines write next to the sources (-fstack-usage): not inputs, left out of the tree hash
_tree = []
hashed = [os.path.join(root, d) for d in ("core", "synth", "util", "synth-open")]
stats = {"tree_hit": 0, "src_hit": 0, "compiled": 0, "unguarded": 0}


def tree_key():
    if not _tree:
        h = hashlib.sha256()
        for d in ("core", "synth", "util", "synth-open"):
            for r, dn, fs in os.walk(os.path.join(root, d)):
                dn[:] = sorted(x for x in dn if x not in SKIP)
                for f in sorted(fs):
                    if f.endswith(OUTPUTS):
                        continue
                    p = os.path.join(r, f)
                    try:
                        b = open(p, "rb").read()
                    except OSError:
                        b = b"?"
                    h.update(os.path.relpath(p, root).encode() + b"\0" + hashlib.sha256(b).digest())
        _tree.append(h.hexdigest())
    return _tree[0]


def pre_line(c):
    """the line with its output half replaced by a preprocess to stdout, None when the line has no known output half"""
    for pat in (r"-fsyntax-only", r"-c -o /dev/null -w"):
        if re.search(r"\s" + pat + r"\s", c):
            return re.sub(r"\s" + pat + r"\s", " -E -P ", c, count=1)
    return None


def toolchain_root(c):
    tool = c.split()[0]
    tool = tool if "/" in tool else (shutil.which(tool) or tool)
    return os.path.realpath(os.path.dirname(os.path.dirname(tool)))


def deps_clean(c, deps):
    """True when every resolved header is under a hashed root (outside the skipped folders) or under the toolchain"""
    tcr = toolchain_root(c) + os.sep
    extra = [os.path.realpath(x) + os.sep for x in os.environ.get("IMX_GCC_SYSROOTS", "").split(":") if x]
    for t in re.sub(r"\\\n", " ", deps).replace("\\ ", "\0").split():
        t = t.replace("\0", " ")
        if t.endswith(":"):
            continue
        p = os.path.realpath(os.path.join(core, t))
        if p.startswith(tcr) or any(p.startswith(x) for x in extra):
            continue
        rel = [h for h in hashed if p.startswith(h + os.sep)]
        if not rel or p.endswith(OUTPUTS) or any(x in SKIP for x in os.path.relpath(p, root).split(os.sep)[:-1]):
            return False
    return True


def head(c):
    tc = c.split()[0]
    if tc not in ver:
        ver[tc] = subprocess.run([tc, "-dumpfullversion", "-dumpmachine"], capture_output=True, text=True).stdout
    return c.replace(root, "<ROOT>").encode() + b"\0" + ver[tc].encode() + b"\0"


def src_key(c):
    """(source key, tree key allowed) of a line, (None, False) when the line cannot be preprocessed"""
    p = pre_line(c)
    if p is None:
        return None, False
    fd, dep = tempfile.mkstemp(suffix=".d")
    os.close(fd)
    try:
        r = subprocess.run(p + " -MD -MF " + shlex.quote(dep), shell=True, cwd=core, capture_output=True)
        if r.returncode != 0:
            return None, False
        clean = deps_clean(c, open(dep, errors="replace").read())
    finally:
        os.unlink(dep)
    return hashlib.sha256(b"src\0" + head(c) + r.stdout).hexdigest(), clean


def put(k):
    tmp = os.path.join(cache, k + ".%d" % os.getpid())
    open(tmp, "w").close()
    os.replace(tmp, os.path.join(cache, k))


def run(c):
    k1 = k2 = None
    clean = False
    if cache:
        k1 = hashlib.sha256(b"tree2\0" + head(c) + tree_key().encode()).hexdigest()
        if os.path.exists(os.path.join(cache, k1)):
            stats["tree_hit"] += 1
            return 0, ""
        k2, clean = src_key(c)
        if not clean:
            stats["unguarded"] += 1
        if k2 and os.path.exists(os.path.join(cache, k2)):
            stats["src_hit"] += 1
            if clean:
                put(k1)
            return 0, ""
    stats["compiled"] += 1
    r = subprocess.run(c, shell=True, cwd=core, capture_output=True, text=True)
    out = r.stderr + r.stdout
    if k1 and r.returncode == 0 and not out.strip():
        if clean:
            put(k1)
        if k2:
            put(k2)
    return r.returncode, out


rc = 0
if cache:
    tree_key()   # once, before the threads start
with ThreadPoolExecutor(jobs) as ex:
    for code, out in ex.map(run, [l for l in open(cmds).read().split("\n") if l.strip()]):
        if out.strip():
            print(out)
        rc |= code != 0
if os.environ.get("IMX_GCC_STATS"):
    print("imx_gcc_pass: " + " ".join("%s=%d" % kv for kv in sorted(stats.items())), file=sys.stderr)
sys.exit(1 if rc else 0)
