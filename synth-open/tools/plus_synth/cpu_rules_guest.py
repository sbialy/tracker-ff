#!/usr/bin/env python3 -I
"""ABI 1.5 cpu_rules on the Tracker+ / Mini plugin loader (core/synth/engines/PlugSynthVoice.cpp), in the plus_synth harness guest.

Usage: cpu_rules_guest.py HARNESS.elf HARNESS.nm [--plg-new FILE.plg] [--plg-old FILE.plg]
Rows: a fake engine of the guest (harness.cpp h2_cpu_fake) declares rules and attaches through the image's attach(); what the Patch Vary reads
(synthvary::cpuLimit: the module hook first, the host table of SynthVaryRule.h behind it) must follow the module where it has a rule, the table
where it has none, and the table again after detach. --plg-new: a real engine .plg of ABI 1.5 (btype with Hi-Pass and Level rules), --plg-old:
the same engine of ABI 1.4 (no rules, the table answers). Exit 0 = every row ok. Host tooling only (Unicorn).
"""
import argparse, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run   # noqa: E402

fails = 0


def row(ok, text):
    global fails
    print(('ok    ' if ok else 'FAIL  ') + text)
    fails += 0 if ok else 1


def ask(g, typ, name):
    g.uc.mem_write(g.sym['h2_buf'], name.encode() + b'\0')
    hook = g.call('h2_cpu_ask', typ)
    cap = struct.unpack('<f', g.uc.mem_read(g.sym['h2_cpu_cap_bits'], 4))[0]
    mask, = struct.unpack('<I', g.uc.mem_read(g.sym['h2_cpu_mask'], 4))
    return hook, cap, mask


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('elf'); ap.add_argument('nm')
    ap.add_argument('--plg-new'); ap.add_argument('--plg-old')
    a = ap.parse_args()
    g = run.Guest(a.elf, a.nm)
    g.call('h_boot')
    r = g.call('h_init', run.TYPES['acd'], 1)   # makes the Synth, hands PlugSynthVoice the registry (and the hook)
    if r != 0:
        sys.exit('cpu_rules_guest: h_init returned %d' % r)
    ALCO, BTYPE = 0x8E, 0x88
    big = float(struct.unpack('<f', struct.pack('<I', 0x7F7FFFFF))[0])

    h, c, m = ask(g, ALCO, 'Antialias')
    row(h == 0 and c == 2.0, 'no engine attached: the host table answers (ALCO Antialias cap 2.0): hook %d cap %g' % (h, c))

    t = g.call('h2_cpu_fake', 0, ALCO, 0)
    row(t == ALCO, 'fake ABI 1.5 engine attaches in slot 0 as type 0x8E: %d' % t)
    h, c, m = ask(g, ALCO, 'Antialias')
    row(h == 1 and c == 5.0 and m == 0, 'module rule wins over the table (Antialias cap 5.0, table 2.0): hook %d cap %g mask %#x' % (h, c, m))
    h, c, m = ask(g, ALCO, 'Foo')
    row(h == 1 and c == 0.0, 'module rule for a parameter the table does not know (Foo cap 0): hook %d cap %g' % (h, c))
    h, c, m = ask(g, ALCO, 'A Wave')
    row(h == 0 and c == big and m == 0x2F0, 'no module rule for A Wave: the table answers (mask 0x2F0): hook %d cap %g mask %#x' % (h, c, m))
    h, c, m = ask(g, ALCO, 'Level')
    row(h == 0 and c == big and m == 0, 'a parameter without a rule (index 3 has none, the rule of index 9 is dropped): hook %d' % h)
    h, c, m = ask(g, BTYPE, 'Level')
    row(h == 0 and c == 0.0, 'another type (B-Type) is not the module of slot 0: the table answers (Level cap 0): hook %d cap %g' % (h, c))

    t = g.call('h2_cpu_fake', 1, BTYPE, 0)
    h, c, m = ask(g, BTYPE, 'Antialias')
    row(t == BTYPE and h == 1 and c == 5.0, 'a second slot has its own rules (B-Type fake, Antialias cap 5.0): hook %d cap %g' % (h, c))
    h, c, m = ask(g, ALCO, 'Antialias')
    row(h == 1 and c == 5.0, 'slot 0 unchanged by slot 1: hook %d cap %g' % (h, c))

    t = g.call('h2_cpu_fake', 1, BTYPE, 1)
    h, c, m = ask(g, BTYPE, 'Antialias')
    row(t == BTYPE and h == 0 and c == big, 'struct_size of ABI 1.4: rules not read, no hook answer, no table row for it: hook %d' % h)
    h, c, m = ask(g, BTYPE, 'Level')
    row(h == 0 and c == 0.0, 'ABI 1.4 engine is still protected by the host table (Level cap 0): hook %d cap %g' % (h, c))

    g.call('h2_cpu_fake', 1, BTYPE, 2)
    h, c, m = ask(g, BTYPE, 'Antialias')
    row(h == 0 and c == big, 'more than PLUG_CPU_RULES_MAX entries: ignored whole: hook %d' % h)
    g.call('h2_cpu_fake', 1, BTYPE, 3)
    h, c, m = ask(g, BTYPE, 'Antialias')
    row(h == 0 and c == big, 'count 0: no rules: hook %d' % h)

    g.call('h2_plug_detach', 0)
    h, c, m = ask(g, ALCO, 'Antialias')
    row(h == 0 and c == 2.0, 'detached: the host table answers again (cap 2.0): hook %d cap %g' % (h, c))
    g.call('h2_plug_detach', 1)

    for path, want, label in ((a.plg_new, 1, 'ABI 1.5 btype.plg'), (a.plg_old, 0, 'ABI 1.4 btype.plg')):
        if not path:
            continue
        data = open(path, 'rb').read()
        g.uc.mem_write(g.sym['h2_plg'], data)
        t = g.call('h2_plug_attach', 2, len(data), -1)
        row(t == BTYPE, '%s attaches in slot 2 as type 0x88: %d' % (label, t))
        for name in ('Hi-Pass', 'Level'):
            h, c, m = ask(g, BTYPE, name)
            row(h == want and c == 0.0, '%s: %s hook %d cap %g (module rule %s, table cap 0 either way)' % (label, name, h, c, 'read' if want else 'absent'))
        h, c, m = ask(g, BTYPE, 'Cutoff')
        row(h == 0 and c == big, '%s: a parameter with no rule anywhere: hook %d' % (label, h))
        g.call('h2_plug_detach', 2)

    print('cpu_rules_guest: %s' % ('GREEN' if fails == 0 else '%d row(s) FAILED' % fails))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
