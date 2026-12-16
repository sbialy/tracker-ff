#!/usr/bin/env bash
# Host test of the module bindings (synth-open/plug/check_ext.py, release_gate.sh EXTRAS_PLG, package_release.sh --extras). Small synthetic images and
# modules, no toolchain:
#   check_ext.py       the console module (module.plg) is good for the exact image it was packed with: exit 0 for that image, 1 for an image that differs
#                      in one byte, a damaged file (file CRC), another kind and a slot address that is not the image's
#   check_ext.py --rel the extras bundle is bound to the extras ABI and to no image: the same file passes for two different images, a file of another ABI,
#                      a damaged file, a round 1 file, a bundle bigger than the region and a bad relocation list are refused
#   release_gate.sh    with EXTRAS_PLG: FAIL (exit 1, before the simulator) for a file of another ABI, passes for the right one with any image
#   package_release.sh a package with plugins and no extras file is refused (EXTRAS=skip says so and goes on), a file of another ABI is refused
set -u
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
bad=0
ok()   { echo "ok   $*"; }
fail() { echo "FAIL $*"; bad=$((bad+1)); }

# mk_ptf <out.ptf> <end> <fill byte>
mk_ptf() {
python3 - "$1" "$2" "$3" <<'PY'
import sys
out, end, fill = sys.argv[1], int(sys.argv[2], 0), int(sys.argv[3], 0)
mem = bytearray([fill]) * end
mem[0:4] = (0x20030000).to_bytes(4, "little")
mem[4:8] = (0x1D1).to_bytes(4, "little")
mem[0x400:0x410] = bytes([0xFF] * 12 + [0xDE, 0xF9, 0xFF, 0xFF])
def rec(addr, rtype, data):
    raw = bytes([len(data), addr >> 8, addr & 0xFF, rtype]) + bytes(data)
    return ":" + (raw + bytes([(-sum(raw)) & 0xFF])).hex().upper()
lines = []
for base in range(0, end, 0x10000):
    lines.append(rec(0, 2, [(base >> 4) >> 8, (base >> 4) & 0xFF]))
    for a in range(base, min(base + 0x10000, end), 16):
        lines.append(rec(a - base, 0, mem[a:min(a + 16, end)]))
lines.append(rec(0, 1, []))
open(out, "w").write("\n".join(lines) + "\n")
PY
}
# mk_plg <out.plg> <image.ptf> [kind] [run]: a module file as pack_ext.py writes it, bound to the image
mk_plg() {   # OUT PTF [KIND] [RUN] [notable: no sub-slot table]
python3 - "$1" "$2" "${3:-6}" "${4:-0x70d80000}" ${5:+"$5"} <<'PY'
import struct, sys, zlib
out, ptf, kind, run = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4], 0)
mem, upper, top = {}, 0, 0
for line in open(ptf):
    raw = bytes.fromhex(line.strip()[1:])
    n, addr, t, d = raw[0], (raw[1] << 8) | raw[2], raw[3], raw[4:4 + raw[0]]
    if t == 0:
        for i in range(n): mem[upper + addr + i] = d[i]
        top = max(top, upper + addr + n)
    elif t == 2: upper = ((d[0] << 8) | d[1]) << 4
flash = bytearray(b"\xff" * top)
for a, b in mem.items(): flash[a] = b
image_id = zlib.crc32(bytes(flash)) & 0xFFFFFFFF
manifest = struct.pack("<I16s32s16sHBBIIIII4x", 96, b"MOD/IT", b"t", b"x", 0, 0, 0, 0, 0, 0, 0, 0)
if kind == 6 and len(sys.argv) < 6:   # the sub-slot table of extras.plg (ext_abi.h ext_rel_table_t): MOD/IT 1 KB at 0, five empty tenants
    manifest += struct.pack("<IHHII", 0x54524558, 2, 6, 52 * 1024, 1024) + struct.pack("<II", 0, 1024) + struct.pack("<II", 1024, 0) * 5
image = bytes(range(64)) * 4
payload = manifest + image
hdr = struct.pack("<IHBBBBH" + "I" * 13, 0x31474C50, 64 + len(manifest), 1, 1, kind, 1, 0, 1, 1 << 16, 1, len(image), 16, 0, 0, len(image) + 16, 0,
                  zlib.crc32(payload) & 0xFFFFFFFF, 128, image_id, run)
