#!/usr/bin/env python3
"""flash_ledger.py: the OG flash budget ledger (synth-open/flash_ledger.tsv) and the checks of release_gate.sh on it.

One row per merge into a release-*-int branch (og-flash-plan PLAN.md 4.1). Columns, tab separated:
  commit  feature  unpadded  tail_pad  end  delta  plus_itc_free  mini_itc_free  sdram_free
  unpadded  text+data of the first link, the FIRST `image (text+data) N of M B` line of the make original log (tail pad 0). This is the budget currency:
            the padded end hides growth until the pad is gone
  tail_pad  the pad `tail pad: N B` the build settled on        end  padded end of the image (BUILD.txt `image text+data`, = highest address)
  delta     unpadded minus the unpadded of the previous row (0 for the first row)
  plus_itc_free, mini_itc_free   SRAM_ITC size minus used of the IMX link (`-` when the row was made without make plus / make mini)
  sdram_free  BUILD.txt `sdram free`

HOW TO ADD A LEDGER ROW (after a merge into release-*-int, before the next merge):
  1. build the merge commit in a clean worktree (a path independent build, `git rev-parse HEAD` checked before and after):
       make original-release > og.log 2>&1 ; make plus > plus.log 2>&1 ; make mini > mini.log 2>&1
     (a feature that does not touch core/AudioEngine, core/libs/Audio or core/source/mtSequencer* may leave plus and mini out, the ITC columns stay `-`)
  2. python3 synth-open/tools/flash_ledger.py row --commit <merge sha> --feature "<what the merge is>" \\
         --og-log og.log --build-txt build/BUILD.txt [--plus-log plus.log --mini-log mini.log] --append
     (without --append the row is only printed). A fix merge starts its feature text with `fix`.
  3. commit the ledger row on the branch (`chore(ledger): row for <sha7>`). The merge commit carries the budget as a trailer line
     `Flash-Budget: <bytes>` (default 512): the gate fails when the row delta is larger. A feature that needs more states it up front.
  4. what grew: python3 synth-open/tools/flash_delta.py --base <previous axf> --new <new axf>

THE GATE (release_gate.sh runs `flash_ledger.py gate`, the last row is the one under test):
  stale     the end of the last row must equal the end of the image under test (else the row was not made for this image: FAIL)
  reserve   FLASH_IMG_PROVEN minus unpadded >= FLASH_RESERVE (default 0 for 2.1, was 2048: floor removed by owner decision 2026-12-16, restore for 2.2) on a release candidate (FLASH_RC=1, or the branch is release-*-pub /
            HEAD carries a tracker-ff-v* tag). A fix merge passes below the reserve (feature starts with `fix`, or Flash-Class: fix)
  growth    delta of the last row <= the Flash-Budget trailer of its commit (default 512)
  kernels   the commit of the last row touched core/AudioEngine, core/libs/Audio or core/source/mtSequencer*: the row needs Plus and Mini ITC free
"""
import argparse
import os
import re
import subprocess
import sys

COLS = ["commit", "feature", "unpadded", "tail_pad", "end", "delta", "plus_itc_free", "mini_itc_free", "sdram_free"]
KERNEL_PATHS = ("core/AudioEngine/", "core/libs/Audio/", "core/source/mtSequencer")
DEFAULT_BUDGET = 512
# reserve floor removed for 2.1 by owner decision 2026-12-16, restore for 2.2 (DEFAULT_RESERVE = 2048).
# The hard limit (--proven, FLASH_IMG_PROVEN) and the per-row growth budget still hold. The old floor is only printed as advice.
DEFAULT_RESERVE = 0
ADVISORY_RESERVE = 2048


def read_ledger(path):
    rows = []
    with open(path) as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#") or line.startswith("commit\t"):
                continue
            c = line.split("\t")
            if len(c) != len(COLS):
                raise ValueError("%s:%d: %d columns, want %d" % (path, n, len(c), len(COLS)))
            rows.append(dict(zip(COLS, c)))
    return rows


def num(s):
    s = s.strip()
    return int(s) if re.fullmatch(r"-?\d+", s) else None


def first_match(text, pat, last=False):
    m = re.findall(pat, text, re.M)
    return (m[-1] if last else m[0]) if m else None


