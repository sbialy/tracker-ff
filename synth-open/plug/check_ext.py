#!/usr/bin/env python3
"""Check that an extension module file (core/include/ext_abi.h, pack_ext.py output) is bound to one firmware image.

    check_ext.py MODULE.plg IMAGE.ptf [--slot 0x70d80000]
    check_ext.py --rel EXTRAS.plg [IMAGE.ptf]

--rel: the file is the extras bundle, the release card modules. It is bound to the extras ABI (ext_abi.h EXTRAS_ABI_MAJOR.MINOR), not to an image: the checks
are the header, the file CRC, the size, the ABI in reserved[0] against ext_abi.h, the text, data and bss inside the release region (EXT_REL_BYTES), the sub-slot
table and the relocation list after the image (every offset inside the image, every service index inside ext_svc.def). IMAGE.ptf may be given and is not read.
Without --rel (the console module) everything below holds.

The same sum the firmware computes before it runs the module (ext_module.cpp imageCrc): the CRC-32 of the flash [0, end) the bootloader
programs from the .ptf, 0xFF where the .ptf has no data, end = the highest address of the .ptf. It must be the image id in the module
header (reserved[0]), and the module's own CRC, kind, rebase table and slot address must hold. Exit 0 when it matches, 1 and the reason
when not. A module is only good for the exact image it was packed with: the tail pad relink of `make original` changes the id, so build
the module after the final image (synth-open/modit/build_modit.sh does) and check it again in the package step."""
import os
import re
import struct
import sys
import zlib

ABI_H = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "core", "include", "ext_abi.h")


def sub_count():
    m = re.search(r"#define EXT_SUB_COUNT ([0-9]+)u", open(ABI_H).read())
    return int(m.group(1))


def rel_bytes():
    m = re.search(r"#define EXT_REL_BYTES \(?([0-9]+)u?(?: \* ([0-9]+)u)?\)?", open(ABI_H).read())
    return int(m.group(1)) * (int(m.group(2)) if m.group(2) else 1)


def abi_version():
    text = open(ABI_H).read()
    return [int(re.search(r"#define EXTRAS_ABI_%s ([0-9]+)u" % k, text).group(1)) for k in ("MAJOR", "MINOR")]


PLUG_INDEX_H = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "plug_index.h")


def loader_bounds():
    """The size bounds plug::checkHeader (synth-open/plug_index.h) applies to an extension image before any CRC: image_size, bss_size, header_size, rebase_count.
    Read from the source so the gate follows it. The sims stage a 52 KB stand-in and cannot see this bound (extras-move-21: the 73 KB real file was refused
    on the unit while every gate was green). None when the source no longer has the expected shape: the caller fails, a guard must not pass blind."""
    t = open(PLUG_INDEX_H).read()
    img = re.search(r"wantKind == PLUG_KIND_EXT \? ([0-9]+)u : [0-9]+u", t)
    hdr = re.search(r"h\.header_size > ([0-9]+) \|\| h\.image_size > maxImage \|\| h\.bss_size > ([0-9]+) \|\| h\.rebase_count > ([0-9]+)", t)
    if not (img and hdr):
        return None
    return {"image": int(img.group(1)), "header": int(hdr.group(1)), "bss": int(hdr.group(2)), "rebase": int(hdr.group(3))}


