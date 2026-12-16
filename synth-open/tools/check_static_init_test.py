#!/usr/bin/env python3
"""Host test of check_static_init.py on canned nm and objdump text (no toolchain): a static constructor that stores to the SDRAM
through a literal pool address and through movw/movt is flagged in both objdump comment styles (";" binutils 2.3x of GCC 10.3, "@"
binutils 2.40 of 12.3.rel1, the style the MK66 gate missed), in the MK66 range and with --imx in the IMX range, and nothing else is."""
import contextlib
import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_static_init as csi

NM = """00001000 T __preinit_array_start
00001000 T __preinit_array_end
00001000 T __init_array_start
00001008 T __init_array_end
"""
TABLE = """
img.axf:     file format elf32-littlearm

Contents of section .text:
 1000 01200000 11200000                    . ... ..
"""
DIS = """
img.axf:     file format elf32-littlearm

Disassembly of section .text:

00002000 <_GLOBAL__sub_I_lit>:
    2000:	4b01      	ldr	r3, [pc, #4]	{c} (2008 <_GLOBAL__sub_I_lit+0x8>)
    2002:	2200      	movs	r2, #0
    2004:	601a      	str	r2, [r3, #0]
    2006:	4770      	bx	lr
    2008:	{lit:08x} 	.word	0x{lit:08x}

00002010 <_GLOBAL__sub_I_movw>:
    2010:	f241 0300 	movw	r3, #{lo}	{c} 0x{lo:x}
    2014:	f2c8 0300 	movt	r3, #{hi}	{c} 0x{hi:x}
    2018:	2200      	movs	r2, #0
    201a:	601a      	str	r2, [r3, #0]
    201c:	4770      	bx	lr
"""


# LTO shape of _sub_I_65535_0.0: the SDRAM address of a buffer goes into an SRAM object, r2 keeps it, then a tail jump (b.w) goes
# through a one-instruction clone into a constructor that only writes through r0. {reader} is the constructor body: "ignore" never reads
# r2 (clean, 0 hits), "read" loads through r2 (the SDRAM address reaches a real access through the tail jump, 1 hit).
TABLE_TAIL = """
Contents of section .text:
 1000 01200000                             . ..
"""
NM_TAIL = NM.replace("00001008 T __init_array_end", "00001004 T __init_array_end")
DIS_TAIL = """
Disassembly of section .text:

00002000 <_sub_I_tail>:
    2000:	4b02      	ldr	r3, [pc, #8]	{c} (200c <_sub_I_tail+0xc>)
    2002:	4a03      	ldr	r2, [pc, #12]	{c} (2010 <_sub_I_tail+0x10>)
    2004:	619a      	str	r2, [r3, #24]
    2006:	4618      	mov	r0, r3
    2008:	f000 b81a 	b.w	2040 <_ZN13elapsedMillisC2Ev.clone>
    200c:	20010a50 	.word	0x20010a50
    2010:	{lit:08x} 	.word	0x{lit:08x}

00002040 <_ZN13elapsedMillisC2Ev.clone>:
    2040:	f000 b806 	b.w	2050 <_ZN13elapsedMillisC2Ev>

00002050 <_ZN13elapsedMillisC2Ev>:
{reader}
"""
READER = {
    "ignore": "    2050:\t2300      \tmovs\tr3, #0\n    2052:\t6003      \tstr\tr3, [r0, #0]\n    2054:\t4770      \tbx\tlr",
    "virt": "    2050:\t6803      \tldr\tr3, [r0, #0]\n    2052:\t681b      \tldr\tr3, [r3, #0]\n    2054:\t4798      \tblx\tr3\n    2056:\t4770      \tbx\tlr",
    "read": "    2050:\t6813      \tldr\tr3, [r2, #0]\n    2052:\t6003      \tstr\tr3, [r0, #0]\n    2054:\t4770      \tbx\tlr",
}


def check_tail(comment, reader, name="_ZN13elapsedMillisC2Ev"):
    def run(tool, *args):
        if tool.endswith("nm"):
            return NM_TAIL
        if "-s" in args:
            return TABLE_TAIL
        return DIS_TAIL.format(c=comment, lit=0x70001000, reader=READER[reader]).replace("_ZN13elapsedMillisC2Ev>", name + ">")

    csi.run = run
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = csi.main(["img.axf"])
    return rc, out.getvalue().count("ERROR: static init touches the SDRAM")


def check(comment, addr, imx):
    def run(tool, *args):
        if tool.endswith("nm"):
            return NM
        if "-s" in args:
            return TABLE
        return DIS.format(c=comment, lit=addr, lo=addr & 0xFFFF, hi=addr >> 16)

    csi.run = run
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = csi.main((["--imx"] if imx else []) + ["img.axf"])
    hits = out.getvalue().count("ERROR: static init touches the SDRAM")
    return rc, hits


bad = 0
for comment in (";", "@"):
    for addr, imx, want in ((0x70001000, False, 2), (0x80001000, False, 0), (0x80001000, True, 2), (0x83E037CC, True, 2),
                            (0x70001000, True, 0), (0x20001000, True, 0), (0x20001000, False, 0)):
        rc, hits = check(comment, addr, imx)
        if hits != want or rc != (1 if want else 0):
            bad += 1
            print("FAIL comment %r addr 0x%08X imx %s: %d hits rc %d, want %d" % (comment, addr, imx, hits, rc, want))
for comment in (";", "@"):
    # a virtual call in a no-argument callee (the elapsedMillis case) is clean, the same body in a function that takes an argument is not
    for reader, name, want in (("ignore", "_ZN13elapsedMillisC2Ev", 0), ("read", "_ZN3Foo3barEPvS0_", 1), ("virt", "_ZN13elapsedMillisC2Ev.isra.0", 0),
                               ("virt", "_ZN3Foo3barEPv", 1)):
        rc, hits = check_tail(comment, reader, name)
        if hits != want or rc != (1 if want else 0):
            bad += 1
            print("FAIL tail jump %r reader %s name %s: %d hits rc %d, want %d" % (comment, reader, name, hits, rc, want))
print("check_static_init_test: %s" % ("PASS" if not bad else "FAIL (%d)" % bad))
sys.exit(1 if bad else 0)
