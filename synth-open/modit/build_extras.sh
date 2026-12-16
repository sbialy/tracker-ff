#!/usr/bin/env bash
# Build the extras bundle, the release card modules: MOD import, IT import and IT export
# (core/FileManager/fileManagerImportMod.cpp, fileManagerImportIt.cpp, fileManagerExportToMod.cpp, unchanged), the custom theme JSON parser,
# the factory self test, the text tenant (random name tables and read only texts) and the two Capture tenants, back to back in the release region (extras.ld, ext_abi.h EXT_SUB_*). pack_ext.py writes
# the sub-slot table from the linked sizes.
#   build_extras.sh IMAGE_DIR OBJ_DIR OUTDIR
# The file is bound to the extras ABI (core/include/ext_abi.h EXTRAS_ABI_MAJOR.MINOR), not to the image: it is linked at an arbitrary base against fake addresses
# for the image services (ext_svc.def, extras_link.py), with --emit-relocs, and pack_ext.py writes the relocation list the loader applies (synth-open/ext_loader.h).
# IMAGE_DIR holds the image build the file is CHECKED against (PolyendTracker.axf, the FINAL one): extras_link.py verify relocates the file as that image's
# loader would and compares it byte for byte with the same objects linked statically against that image. The file itself does not depend on it.
# OBJ_DIR is the object folder core/makefile fills with the module's objects (every SYNTH_OPEN build, <core build dir>/obj/modit):
# the sources and modit_dispatch.cpp, modit_entry.cpp compiled with the image's own flags and the forced include modit_names.h (it renames
# the five entry members of the sources so the image's forwarders keep the stock names). OUTDIR/extras.plg is the result. A symbol the tenants use that
# ext_svc.def does not list is an error. SIZE_ONLY=1 links with unresolved symbols ignored and packs nothing.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); fw=$(cd "$here/../.." && pwd)
img=$(cd "$1" && pwd); objdir=$(cd "$2" && pwd); mkdir -p "$3"; out=$(cd "$3" && pwd)
TC=${TOOLCHAIN:-/Users/sbialy/prj/poly/agt/12.3.rel1/bin/arm-none-eabi-}
axf=$img/PolyendTracker.axf
[ -f "$axf" ] || { echo "IMAGE_DIR needs PolyendTracker.axf"; exit 1; }
objs=()
for n in fileManagerImportMod fileManagerImportIt fileManagerExportToMod modit_dispatch modit_entry ThemeManagerJson mtTest mtSequencer_captureMod mtSequencer_captureFile extrasTextsData mtRandomNameTabs ThemesExtra LiberationSans-Bold_14_L4 LiberationSans-Bold_17_L4 LiberationSans-Regular_12_L4 LiberationSans-Regular_14_L4 LiberationSans-Regular_17_L4; do
  [ -f "$objdir/$n.o" ] || { echo "no $objdir/$n.o: build the SYNTH_OPEN image first (make original-release)"; exit 1; }
  objs+=("$objdir/$n.o")
done
# the region size of ext_abi.h (EXT_REL_BYTES, "(N * 1024u)" or "Nu"): the linker's last check, pack_ext.py and the loader check it again
region=$(python3 -I -c 'import re,sys; m=re.search(r"#define EXT_REL_BYTES \(?([0-9]+)u?(?: \* ([0-9]+)u)?\)?", open(sys.argv[1]).read()); print(int(m.group(1)) * int(m.group(2) or 1))' "$fw/core/include/ext_abi.h")
def="$fw/synth-open/modit/ext_svc.def"
quiet=(); ${TC}ld --help | grep -q -e --no-warn-rwx-segments && quiet=(--no-warn-rwx-segments)
# link OUT.elf BASE SVCDIR: the objects and the service stubs of SVCDIR at BASE
linkit() {
  local o=$1 base=$2 d=$3 rc=0
  ${TC}gcc -c -mcpu=cortex-m4 -mthumb -x assembler "$d/svc_stubs.S" -o "$d/svc_stubs.o"
  ${TC}ld -o "$o" -T "$here/extras.ld" --defsym=MODULE_BASE=$base --defsym=REGION_BYTES=$region --emit-relocs \
     --gc-sections -e ext_entry -Map "${o%.elf}.map" ${quiet[@]+"${quiet[@]}"} ${SIZE_ONLY:+--unresolved-symbols=ignore-all} "${objs[@]}" "$d/svc_stubs.o" "$d/svc_syms.ld" \
     2>"${o%.elf}.err" || rc=$?
  local und; und=$(grep -o "undefined reference to \`[^']*'" "${o%.elf}.err" | sort -u || true)
  [ -z "$und" ] || echo "$und"
  [ "$rc" -eq 0 ] || { cat "${o%.elf}.err"; exit 1; }
}
TOOLCHAIN=$TC python3 -I "$here/extras_link.py" layout --layout "$here/ext_layout.def" "${objs[@]}"
TOOLCHAIN=$TC python3 -I "$here/extras_link.py" gen --def "$def" --outdir "$out/svc" "${objs[@]}"
linkit "$out/extras.elf" 0x60000000 "$out/svc"
${TC}size -A "$out/extras.elf" | awk 'NF==3 && $2>0'
[ -n "${SIZE_ONLY:-}" ] && exit 0
TOOLCHAIN=$TC python3 -I "$fw/synth-open/plug/pack_ext.py" --region rel --elf "$out/extras.elf" --svc-map "$out/svc/svc_map.json" --out "$out/extras.plg" \
   --name "extras" --author "tracker-ff" --licence "see the release" --version "1.4.1"
ls -l "$out/extras.plg"
# the check against this image: the same objects linked with the real addresses of its services, and the file relocated the way its loader does
addr=$(${TC}nm "$axf" | awk '/_ZN12_GLOBAL__N_18s_extRelE/{a=$1} END{print a}')
[ -n "$addr" ] || { echo "the image has no release region (s_extRel): not built with FEATURE_EXT_HOOKS"; exit 1; }
TOOLCHAIN=$TC python3 -I "$here/extras_link.py" gen --def "$def" --outdir "$out/svc-real" --real "$axf" "${objs[@]}" >/dev/null
linkit "$out/extras-real.elf" 0x$addr "$out/svc-real"
TOOLCHAIN=$TC python3 -I "$here/extras_link.py" verify --def "$def" --plg "$out/extras.plg" --axf "$axf" --real-elf "$out/extras-real.elf"
