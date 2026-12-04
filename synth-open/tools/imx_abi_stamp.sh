#!/bin/sh
# imx_abi_stamp.sh TOOLCHAIN_PREFIX IMX_GCC12 LIB BUILD_DIR...
# make does not track the compiler, the -DIMX_GCC12 define or the closed libPolySynth.a. Keep a stamp "gcc version / knob / lib sha256" in each IMX build dir
# and delete that build dir when it differs, so an object built with another compiler (GCC 10.3) or against another library is never linked into the image.
set -u
tc=${1:?toolchain prefix}; knob=${2-}; lib=${3:?lib}; shift 3
ver=$("${tc}gcc" -dumpfullversion 2>/dev/null || "${tc}gcc" -dumpversion 2>/dev/null || echo unknown)
if [ -f "$lib" ]; then
  if command -v shasum >/dev/null 2>&1; then sha=$(shasum -a 256 "$lib" | cut -d' ' -f1); else sha=$(sha256sum "$lib" | cut -d' ' -f1); fi
else sha=nolib; fi
stamp="gcc=$ver gcc12=${knob:-0} lib=$sha"
for d in "$@"; do
  case "$d" in */build-IMX-PLUS|*/build-IMX-MINI|*/build-PLUS|*/build-MINI) ;; *) echo "imx_abi_stamp: refusing $d" >&2; exit 2 ;; esac
  if [ -d "$d" ] && [ "$(cat "$d/.imx-abi-stamp" 2>/dev/null)" != "$stamp" ]; then
    echo "imx_abi_stamp: $d was built with a different compiler, knob or libPolySynth.a, cleaning ($stamp)"
    rm -rf "$d"
  fi
  mkdir -p "$d" && printf '%s\n' "$stamp" > "$d/.imx-abi-stamp"
done
