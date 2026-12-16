#!/usr/bin/env bash
# Host test and negative control of the image tail check in release_gate.sh (check_ptf.py --min-tail 0x800).
#   synth-open/tools/release_gate_tail_test.sh [REAL_IMAGE.ptf]
# Builds small valid .ptf files (vector table, stock flash config, data up to a chosen end) whose last 4 KB sector holds N bytes, and checks:
#   check_ptf.py --min-tail 0x800   exit 0 for a tail of 0x800 and more (and for 0 = the image ends on a sector line), exit 1 below
#   release_gate.sh                 exit 1 BEFORE the simulator for a short tail (so the control needs no plugins or old release), exit 2 without an image
#   check_ptf.py --proven 0xFC2AC  exit 1 for an image that ends past the device-proven end, exit 0 with ALLOW_UNPROVEN_END=1 (and a WARNING line),
#                                   --warn-proven only warns. release_gate.sh does the same before the simulator (IMAGE_CHECK_ONLY=1 stops after it)
# With REAL_IMAGE (a built release .ptf) the same image is also cut so that its last sector holds 0x100 B: the gate must fail on it.
# The SDRAM floor (SDRAM_MIN 16384 B) has its own block at the end: the figure from SDRAM_FREE or from the BUILD.txt next to the image, RED below the floor.
# The flash ledger checks (stale row, reserve, declared growth, shared kernels) have their own block at the end, each with a negative control.
# The positive case of the gate on a real image is the full release_gate.sh run (it takes minutes, the simulator runs).
set -u
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
bad=0
export SDRAM_FREE=519416   # the 1.4.0 release image, the SDRAM check of the gate has its own block at the end
export FLASH_LEDGER=off    # the flash ledger checks have their own block at the end (the test images are not in the committed ledger)
ok()   { echo "ok   $*"; }
fail() { echo "FAIL $*"; bad=$((bad+1)); }

# mk <out.ptf> <end address>: image of [0, end): vector table (SP 0x20030000, reset 0x1D1), stock flash config at 0x400, 0x5A elsewhere
mk() {
python3 - "$1" "$2" <<'PY'
import sys
out, end = sys.argv[1], int(sys.argv[2], 0)
mem = bytearray([0x5A]) * end
mem[0:4] = (0x20030000).to_bytes(4, "little")
mem[4:8] = (0x1D1).to_bytes(4, "little")
mem[0x400:0x410] = bytes([0xFF] * 12 + [0xDE, 0xF9, 0xFF, 0xFF])
def rec(addr, rtype, data):
    raw = bytes([len(data), addr >> 8, addr & 0xFF, rtype]) + bytes(data)
    return ":" + (raw + bytes([(-sum(raw)) & 0xFF])).hex().upper()
lines = []
for base in range(0, end, 0x10000):   # type 02 segment address every 64 KB, like the stock images
    lines.append(rec(0, 2, [(base >> 4) >> 8, (base >> 4) & 0xFF]))
    for a in range(base, min(base + 0x10000, end), 16):
        lines.append(rec(a - base, 0, mem[a:min(a + 16, end)]))
lines.append(rec(0, 1, []))
open(out, "w").write("\n".join(lines) + "\n")
PY
}

# cut <in.ptf> <out.ptf> <tail>: the real image with everything above (last sector line + tail) dropped
cut_tail() {
python3 - "$1" "$2" "$3" <<'PY'
import sys
src, out, tail = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
rows, upper, top = [], 0, 0
for line in open(src):
    raw = bytes.fromhex(line.strip()[1:])
    if raw[3] == 0:
        top = max(top, upper + ((raw[1] << 8) | raw[2]) + raw[0])
    elif raw[3] == 2:
        upper = ((raw[4] << 8) | raw[5]) << 4
end = (top & ~0xFFF) + tail
upper = 0
with open(out, "w") as f:
    for line in open(src):
        raw = bytes.fromhex(line.strip()[1:])
        if raw[3] == 2:
            upper = ((raw[4] << 8) | raw[5]) << 4
        if raw[3] == 0:
            a = upper + ((raw[1] << 8) | raw[2])
            if a >= end:
                continue
            n = min(raw[0], end - a)
            data = raw[4:4 + n]
            r = bytes([n, raw[1], raw[2], 0]) + data
            line = ":" + (r + bytes([(-sum(r)) & 0xFF])).hex().upper()
        f.write(line.strip() + "\n")
PY
}

