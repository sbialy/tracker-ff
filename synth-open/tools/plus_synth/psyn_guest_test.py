#!/usr/bin/env python3 -I
"""psyn_guest_test.py HARNESS.elf HARNESS.nm FILE.psyn OUTDIR (round poly-psyn-host-210): the CE .psyn host of Tracker+ and Mini under Unicorn.

The guest is the plus_synth harness built with -DFF_PSYN_GUEST (psyn_guest_test.sh): the unmodified closed libPolySynth, our registry.cpp and
core/synth/engines/PsynSynthVoice.cpp, which relocates the .psyn into its arena and runs its M7 code. Rows:
  L1 scan lists the file under a stored number 224..255, L2 attach registers type 0x100 + stored, L3 a 4 voice instrument plays a note
  (peak > 0, no NaN), L4 a changed parameter survives save and load of the patch, L5 a rescan keeps the stored number, then each bad file
  in a fresh guest: R1 bad magic, R2 PSYN_API_VERSION 2, R3 version 0, R4 bss over the arena, R5 a factory code name, R6 a truncated image
  (listed, attach fails), R7 a corrupt relocation tag (attach fails), R8 a project stored number with no file on the card (Missing, no fault).
Every refusal must leave a popup text (refusalText) and the guest must not fault. Exit 0 when every row passes.
"""
import math, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run  # noqa: E402  the plus_synth Guest (Unicorn, ARM max CPU model: every FPv5 instruction of an M7 .psyn)

BLOCK, RATE = run.BLOCK, run.RATE
fails = []


def row(name, ok, info=''):
    print('%-4s %-3s %s' % ('ok' if ok else 'FAIL', name, info))
    if not ok:
        fails.append(name)


def guest(elf, nm):
    g = run.Guest(elf, nm)
    g.uc.mem_map(0xE000E000, 0x1000)   # SCB: the cache maintenance of syncInstructionCache (DCCIMVAC, ICIALLU) lands here
    g.call('h_boot')
    r = g.call('h_init', 1, 1)   # an ACD Synth first: createSynth registers the types and hands the hosts the registry
    assert r == 0, 'h_init(acd) %d' % r
    return g


def put(g, data, name='OXIDE.psyn'):
    g.uc.mem_write(g.sym['h2_psyn'], bytes(data))
    g.uc.mem_write(g.sym['h2_psyn_len'], struct.pack('<i', len(data)))
    g.uc.mem_write(g.sym['h2_psyn_name'], name.encode() + b'\0')


def msg(g):
    if not g.call('h2_psyn_refusal'):
        return None
    raw = g.uc.mem_read(g.sym['h2_psyn_msg'], 96)
    return raw[:48].split(b'\0')[0].decode(), raw[48:].split(b'\0')[0].decode()


def text(g, sym, n=16384):
    return bytes(g.uc.mem_read(g.sym[sym], n)).split(b'\0')[0].decode()


def set_buf(g, s):
    g.uc.mem_write(g.sym['h2_buf'], s.encode() + b'\0')


def bits(f):
    return struct.unpack('<i', struct.pack('<f', f))[0]


def unbits(b):
    return struct.unpack('<f', struct.pack('<i', b))[0]


def play(g, ms_on=400, ms_off=300, note=60):
    pk, nan, frames = 0.0, 0, []
    g.call('h_note', 1, note, 100)
    for i in range(int((ms_on + ms_off) * RATE / 1000 / BLOCK)):
        if i == int(ms_on * RATE / 1000 / BLOCK):
            g.call('h_note', 0, note, 0)
        g.call('h_main')
        g.call('h_render')
        L, R = g.floats('h_outL', BLOCK), g.floats('h_outR', BLOCK)
        for x in L + R:
            if math.isnan(x):
                nan += 1
            else:
                pk = max(pk, abs(x))
        frames.extend(zip(L, R))
    return pk, nan, frames


