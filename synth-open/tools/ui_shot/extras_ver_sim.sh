# extras_ver_sim.sh: several firmware releases and rebuilds on one card. A 2.1 image reads extras-abi<major>.plg (ext_loader.h extrasName) and
# takes any file of its ABI major with a minor up to its own, whatever build it is. A 2.0.0 image reads extras.plg.
# Host sim only: every ui_shot binary has the loader rules compiled in (make EXTHOOKS=1, the loader rules run for real, the module code does not).
#   NEW_BIN     the sim of this tree, MODIT_ID=0x21000001 (the 2.1 image)
#   REBUILD_BIN the sim of this tree built again with another MODIT_ID (0x21000002) and another BUILD_TAG: the image of the next patch release.
#               Its image id differs, its extras file must be the same file
#   OLD_BIN     the sim of release-2.0.0-int, MODIT_ID=0x20000000 (the 2.0.0 image: reads extras.plg)
#   OLD_TREE    the release-2.0.0-int tree (its make_host_module.py writes the 2.0.0 file, the region of 2.0.0 differs from this tree's)
# Rows (the observation of each cell: ui_shot `theme 3` prints the hook of the loaded file, `texts` the text tenant, a screen shot of File > Import Mod
# shows the popup or the browser):
#   M1..M9  {2.0.0 image, 2.1 image, 2.1 rebuild} x {card with the old file only, the new file only, both}
#   R1      the rebuild loads the byte identical file the 2.1 image loads (one card, two images, the same screens)
#   A1..A4  the ABI rule on the 2.1 image: same major with a lower or equal minor loads, a higher minor, another major or a lower major is refused
#           with the popup of a file of another version
#   N1..N3  2.1 image, no file at all: one notice per power cycle (a screen shot just after the first silent load, none later)
#   U1      the loader never changed any file of the card (hash of the card before and after)
# "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)". SHOTS=DIR keeps the screen shots.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
NEW_BIN="${NEW_BIN:?NEW_BIN}"; OLD_BIN="${OLD_BIN:?OLD_BIN}"; OLD_TREE="${OLD_TREE:?OLD_TREE}"; REBUILD_BIN="${REBUILD_BIN:?REBUILD_BIN}"
OLD_ID=0x20000000
NEW_NAME=extras-abi3.plg
WORK="$(mktemp -d "${TMPDIR:-/tmp}/extras_ver.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
SHOTS="${SHOTS:-$WORK/shots}"; mkdir -p "$SHOTS"
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
# the two files: the 2.0.0 one with the region of 2.0.0 (its own tree's script), the 2.1 one with the region of this tree
python3 -I "$OLD_TREE/synth-open/tools/modit/make_host_module.py" "$WORK/f200.plg" --image-id $OLD_ID || exit 2
python3 -I "$ROOT/synth-open/tools/modit/make_host_module.py" "$WORK/f21.plg" || exit 2
# the ABI rows: the same stand-in packed for other extras ABIs, put under the 2.1 name by the card (ABI of this tree is 3.0)
python3 -I "$ROOT/synth-open/tools/modit/make_host_module.py" "$WORK/fa_minor_up.plg" --abi 3.1 || exit 2
python3 -I "$ROOT/synth-open/tools/modit/make_host_module.py" "$WORK/fa_major_up.plg" --abi 4.0 || exit 2
python3 -I "$ROOT/synth-open/tools/modit/make_host_module.py" "$WORK/fa_major_0.plg" --abi 0.0 || exit 2
# card NAME OLD NEW: the old file as Plugins/Ext/extras.plg (1/0), the new one as Plugins/Ext/extras-21000001.plg (1/0)
card() {
    local sd="$WORK/$1"; mkdir -p "$sd/Plugins/Ext" "$sd/Themes" "$sd/Mods"
    printf '{ "background": "#123456", "topBar": { "text": "#FF00FF", "background": "#000000", "frame": "#222222" } }' > "$sd/Themes/Test.json"
    cp "$ROOT"/synth-open/tools/modit/fixtures/golden.* "$sd/Mods/"
    mkdir -p "$sd/Features"; printf 'feature 1\non 0\n' > "$sd/Features/capture.cfg"   # no Capture tick: the notice rows own the first silent load
    [ "$2" = 1 ] && cp "$WORK/f200.plg" "$sd/Plugins/Ext/extras.plg"
    [ "$3" = 1 ] && cp "$WORK/f21.plg" "$sd/Plugins/Ext/$NEW_NAME"
    echo "$sd"
}
OPEN="wait 500; tap File; wait 300; tap F3; wait 800"
# run BIN SD NAME: prints "hook set|null" of the theme tenant, writes the Import Mod screen to $SHOTS/NAME.png
run() { ASAN_OPTIONS=detect_leaks=0 "$1" "$2" "wait 500; theme 3; $OPEN; shot $SHOTS/$3.png" 2>&1 | sed -n 's/^theme 3 .* hook \(.*\)$/\1/p'; }
same() { cmp -s "$SHOTS/$1.png" "$SHOTS/$2.png"; }

