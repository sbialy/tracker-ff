#!/usr/bin/env python3
"""ab_rec_check.py RAW MARK PTI LENGTH STOP_FRAMES [--min-rms N]
The take of the Synth play page REC (synth_rec_sim.sh) against the reference of ui_shot (UISHOT_AUDIO_DUMP: every rendered block, 16 bit L R
interleaved). MARK is the audiomark printed right before the REC press that started the take, so take frame k is rendered frame MARK + k, mono
as (L + R) >> 1. PTI is the workspace file of the new instrument, LENGTH its length in frames (instrinfo), STOP_FRAMES the frames the take had
when the stop was pressed (recstate): the file must hold exactly rendered frames MARK .. MARK + LENGTH - 1, its last frame is the last one above
-60 dBFS (|v| > 32) and everything the take dropped (LENGTH .. STOP_FRAMES - 1) is at or below it. Prints one PASS or FAIL line, exit 0 on PASS.
--require-stereo: the reference itself must have a left that differs from its right over the kept frames (L != R in at least a tenth of them, by
more than 100 somewhere). With a centred part L == R and (L + L) >> 1 equals (L + R) >> 1: a mono mix that reads one channel twice would pass
unseen. The sim pans the part hard to one side so the check can tell the two apart."""
import struct
import sys


def main():
    names = ("RAW", "MARK", "PTI", "LENGTH", "STOP_FRAMES")
    args = sys.argv[1:6]
    # an empty or missing value means the ui_shot run did not print its audiomark / instrinfo / recstate line (killed, timed out): say which one
    missing = [n for i, n in enumerate(names) if i >= len(args) or not args[i].strip()]
    if missing:
        print("FAIL: ab_rec_check.py has no value for %s (the ui_shot run did not print the line it comes from: audiomark, instrinfo, recstate)" % ", ".join(missing))
        return 2
    try:
        raw, mark, pti, length, stop = args[0], int(args[1]), args[2], int(args[3]), int(args[4])
    except ValueError as e:
        print("FAIL: ab_rec_check.py: MARK, LENGTH and STOP_FRAMES must be integers, got %r (%s)" % (args[1:2] + args[3:5], e))
        return 2
    min_rms = float(sys.argv[sys.argv.index("--min-rms") + 1]) if "--min-rms" in sys.argv else 0.0
    d = open(pti, "rb").read()
    if len(d) < 2 * length:
        print("FAIL %s: %d bytes, the take has %d" % (pti, len(d), 2 * length))
        return 1
    data = struct.unpack("<%dh" % length, d[len(d) - 2 * length:])
    r = open(raw, "rb").read()
    need = mark + max(length, stop)
    if len(r) // 4 < need:
        print("FAIL: the reference has %d frames, %d needed" % (len(r) // 4, need))
        return 1
    lr = struct.unpack("<%dh" % (2 * need), r[: 4 * need])
    ref = [(lr[2 * (mark + k)] + lr[2 * (mark + k) + 1]) >> 1 for k in range(max(length, stop))]
    for k in range(length):
        if data[k] != ref[k]:
            print("FAIL %s: frame %d is %d, rendered frame %d is %d" % (pti, k, data[k], mark + k, ref[k]))
            return 1
    if length and abs(data[length - 1]) <= 32:
        print("FAIL %s: the last frame is %d, the take must end on a frame above -60 dBFS" % (pti, data[length - 1]))
        return 1
    for k in range(length, stop):
        if abs(ref[k]) > 32:
            print("FAIL %s: dropped frame %d is %d, louder than -60 dBFS" % (pti, k, ref[k]))
            return 1
    if "--require-stereo" in sys.argv:
        diff = [abs(lr[2 * (mark + k)] - lr[2 * (mark + k) + 1]) for k in range(length)]
        if length == 0 or sum(1 for x in diff if x) * 10 < length or max(diff) <= 100:
            print("FAIL %s: left and right of the reference are the same (%d of %d frames differ, max %d): a mono mix of one channel twice would pass" % (pti, sum(1 for x in diff if x), length, max(diff) if diff else 0))
            return 1
    sq = sum(v * v for v in data)
    rms = (sq / max(1, length)) ** 0.5
    if rms < min_rms:
        print("FAIL %s: rms %.1f, silence" % (pti, rms))
        return 1
    print("PASS %s: %d frames = rendered frames %d..%d, %d trimmed of %d, rms %.1f" % (pti, length, mark, mark + length - 1, max(0, stop - length), stop, rms))
    return 0


if __name__ == "__main__":
    sys.exit(main())