chk() { # <expect rc> <label> <ptf>
    python3 -I "$here/check_ptf.py" --min-tail 0x800 "$3" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$1" ]; then ok "check_ptf $2 -> $rc"; else fail "check_ptf $2: want $1 got $rc"; sed 's/^/     /' "$tmp/o"; fi
}
gate() { # <expect rc> <label> <ptf or ->
    if [ "$3" = - ]; then IMAGE="$tmp/none.ptf" "$here/release_gate.sh" > "$tmp/o" 2>&1; else IMAGE="$3" "$here/release_gate.sh" > "$tmp/o" 2>&1; fi
    local rc=$?
    if [ "$rc" = "$1" ]; then ok "release_gate $2 -> $rc"; else fail "release_gate $2: want $1 got $rc"; sed 's/^/     /' "$tmp/o" | head -8; fi
}

mk "$tmp/t0100.ptf" 0xF8100;  chk 1 "tail 0x100" "$tmp/t0100.ptf"
mk "$tmp/t0124.ptf" 0xF8124;  chk 1 "tail 0x124 (the tip image before the pad)" "$tmp/t0124.ptf"
mk "$tmp/t07ff.ptf" 0xF87FF;  chk 1 "tail 0x7ff (one under the line)" "$tmp/t07ff.ptf"
mk "$tmp/t0800.ptf" 0xF8800;  chk 0 "tail 0x800 (the line)" "$tmp/t0800.ptf"
mk "$tmp/t0e48.ptf" 0xF8E48;  chk 0 "tail 0xe48 (the padded release)" "$tmp/t0e48.ptf"
mk "$tmp/t1000.ptf" 0xF9000;  chk 0 "tail 0 (ends on a sector line, full last sector)" "$tmp/t1000.ptf"
gate 1 "short tail 0x100 (negative control)" "$tmp/t0100.ptf"
grep -q "release gate: FAIL - image check" "$tmp/o" && grep -q "last 4 KB sector" "$tmp/o" && ok "gate message names the sector" || { fail "gate message"; sed 's/^/     /' "$tmp/o"; }
gate 2 "no image" -
if [ -n "${1:-}" ]; then
    cut_tail "$1" "$tmp/real_short.ptf" 0x100 || fail "cut_tail"
    chk 1 "REAL image cut to a 0x100 tail" "$tmp/real_short.ptf"
    gate 1 "REAL image cut to a 0x100 tail (negative control)" "$tmp/real_short.ptf"
    chk 0 "REAL image as built" "$1"
fi

