#!/usr/bin/env python3
"""extras_link.py: what the extras bundle links against instead of one image (core/include/ext_abi.h EXTRAS_ABI_*, synth-open/modit/ext_svc.def).

    extras_link.py gen   --def ext_svc.def --outdir DIR [--real AXF] [--toolchain PREFIX] OBJ...
    extras_link.py check --def ext_svc.def OBJ...
    extras_link.py layout [--suggest] --layout ext_layout.def OBJ...

gen reads the tenant objects, finds every symbol they use that no tenant defines (the link time symbols __ext_base, __init_array_start,
__init_array_end and __noinit_start of extras.ld are the module's own) and requires each of them to be a service of ext_svc.def. It writes in DIR:
  svc_stubs.S   one 8 byte stub per service a tenant CALLS: `ldr.w pc, [pc]` over a word that holds the address of the service. The calls stay
                direct branches inside the module, the word is the only thing the loader has to fill (R_ARM_ABS32 against __svc_<i>)
  svc_syms.ld   __svc_<i> for every service and the name itself for every service that is only a data object (or a function whose address is
                taken): fake addresses FAKE_BASE + 0x100 * i. pack_ext.py finds every word that holds one through the relocation records and turns it into
                an entry of the relocation list
  svc_map.json  {"names": service names in index order, "thunked": the names that have a stub}
With --real AXF the same files are written with the real addresses of one image (nm of the AXF, readelf for the Thumb bit): the module linked that
way is what the loader must produce from the fake link and the image's service table. build_extras.sh compares the two, byte for byte.
check only lists what the tenants use. Exit 1 and the reason when a name is missing from ext_svc.def.

    extras_link.py verify --def ext_svc.def --plg extras.plg --axf IMAGE.axf --real-elf REAL.elf [--run ADDR]

verify does what the image's loader does (synth-open/ext_loader.h relocate) with the service table of IMAGE.axf and the region address of its s_extRel (or
--run), on the file, and compares the result with the image bytes of REAL.elf, the same objects linked with the real addresses (gen --real). Equal to the last
byte, or exit 1 with the first words that differ: every relocation of the file is then right for that image."""
import json
import os
import re
import subprocess
import sys

FAKE_BASE = 0xC0000000
OWN = {"__ext_base", "__init_array_start", "__init_array_end", "__noinit_start", "__rw_start", "__image_end", "__bss_end"}
CALLS = ("R_ARM_THM_CALL", "R_ARM_THM_JUMP24", "R_ARM_THM_JUMP19", "R_ARM_CALL", "R_ARM_JUMP24", "R_ARM_THM_JUMP11", "R_ARM_THM_JUMP8")


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode:
        sys.exit("%s failed: %s" % (" ".join(cmd), p.stderr.decode()))
    return p.stdout.decode()


def svc_names(path):
    return re.findall(r'^EXT_SVC\("([^"]+)"\)', open(path).read(), re.M)


def scan(tc, objs):
    """(used, called): the undefined symbols of the objects that no object defines, and the ones a branch instruction reaches."""
    defined, undefined, called = set(), set(), set()
    for o in objs:
        for line in run([tc + "nm", o]).splitlines():
            p = line.split()
            if len(p) == 2 and p[0] == "U":
                undefined.add(p[1])
            elif len(p) == 3 and p[1] not in ("U", "w", "v"):
                defined.add(p[2])
        for line in run([tc + "readelf", "-r", "-W", o]).splitlines():
            p = line.split()
            if len(p) >= 5 and p[2] in CALLS:
                called.add(p[4].split("+")[0].split("-")[0])
    used = {u for u in undefined - defined - OWN}
    return used, called & used


# services that an image may lack: weak in ext_module.cpp (the 10.3 libstdc++ of the CI gate has no std::__throw_bad_array_new_length), a 0 word in that table
OPTIONAL = ("_ZSt28__throw_bad_array_new_lengthv",)


def real_values(tc, axf, names):
    """name -> address of the image, with the Thumb bit of a function (what ext_svc_table holds, written by `.word symbol`)."""
    val = {}
    for line in run([tc + "readelf", "-s", "-W", axf]).splitlines():
        p = line.split()
        if len(p) >= 8 and p[7] in names and p[6] != "UND":
            val[p[7]] = int(p[1], 16)
    for n in OPTIONAL:
        if n in names and n not in val:
            val[n] = 0   # a weak entry of ext_svc_table (ext_module.cpp) that this image's libstdc++ does not have: the word is 0
    missing = [n for n in names if n not in val]
    if missing:
        sys.exit("the image has no symbol %s" % ", ".join(missing[:5]))
    return val