def check_extras(path):
    plg = open(path, "rb").read()
    if len(plg) < 64:
        print("%s: too short" % path); return 1
    (magic, hsize, major, minor, kind, cpu, flags, uid, version, min_host, image_size, bss_size, nrel, entry, ram, cycles, crc, rw, abi, base) = struct.unpack(
        "<IHBBBBH" + "I" * 13, plg[:64])
    if magic != 0x31474C50 or kind != 6:
        print("%s: not an extension module (magic %08x kind %d)" % (path, magic, kind)); return 1
    if zlib.crc32(plg[64:]) & 0xFFFFFFFF != crc:
        print("%s: file CRC mismatch (damaged)" % path); return 1
    lb = loader_bounds()
    if lb is None:
        print("%s: cannot read the plug::checkHeader bounds from synth-open/plug_index.h (the guard needs them)" % path); return 1
    if hsize > lb["header"] or image_size > lb["image"] or bss_size > lb["bss"] or nrel > lb["rebase"]:
        print("%s: plug::checkHeader would refuse this file as too big on the unit (header %d of %d B, image %d of %d B, bss %d of %d B, %d of %d relocations, plug_index.h): "
              "raise the extension bound there and prove it with ext_loader_test build/extras.plg rel" % (
                  path, hsize, lb["header"], image_size, lb["image"], bss_size, lb["bss"], nrel, lb["rebase"])); return 1
    if hsize + image_size + 4 * nrel != len(plg):
        print("%s: size %d, header says %d (image %d, %d relocations)" % (path, len(plg), hsize + image_size + 4 * nrel, image_size, nrel)); return 1
    if ram > rel_bytes():
        print("%s needs %d B (text, data, bss), the release region has %d B (ext_abi.h EXT_REL_BYTES)" % (path, ram, rel_bytes())); return 1
    if hsize != 64 + 96 + 16 + 8 * sub_count():
        print("%s: no sub-slot table (header %d B, want %d)" % (path, hsize, 64 + 96 + 16 + 8 * sub_count())); return 1
    tmagic, tver, tcount, tregion, tused = struct.unpack_from("<IHHII", plg, 160)
    subs = [struct.unpack_from("<II", plg, 176 + 8 * i) for i in range(tcount if tcount <= 8 else 0)]
    end, ok = 0, tmagic == 0x54524558 and tver == 2 and tcount == sub_count() and tregion <= rel_bytes() and tregion % 1024 == 0
    for at, n in subs:
        ok = ok and at == end and at % 1024 == 0 and n % 1024 == 0
        end = at + n
    if not (ok and end == tused <= tregion and ram <= tused):
        print("%s: bad sub-slot table (magic %08x version %d count %d region %d used %d, sub-slots %s)" % (path, tmagic, tver, tcount, tregion, tused, subs)); return 1
    want = abi_version()
    if abi >> 16 != want[0] or abi & 0xFFFF > want[1]:
        print("%s is packed for the extras ABI %d.%d, ext_abi.h has %d.%d" % (path, abi >> 16, abi & 0xFFFF, want[0], want[1])); return 1
    svcs = len(re.findall(r'^EXT_SVC\("', open(os.path.join(os.path.dirname(ABI_H), "..", "..", "synth-open", "modit", "ext_svc.def")).read(), re.M))
    rels = struct.unpack_from("<%dI" % nrel, plg, hsize + image_size)
    for e in rels:
        if (e & 0xFFFF) * 4 + 4 > image_size or (e >> 16) > svcs:
            print("%s: relocation %08x is outside the image (%d B) or names a service past ext_svc.def (%d)" % (path, e, image_size, svcs)); return 1
    print("%s: extras ABI %d.%d (no image binding), %d relocations (%d image services of %d), %d B" % (path, abi >> 16, abi & 0xFFFF, nrel, sum(1 for e in rels if e >> 16), svcs, len(plg)))
    return 0


def flash_of(path):
    mem = {}
    upper = 0
    lo, top = None, 0
    for line in open(path):
        line = line.strip()
        if not line.startswith(":"):
            continue
        rec = bytes.fromhex(line[1:])
        if sum(rec) & 0xFF:
            sys.exit("%s: bad record checksum" % path)
        n, addr, typ, data = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:4 + rec[0]]
        if typ == 0:
            a = upper + addr
            for i in range(n):
                mem[a + i] = data[i]
            top = max(top, a + n)
        elif typ == 4:
            upper = ((data[0] << 8) | data[1]) << 16
        elif typ == 2:
            upper = ((data[0] << 8) | data[1]) << 4
    if not mem:
        sys.exit("%s: no data records" % path)
    if min(mem) != 0:
        sys.exit("%s: the image does not start at address 0" % path)
    flash = bytearray(b"\xff" * top)
    for a, b in mem.items():
        flash[a] = b
    return bytes(flash)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    rel = "--rel" in sys.argv
    if rel:
        if not 1 <= len(args) <= 2:
            sys.exit(__doc__)
        return check_extras(args[0])
    slot = None
    if "--slot" in sys.argv:
        slot = int(sys.argv[sys.argv.index("--slot") + 1], 0)
        args = [a for a in args if a != sys.argv[sys.argv.index("--slot") + 1]]
    if len(args) != 2:
        sys.exit(__doc__)
    plg = open(args[0], "rb").read()
    if len(plg) < 64:
        print("%s: too short" % args[0]); return 1
    (magic, hsize, major, minor, kind, cpu, flags, uid, version, min_host, image_size, bss_size, rebase, entry, ram, cycles, crc, rw,
     image_id, run) = struct.unpack("<IHBBBBH" + "I" * 13, plg[:64])
    if magic != 0x31474C50 or kind != 6 or rebase != 0:
        print("%s: not an extension module (magic %08x kind %d rebase %d)" % (args[0], magic, kind, rebase)); return 1
    if zlib.crc32(plg[64:]) & 0xFFFFFFFF != crc:
        print("%s: file CRC mismatch (damaged)" % args[0]); return 1
    if hsize + image_size != len(plg):
        print("%s: size %d, header says %d" % (args[0], len(plg), hsize + image_size)); return 1
    flash = flash_of(args[1])
    want = zlib.crc32(flash) & 0xFFFFFFFF
    if want != image_id:
        print("%s is bound to image id %08x, %s has %08x over [0, 0x%x): NOT the same image" % (args[0], image_id, args[1], want, len(flash)))
        return 1
    if slot is not None and run != slot:
        print("%s is linked for 0x%08x, the image's slot is 0x%08x" % (args[0], run, slot)); return 1
    print("%s: bound to %s (image id %08x over [0, 0x%x), slot 0x%08x, %d B)" % (args[0], args[1], want, len(flash), run, len(plg)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