def itc_free(log):
    """SRAM_ITC size minus used from the `-print-memory-usage` table of the IMX link (`SRAM_ITC:  used B  size B  pct`)."""
    m = re.findall(r"SRAM_ITC:\s+(\d+) B\s+(\d+) B", log)
    return str(int(m[-1][1]) - int(m[-1][0])) if m else "-"


def make_row(commit, feature, og_log, build_txt, plus_log, mini_log, prev):
    og = open(og_log, errors="replace").read()
    bt = open(build_txt, errors="replace").read()
    unpadded = first_match(og, r"^image \(text\+data\) (\d+) of")
    pad = first_match(og, r"^tail pad: (\d+) B\s*$", last=True)
    end = first_match(bt, r"^image text\+data: (\d+)")
    sdram = first_match(bt, r"^sdram free: (-?\d+)")
    if None in (unpadded, pad, end, sdram):
        raise ValueError("missing in the logs: " + ", ".join(n for n, v in (("image (text+data) line", unpadded), ("tail pad line", pad),
                         ("BUILD.txt image text+data", end), ("BUILD.txt sdram free", sdram)) if v is None))
    pv = num(prev["unpadded"]) if prev else None
    delta = int(unpadded) - pv if pv is not None else 0
    plus = itc_free(open(plus_log, errors="replace").read()) if plus_log else "-"
    mini = itc_free(open(mini_log, errors="replace").read()) if mini_log else "-"
    return [commit, feature.replace("\t", " "), unpadded, pad, end, str(delta), plus, mini, sdram]


