#!/bin/sh
# sd_delete_depth_test.sh OUTDIR: SdCard::delete_node of the original Tracker (MK66) and of Tracker+ / Mini (IMX), each cut out of its
# SD.cpp and run by sd_delete_depth_test.cpp against an in-memory card. Run from the repository root.
set -e
out="${1:?OUTDIR}"
mkdir -p "$out"
for p in mk66:platforms/mk66/3rdparty/SD/SD.cpp imx:platforms/imx/sdmmc/sd/SD.cpp; do
  name="${p%%:*}"; src="${p#*:}"
  awk '/^FRESULT SdCard::delete_node\(/,/^}/' "$src" > "$out/sd_node_$name.inc"
  [ -s "$out/sd_node_$name.inc" ] || { echo "FAIL $name: no SdCard::delete_node in $src"; exit 1; }
  c++ -std=c++20 -O1 -Wall -Wextra -Werror -DSD_NODE_INC="\"$out/sd_node_$name.inc\"" synth-open/tools/sd_delete_depth_test.cpp -o "$out/sd_delete_depth_$name"
  echo "## $name ($src)"
  "$out/sd_delete_depth_$name"
done