def layout_defs(path):
    """([(type, size)], [(type, member, offset)]) of ext_layout.def."""
    t = open(path).read()
    return ([(n, int(v)) for n, v in re.findall(r'^EXT_LAYOUT\("([^"]+)", *([0-9]+)\)', t, re.M)],
            [(n, m, int(v)) for n, m, v in re.findall(r'^EXT_FIELD\("([^"]+)", *"([^"]+)", *([0-9]+)\)', t, re.M)])


def type_info(tc, objs):
    """(sizes, members) of the defined struct, class and union types in the debug info of the objects:
    sizes[name] = set of byte sizes, members[name][member] = set of byte offsets (direct members with a data member location, bit fields left out)."""
    sizes, members = {}, {}

    def close(rec):
        if rec and rec["kind"] == "T" and rec["name"] and not rec["decl"]:
            if rec["size"] is not None:
                sizes.setdefault(rec["name"], set()).add(rec["size"])
            for mn, mo in rec["m"]:
                members.setdefault(rec["name"], {}).setdefault(mn, set()).add(mo)

    for o in objs:
        stack = []   # (depth, record or None)
        for line in run([tc + "readelf", "--debug-dump=info", "-W", o]).splitlines():
            m = re.match(r"\s*<(\d+)><[0-9a-f]+>: Abbrev Number: \d+ \((DW_TAG_\w+)\)", line)
            if m:
                d, tag = int(m.group(1)), m.group(2)
                while stack and stack[-1][0] >= d:
                    close(stack.pop()[1])
                rec = None
                if re.fullmatch(r"DW_TAG_(structure|class|union)_type", tag):
                    rec = {"kind": "T", "name": None, "size": None, "decl": False, "m": []}
                elif tag == "DW_TAG_member" and stack and stack[-1][1] and stack[-1][1]["kind"] == "T" and stack[-1][0] == d - 1:
                    rec = {"kind": "M", "name": None, "loc": None, "bit": False, "owner": stack[-1][1]}
                stack.append((d, rec))
                continue
            rec = stack[-1][1] if stack else None
            if rec is None:
                continue
            if "DW_AT_name" in line and rec["name"] is None:
                rec["name"] = line.split()[-1]
            elif "DW_AT_byte_size" in line and rec["kind"] == "T" and rec["size"] is None:
                rec["size"] = int(line.split()[-1], 0)
            elif "DW_AT_declaration" in line and rec["kind"] == "T":
                rec["decl"] = True
            elif "DW_AT_data_member_location" in line and rec["kind"] == "M":
                v = line.split(":", 1)[1].strip()
                rec["loc"] = int(re.findall(r"\d+", v)[-1]) if "DW_OP" in v else int(v.split()[-1], 0)
            elif ("DW_AT_data_bit_offset" in line or "DW_AT_bit_size" in line) and rec["kind"] == "M":
                rec["bit"] = True
            if rec["kind"] == "M" and rec["name"] and rec["loc"] is not None and not rec["bit"] and (rec["name"], rec["loc"]) not in rec["owner"]["m"]:
                rec["owner"]["m"].append((rec["name"], rec["loc"]))
        while stack:
            close(stack.pop()[1])
    return sizes, members


def layout(opt, objs):
    tc = opt.get("--toolchain", os.environ.get("TOOLCHAIN", "arm-none-eabi-"))
    sized, fields = layout_defs(opt["--layout"])
    got, mem = type_info(tc, objs)
    bad = []
    for n, v in sized:
        if v not in got.get(n, ()):
            bad.append("%s: ext_layout.def says %d bytes, the tenants were compiled with %s" % (n, v, sorted(got[n]) if n in got else "no such type in the debug info"))
    for n, m, v in fields:
        offs = mem.get(n, {}).get(m)
        if offs is None:
            bad.append("%s.%s: no such member in the debug info of the tenants (renamed, removed or not a plain data member)" % (n, m))
        elif offs != {v}:
            bad.append("%s.%s: ext_layout.def says offset %d, the tenants were compiled with %s" % (n, m, v, "/".join(str(x) for x in sorted(offs))))
    if "--suggest" in opt:
        for n, v in sized:
            print('EXT_LAYOUT("%s", %s)' % (n, "/".join(str(x) for x in sorted(got.get(n, ())))))
            for fn, m, o in fields:
                if fn == n:
                    print('EXT_FIELD("%s", "%s", %s)' % (n, m, "/".join(str(x) for x in sorted(mem.get(n, {}).get(m, ())))))
    if bad:
        sys.exit("an image type the extras tenants use changed size or a field moved (an extras ABI change: bump EXTRAS_ABI_MAJOR in core/include/ext_abi.h and update "
                 "synth-open/modit/ext_layout.def, extras_link.py layout --suggest prints the numbers):\n  " + "\n  ".join(bad))
    print("layout: %d image types and %d fields match ext_layout.def" % (len(sized), len(fields)))