def git(root, *args):
    r = subprocess.run(["git", "-C", root] + list(args), capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def trailer(root, commit, key):
    msg = git(root, "log", "-1", "--format=%B", commit)
    if msg is None:
        return None
    for line in reversed(msg.strip().splitlines()):   # trailers sit in the last paragraph
        m = re.match(r"^%s:\s*(\S.*?)\s*$" % re.escape(key), line, re.I)
        if m:
            return m.group(1)
    return None


def gate(a):
    msgs, fail = [], []
    rows = read_ledger(a.ledger)
    if not rows:
        print("flash ledger: no rows in %s" % a.ledger)
        return 1
    last, prev = rows[-1], (rows[-2] if len(rows) > 1 else None)
    un, end = num(last["unpadded"]), num(last["end"])
    if un is None or end is None:
        print("flash ledger: FAIL - last row has no numbers (unpadded %r, end %r)" % (last["unpadded"], last["end"]))
        return 1
    if a.image_end is not None and end != a.image_end:
        fail.append("stale ledger: the last row (%s) ends 0x%X, the image under test ends 0x%X: add the row of this image (flash_ledger.py --help)" %
                    (last["commit"][:7], end, a.image_end))
    # delta recomputed from the two rows, the stored column must agree
    delta = un - num(prev["unpadded"]) if prev and num(prev["unpadded"]) is not None else 0
    if num(last["delta"]) != delta:
        fail.append("delta column %s of row %s is not unpadded minus the previous row (%+d)" % (last["delta"], last["commit"][:7], delta))
    fix = last["feature"].lower().startswith("fix")
    cls = a.flash_class if a.flash_class is not None else trailer(a.root, last["commit"], "Flash-Class")
    if cls and cls.lower() == "fix":
        fix = True
    # reserve
    room = a.proven - un
    if a.rc:
        if room >= a.reserve:
            msgs.append("reserve ok (%d B between the unpadded end and the proven 0x%X, floor %d B)" % (room, a.proven, a.reserve))
        elif fix:
            msgs.append("reserve %d B is under the floor %d B, passes as a fix merge" % (room, a.reserve))
        else:
            fail.append("reserve: %d B between the unpadded end %d and the proven 0x%X, the floor is %d B and this is not a fix merge" % (room, un, a.proven, a.reserve))
    else:
        msgs.append("reserve not enforced (not a release candidate): %d B between the unpadded end and the proven 0x%X, floor %d B" % (room, a.proven, a.reserve))
    if a.reserve < ADVISORY_RESERVE and room < ADVISORY_RESERVE:
        msgs.append("reserve advisory: %d B between the unpadded end and the proven 0x%X, the old floor was %d B (removed for 2.1)" % (room, a.proven, ADVISORY_RESERVE))
    # declared growth
    b = a.budget if a.budget is not None else trailer(a.root, last["commit"], "Flash-Budget")
    budget = DEFAULT_BUDGET
    if b is not None:
        if num(str(b)) is None or int(b) < 0:
            fail.append("Flash-Budget trailer %r is not a number of bytes" % b)
        else:
            budget = int(b)
    if delta > budget:
        fail.append("growth: row %s grew the image by %d B, the budget is %d B (%s): trim in the same branch or state `Flash-Budget: %d` in the merge commit" %
                    (last["commit"][:7], delta, budget, "Flash-Budget trailer" if b is not None else "default", delta))
    else:
        msgs.append("growth ok (%+d B of %d B%s)" % (delta, budget, "" if b is not None else ", default"))
    # shared kernels
    files = a.files
    if files is None:
        d = git(a.root, "diff", "--name-only", last["commit"] + "^1", last["commit"])
        files = d.split() if d else []
    kern = [f for f in files if f.startswith(KERNEL_PATHS)]
    if kern:
        miss = [c for c in ("plus_itc_free", "mini_itc_free") if num(last[c]) is None or num(last[c]) < 0]
        if miss:
            fail.append("shared kernels: %s touched (%s) and the ledger row has no usable %s: run make plus and make mini, add the row with --plus-log and --mini-log" %
                        (kern[0], len(kern), ", ".join(miss)))
        else:
            msgs.append("shared kernels ok (%d file(s) touched, Plus ITC free %s B, Mini %s B)" % (len(kern), last["plus_itc_free"], last["mini_itc_free"]))
    else:
        msgs.append("shared kernels: not touched")
    for m in msgs:
        print("flash ledger: " + m)
    for m in fail:
        print("flash ledger: FAIL - " + m)
    return 1 if fail else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("row", help="build a ledger row from the build logs")
    r.add_argument("--commit", required=True)
    r.add_argument("--feature", required=True)
    r.add_argument("--og-log", required=True, help="log of make original-release (first `image (text+data)` line, `tail pad:` line)")
    r.add_argument("--build-txt", required=True, help="build/BUILD.txt next to the image")
    r.add_argument("--plus-log")
    r.add_argument("--mini-log")
    r.add_argument("--ledger", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "flash_ledger.tsv"))
    r.add_argument("--append", action="store_true")
    g = sub.add_parser("gate", help="the checks of release_gate.sh (exit 1 on a failing one)")
    g.add_argument("--ledger", required=True)
    g.add_argument("--root", default=".", help="repository for the commit trailers and the diff")
    g.add_argument("--image-end", type=lambda s: int(s, 0), help="end of the image under test")
    g.add_argument("--proven", type=lambda s: int(s, 0), required=True)
    g.add_argument("--reserve", type=int, default=DEFAULT_RESERVE)
    g.add_argument("--rc", action="store_true", help="a release candidate: the reserve is enforced")
    g.add_argument("--budget", type=int, help="Flash-Budget in bytes (default: the trailer of the row commit, else 512)")
    g.add_argument("--flash-class", help="fix: a fix merge (default: the Flash-Class trailer)")
    g.add_argument("--files", help="files the row commit touched, space separated (default: git diff of the commit against its first parent)")
    a = ap.parse_args(argv)
    if a.cmd == "row":
        path = os.path.normpath(a.ledger)
        prev = None
        if os.path.exists(path):
            rows = read_ledger(path)
            prev = rows[-1] if rows else None
        try:
            row = make_row(a.commit, a.feature, a.og_log, a.build_txt, a.plus_log, a.mini_log, prev)
        except (OSError, ValueError) as e:
            print("flash_ledger: %s" % e, file=sys.stderr)
            return 2
        line = "\t".join(row)
        print(line)
        if a.append:
            new = not os.path.exists(path) or os.path.getsize(path) == 0
            with open(path, "a") as f:
                if new:
                    f.write("\t".join(COLS) + "\n")
                f.write(line + "\n")
            print("appended to %s" % path, file=sys.stderr)
        return 0
    a.files = a.files.split() if a.files is not None else None
    try:
        return gate(a)
    except (OSError, ValueError) as e:
        print("flash ledger: FAIL - %s" % e)
        return 1


if __name__ == "__main__":
    sys.exit(main())