open(out, "wb").write(hdr + payload)
PY
}
# mk_ext <out.plg> [abi major.minor] [relocs: comma list of hex words] [notable]: an extras file as pack_ext.py writes it: bound to the extras ABI, no image id,
# no run address, the relocation list after the image
mk_ext() {
python3 - "$1" "${2:-}" "${3:-}" ${4:+"$4"} <<'PY'
import os, re, struct, sys, zlib
m = re.search(r"#define EXT_REL_BYTES \(([0-9]+)u \* ([0-9]+)u\)", open(os.environ["ABI_H"]).read())
REGION = int(m.group(1)) * int(m.group(2))
hdr = open(os.environ["ABI_H"]).read()
abi = sys.argv[2] or "%s.%s" % tuple(re.search(r"#define EXTRAS_ABI_%s ([0-9]+)u" % k, hdr).group(1) for k in ("MAJOR", "MINOR"))
out, rels = sys.argv[1], [int(x, 0) for x in sys.argv[3].split(",") if x]
major, minor = [int(x) for x in abi.split(".")]
manifest = struct.pack("<I16s32s16sHBBIIIII4x", 96, b"MOD/IT", b"t", b"x", 0, 0, 0, 0, 0, 0, 0, 0)
if len(sys.argv) < 5:   # the sub-slot table (ext_abi.h ext_rel_table_t): the region this tree has, MOD/IT 1 KB at 0, five empty tenants
    manifest += struct.pack("<IHHII", 0x54524558, 2, 6, REGION, 1024) + struct.pack("<II", 0, 1024) + struct.pack("<II", 1024, 0) * 5
image = bytes(range(64)) * 4
payload = manifest + image + b"".join(struct.pack("<I", r) for r in rels)
hdr = struct.pack("<IHBBBBH" + "I" * 13, 0x31474C50, 64 + len(manifest), 1, 1, 6, 1, 0, 1, 1 << 16, 1, len(image), 16, len(rels), 0, len(image) + 16, 0,
                  zlib.crc32(payload) & 0xFFFFFFFF, 128, major << 16 | minor, 0)
open(out, "wb").write(hdr + payload)
PY
}
export ABI_H="$root/core/include/ext_abi.h"
chk() { python3 -I "$root/synth-open/plug/check_ext.py" "$@" > "$tmp/out.txt" 2>&1; }

