#!/usr/bin/env python3
"""mtp_norm.py FILE: a pattern file (.mtp, strPattern 16,432 B) on stdout with the bytes that no reader looks at set to 0.

fx34_compat_sim A2 compares the card of this tree with the one of release-1.4.0-int byte for byte. Sequencer::clearPattern of 1.4.0 left the
rest of the buffer's previous pattern in the file header padding (offsets 14 and 15), tempoRezerwa (16..19), the value byte of every FX slot whose
type is 0, and so the crc. This tree zeroes them (a MOD or IT import wrote different files on every run). Those bytes are dead: the player ignores
the value of an FX of type 0, nothing reads the padding or tempoRezerwa. Every other byte, the types, notes, values of live FX, volume, micromove,
lengths and the header, stays as it is and still has to match."""
import sys

SIZE, TRACKS, STEPS, TRACK0, STRIDE = 16432, 16, 128, 28, 1025
d = bytearray(open(sys.argv[1], 'rb').read())
if len(d) != SIZE:
    sys.stdout.buffer.write(bytes(d))
    sys.exit(0)
d[14:20] = bytes(6)
for t in range(TRACKS):
    for s in range(STEPS):
        o = TRACK0 + t * STRIDE + 1 + s * 8
        for fx in (2, 4):
            if d[o + fx] == 0:
                d[o + fx + 1] = 0
d[SIZE - 4:] = bytes(4)
sys.stdout.buffer.write(bytes(d))
