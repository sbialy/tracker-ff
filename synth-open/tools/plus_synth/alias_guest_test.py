#!/usr/bin/env python3 -I
"""alias_guest_test.py HARNESS.elf HARNESS.nm (engine id alias, design T-I3): how the closed libPolySynth of Tracker+ and Mini reads a .patch file.

The guest is the plus_synth harness built with -DFF_ALIAS_GUEST (alias_guest_test.sh): the unmodified closed lib over a card in guest memory that
logs every FileSystem call (open, read size, seek, close, list). The patches are SYNTHETIC: the lib saves its own default ACD patch and the test
changes field 1. Rows:
  I1 listing a folder is ONE list call and opens no file (a file with a foreign id in Patches/ACD/ is listed)
  I2 the type query (loadPatchInstrumentType) reads only the head varint, byte by byte, never seeks, and answers with the id it read
  I3 a load reads sequentially to a short read of 0, never seeks, opens the file once (no size query exists in the API: the stream length is the file's)
  I4 a file whose head is longer than the canonical one (08 81 00 for id 1) loads equal: the lib depends on no file size, so a head that grows or
     shrinks by one byte in AliasFs (engine_alias.h Splice) needs no buffer
  I5 a file with a foreign id (08 64) is refused by load (the lib compares the id with the engine)
The decision (design section 9): an in place rewrite in AliasFs, no 8 KiB SDRAM copy. Exit 0 when every row passes.
"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run  # noqa: E402

fails = []


def row(name, ok, info=''):
    print('%-4s %-3s %s' % ('ok' if ok else 'FAIL', name, info))
    if not ok:
        fails.append(name)


def main():
    elf, nm = sys.argv[1:3]
    g = run.Guest(elf, nm)
    g.uc.mem_map(0xE000E000, 0x1000)
    g.call('h_boot')
    assert g.call('h2_init') == 0
    g.call('h3_addfs', 2)   # kPatches
    st = g.call('h2_store', 2, 1)

    def setbuf(s):
        g.uc.mem_write(g.sym['h2_buf'], s.encode() + b'\0')

    def log():
        n = struct.unpack('<i', g.uc.mem_read(g.sym['h3_loglen'], 4))[0]
        t = bytes(g.uc.mem_read(g.sym['h3_log'], n)).decode(errors='replace')
        g.call('h3_logclear')
        return [l.split() for l in t.splitlines() if l and l[0] != 'W']

    def put(path, data):
        g.uc.mem_write(g.sym['h2_path'], path.encode() + b'\0')
        g.uc.mem_write(g.sym['h2_fsbuf'], bytes(data))
        assert g.call('h3_put', len(data)) == 1

    p = g.call('h2_create_patch', st, 1)
    setbuf('probe')
    assert g.call('h2_save', st, p) == 1
    n = g.call('h3_get', 0)
    F = bytes(g.uc.mem_read(g.sym['h2_fsbuf'], n))
    assert F[:2] == b'\x08\x01'
    body = F[2:]
    put('ACD/ok.patch', F)
    put('ACD/f64.patch', b'\x08\x64' + body)
    put('ACD/long.patch', b'\x08\x81\x00' + body)

    log()
    c = g.call('h2_list', st, 1)
    names = bytes(g.uc.mem_read(g.sym['h2_buf'], 200)).split(b'\0\0')[0].split(b'\0')
    lg = log()
    row('I1', c == 4 and {b'ok', b'f64', b'long'} <= set(names) and [l[0] for l in lg] == ['L', 'L='],
        'list: %d names, calls %s' % (c, [l[0] for l in lg]))

    def typeq(name):
        setbuf('ACD/' + name)
        log()
        t = g.call('h2_load_type', st)
        return t, log()
    t, lg = typeq('ok')
    reads = [l for l in lg if l[0] == 'R']
    row('I2', t == 1 and all(l[1] == '1' for l in reads) and len(reads) == 2 and not [l for l in lg if l[0] == 'S'],
        'type %d, %d one byte reads, no seek' % (t, len(reads)))
    t64, lg = typeq('f64')
    row('I2b', t64 == 100, 'the type query of `08 64` answers 100 (the lib takes the id as the type)')

    def load(name, expect_type):
        setbuf(name)
        q = g.call('h2_create_patch', st, 1)
        log()
        r = g.call('h2_load', st, q, 1)
        return r, q, log()
    r, q, lg = load('ok', 1)
    opens = [l for l in lg if l[0] == 'O']
    seeks = [l for l in lg if l[0] == 'S']
    reads = [l for l in lg if l[0] == 'R']
    row('I3', r == 1 and len(opens) == 1 and not seeks and reads and reads[-1][2] == '0' and all(l[2] != '0' for l in reads[:-1]),
        'rc %d, %d open, %d seeks, %d reads, the last one is a short read of 0' % (r, len(opens), len(seeks), len(reads)))
    vals_ok = g.call('h2_pget', q, 0)
    r2, q2, lg2 = load('long', 1)
    row('I4', r2 == 1 and g.call('h2_pget', q2, 0) == vals_ok, 'head 08 81 00 (3 bytes for id 1): rc %d, parameter 0 equal' % r2)
    r3, _, _ = load('f64', 1)
    row('I5', r3 == 0, 'a `08 64` file is refused by load (rc %d)' % r3)
    print('alias_guest_test: %s' % ('GREEN' if not fails else 'RED (%s)' % ', '.join(fails)))
    sys.exit(1 if fails else 0)


main()