mk_ptf "$tmp/a.ptf" 0x20800 0x5A      # the image
mk_ptf "$tmp/b.ptf" 0x20800 0x5B      # another build: one fill byte differs everywhere
mk_plg "$tmp/a.plg" "$tmp/a.ptf"
chk "$tmp/a.plg" "$tmp/a.ptf" --slot 0x70d80000 && ok "check_ext: the module of this image passes" || fail "check_ext good: $(cat "$tmp/out.txt")"
chk "$tmp/a.plg" "$tmp/b.ptf" && fail "check_ext: a module of another image passed" || { grep -q "NOT the same image" "$tmp/out.txt" && ok "check_ext: another image refused" || fail "check_ext other image: $(cat "$tmp/out.txt")"; }
python3 - "$tmp/a.plg" "$tmp/dmg.plg" <<'PY'
import sys
b = bytearray(open(sys.argv[1], "rb").read()); b[200] ^= 1; open(sys.argv[2], "wb").write(b)
PY
chk "$tmp/dmg.plg" "$tmp/a.ptf" && fail "check_ext: a damaged module passed" || { grep -q "CRC" "$tmp/out.txt" && ok "check_ext: damaged file refused (CRC)" || fail "check_ext damaged: $(cat "$tmp/out.txt")"; }
mk_plg "$tmp/k.plg" "$tmp/a.ptf" 4
chk "$tmp/k.plg" "$tmp/a.ptf" && fail "check_ext: a synth plugin passed" || ok "check_ext: another plugin kind refused"
chk "$tmp/a.plg" "$tmp/a.ptf" --slot 0x70d90000 && fail "check_ext: wrong slot passed" || ok "check_ext: another slot address refused"
# the extras bundle (--rel): bound to the extras ABI, no image in the check
mk_ext "$tmp/x.plg"
chk --rel "$tmp/x.plg" && ok "check_ext --rel: a bundle of this ABI passes with no image" || fail "check_ext rel good: $(cat "$tmp/out.txt")"
chk --rel "$tmp/x.plg" "$tmp/a.ptf" && chk --rel "$tmp/x.plg" "$tmp/b.ptf" && ok "check_ext --rel: the same file passes for two different images (a rebuild reuses it)" || fail "check_ext rel two images: $(cat "$tmp/out.txt")"
abi_major="$(sed -n 's/^#define EXTRAS_ABI_MAJOR \([0-9]*\)u.*/\1/p' "$root/core/include/ext_abi.h")"
abi_minor="$(sed -n 's/^#define EXTRAS_ABI_MINOR \([0-9]*\)u.*/\1/p' "$root/core/include/ext_abi.h")"
mk_ext "$tmp/hi.plg" "$abi_major.$((abi_minor + 1))"
chk --rel "$tmp/hi.plg" && fail "check_ext --rel: a higher minor than ext_abi.h passed" || { grep -q "extras ABI" "$tmp/out.txt" && ok "check_ext --rel: a file of a higher minor refused" || fail "check_ext rel minor: $(cat "$tmp/out.txt")"; }
mk_ext "$tmp/maj.plg" "$((abi_major + 1)).0"
chk --rel "$tmp/maj.plg" && fail "check_ext --rel: another major passed" || ok "check_ext --rel: a file of another major refused"
mk_ext "$tmp/old.plg" "0.0"
chk --rel "$tmp/old.plg" && fail "check_ext --rel: a file with no ABI passed" || ok "check_ext --rel: a file with no ABI (the old image binding) refused"
python3 - "$tmp/x.plg" "$tmp/dmg2.plg" <<'PY'
import sys
b = bytearray(open(sys.argv[1], "rb").read()); b[200] ^= 1; open(sys.argv[2], "wb").write(b)
PY
chk --rel "$tmp/dmg2.plg" && fail "check_ext --rel: a damaged bundle passed" || { grep -q "CRC" "$tmp/out.txt" && ok "check_ext --rel: a damaged bundle refused (CRC)" || fail "check_ext rel damaged: $(cat "$tmp/out.txt")"; }
mk_ext "$tmp/r1.plg" 1.0 "" notable
chk --rel "$tmp/r1.plg" && fail "check_ext --rel: a round 1 bundle without the sub-slot table passed" || { grep -q "no sub-slot table" "$tmp/out.txt" && ok "check_ext --rel: a round 1 bundle without the sub-slot table refused" || fail "check_ext rel no table: $(cat "$tmp/out.txt")"; }
python3 - "$tmp/x.plg" "$tmp/big.plg" <<'PY'
import os, re, struct, sys
m = re.search(r"#define EXT_REL_BYTES \(([0-9]+)u \* ([0-9]+)u\)", open(os.environ["ABI_H"]).read())
b = bytearray(open(sys.argv[1], "rb").read()); struct.pack_into("<I", b, 40, int(m.group(1)) * int(m.group(2)) + 8); open(sys.argv[2], "wb").write(b)
PY
chk --rel "$tmp/big.plg" && fail "check_ext --rel: a bundle bigger than the region passed" || { grep -q "release region has" "$tmp/out.txt" && ok "check_ext --rel: a bundle bigger than the region refused" || fail "check_ext rel big: $(cat "$tmp/out.txt")"; }
# the loader bound (plug::checkHeader, plug_index.h): an image the unit would refuse as too big must fail the gate even though the region would take it
python3 - "$tmp/x.plg" "$tmp/huge.plg" "$root" <<'PY'
import os, re, struct, sys
t = open(os.path.join(sys.argv[3], "synth-open", "plug_index.h")).read()
bound = int(re.search(r"wantKind == PLUG_KIND_EXT \? ([0-9]+)u", t).group(1))
b = bytearray(open(sys.argv[1], "rb").read()); struct.pack_into("<I", b, 24, bound + 4); open(sys.argv[2], "wb").write(b)
PY
chk --rel "$tmp/huge.plg" && fail "check_ext --rel: an image over the plug::checkHeader bound passed" || { grep -q "plug::checkHeader would refuse" "$tmp/out.txt" && ok "check_ext --rel: an image over the plug::checkHeader bound refused (negative control)" || fail "check_ext rel loader bound: $(cat "$tmp/out.txt")"; }
mk_ext "$tmp/rl.plg" "" "0x0004,0x10008,0x0010"
chk --rel "$tmp/rl.plg" && ok "check_ext --rel: a relocation list inside the image passes" || fail "check_ext rel relocs: $(cat "$tmp/out.txt")"
mk_ext "$tmp/rl2.plg" "" "0x0400"
chk --rel "$tmp/rl2.plg" && fail "check_ext --rel: a relocation past the image passed" || { grep -q "outside the image" "$tmp/out.txt" && ok "check_ext --rel: a relocation past the image refused" || fail "check_ext rel reloc past: $(cat "$tmp/out.txt")"; }
mk_ext "$tmp/rl3.plg" "" "0x7FFF0020"
chk --rel "$tmp/rl3.plg" && fail "check_ext --rel: a service past ext_svc.def passed" || ok "check_ext --rel: a relocation to a service that ext_svc.def does not list refused"

