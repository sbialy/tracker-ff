#!/usr/bin/env bash
# boot_gate_job.sh <plus|mini|mk66> [<tree> [<out dir>]] - one run_tests job: the Renode boot gate (poly-devtools tools/renode-gate/boot_gate.sh) on the
# linked axf of ONE image of a tree. The image is run from reset with the SDRAM unmapped and FAILs on a pre-main SDRAM access (the beta 1 Mini flash hang class).
#   axf     AXF_PLUS / AXF_MINI / AXF_MK66, else <tree>/platforms/imx/build-PLUS/TrackerPlus.axf, build-MINI/TrackerMini.axf, platforms/mk66/build-trim/PolyendTracker.axf
#           (make plus, make mini, make original-release, all native 12.3). A tree that has not built them has none: pass AXF_PLUS / AXF_MINI,
#           else the job SKIPs.
#           AXF_DIR=<native gate run>/<sha7> (the dir native_gate.sh -o leaves, it keeps TrackerPlus.axf and TrackerMini.axf) supplies plus and mini in one go
#           (a file there wins over the tree default, AXF_PLUS / AXF_MINI win over it, mk66 uses PolyendTracker.axf there when present). A dir whose name is not a prefix of the
#           tree's HEAD prints an `AXF_DIR WARN` line (a run on another sha checks that sha's image).
#   gate    RENODE_GATE_DIR, else tools/renode-gate of the poly-devtools checkout that has main (ui_shot/smoke_defaults.sh, then the other known checkouts); Renode via fetch_renode.sh (RENODE_HOME)
#   nm      NM, else TOOLCHAIN prefix, else <tree>/agt/12.3.rel1, else ~/prj/poly/agt/12.3.rel1 (boot_gate.sh needs an nm that reads ARM ELF)
# Verdict lines start with BOOT_GATE (run_tests greps them): PASS (rc 0), FAIL (rc 1, the image touches the SDRAM before the app set it up), SKIP (rc 0, LOUD:
# nothing was checked, run_tests prints a banner and never counts it as a pass), BLOCKED (rc 2: BOOT_REQUIRE=1 = TIER=rc, or boot_gate.sh could not run the image).
# A missing Renode, gate directory, nm or axf is a SKIP in a merge round and BLOCKED in the release (TIER=rc sets BOOT_REQUIRE=1), never RED in a merge round.
set -u
prod=${1:-}; root=${2:-$PWD}; out=${3:-}
case $prod in plus|mini|mk66) ;; *) echo "BOOT_GATE BLOCKED $prod: usage boot_gate_job.sh <plus|mini|mk66> [tree [outdir]]"; exit 2;; esac
skip() {
  if [ "${BOOT_REQUIRE:-0}" = 1 ]; then echo "BOOT_GATE BLOCKED $prod: $* (the release needs all three images to PASS)"; exit 2; fi
  echo "BOOT_GATE SKIP $prod: $* - NOTHING WAS CHECKED for this image"; exit 0
}
gate=${RENODE_GATE_DIR:-}
if [ -z "$gate" ]; then
  . "$(cd "$(dirname "$0")" && pwd)/ui_shot/smoke_defaults.sh"
  d=$(smoke_devtools_dir tools/renode-gate/boot_gate.sh) && [ -x "$d/tools/renode-gate/boot_gate.sh" ] && gate=$d/tools/renode-gate
fi
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "boot_gate_job defaults: RENODE_GATE_DIR=$gate"; exit 0; }
[ -n "$gate" ] && [ -x "$gate/boot_gate.sh" ] || skip "no poly-devtools tools/renode-gate (set RENODE_GATE_DIR)"
. "$gate/pins.env"
rh=${RENODE_HOME:-$HOME/.cache/poly-renode/$RENODE_VERSION}
{ [ -x "$rh/Renode.app/Contents/MacOS/renode" ] || ls "$rh"/renode_*/renode > /dev/null 2>&1; } || skip "no Renode in $rh ($gate/fetch_renode.sh installs the pinned one)"
dflt() { # dflt NAME TREE_DEFAULT: AXF_DIR/NAME when that file exists, else the tree default
  if [ -n "${AXF_DIR:-}" ] && [ -f "$AXF_DIR/$1" ]; then echo "$AXF_DIR/$1"; else echo "$2"; fi
}
if [ -n "${AXF_DIR:-}" ]; then
  d7=$(basename "$AXF_DIR"); h=$(git -C "$root" rev-parse HEAD 2> /dev/null || true)
  case $h in "$d7"*) ;; *) echo "AXF_DIR WARN $prod: $AXF_DIR is not the HEAD of $root (${h:0:7}), the verdict is for that dir's image";; esac
fi
case $prod in
  plus) axf=${AXF_PLUS:-$(dflt TrackerPlus.axf "$root/platforms/imx/build-PLUS/TrackerPlus.axf")};;
  mini) axf=${AXF_MINI:-$(dflt TrackerMini.axf "$root/platforms/imx/build-MINI/TrackerMini.axf")};;
  mk66) axf=${AXF_MK66:-$(dflt PolyendTracker.axf "$root/platforms/mk66/build-trim/PolyendTracker.axf")};;
esac
[ -f "$axf" ] || skip "no axf $axf (make $([ "$prod" = mk66 ] && echo original-release || echo "$prod"))"
nm=${NM:-}
if [ -z "$nm" ]; then
  for c in "${TOOLCHAIN:+${TOOLCHAIN}nm}" "$root/agt/12.3.rel1/bin/arm-none-eabi-nm" "$HOME/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-nm"; do [ -n "$c" ] && [ -x "$c" ] && { nm=$c; break; }; done
fi
[ -n "$nm" ] || skip "no arm-none-eabi-nm (set NM or TOOLCHAIN)"
[ -z "$out" ] || mkdir -p "$out"
sum=$(env NM="$nm" RENODE_HOME="$rh" ${out:+GATE_OUT="$out"} "$gate/boot_gate.sh" "$axf" "$prod" "$prod" 2>&1); rc=$?
echo "$sum"
echo "axf: $axf ($(shasum -a 256 "$axf" | cut -c1-12), $(ls -l "$axf" | awk '{print $5}') B)"
case $rc in
  0) echo "BOOT_GATE PASS $prod";;
  1) echo "BOOT_GATE FAIL $prod: the image touched the SDRAM (or faulted) before the app set it up, see the log named above"; exit 1;;
  *) echo "BOOT_GATE BLOCKED $prod: boot_gate.sh could not run the image (rc $rc, a missing marker symbol is the usual reason)"; exit 2;;
esac