# device-proven end (0xFC2AC): fatal for --proven, a warning for --warn-proven, overridable with ALLOW_UNPROVEN_END=1
chkp() { # <expect rc> <label> <ptf> <check_ptf args...>   (env ALLOW_UNPROVEN_END passes through)
    local want="$1" label="$2" ptf="$3"; shift 3
    python3 -I "$here/check_ptf.py" "$@" "$ptf" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$want" ]; then ok "check_ptf $label -> $rc"; else fail "check_ptf $label: want $want got $rc"; sed 's/^/     /' "$tmp/o"; fi
}
mk "$tmp/p_end.ptf" 0xFC2AC;  chkp 0 "end 0xFC2AC (the proven end itself) --proven" "$tmp/p_end.ptf" --proven 0xFC2AC
mk "$tmp/p_over1.ptf" 0xFC2AD; chkp 1 "end 0xFC2AD (one past) --proven" "$tmp/p_over1.ptf" --proven 0xFC2AC
grep -q "device-proven" "$tmp/o" && grep -q "ALLOW_UNPROVEN_END=1" "$tmp/o" && ok "message names the proven end and the override" || { fail "proven message"; sed 's/^/     /' "$tmp/o"; }
mk "$tmp/p_good.ptf" 0xFB900;  chkp 0 "end 0xFB900 --proven --min-tail" "$tmp/p_good.ptf" --min-tail 0x800 --proven 0xFC2AC
grep -q "B under the device-proven 0xFC2AC" "$tmp/o" && ok "ok line reports the free bytes against the proven end" || { fail "ok line"; sed 's/^/     /' "$tmp/o"; }
mk "$tmp/p_over.ptf" 0xFC900;  chkp 1 "end 0xFC900 --proven --min-tail" "$tmp/p_over.ptf" --min-tail 0x800 --proven 0xFC2AC
ALLOW_UNPROVEN_END=1 chkp 0 "end 0xFC900 --proven with ALLOW_UNPROVEN_END=1" "$tmp/p_over.ptf" --min-tail 0x800 --proven 0xFC2AC
grep -q "WARNING" "$tmp/o" && grep -q "ALLOW_UNPROVEN_END=1 is set" "$tmp/o" && ok "override prints a WARNING" || { fail "override warning"; sed 's/^/     /' "$tmp/o"; }
ALLOW_UNPROVEN_END=0 chkp 1 "end 0xFC900 --proven with ALLOW_UNPROVEN_END=0 (only 1 overrides)" "$tmp/p_over.ptf" --proven 0xFC2AC
chkp 0 "end 0xFC900 --warn-proven (make original)" "$tmp/p_over.ptf" --warn-proven 0xFC2AC
grep -q "WARNING" "$tmp/o" && ok "--warn-proven prints a WARNING" || { fail "warn-proven"; sed 's/^/     /' "$tmp/o"; }
gatep() { # <expect rc> <label> <ptf>   release_gate.sh up to its image check
    IMAGE="$3" IMAGE_CHECK_ONLY=1 "$here/release_gate.sh" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$1" ]; then ok "release_gate $2 -> $rc"; else fail "release_gate $2: want $1 got $rc"; sed 's/^/     /' "$tmp/o" | head -8; fi
}
gatep 0 "end 0xFB900, within the proven end" "$tmp/p_good.ptf"
PROVEN_END=0xFC2AC gatep 1 "end 0xFC900, past the proven end 0xFC2AC (negative control, the default end sits above any test image)" "$tmp/p_over.ptf"
grep -q "release gate: FAIL - image check" "$tmp/o" && grep -q "device-proven" "$tmp/o" && ok "gate message names the proven end" || { fail "gate proven message"; sed 's/^/     /' "$tmp/o"; }
PROVEN_END=0xFC2AC ALLOW_UNPROVEN_END=1 gatep 0 "end 0xFC900 past 0xFC2AC with ALLOW_UNPROVEN_END=1" "$tmp/p_over.ptf"
grep -q "release gate: WARNING" "$tmp/o" && ok "gate prints the override warning" || { fail "gate override warning"; sed 's/^/     /' "$tmp/o"; }
PROVEN_END=0xFD000 gatep 0 "end 0xFC900 with PROVEN_END=0xFD000 (a newly proven end)" "$tmp/p_over.ptf"

