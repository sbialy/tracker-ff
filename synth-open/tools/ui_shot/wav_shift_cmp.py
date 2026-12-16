#!/usr/bin/env python3
"""wav_shift_cmp.py NEW.wav BASE.wav : is the master output of NEW the output of BASE, bit for bit, up to the output order shift?

Since the line out is created after the final mixer (upstream a431324b, 4bbfbed3) the dumped master blocks of this tree start one audio block
(128 frames, 2.9 ms) earlier than the ones of a tree from before it: NEW[k] == BASE[k + 128 frames]. A tree without the reorder (lag 0) is also
accepted. Prints "exact" or "shift128" and exits 0, else prints "differs" and exits 1. Exit 2 on a file that is not a wav.
"""
import struct
import sys

BLOCK = 128


def pcm(path):
    b = open(path, "rb").read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise ValueError(path + ": not a wav")
    pos, frame = 12, None
    while pos + 8 <= len(b):
        tag, size = b[pos:pos + 4], struct.unpack("<I", b[pos + 4:pos + 8])[0]
        if tag == b"fmt ":
            ch, bits = struct.unpack("<HH", b[pos + 10:pos + 12] + b[pos + 22:pos + 24])
            frame = ch * bits // 8
        elif tag == b"data":
            if frame is None:
                raise ValueError(path + ": data before fmt")
            return b[pos + 8:pos + 8 + size], frame
        pos += 8 + size + (size & 1)
    raise ValueError(path + ": no data chunk")


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        new, fn = pcm(argv[1])
        base, fb = pcm(argv[2])
    except (OSError, ValueError) as e:
        print(e, file=sys.stderr)
        return 2
    if fn != fb or not new or not base:
        print("differs")
        return 1
    if new == base:
        print("exact")
        return 0
    s = BLOCK * fn
    n = min(len(new), len(base)) - s
    if n > len(new) // 2 and new[:n] == base[s:s + n]:
        print("shift128")
        return 0
    print("differs")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
