#!/usr/bin/env python3
"""extras_name.py FILE.plg: the card file name of an extras bundle, extras-abi<major>.plg.

The major is the extras ABI the bundle was packed for (header.reserved[0] >> 16, core/include/ext_abi.h EXTRAS_ABI_MAJOR). The firmware reads
/Plugins/Ext/extras-abi<its own major>.plg (synth-open/ext_loader.h extrasName, the same format), so every build and patch release of one ABI
reads the same file and a release with another major finds its own. Older releases read /Plugins/Ext/extras.plg (2.0.0) and /Plugins/Ext/modit.plg
(1.4.0): this name never equals either of them. Prints the name, exit 1 when FILE is not a plugin file."""
import struct
import sys

PLUG_MAGIC = 0x31474C50   # "PLG1"


def name_of(blob):
    if len(blob) < 64 or struct.unpack_from("<I", blob, 0)[0] != PLUG_MAGIC:
        raise ValueError("not a plugin file")
    return "extras-abi%d.plg" % (struct.unpack_from("<I", blob, 56)[0] >> 16)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        print(name_of(open(sys.argv[1], "rb").read(64)))
    except (OSError, ValueError) as e:
        sys.exit("extras_name.py: %s: %s" % (sys.argv[1], e))