# SDRAM floor (SDRAM_MIN 16384 B, 16 MiB minus .noinit_RAM4): SDRAM_FREE gives the figure, else the BUILD.txt next to the image
SDRAM_FREE=16384 gatep 0 "SDRAM free 16384 (the floor itself)" "$tmp/p_good.ptf"
grep -q "release gate: SDRAM ok (16384 B free" "$tmp/o" && ok "gate prints the SDRAM line" || { fail "SDRAM ok line"; sed 's/^/     /' "$tmp/o"; }
SDRAM_FREE=16383 gatep 1 "SDRAM free 16383 (one under the floor)" "$tmp/p_good.ptf"
SDRAM_FREE=1000 gatep 1 "SDRAM free 1000 (negative control)" "$tmp/p_good.ptf"
grep -q "release gate: FAIL - SDRAM: 1000 B free, the floor is 16384 B" "$tmp/o" && ok "gate message names the SDRAM floor" || { fail "SDRAM message"; sed 's/^/     /' "$tmp/o"; }
SDRAM_FREE=-5 gatep 1 "SDRAM free -5 (over the 16 MiB)" "$tmp/p_good.ptf"
SDRAM_FREE=abc gatep 2 "SDRAM free not a number" "$tmp/p_good.ptf"
SDRAM_FREE=30000 SDRAM_MIN=40000 gatep 1 "SDRAM_MIN raised above the free bytes" "$tmp/p_good.ptf"
mkdir -p "$tmp/bt"; cp "$tmp/p_good.ptf" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf"
bt="$tmp/bt/BUILD.txt"
printf 'firmware: PolyendTracker_FF_9.9.9.ptf\nsdram used: 16257800\nsdram free: 519416\n' > "$bt"
( unset SDRAM_FREE; gatep 0 "BUILD.txt next to the image, 519416 B free" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf" )
printf 'firmware: PolyendTracker_FF_9.9.9.ptf\nsdram used: 16770000\nsdram free: 7216\n' > "$bt"
( unset SDRAM_FREE; gatep 1 "BUILD.txt next to the image, 7216 B free (negative control)" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf" )
printf 'firmware: PolyendTracker_FF_1.0.0.ptf\nsdram used: 16257800\nsdram free: 519416\n' > "$bt"
( unset SDRAM_FREE; gatep 2 "BUILD.txt of another image" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf" )
printf 'firmware: PolyendTracker_FF_9.9.9.ptf\nfree: 25772\n' > "$bt"
( unset SDRAM_FREE; gatep 2 "BUILD.txt without an sdram line (built before the check)" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf" )
rm -f "$bt"
( unset SDRAM_FREE; gatep 2 "no BUILD.txt and no SDRAM_FREE" "$tmp/bt/PolyendTracker_FF_9.9.9.ptf" )

# Flash ledger (flash_ledger.py gate, PLAN.md 4.2): FLASH_LEDGER points at a temporary ledger whose last row is the p_good image (end 0xFB900 = 1030400).
# Each check has a negative control that goes RED, then the repaired input goes GREEN. FLASH_RC=1 makes the run a release candidate, FLASH_DIFF_FILES the commit's file list.
H=$'commit\tfeature\tunpadded\ttail_pad\tend\tdelta\tplus_itc_free\tmini_itc_free\tsdram_free'
ledger() { # <file> <feature> <unpadded> <delta> <plus itc> <mini itc> [end]   (previous row: unpadded 1029800)
    printf '# test ledger\n%s\naaaaaaa1\tbaseline\t1029800\t100\t1029900\t0\t64\t72\t345792\naaaaaaa2\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t345792\n' "$H" "$2" "$3" "$((1030400 - $3))" "${7:-1030400}" "$4" "$5" "$6" > "$1"
}
LG="$tmp/ledger.tsv"
gatel() { # <expect rc> <label> [env assignments are set by the caller]
    IMAGE="$tmp/p_good.ptf" IMAGE_CHECK_ONLY=1 FLASH_LEDGER="$LG" "$here/release_gate.sh" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$1" ]; then ok "release_gate ledger: $2 -> $rc"; else fail "release_gate ledger: $2: want $1 got $rc"; sed 's/^/     /' "$tmp/o" | head -8; fi
}
ledger "$LG" "small feature" 1030000 200 64 72
FLASH_RC=1 gatel 0 "last row matches the image, delta +200, reserve ok"
grep -q "release gate: flash ledger: reserve ok" "$tmp/o" && grep -q "growth ok (+200 B of 512 B, default)" "$tmp/o" && ok "gate prints the reserve and growth lines" || { fail "ledger ok lines"; sed 's/^/     /' "$tmp/o"; }
ledger "$LG" "small feature" 1030000 200 64 72 1030404
FLASH_RC=1 gatel 1 "stale row: ends 0xFB904, the image ends 0xFB900 (negative control)"
grep -q "release gate: FAIL - flash ledger" "$tmp/o" && grep -q "stale ledger" "$tmp/o" && ok "stale message" || { fail "stale message"; sed 's/^/     /' "$tmp/o"; }
LG="$tmp/missing.tsv"; gatel 2 "no ledger file"; LG="$tmp/ledger.tsv"
ledger "$LG" "small feature" 1030000 999 64 72
FLASH_RC=1 gatel 1 "delta column that is not unpadded minus the previous row"
# reserve: PROVEN_END 0xFC000 = 1032192, unpadded 1030000: 2192 B of room
ledger "$LG" "small feature" 1030000 200 64 72
PROVEN_END=0xFC000 FLASH_RC=1 gatel 0 "reserve 2192 B >= 2048"
PROVEN_END=0xFC000 FLASH_RC=1 FLASH_RESERVE=2193 gatel 1 "reserve 2192 B < 2193 (negative control)"
grep -q "reserve: 2192 B" "$tmp/o" && ok "reserve message names the room" || { fail "reserve message"; sed 's/^/     /' "$tmp/o"; }
PROVEN_END=0xFC000 FLASH_RC=0 FLASH_RESERVE=4096 gatel 0 "reserve below the floor but FLASH_RC=0 (not a release candidate)"
grep -q "reserve not enforced" "$tmp/o" && ok "not-enforced line" || { fail "not enforced line"; sed 's/^/     /' "$tmp/o"; }
ledger "$LG" "fix(sequencer): a fix merge" 1030000 200 64 72
PROVEN_END=0xFC000 FLASH_RC=1 FLASH_RESERVE=4096 gatel 0 "reserve below the floor, a fix merge passes"
PROVEN_END=0xFC000 FLASH_RC=1 FLASH_RESERVE=4096 FLASH_CLASS=feature gatel 0 "a fix feature text passes whatever the class override says"
ledger "$LG" "small feature" 1030000 200 64 72
PROVEN_END=0xFC000 FLASH_RC=1 FLASH_RESERVE=4096 FLASH_CLASS=fix gatel 0 "Flash-Class fix passes below the floor"
# declared growth: default 512, the trailer or FLASH_BUDGET raises it
# +600 B: the previous row ends 600 B lower than the last one
printf '# t\n%s\naaaaaaa1\tbaseline\t1029400\t100\t1029500\t0\t64\t72\t345792\naaaaaaa2\tfeature +600\t1030000\t400\t1030400\t600\t64\t72\t345792\n' "$H" > "$LG"
FLASH_RC=0 gatel 1 "growth +600 B over the default 512 B (negative control)"
grep -q "growth: row aaaaaaa grew the image by 600 B, the budget is 512 B" "$tmp/o" && ok "growth message names delta and budget" || { fail "growth message"; sed 's/^/     /' "$tmp/o"; }
FLASH_RC=0 FLASH_BUDGET=600 gatel 0 "growth +600 B within a declared Flash-Budget 600"
FLASH_RC=0 FLASH_BUDGET=599 gatel 1 "growth +600 B over a declared Flash-Budget 599"
FLASH_RC=0 FLASH_BUDGET=abc gatel 1 "Flash-Budget that is not a number"
# the Flash-Budget trailer of the row's commit: a temporary repository with three commits
R="$tmp/repo"; mkdir -p "$R"; git -C "$R" init -q . && git -C "$R" config user.email t@t && git -C "$R" config user.name t && git -C "$R" config commit.gpgsign false
echo 1 > "$R/f"; git -C "$R" add f; git -C "$R" commit -q -m "feat: plain"; c1="$(git -C "$R" rev-parse HEAD)"
echo 2 > "$R/f"; git -C "$R" commit -q -am "feat: declared" -m "body" -m "Flash-Budget: 700"; c2="$(git -C "$R" rev-parse HEAD)"
echo 3 > "$R/f"; git -C "$R" commit -q -am "feat: bad trailer" -m "Flash-Budget: lots"; c3="$(git -C "$R" rev-parse HEAD)"
lg2() { printf '# t\n%s\naaaaaaa1\tbaseline\t1029400\t100\t1029500\t0\t64\t72\t345792\n%s\tfeature +600\t1030000\t400\t1030400\t600\t64\t72\t345792\n' "$H" "$1" > "$tmp/l2.tsv"; }
glg() { python3 -I "$here/flash_ledger.py" gate --ledger "$tmp/l2.tsv" --root "$R" --image-end 0xFB900 --proven 0xFEFFC "$@" > "$tmp/o" 2>&1; }
lg2 "$c1"; glg; [ $? = 1 ] && ok "no trailer: default 512 B, +600 is RED (negative control)" || { fail "no trailer"; sed 's/^/     /' "$tmp/o"; }
lg2 "$c2"; glg; [ $? = 0 ] && grep -q "of 700 B" "$tmp/o" && ok "Flash-Budget: 700 trailer read from the commit, +600 passes" || { fail "trailer 700"; sed 's/^/     /' "$tmp/o"; }
lg2 "$c3"; glg; [ $? = 1 ] && ok "Flash-Budget: lots is RED" || { fail "bad trailer"; sed 's/^/     /' "$tmp/o"; }
# shared kernels: the commit touched core/AudioEngine, core/libs/Audio or core/source/mtSequencer*: Plus and Mini ITC free are needed in the row
ledger "$LG" "audio kernel change" 1030000 200 - -
FLASH_RC=0 FLASH_DIFF_FILES="core/AudioEngine/mtAudioEngine.cpp" gatel 1 "AudioEngine touched, no ITC figures in the row (negative control)"
grep -q "shared kernels: core/AudioEngine" "$tmp/o" && ok "kernel message names the file" || { fail "kernel message"; sed 's/^/     /' "$tmp/o"; }
FLASH_RC=0 FLASH_DIFF_FILES="core/libs/Audio/effect.cpp" gatel 1 "core/libs/Audio touched, no ITC figures (negative control)"
FLASH_RC=0 FLASH_DIFF_FILES="core/source/mtSequencerPlay.cpp" gatel 1 "mtSequencer* touched, no ITC figures (negative control)"
FLASH_RC=0 FLASH_DIFF_FILES="core/interface/x.cpp synth-open/y.cpp" gatel 0 "no kernel touched, ITC figures not needed"
ledger "$LG" "audio kernel change" 1030000 200 64 -
FLASH_RC=0 FLASH_DIFF_FILES="core/AudioEngine/mtAudioEngine.cpp" gatel 1 "AudioEngine touched, Mini ITC missing (negative control)"
ledger "$LG" "audio kernel change" 1030000 200 64 72
FLASH_RC=0 FLASH_DIFF_FILES="core/AudioEngine/mtAudioEngine.cpp" gatel 0 "AudioEngine touched, Plus and Mini ITC in the row"
grep -q "shared kernels ok" "$tmp/o" && ok "kernel ok line" || { fail "kernel ok line"; sed 's/^/     /' "$tmp/o"; }
# the committed ledger of this tree parses and its last row passes the checks that need no image
python3 -I "$here/flash_ledger.py" gate --ledger "$here/../flash_ledger.tsv" --root "$here/../.." --proven 0xFEFFC --rc > "$tmp/o" 2>&1 && ok "committed flash_ledger.tsv: last row passes" || { fail "committed ledger"; sed 's/^/     /' "$tmp/o"; }
# the plugin set: every .plg and .plgi the lock pins has to be in PLG_DIR (the sha256 check of the simulator skips a file that is not there)
printf '{"sets":{"a":{"files":{"x.plg":"0","x.plgi":"0","x.json":"0"}},"b":{"files":{"alco.plg":"0","alco.plgi":"0","alco.wasm":"0"}}}}\n' > "$tmp/lock.json"
mkdir "$tmp/pd"; for f in x.plg x.plgi alco.plg alco.plgi; do : > "$tmp/pd/$f"; done
pgate() { # <expect rc> <label> <PLG_DIR>   release_gate.sh up to the plugin set check (the .json and .wasm of the lock are not plugin files)
    IMAGE="$tmp/t0e48.ptf" IMAGE_CHECK_ONLY=1 PLG_DIR="$3" EXTERNAL_LOCK="$tmp/lock.json" "$here/release_gate.sh" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$1" ]; then ok "release_gate plugin set: $2 -> $rc"; else fail "release_gate plugin set $2: want $1 got $rc"; sed 's/^/     /' "$tmp/o" | head -8; fi
}
pgate 0 "complete folder" "$tmp/pd"
grep -q "plugin set ok" "$tmp/o" && ok "plugin set ok line" || { fail "plugin set ok line"; sed 's/^/     /' "$tmp/o"; }
rm "$tmp/pd/alco.plg"
pgate 1 "alco.plg missing (negative control)" "$tmp/pd"
grep -q "FAIL - plugin set incomplete" "$tmp/o" && grep -q "alco.plg" "$tmp/o" && ok "plugin set message names alco.plg" || { fail "plugin set message"; sed 's/^/     /' "$tmp/o"; }
: > "$tmp/pd/alco.plg"; rm "$tmp/pd/x.plgi"
pgate 1 "x.plgi missing (negative control)" "$tmp/pd"
grep -q "x.plgi" "$tmp/o" && ok "plugin set message names x.plgi" || { fail "plugin set message x.plgi"; sed 's/^/     /' "$tmp/o"; }
pgate 2 "PLG_DIR that is not a folder" "$tmp/nodir"
# The SKIP guard (negative controls): a gate that skipped a scenario is not a pass.
sgate() { # <expect rc> <label> [env...]   release_gate.sh past the image checks, with the stand-in simulator $tmp/sim.sh
    local want="$1" label="$2"; shift 2
    env -u EXTERNAL_SRC_EFFECTS_OS IMAGE="$tmp/t0e48.ptf" PLG_DIR="$tmp/pd" EXTERNAL_LOCK="$tmp/lock.json" OLD_REF=HEAD LOG="$tmp/sim.log" RELEASE_GATE_SIM="$tmp/sim.sh" "$@" "$here/release_gate.sh" > "$tmp/o" 2>&1; local rc=$?
    if [ "$rc" = "$want" ]; then ok "release_gate SKIP guard: $label -> $rc"; else fail "release_gate SKIP guard $label: want $want got $rc"; sed 's/^/     /' "$tmp/o" | head -8; fi
}
: > "$tmp/pd/alco.plg"; : > "$tmp/pd/x.plgi"
printf '#!/usr/bin/env bash\necho "ran" > "%s/sim.ran"\necho "ok    A1 a"\necho "RESULT: GREEN (1 checks)"\n' "$tmp" > "$tmp/sim.sh"; chmod +x "$tmp/sim.sh"
mkdir -p "$tmp/eos"
rm -f "$tmp/sim.ran"
sgate 2 "EXTERNAL_SRC_EFFECTS_OS unset" 
[ ! -e "$tmp/sim.ran" ] && grep -q "EXTERNAL_SRC_EFFECTS_OS is unset" "$tmp/o" && ok "unset variable stops before the simulator" || { fail "unset variable did not stop before the simulator"; sed 's/^/     /' "$tmp/o" | head -5; }
sgate 2 "EXTERNAL_SRC_EFFECTS_OS not a folder" EXTERNAL_SRC_EFFECTS_OS="$tmp/nodir"
sgate 0 "variable set, no SKIP line (positive control)" EXTERNAL_SRC_EFFECTS_OS="$tmp/eos"
printf '#!/usr/bin/env bash\necho "ok    A1 a"\necho "     SKIP: no insert twin sources (effects-os checkout at the pinned tag)"\necho "RESULT: GREEN (1 checks)"\n' > "$tmp/sim.sh"
sgate 1 "simulator printed SKIP although the variable is set" EXTERNAL_SRC_EFFECTS_OS="$tmp/eos"
grep -q "FAIL - the simulator skipped" "$tmp/o" && ok "SKIP message names the guard" || { fail "SKIP message"; sed 's/^/     /' "$tmp/o" | head -5; }
echo
[ "$bad" = 0 ] && { echo "release_gate_tail_test: all passed"; exit 0; }
echo "release_gate_tail_test: $bad failed"; exit 1
