#!/usr/bin/env python3
"""Copy the two busy-wait functions out of the real MK66 fsl_sd.c (text from stdin) to stdout."""
import re, sys
src = sys.stdin.read()
out = []
for name in ("SD_WaitWriteComplete", "SD_WaitData0Idle"):
    m = re.search(r"^static status_t %s\(sd_card_t\* card\)\s*\n\{" % name, src, re.M)
    if not m:
        continue
    i, depth = m.end(), 1
    while depth:
        depth += {"{": 1, "}": -1}.get(src[i], 0)
        i += 1
    out.append(src[m.start():i])
print("\n\n".join(out))