# the reference screens: a good card shows the browser, an empty one the missing popup (each of the two images)
run "$NEW_BIN" "$(card ref_new_ok 0 1)" ref_new_ok > /dev/null
run "$NEW_BIN" "$(card ref_new_none 0 0)" ref_new_none > /dev/null
run "$REBUILD_BIN" "$(card ref_rb_ok 0 1)" ref_rb_ok > /dev/null
run "$OLD_BIN" "$(card ref_old_ok 1 0)" ref_old_ok > /dev/null
run "$OLD_BIN" "$(card ref_old_none 0 0)" ref_old_none > /dev/null
same ref_new_ok ref_new_none && fail "reference: the 2.1 browser and its popup differ" "identical screens"
same ref_old_ok ref_old_none && fail "reference: the 2.0.0 browser and its popup differ" "identical screens"

# cell NAME BIN OLD NEW EXPECT_HOOK REFOK REFNONE: hook as expected and the screen is the browser (loaded) or the popup (not)
cell() {
    local name="$1" bin="$2" o="$3" n="$4" want="$5" refok="$6" refnone="$7" sd h
    sd="$(card "$name" "$o" "$n")"
    local before; before="$(cd "$sd/Plugins" && find . -type f | sort | xargs shasum | shasum)"   # the loader writes nothing under Plugins
    h="$(run "$bin" "$sd" "$name")"
    local after; after="$(cd "$sd/Plugins" && find . -type f | sort | xargs shasum | shasum)"
    local screen=popup; same "$name" "$refok" && screen=browser
    local ok=1; [ "$h" = "$want" ] || ok=0
    if [ "$want" = set ]; then [ "$screen" = browser ] || ok=0; else [ "$screen" = popup ] && same "$name" "$refnone" || ok=0; fi
    [ "$before" = "$after" ] || { ok=0; h="$h, card files changed"; }
    CELL_LINE="$name | $o | $n | hook $h | Import Mod $screen"
    if [ "$ok" = 1 ]; then pass "$name: $CELL_LINE"; else fail "$name: $CELL_LINE" "wanted hook $want"; fi
}
echo "-- matrix: image x card (old = Plugins/Ext/extras.plg of 2.0.0, new = Plugins/Ext/$NEW_NAME of 2.1)"
cell M1 "$OLD_BIN" 1 0 set ref_old_ok ref_old_none     # 2.0.0, only its own file: loads
cell M2 "$OLD_BIN" 0 1 null ref_old_ok ref_old_none    # 2.0.0, only the 2.1 file: the name it reads is not there, popup, falls back
cell M3 "$OLD_BIN" 1 1 set ref_old_ok ref_old_none     # 2.0.0, both: loads extras.plg
cell M4 "$NEW_BIN" 1 0 null ref_new_ok ref_new_none    # 2.1, only the old file: not read, popup, falls back
cell M5 "$NEW_BIN" 0 1 set ref_new_ok ref_new_none     # 2.1, only its file: loads
cell M6 "$NEW_BIN" 1 1 set ref_new_ok ref_new_none     # 2.1, both: loads its own
cell M7 "$REBUILD_BIN" 1 0 null ref_rb_ok ref_new_none # 2.1 rebuild (other image id), only the old file: popup, falls back
cell M8 "$REBUILD_BIN" 0 1 set ref_rb_ok ref_new_none  # 2.1 rebuild, only the file of the 2.1 image: loads the same file
cell M9 "$REBUILD_BIN" 1 1 set ref_rb_ok ref_new_none  # 2.1 rebuild, both: loads the new one
same M5 M8 && pass "R1 one card (the 2.1 file), two builds: the same screen, the file was not packed per build" || fail "R1 rebuild screen" "M5 and M8 differ"
# the ABI rule: the file under the name of this image, packed for another ABI
abicell() {   # abicell NAME FILE EXPECT_HOOK
    local sd; sd="$(card "$1" 0 0)"; cp "$WORK/$2" "$sd/Plugins/Ext/$NEW_NAME"
    local h; h="$(run "$NEW_BIN" "$sd" "$1")"
    if [ "$h" = "$3" ]; then pass "$1: $2 -> hook $h"; else fail "$1: $2" "hook $h, wanted $3"; fi
}
abicell A1 f21.plg set              # 2.0 on 2.0: loads
abicell A2 fa_minor_up.plg null     # 2.1 on a 2.0 image: it may call a service this image does not have
abicell A3 fa_major_up.plg null     # 3.0 on a 2.x image
abicell A4 fa_major_0.plg null      # 0.0: an older format
# the 2.1 text tenant over the same cards: names and help come from the new file only
txt() { ASAN_OPTIONS=detect_leaks=0 "$NEW_BIN" "$1" "wait 500; tap Config; wait 800; texts" 2>&1 | sed -n "s/^texts name '\([^']*\)'.* hook \(.*\)$/\1 \2/p"; }
t4="$(txt "$(card T4 1 0)")"; t5="$(txt "$(card T5 0 1)")"; t6="$(txt "$(card T6 1 1)")"
[ "$t4" = "Untitled null" ] && pass "T4 2.1, only the old file: names stay Untitled, texts hook null ($t4)" || fail "T4 texts with the old file only" "$t4"
case "$t5" in *" set") pass "T5 2.1, only its file: the text tenant is loaded ($t5)";; *) fail "T5 texts with its own file" "$t5";; esac
case "$t6" in *" set") pass "T6 2.1, both files: the text tenant is loaded ($t6)";; *) fail "T6 texts with both files" "$t6";; esac