def write_wav(path, frames):
    import wave
    with wave.open(path, 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<hh', *(max(-32767, min(32767, int(v * 32767))) for v in fr)) for fr in frames))


def main():
    elf, nm, path, out = sys.argv[1:5]
    data = bytearray(open(path, 'rb').read())
    hdr = struct.unpack_from('<IHHHH8s24s16sBBBB9I', data, 0)
    code, ro, dat, bss = hdr[12], hdr[13], hdr[14], hdr[15]
    print('psyn %s: api %d flags 0x%x code %d rodata %d data %d bss %d relocs %d' % (os.path.basename(path), hdr[1], hdr[2], code, ro, dat, bss, hdr[19]))

    g = guest(elf, nm)
    put(g, data)
    n = g.call('h2_psyn_scan')
    st = g.call('h2_psyn_stored')
    row('L1', n == 1 and 224 <= st <= 255, 'scan %d, stored %d' % (n, st))
    t = g.call('h2_psyn_attach', st)
    row('L2', t == 0x100 + st, 'type 0x%x, arena %d B in use' % (t & 0xFFFFFFFF, g.call('h2_psyn_used')))
    r = g.call('h_init', t, 4)
    np_ = g.call('h_nparams') if r == 0 else -1
    names = []
    for i in range(max(0, np_)):
        if g.call('h_param_name', i) > 0:
            names.append(text(g, 'h_name', 64))
    pk, nan, frames = play(g)
    write_wav(os.path.join(out, 'oxide_note.wav'), frames)
    row('L3', r == 0 and np_ > 0 and pk > 1e-4 and nan == 0, 'h_init %d, %d params (%s ...), peak %.4f, nan %d' % (r, np_, ', '.join(names[:4]), pk, nan))
    # a parameter away from its default, saved and loaded again into a new patch of the same type
    pid = 1 if np_ > 1 else 0
    before = unbits(g.call('h_param_get', pid))
    g.call('h_param_info', pid)
    lo, hi = g.floats('h_info', 3)[1:3]
    want = lo + (hi - lo) * 0.25 if hi > lo else before
    g.call('h_param_set', pid, bits(want))
    set_buf(g, 'psyn_test')
    sv = g.call('h_psyn_save')
    g.call('h_param_set', pid, bits(before))
    set_buf(g, 'psyn_test')
    ld = g.call('h_psyn_reload', t)
    after = unbits(g.call('h_param_get', pid))
    pk2, nan2, _ = play(g, 200, 100)
    row('L4', sv == 1 and ld == 1 and abs(after - want) < 1e-3 and pk2 > 1e-4 and nan2 == 0,
        'param %d "%s" %.4f -> saved %.4f, reloaded %.4f (save %d load %d), plays after reload peak %.4f' %
        (pid, names[pid] if pid < len(names) else '?', before, want, after, sv, ld, pk2))
    n2 = g.call('h2_psyn_scan')
    st2 = g.call('h2_psyn_stored')
    row('L5', n2 == 1 and st2 == st and g.call('h2_psyn_attach', st2) == t, 'rescan stored %d (was %d)' % (st2, st))

    def bad(name, mutate, expect_scan, expect_text, attach_ok=False, fname='BAD.psyn'):
        gg = guest(elf, nm)
        d = bytearray(data)
        d = mutate(d) or d
        put(gg, d, fname)
        n = gg.call('h2_psyn_scan')
        s = gg.call('h2_psyn_stored')
        a = gg.call('h2_psyn_attach', s) if s >= 0 else -1
        m = msg(gg)
        ok = n == expect_scan and (a >= 0) == attach_ok and (expect_text is None or (m is not None and expect_text in m[1]))
        # the guest is still sound: the ACD instrument of h_init plays
        r = gg.call('h_init', 1, 1)
        p, nn, _ = play(gg, 100, 50)
        ok = ok and r == 0 and p > 1e-4 and nn == 0
        row(name, ok, 'scan %d, attach %d, popup %s, ACD after it peak %.3f' % (n, a, m, p))

    def magic(d): d[0:4] = b'XXXX'
    def ver(v):
        def f(d): struct.pack_into('<H', d, 4, v)
        return f
    def huge(d): struct.pack_into('<I', d, 76, 600 * 1024)
    def factory(d): d[12:20] = b'DIRT\0\0\0\0'
    def trunc(d): return d[:128 + (code + ro + dat) // 2]
    def reloc(d):
        off = 128 + code + ro + dat
        struct.pack_into('<I', d, off, 0xC0000010)
    bad('R1', magic, 0, 'not a valid')
    bad('R2', ver(2), 0, 'psyn API 2')
    bad('R3', ver(0), 0, 'psyn API 0')
    bad('R4', huge, 0, 'larger than')
    bad('R5', factory, 0, 'factory')
    bad('R6', trunc, 1, None)
    bad('R7', reloc, 1, None)
    # R8 a project whose .psyn is not on the card: the firmware path (Synth.cpp attachCardEngine) asks the list and the host, the part is
    # Missing (stored number kept, no patch of that type is made), the rest plays
    gg = guest(elf, nm)
    put(gg, b'', 'none')
    n = gg.call('h2_psyn_scan')
    miss = gg.call('h2_psyn_missing', 230)
    a = gg.call('h2_psyn_attach', 230)
    r = gg.call('h_init', 1, 1)
    p, nn, _ = play(gg, 100, 50)
    row('R8', n == 0 and miss == 1 and a == -1 and r == 0 and p > 1e-4 and nn == 0,
        'no file: scan %d, stored 230 missing %d, attach %d, ACD plays peak %.3f' % (n, miss, a, p))
    print('psyn_guest_test: %s' % ('GREEN %d rows' % 13 if not fails else 'RED ' + ' '.join(fails)))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
