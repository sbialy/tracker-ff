#!/usr/bin/env bash
# engines/sdk/VERSION states the plugin ABI and host level the SDK header set stands for, and says both must equal
# synth-open/plug/plug_abi.h. Nothing checked that: the file said abi 1.4 while plug_abi.h had moved to 1.6 over two ABI rounds, and the
# module repositories read this file when they vendor the SDK. This is the check.
#   sdk_version_check.sh [ROOT]     ROOT = the tracker-ff tree, default the one this script is in
#   SDK_VERSION_FILE, PLUG_ABI_H    other files (the self test below)
#   sdk_version_check.sh --selftest a VERSION with a wrong abi, a wrong host_level and a missing line must each fail
# Prints "sdk_version_check: PASS (abi A.B, host_level N)" or the differences and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" = --selftest ]; then
  W=$(mktemp -d "${TMPDIR:-/tmp}/sdkver.XXXXXX"); trap 'rm -rf "$W"' EXIT; bad=0
  printf '#define PLUG_ABI_MAJOR 2   // x\n#define PLUG_ABI_MINOR 7\n#define PLUG_HOST_LEVEL 5        // y\n' > "$W/abi.h"
  t() {  # name want_rc version-text
    printf '%b' "$3" > "$W/VERSION"
    SDK_VERSION_FILE=$W/VERSION PLUG_ABI_H=$W/abi.h bash "$0" > "$W/out" 2>&1; rc=$?
    [ "$rc" = "$2" ] || { echo "FAIL selftest $1: rc $rc want $2: $(tail -1 "$W/out")"; bad=$((bad+1)); }
  }
  t equal 0 '# c\nsdk_version 9.9.9\nabi 2.7\nhost_level 5\n'
  t abi_minor 1 'sdk_version 9.9.9\nabi 2.6\nhost_level 5\n'
  t abi_major 1 'sdk_version 9.9.9\nabi 1.7\nhost_level 5\n'
  t host_level 1 'sdk_version 9.9.9\nabi 2.7\nhost_level 4\n'
  t no_abi_line 1 'sdk_version 9.9.9\nhost_level 5\n'
  t no_level_line 1 'sdk_version 9.9.9\nabi 2.7\n'
  t no_sdk_version 1 'abi 2.7\nhost_level 5\n'
  if [ "$bad" = 0 ]; then echo "sdk_version_check selftest: PASS"; exit 0; else echo "sdk_version_check selftest: $bad FAILED"; exit 1; fi
fi
ROOT=$(cd "${1:-$HERE/../..}" && pwd)
V=${SDK_VERSION_FILE:-$ROOT/engines/sdk/VERSION}; H=${PLUG_ABI_H:-$ROOT/synth-open/plug/plug_abi.h}
[ -f "$V" ] && [ -f "$H" ] || { echo "sdk_version_check: FAIL (no $V or no $H)"; exit 1; }
def() { awk -v n="$1" '$1 == "#define" && $2 == n { print $3; exit }' "$H"; }      # the value of a #define in plug_abi.h
val() { awk -v n="$1" '$1 == n { print $2; exit }' "$V"; }                          # the value of a line in VERSION
want_abi="$(def PLUG_ABI_MAJOR).$(def PLUG_ABI_MINOR)"; want_lvl=$(def PLUG_HOST_LEVEL)
got_abi=$(val abi); got_lvl=$(val host_level); sdk=$(val sdk_version)
bad=0
case $want_abi in [0-9]*.[0-9]*) ;; *) echo "sdk_version_check: cannot read PLUG_ABI_MAJOR and PLUG_ABI_MINOR from $H"; bad=1;; esac
case ${want_lvl:-x} in *[!0-9]*) echo "sdk_version_check: cannot read PLUG_HOST_LEVEL from $H"; bad=1;; esac
[ "$got_abi" = "$want_abi" ] || { echo "sdk_version_check: $V says abi ${got_abi:-nothing}, plug_abi.h is $want_abi"; bad=1; }
[ "$got_lvl" = "$want_lvl" ] || { echo "sdk_version_check: $V says host_level ${got_lvl:-nothing}, plug_abi.h is $want_lvl"; bad=1; }
case ${sdk:-x} in [0-9]*.[0-9]*.[0-9]*) ;; *) echo "sdk_version_check: $V has no sdk_version A.B.C line"; bad=1;; esac
[ "$bad" = 0 ] || { echo "sdk_version_check: FAIL"; exit 1; }
echo "sdk_version_check: PASS (abi $got_abi, host_level $got_lvl, sdk_version $sdk)"
