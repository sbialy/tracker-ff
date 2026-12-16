#!/bin/bash
# regress_crashes.sh [UI_SHOT_BINARY]
#
# Regression checks for the two ui_shot problems found by UI scenario runs:
#   sampleload   the SampleLoad page lists the card root without crashing (host file system stub: list entries were never allocated)
#   locked       a folder that cannot be opened, entered on SampleLoad, shows an empty list with "/.." and does not crash
#                (firmware: cFileManager::listOnlyFolderNames kept the kListError result in a uint8_t)
#   perf-trip    pattern editor, Performance page, pattern editor: the second pattern screen equals the first
#                (host FT812 model: BITMAP_SIZE and the transform set inside SAVE_CONTEXT leaked out of RESTORE_CONTEXT)
#   synth-enum-oom    synth patch editor: the value list of an enum parameter (WTFM Character 1, 9 values of 24 B = a 216 B block) when
#                     the heap is full, operator new returns null like on the MK66 (host_fault.cpp). The page shows the bar instead
#   synth-badparam / synth-badmacro-name / synth-badmacro-value
#                     synth patch editor: a parameter or macro index outside the patch (corrupt metadata, host_poke.cpp paramid and
#                     macroid) must be refused by the three bounds checks (they were written with && and never fired)
#   synth-lists-oom   synth patch editor: each of its eight section and parameter lists fails once at Edit Patch. The editor does
#                     not open and the Synth page stays with "Not enough memory" (the lists were plain new, a null on the MK66)
#   proj-browser-oom / proj-aftersave-oom
#                     Project page: the two browser lists at Open, and the path and name kept for the open after "Save" in the
#                     save changes window (fProjEdit.cpp, all four were plain new). The browser stays closed, the save still runs
# Exit code is the number of failed checks. Host only, nothing here is in the firmware image.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-$ROOT/build/ui-shot/ui_shot}"
[ -x "$BIN" ] || { echo "regress_crashes.sh: no ui_shot at $BIN (build it with ui_shot.sh first)" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
TMP="$(mktemp -d "${TMPDIR:-/tmp}/uishot-regress.XXXXXX")"
cleanup() { chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
fails=0
pass() { echo "ok   $1"; }
fail() { echo "FAIL $1"; fails=$((fails + 1)); }

# ui_shot SD_DIR "script" with a time limit, a stuck run counts as a failure
run() { local sd="$1" script="$2" log="$3"; mkdir -p "$sd"; timeout 120 "$BIN" "$sd" "$script" >"$log" 2>&1; }

run "$TMP/sd1" "wait 500; tap SampleLoad; wait 1500; shot $TMP/sampleload.png" "$TMP/sampleload.log"
if [ $? -eq 0 ] && [ -s "$TMP/sampleload.png" ]; then pass sampleload; else fail "sampleload ($(grep -m1 -E 'signal|ERROR' "$TMP/sampleload.log"))"; fi

mkdir -p "$TMP/sd2/Locked"; chmod 000 "$TMP/sd2/Locked"
# the SD card root lists Fonts, Locked, Plugins ... once the firmware has created its folders: Locked is the first folder after the card's own
run "$TMP/sd2" "wait 500; tap SampleLoad; wait 1500; tap Down; wait 300; tap F1; wait 2500; shot $TMP/locked.png" "$TMP/locked.log"
if [ $? -eq 0 ] && [ -s "$TMP/locked.png" ]; then pass locked; else fail "locked ($(grep -m1 -E 'signal|ERROR' "$TMP/locked.log"))"; fi
chmod 755 "$TMP/sd2/Locked"

run "$TMP/sd3" "wait 800; shot $TMP/pat1.png; tap Performance; wait 1000; tap Pattern; wait 1000; shot $TMP/pat2.png" "$TMP/perf.log"
if [ $? -eq 0 ] && cmp -s "$TMP/pat1.png" "$TMP/pat2.png"; then pass perf-trip; else fail "perf-trip (pattern screen differs after the Performance page)"; fi

# synth patch editor (instrument 64 is the first synth part, WTFM). Edit Patch, section Osc, param list focused: the list of
# Character 1 appears with Down 5 (216 B of strings). pad 25 selects macro section M1
SYN_PAGE='instr 64; tap Params; wait 1200'   # the Synth page, F8 is Edit Patch
SYN="$SYN_PAGE; tap F8; wait 2000"
export UISHOT_POKE="$TMP/poke"

# control: the list shows, the injection is not active
run "$TMP/sd4" "$SYN; tap Right; wait 800; tap Right; wait 800; tap Down 5; wait 600" "$TMP/enum-ok.log"
if [ $? -eq 0 ]; then pass synth-enum-control; else fail "synth-enum-control ($(grep -m1 -E 'signal|ERROR' "$TMP/enum-ok.log"))"; fi
UISHOT_FAIL=size=216 UISHOT_FAIL_REPORT="$TMP/enum.rep" run "$TMP/sd4" "$SYN; tap Right; wait 800; tap Right; wait 800; tap Down 5; wait 600; shot $TMP/enum.png" "$TMP/enum.log"
if [ $? -eq 0 ] && [ -s "$TMP/enum.png" ] && grep -q 'failed alloc of 216 B' "$TMP/enum.rep" 2>/dev/null; then pass synth-enum-oom
else fail "synth-enum-oom ($(grep -m1 -E 'signal|ERROR' "$TMP/enum.log"), injected: $(wc -l <"$TMP/enum.rep" 2>/dev/null))"; fi

# the index is set after the list was built, the next key reads it. 2147483647 puts the read far outside the heap
rm -f "$TMP/poke.out"
run "$TMP/sd4" "$SYN; tap Right; wait 800; tap Right; wait 800; poke paramid 5 2147483647; tap Down 5; wait 600; shot $TMP/bp.png" "$TMP/bp.log"
if [ $? -eq 0 ] && grep -q 'paramid\[5\] = 2147483647' "$TMP/poke.out" 2>/dev/null; then pass synth-badparam; else fail "synth-badparam ($(grep -m1 -E 'signal|ERROR' "$TMP/bp.log"))"; fi
rm -f "$TMP/poke.out"
run "$TMP/sd4" "$SYN; pad 25; wait 800; poke macroid 9 2147483647; tap F6; wait 600; shot $TMP/bmn.png" "$TMP/bmn.log"
if [ $? -eq 0 ] && grep -q 'macroid\[9\] = 2147483647' "$TMP/poke.out" 2>/dev/null; then pass synth-badmacro-name; else fail "synth-badmacro-name ($(grep -m1 -E 'signal|ERROR' "$TMP/bmn.log"))"; fi
rm -f "$TMP/poke.out"
run "$TMP/sd4" "$SYN; pad 25; wait 800; tap Down; wait 500; poke macroid 9 2147483647; enc 1; wait 600; shot $TMP/bmv.png" "$TMP/bmv.log"
if [ $? -eq 0 ] && grep -q 'macroid\[9\] = 2147483647' "$TMP/poke.out" 2>/dev/null; then pass synth-badmacro-value; else fail "synth-badmacro-value ($(grep -m1 -E 'signal|ERROR' "$TMP/bmv.log"))"; fi

# synth-lists-oom: Edit Patch on a full heap. One of the eight lists of newPatchEditorLists is failed per run (host sizes, in the
# order they are allocated; the injection is armed for that one key only). The editor must not open: the Synth page stays with
# "Not enough memory" and no list is kept (paramid and macroid find none). The next press, with memory again, opens it.
ARM="$TMP/arm"
for spec in size=384 size=384,skip=1 size=128 size=64 size=1440 size=240 size=240,skip=1 size=120; do
    rm -f "$TMP/poke.out" "$TMP/lists.rep" "$ARM"
    UISHOT_FAIL=$spec UISHOT_FAIL_ARM="$ARM" UISHOT_FAIL_REPORT="$TMP/lists.rep" run "$TMP/sd4" \
      "$SYN_PAGE; touch $ARM; tap F8; wait 300; rm $ARM; poke imode; poke popup; poke paramid 15 -1; poke macroid 15 -1; wait 5000; tap F8; wait 2000; poke imode; poke paramid 15 -1; poke macroid 15 -1" "$TMP/lists.log"
    rc=$?
    got="$(tr '\n' '|' <"$TMP/poke.out" 2>/dev/null)"
    want="imode synth|popup 'Not enough memory'|paramid: no list or bad position|macroid: no list or bad position|imode other|paramid[15] = -1|macroid[15] = -1|"
    if [ $rc -eq 0 ] && [ "$(wc -l <"$TMP/lists.rep" 2>/dev/null | tr -d ' ')" = 1 ] && [ "$got" = "$want" ]; then pass "synth-lists-oom $spec"
    else fail "synth-lists-oom $spec (rc $rc, $(grep -m1 -E 'signal|ERROR' "$TMP/lists.log"), got: $got)"; fi
done
# control: the same key without the injection opens the editor at once, no popup
rm -f "$TMP/poke.out"
run "$TMP/sd4" "$SYN_PAGE; tap F8; wait 2000; poke imode; poke popup; poke paramid 15 -1" "$TMP/lists-ok.log"
if [ $? -eq 0 ] && [ "$(tr '\n' '|' <"$TMP/poke.out" 2>/dev/null)" = "imode other|popup none|paramid[15] = -1|" ]; then pass synth-lists-control
else fail "synth-lists-control ($(tr '\n' '|' <"$TMP/poke.out" 2>/dev/null))"; fi

# proj-browser-oom: Project page, Open, on a full heap. Either browser list fails (2048 B of pointers on the host, 256 B of
# selection marks): the browser does not open, the Project page stays with "Not enough memory" (the screen after the popup is the
# one before the key). The next press opens the browser, the same screen as an open without the injection (control).
run "$TMP/sd5" "wait 500; tap File; wait 800; tap F2; wait 1000; shot $TMP/br-ok.png" "$TMP/br-ok.log"
if [ $? -eq 0 ] && [ -s "$TMP/br-ok.png" ]; then pass proj-browser-control; else fail "proj-browser-control ($(grep -m1 -E 'signal|ERROR' "$TMP/br-ok.log"))"; fi
for spec in size=2048 size=256; do
    rm -f "$TMP/poke.out" "$TMP/br.rep" "$ARM" "$TMP"/br[123].png
    UISHOT_FAIL=$spec UISHOT_FAIL_ARM="$ARM" UISHOT_FAIL_REPORT="$TMP/br.rep" run "$TMP/sd5" \
      "wait 500; tap File; wait 800; shot $TMP/br1.png; touch $ARM; tap F2; wait 300; rm $ARM; poke popup; wait 5000; shot $TMP/br2.png; tap F2; wait 1000; shot $TMP/br3.png" "$TMP/br.log"
    rc=$?
    got="$(tr '\n' '|' <"$TMP/poke.out" 2>/dev/null)"
    if [ $rc -eq 0 ] && [ "$(wc -l <"$TMP/br.rep" 2>/dev/null | tr -d ' ')" = 1 ] && [ "$got" = "popup 'Not enough memory'|" ] &&
       cmp -s "$TMP/br1.png" "$TMP/br2.png" && cmp -s "$TMP/br3.png" "$TMP/br-ok.png" && ! cmp -s "$TMP/br1.png" "$TMP/br3.png"; then pass "proj-browser-oom $spec"
    else fail "proj-browser-oom $spec (rc $rc, $(grep -m1 -E 'signal|ERROR' "$TMP/br.log"), got: $got)"; fi
done

# proj-aftersave-oom: a changed project P2, Open on P1, "Save" in the save changes window. The path (255 B) or the name (80 B) kept
# for the open after the save fails: P2 is still saved (its project file is newer than the mark), nothing opens and the Workspace
# still holds P2. Without the injection (control) the same keys leave P1 in the Workspace.
AFTER="wait 500; saveproj P1; saveproj P2; dirty; tap File; wait 800; tap F2; wait 1000; tap Down; wait 300; tap F8; wait 800"
wsname() { strings -n 2 "$1/Workspace/project.mt" 2>/dev/null | grep -x -m1 -E 'P[12]'; }
run "$TMP/sd6" "$AFTER; tap F8; wait 8000" "$TMP/as-ok.log"
rc=$?
if [ $rc -eq 0 ] && [ "$(wsname "$TMP/sd6")" = P1 ]; then pass proj-aftersave-control
else fail "proj-aftersave-control (rc $rc, Workspace holds '$(wsname "$TMP/sd6")')"; fi
for spec in size=255 size=80; do
    sd="$TMP/sd7-${spec#size=}"
    rm -f "$TMP/as.rep" "$ARM" "$TMP/mark"
    UISHOT_FAIL=$spec UISHOT_FAIL_ARM="$ARM" UISHOT_FAIL_REPORT="$TMP/as.rep" run "$sd" \
      "$AFTER; touch $TMP/mark; wait 1500; touch $ARM; tap F8; wait 300; rm $ARM; wait 8000" "$TMP/as.log"
    rc=$?
    if [ $rc -eq 0 ] && [ "$(wc -l <"$TMP/as.rep" 2>/dev/null | tr -d ' ')" = 1 ] && [ "$(wsname "$sd")" = P2 ] &&
       [ -n "$(find "$sd/Projects/P2" -name project.mt -newer "$TMP/mark" 2>/dev/null)" ]; then pass "proj-aftersave-oom $spec"
    else fail "proj-aftersave-oom $spec (rc $rc, $(grep -m1 -E 'signal|ERROR' "$TMP/as.log"), Workspace holds '$(wsname "$sd")', saved: $(find "$sd/Projects/P2" -name project.mt -newer "$TMP/mark" 2>/dev/null | wc -l | tr -d ' '))"; fi
done
unset UISHOT_POKE

echo "$fails check(s) failed"
exit "$fails"