echo "-- the notice: once per power cycle, after a silent load that nobody showed a popup for"
notice() {   # notice NAME OLD NEW: the first silent ask (texts), a screen shot at once and one after the popup time
    local sd; sd="$(card "$1" "$2" "$3")"
    ASAN_OPTIONS=detect_leaks=0 "$NEW_BIN" "$sd" "wait 500; texts; wait 400; shot $SHOTS/$1_a.png; wait 8000; shot $SHOTS/$1_b.png; texts; wait 400; shot $SHOTS/$1_c.png" >/dev/null 2>&1
}
notice N1 0 0
notice N2 1 0
notice N3 0 1
if ! same N1_a N1_b && same N1_b N1_c; then pass "N1 no file: the notice is on screen at once (screen a), gone after the popup time (b), the next failed ask shows none (c equals b)"; else
    fail "N1 notice once" "a=b $(same N1_a N1_b && echo same || echo differs), b=c $(same N1_b N1_c && echo same || echo differs)"; fi
same N3_a N3_b && pass "N3 own file present: no notice (screen a equals screen b)" || fail "N3 no notice with the file" "screens differ"
same N1_a N2_a && pass "N2 only the old extras.plg: the same notice as no file (it names this image's file)" || fail "N2" "screens differ"

echo "screen shots: $SHOTS"
if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