# the gate: before the simulator, so no plugins or old release are needed (OLD_REF is any commit)
gate() { IMAGE="$1" EXTRAS_PLG="$2" OLD_REF=HEAD ALLOW_UNPROVEN_END=1 SDRAM_FREE=519416 FLASH_LEDGER=off IMAGE_CHECK_ONLY=1 bash "$root/synth-open/tools/release_gate.sh" > "$tmp/gate.txt" 2>&1; }
gate "$tmp/a.ptf" "$tmp/x.plg" && grep -q "extras bundle ok" "$tmp/gate.txt" && ok "release_gate: the bundle of this ABI passes" || fail "gate good: $(tail -3 "$tmp/gate.txt")"
gate "$tmp/b.ptf" "$tmp/x.plg" && grep -q "extras bundle ok" "$tmp/gate.txt" && ok "release_gate: the same bundle passes for another image" || fail "gate other image: $(tail -3 "$tmp/gate.txt")"
gate "$tmp/a.ptf" "$tmp/maj.plg"; rc=$?
[ "$rc" = 1 ] && grep -q "FAIL - extras bundle" "$tmp/gate.txt" && ok "release_gate: a bundle of another ABI fails (exit 1)" || fail "gate bad: rc $rc $(tail -3 "$tmp/gate.txt")"

# the package: a card kit with plugins and no modit.plg, MODIT=skip, a module of another image
mkdir -p "$tmp/card/Plugins/Synth" "$tmp/card/Plugins/Master" "$tmp/notices"; : > "$tmp/card/Plugins/Synth/x.plg"; : > "$tmp/card/Plugins/Master/y.plg"
cp "$tmp/a.ptf" "$tmp/PolyendTracker_FF_1.4.0.ptf"
pkg() { MISMATCH_GATE=skip STACK_GATE=skip "$@" bash "$root/synth-open/tools/package_release.sh" "$tmp/PolyendTracker_FF_1.4.0.ptf" "$tmp/out" --card "$tmp/card" --notices "$tmp/notices" $PKGARGS > "$tmp/pkg.txt" 2>&1; }
PKGARGS="" pkg env; rc=$?
[ "$rc" = 1 ] && grep -q "no extras file" "$tmp/pkg.txt" && ok "package_release: plugins and no extras file: refused" || fail "package no module: rc $rc $(tail -3 "$tmp/pkg.txt")"
PKGARGS="" pkg env EXTRAS=skip; grep -q "EXTRAS=skip, this package has NO extras file" "$tmp/pkg.txt" && ok "package_release: EXTRAS=skip goes on and says so" || fail "package skip: $(tail -3 "$tmp/pkg.txt")"
cp "$tmp/maj.plg" "$tmp/other.plg"
PKGARGS="--extras $tmp/other.plg" pkg env; rc=$?
[ "$rc" = 1 ] && grep -q "extras" "$tmp/pkg.txt" && ok "package_release: an extras file of another ABI: refused" || fail "package other abi: rc $rc $(tail -3 "$tmp/pkg.txt")"
# a kit that holds the extras.plg of 2.0.0 (some other image): that name belongs to the 2.0.0 firmware, the package leaves it out and, with no file of this image, refuses
mkdir -p "$tmp/card/Plugins/Ext"; cp "$tmp/other.plg" "$tmp/card/Plugins/Ext/extras.plg"
PKGARGS="" pkg env; rc=$?
[ "$rc" = 1 ] && grep -q "kit's extras.plg is left out" "$tmp/pkg.txt" && grep -q "no extras file" "$tmp/pkg.txt" && ok "package_release: the card kit's extras.plg of another release is left out, no file of this image: refused" || fail "package kit other image: rc $rc $(tail -3 "$tmp/pkg.txt")"
# the file is named after the extras ABI major, never extras.plg: the package carries that one and nothing else under Plugins/Ext
want="$(python3 -I "$root/synth-open/plug/extras_name.py" "$tmp/x.plg")"
[ "$want" = "extras-abi$abi_major.plg" ] && [ "$(python3 -I "$root/synth-open/plug/extras_name.py" "$tmp/maj.plg")" != "$want" ] && ok "extras_name.py: the name follows the ABI major ($want, another major another name)" || fail "extras_name: gives $want"
# no plugins in this package (no --card, no --modules: the plugin notices of a card kit cannot be faked here): the file lands under its own name
MISMATCH_GATE=skip STACK_GATE=skip bash "$root/synth-open/tools/package_release.sh" "$tmp/PolyendTracker_FF_1.4.0.ptf" "$tmp/out2" --extras "$tmp/x.plg" > "$tmp/pkg.txt" 2>&1; rc=$?
ext="$tmp/out2/PolyendTracker_FF_1.4.0/Plugins/Ext"
[ "$rc" = 0 ] && [ "$(ls "$ext")" = "$want" ] && cmp -s "$tmp/x.plg" "$ext/$want" && ok "package_release --extras: Plugins/Ext holds $want only, no extras.plg (a 2.0.0 file on the user's card is never replaced)" || fail "package good: rc $rc ext=$(ls "$ext" 2>&1) $(tail -3 "$tmp/pkg.txt")"

[ "$bad" -eq 0 ] && echo "RESULT: GREEN" || echo "RESULT: RED ($bad failing)"
exit "$bad"
