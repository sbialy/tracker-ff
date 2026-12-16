#!/bin/sh
# imx_abi_stamp.sh TOOLCHAIN_PREFIX LIB BUILD_DIR...
# make does not track the compiler or the closed libPolySynth.a. Keep a stamp "gcc version / lib sha256" in each IMX build dir
# and delete that build dir when it differs, so an object built with another compiler (GCC 10.3) or against another library is never linked into the image.
set -u
tc=${1:?toolchain prefix}; lib=${2:?lib}; shift 2
ver=$("${tc}gcc" -dumpfullversion 2>/dev/null || "${tc}gcc" -dumpversion 2>/dev/null || echo unknown)
if [ -f "$lib" ]; then
  if command -v shasum >/dev/null 2>&1; then sha=$(shasum -a 256 "$lib" | cut -d' ' -f1); else sha=$(sha256sum "$lib" | cut -d' ' -f1); fi
else sha=nolib; fi
stamp="gcc=$ver lib=$sha"
for d in "$@"; do
  case "$d" in */build-IMX-PLUS|*/build-IMX-MINI|*/build-PLUS|*/build-MINI) ;; *) echo "imx_abi_stamp: refusing $d" >&2; exit 2 ;; esac
  if [ -d "$d" ] && [ "$(cat "$d/.imx-abi-stamp" 2>/dev/null)" != "$stamp" ]; then
    echo "imx_abi_stamp: $d was built with a different compiler or libPolySynth.a, cleaning ($stamp)"
    rm -rf "$d"
  fi
  mkdir -p "$d" && printf '%s\n' "$stamp" > "$d/.imx-abi-stamp"
done
