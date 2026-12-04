"""Identity of a ui_shot binary that survives a relink: sha256 over the section bytes of every segment but __LINKEDIT.

The file itself differs build to build (ld records object file mtimes as N_OSO stabs, the UUID and signature follow), the code and data do not.
capture_sim.sh keys its run cache on this."""
import sys, struct, hashlib
d = open(sys.argv[1], 'rb').read()
magic, cpu, sub, ft, ncmds, sz, fl, _ = struct.unpack_from('<IiiIIIII', d, 0)
assert magic == 0xfeedfacf
off = 32
h = hashlib.sha256()
for _ in range(ncmds):
    cmd, cs = struct.unpack_from('<II', d, off)
    if cmd == 0x19:  # LC_SEGMENT_64
        seg = d[off+8:off+24].rstrip(b'\0')
        nsect = struct.unpack_from('<I', d, off+64)[0]
        if seg != b'__LINKEDIT':
            for i in range(nsect):
                so = off + 72 + i * 80
                name = d[so:so+16].rstrip(b'\0'); size, o = struct.unpack_from('<QI', d, so+40)
                typ = struct.unpack_from('<I', d, so+64)[0] & 0xff
                h.update(name + struct.pack('<Q', size))
                if o and typ not in (1, 12, 18):  # not zerofill
                    h.update(d[o:o+size])
    off += cs
print(h.hexdigest()[:64])
