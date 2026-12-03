#!/usr/bin/env python3
"""fat_find.py IMG DIR : lists DIR (one level under the root, long names) of a FAT32 card image and prints 'NAME SIZE' per file.
fat_find.py IMG DIR NAME : prints the content of DIR/NAME. Read only, no mount, no tools. Used by the crash report Renode row."""
import struct, sys

def main():
    img = open(sys.argv[1], 'rb').read()
    bps, spc, rsv, nfat = struct.unpack_from('<HBHB', img, 11)
    fatsz = struct.unpack_from('<I', img, 36)[0]
    root = struct.unpack_from('<I', img, 44)[0]
    fat0 = rsv * bps
    data0 = (rsv + nfat * fatsz) * bps
    csz = spc * bps
    def nxt(c): return struct.unpack_from('<I', img, fat0 + 4 * c)[0] & 0x0FFFFFFF
    def chain(c):
        out = b''
        while 2 <= c < 0x0FFFFFF8:
            o = data0 + (c - 2) * csz
            out += img[o:o + csz]
            c = nxt(c)
        return out
    def entries(c):
        raw = chain(c)
        lfn = []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0: break
            if e[0] == 0xE5: lfn = []; continue
            if e[11] == 0x0F:
                part = e[1:11] + e[14:26] + e[28:32]
                lfn.insert(0, part.decode('utf-16le').split('\0')[0].split('￿')[0])
                continue
            name = ''.join(lfn) if lfn else (e[0:8].decode('latin1').strip() + ('.' + e[8:11].decode('latin1').strip() if e[8:11].strip() else ''))
            lfn = []
            cl = struct.unpack_from('<H', e, 20)[0] << 16 | struct.unpack_from('<H', e, 26)[0]
            yield name, bool(e[11] & 0x10), cl, struct.unpack_from('<I', e, 28)[0]
    d = next((cl for n, isd, cl, sz in entries(root) if isd and n.lower() == sys.argv[2].lower()), None)
    if d is None:
        print('no folder', sys.argv[2]); return 1
    for n, isd, cl, sz in entries(d):
        if isd: continue
        if len(sys.argv) > 3:
            if n.lower() == sys.argv[3].lower():
                sys.stdout.write(chain(cl)[:sz].decode('latin1')); return 0
        else:
            print(n, sz)
    return 0 if len(sys.argv) < 4 else 1

sys.exit(main())