def verify(opt):
    import struct
    tc = opt.get("--toolchain", os.environ.get("TOOLCHAIN", "arm-none-eabi-"))
    names = svc_names(opt["--def"])
    plg = open(opt["--plg"], "rb").read()
    hdr = struct.unpack("<IHBBBBH" + "I" * 13, plg[:64])
    hsize, isize, nrel = hdr[1], hdr[10], hdr[12]
    image = bytearray(plg[hsize:hsize + isize])
    rels = struct.unpack("<%dI" % nrel, plg[hsize + isize:hsize + isize + 4 * nrel])
    sym = run([tc + "nm", opt["--axf"]])
    run_addr = int(opt["--run"], 0) if "--run" in opt else int(next(l.split()[0] for l in sym.splitlines() if l.endswith("_ZN12_GLOBAL__N_18s_extRelE")), 16)
    real = real_values(tc, opt["--axf"], names)
    svc = [real[n] for n in names]
    for e in rels:
        off, idx = (e & 0xFFFF) * 4, e >> 16
        w = struct.unpack_from("<I", image, off)[0]
        struct.pack_into("<I", image, off, (w + (svc[idx - 1] if idx else run_addr)) & 0xFFFFFFFF)
    binf = opt["--real-elf"] + ".bin.tmp"
    run([tc + "objcopy", "-O", "binary", "-j", ".text", "-j", ".data", "-j", ".theme", "-j", ".selftest", "-j", ".takefile", "-j", ".texts", "-j", ".cap", opt["--real-elf"], binf])
    want = open(binf, "rb").read()
    os.remove(binf)
    want += b"\0" * (isize - len(want))
    if bytes(image) != want:
        bad = [i for i in range(0, isize, 4) if image[i:i + 4] != want[i:i + 4]]
        sys.exit("verify: %d of %d words differ from the static link, first at +0x%x: loaded %s, linked %s" % (
            len(bad), isize // 4, bad[0], bytes(image[bad[0]:bad[0] + 4]).hex(), want[bad[0]:bad[0] + 4].hex()))
    print("verify: the relocated file equals the static link for %s (region 0x%08x, %d relocations, %d bytes)" % (
        os.path.basename(opt["--axf"]), run_addr, nrel, isize))


def main():
    args = sys.argv[1:]
    if not args or args[0] not in ("gen", "check", "verify", "layout"):
        sys.exit(__doc__)
    mode = args[0]
    opt, objs, i = {}, [], 1
    while i < len(args):
        if args[i] == "--suggest":
            opt["--suggest"] = True
            i += 1
        elif args[i] in ("--def", "--layout", "--outdir", "--real", "--toolchain", "--plg", "--axf", "--real-elf", "--run"):
            opt[args[i]] = args[i + 1]
            i += 2
        else:
            objs.append(args[i])
            i += 1
    if mode == "verify":
        return verify(opt)
    if mode == "layout":
        return layout(opt, objs)
    tc = opt.get("--toolchain", os.environ.get("TOOLCHAIN", "arm-none-eabi-"))
    names = svc_names(opt["--def"])
    if len(set(names)) != len(names):
        sys.exit("%s names a service twice" % opt["--def"])
    used, called = scan(tc, objs)
    missing = sorted(used - set(names))
    if missing:
        sys.exit("the extras tenants use image symbols that ext_svc.def does not list (append them at the END and raise EXTRAS_ABI_MINOR in "
                 "core/include/ext_abi.h): " + ", ".join(missing))
    if mode == "check":
        print("%d services used of %d listed, %d called" % (len(used), len(names), len(called)))
        return
    out = opt["--outdir"]
    os.makedirs(out, exist_ok=True)
    real = real_values(tc, opt["--real"], names) if "--real" in opt else None
    val = lambda i, n: real[n] if real else FAKE_BASE + 0x100 * i
    thunked = [n for n in names if n in called]
    with open(os.path.join(out, "svc_stubs.S"), "w") as f:
        f.write("    .syntax unified\n    .thumb\n    .section .text.ext_svc_stubs,\"ax\",%progbits\n")
        for i, n in enumerate(names):
            if n in called:
                f.write("    .balign 4\n    .global %s\n    .type %s, %%function\n    .thumb_func\n%s:\n    ldr.w pc, [pc]\n    .word __svc_%d\n" % (n, n, n, i))
    with open(os.path.join(out, "svc_syms.ld"), "w") as f:
        for i, n in enumerate(names):
            if n in used:
                f.write("__svc_%d = 0x%08x;\n" % (i, val(i, n)))
                if n not in called:
                    f.write("%s = 0x%08x;\n" % (n, val(i, n)))
    with open(os.path.join(out, "svc_map.json"), "w") as f:
        json.dump({"names": names, "thunked": thunked}, f)
    print("services: %d used of %d listed, %d through stubs (%d B), %d data or address only" % (len(used), len(names), len(thunked), 8 * len(thunked),
                                                                                                  len(used) - len(thunked)))


if __name__ == "__main__":
    main()
