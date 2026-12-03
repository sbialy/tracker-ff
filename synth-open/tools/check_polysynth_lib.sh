#!/bin/sh
# check_polysynth_lib.sh LIB PINNED_SHA256
# IMX_GCC12=1 builds swap dynamic std::span fields at the libPolySynth.a boundary (core/synth/lib_span_abi.h). The swap is right only for
# the library the shim was reviewed against (built with GCC 10.3). A different libPolySynth.a (rebuilt, or built with GCC 11+ where the
# span layout matches 12.3) makes it wrong, so the build fails loudly until the shim is reviewed and the pin in the Makefile
# (IMX_GCC12_LIB_SHA256) is moved on purpose.
set -u
lib=${1:?lib path}; pin=${2:?pinned sha256}
[ -f "$lib" ] || { echo "check_polysynth_lib: $lib not found" >&2; exit 2; }
if command -v sha256sum >/dev/null 2>&1; then got=$(sha256sum "$lib" | cut -d' ' -f1)
elif command -v shasum >/dev/null 2>&1; then got=$(shasum -a 256 "$lib" | cut -d' ' -f1)
else got=$(python3 -I -c 'import hashlib,sys;print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$lib"); fi
if [ "$got" != "$pin" ]; then
  echo "check_polysynth_lib: FAIL $lib" >&2
  echo "  sha256 now  $got" >&2
  echo "  sha256 pin  $pin" >&2
  echo "  IMX_GCC12 swaps std::span fields for a GCC 10.3 libPolySynth.a. The library changed: review core/synth/lib_span_abi.h and its 3 call sites" >&2
  echo "  against the new library (probe sizeof/offsetof of std::span with the compiler that built it, rerun the Renode synth rows), then move IMX_GCC12_LIB_SHA256 in the Makefile." >&2
  exit 1
fi
echo "check_polysynth_lib: OK $pin"
