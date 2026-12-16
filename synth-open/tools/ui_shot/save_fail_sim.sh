#!/bin/bash
# save_fail_sim.sh [UI_SHOT_BINARY NAME]
#
# A Save As the card does not finish must say so (review 2.1 R2-11, core/FileManager/ProjectSave.cpp copyPaterns): before the fix a
# pattern file the card refused was skipped and the save ended as saved. The card refusal here is a read only pattern file and folder
# of the project on the host card (the host file system answers a failed open, as FatFs does for a write protected or full card).
#
#   S1  the first Save As of a fresh project ends saved
#   S2  the second Save As into the same folder with the pattern file read only ends with the save error: the popup says not saved
#   S3  the read only file kept its bytes (nothing half written)
#   S4  the folder writable again: the next Save As ends saved
#   P1  a synth patch the card does not take (an injected open failure of Projects/P1\0.patch and its .tmp, host_simcard.cpp) fails the Save As
#       too (finding 9: the Tracker+ and Mini copyWorkspacePatches returned true whatever happened, ProjectSave.cpp did not look)
#   P2  the patch file in the project folder kept its bytes, no .tmp or .bak is left
#   L1  the path guard (fileManagerDefs.h projectFolderFits, R2-23): a project folder of 203 characters (folder/name) still saves
#   L2  204 characters is refused: the .pti of a 31 character sample name would be cut at PATCH_SIZE (the guard counted 18 for it)
#   R1  the recent projects list after three Save As: the two before the open one
#   R2  a recents file cut to one byte reads as an empty list (R2-26: the __NOINIT list kept the entries of the previous read)
#   M0  project.mt is written through project.mt.tmp and a rename (review 2.1 r9, fileReplace.h): no .tmp or .bak left after a Workspace save
#   M1  a Workspace save whose project.mt.tmp the card refuses keeps the old project.mt (stock removed it first, then wrote it again)
#   M2  a replace cut between its two renames (project.mt gone, the old one at project.mt.bak) opens the old project at the next start
#   M3  the same for the Save As copy in the project folder: Open of a project whose project.mt is only at .bak opens it
#   S5  R2-11 streamed half: a streamed sample whose read the card cuts in the middle of the Save As copy (read fault past the pre-cache)
#       fails the save and says so (before the fix the stream was set up on the partial copy and the save ended as saved)
#   W0  the whole Workspace save (wsaveall: autosave, the save before an Open) of a fresh card writes the Init synth patches, no popup
#   W1  that save with an edited synth patch the card does not take (open fault on Workspace/0.patch and its .tmp) says the project is
#       not saved (finding 9 parity: Tracker+ and Mini used to drop the result of saveDirtyWorkspacePatches)
#   W2  a part whose Workspace patch and library Init patch the card does not open gets the built in Init, which the card does not
#       take either: the next Workspace save tries again and says the project is not saved (Tracker+ and Mini cleared that flag)
#   E2  the sample editor's Apply (seimport) of a fresh card writes the instrument, no popup
#   E3  that Apply with an instrument file the card does not take says the sample is not saved (the sample editor cleared it in silence)
#   X1-X7  the same failures must be DRAWN (pixels, not the popup state), see the X block below, through the real Sample Editor page too
#   E1  a save that fails on a screen that never showed it (the Song screen, a Workspace save the card refuses) says the project is not saved
#   B1  B2 (Tracker+ and Mini) a Workspace slot file left at its .bak comes back on the next start (slot .bak)
# The original Tracker sim by default, a Tracker+ or Mini sim (plus_smoke.sh, mini_smoke.sh) with UI_SHOT_BINARY NAME.
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
NCPU="$(sh "$HERE/../jobs.sh" n)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/save_fail.XXXXXX")"
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT
mkdir -p "$ROOT/build/ui-shot"
[ -n "${1:-}" ] && UI_SHOT_BIN="$1"
NAME="${2:-og}"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$NCPU" >"$ROOT/build/ui-shot.make.log" 2>&1 || { tail -30 "$ROOT/build/ui-shot.make.log"; exit 2; }
BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot/ui_shot}"

fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s %s\n' "$NAME" "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s %s\n      %s\n' "$NAME" "$1" "${2:-}"; }
expect() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "expected: $2
      got:      $3"; fi; }
ui() {
    rm -f "$WORK/poke" "$WORK/poke.out"
    UISHOT_POKE="$WORK/poke" SIM_CARD_FAULTS="${FAULTS:-}" ASAN_OPTIONS=detect_leaks=0 timeout "${UI_TIMEOUT:-150}" "$BIN" "$1" "$2" 2>"$WORK/err.txt" || { echo "ui_shot failed:"; tail -5 "$WORK/err.txt"; fails=$((fails+1)); }
    [ -f "$WORK/poke.out" ] && cat "$WORK/poke.out"
}
# "started S idle I status N": the projsave line without the time
saved() { grep '^projsave' <<<"$1" | sed -E 's/ after [0-9]+ ms//; s/ op [0-9]+\)/)/'; }
sha() { shasum "$1" 2>/dev/null | cut -c1-12; }

sd="$WORK/card"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; instr 48; dirty; wait 15000; projsave Projects S1; poke popuplines")"
expect "S1 the first Save As ends saved, no popup" "projsave Projects/S1 started 1 idle 1 (status 0)|popuplines none" "$(saved "$out")|$(grep '^popuplines' <<<"$out")"
pat="$(ls "$sd/Projects/S1/patterns/"*.mtp 2>/dev/null | head -1)"
[ -n "$pat" ] || fail "S1 the project has a pattern file" "none in $sd/Projects/S1/patterns"
before="$(sha "$pat")"
chmod a-w "$pat" "$sd/Projects/S1/patterns"
out="$(ui "$sd" "wait 500; projsave Projects S1; poke popuplines")"
expect "S2 the Save As with a read only pattern file says the project is not saved" "popuplines 'Project not saved' 'card error or file full'" "$(grep '^popuplines' <<<"$out")"
expect "S3 the read only pattern file kept its bytes" "$before" "$(sha "$pat")"
chmod u+w "$pat" "$sd/Projects/S1/patterns"
out="$(ui "$sd" "wait 500; projsave Projects S1; poke popuplines")"
expect "S4 writable again: the next Save As ends saved, no popup" "projsave Projects/S1 started 1 idle 1 (status 0)|popuplines none" "$(saved "$out")|$(grep '^popuplines' <<<"$out")"

sd="$WORK/patch"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; dirty; wait 15000; projsave Projects P1; poke popuplines")"
expect "P0 a fresh project saved with its synth patches, no popup" "present|popuplines none" "$([ -s "$sd/Projects/P1/0.patch" ] && echo present || echo absent)|$(grep '^popuplines' <<<"$out")"
before="$(sha "$sd/Projects/P1/0.patch")"
out="$(FAULTS='open=P1\0.patch' ui "$sd" "wait 500; projsave Projects P1; poke popuplines")"
expect "P1 the Save As with a patch the card refuses says the project is not saved" "popuplines 'Project not saved' 'card error or file full'" "$(grep '^popuplines' <<<"$out")"
expect "P2 the patch in the project folder kept its bytes, no .tmp or .bak left" "$before|" "$(sha "$sd/Projects/P1/0.patch")|$(ls "$sd/Projects/P1" | grep -E '\.(tmp|bak)$')"

# a folder of N characters under the card root: Projects/ and components of up to 40 characters
deep() { local n=$1 p="Projects" c; while [ ${#p} -lt "$n" ]; do c=$(( n - ${#p} - 1 )); [ $c -gt 40 ] && c=40; p="$p/$(printf 'd%.0s' $(seq 1 $c))"; done; printf '%s' "$p"; }
sd="$WORK/deep"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
D201="$(deep 201)"; D202="$(deep 202)"; mkdir -p "$sd/$D201" "$sd/$D202"
out="$(ui "$sd" "wait 500; saveproj $D201 N; saveproj $D202 N")"
expect "L1 folder and name of 203 characters: the save runs" "ok" "$(grep '^saveproj' <<<"$out" | sed -n 1p | awk '{print $2}')"
expect "L2 204 characters: refused, nothing written" "refused|absent" "$(grep '^saveproj' <<<"$out" | sed -n 2p | awk '{print $2}')|$([ -e "$sd/$D202/N" ] && echo present || echo absent)"

sd="$WORK/recents"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; projsave Projects A; projsave Projects B; projsave Projects C; poke recents; put Projects/recents x; poke recents")"
expect "R1 three Save As: the two before the open one are recent" "recents 2 'B' 'A'" "$(grep '^recents' <<<"$out" | sed -n 1p)"
expect "R2 a recents file of one byte: an empty list, nothing of the last read" "recents 0" "$(grep '^recents' <<<"$out" | sed -n 2p)"

sd="$WORK/mt"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; tempo 133; wsave; proj")"
expect "M0 the Workspace save wrote project.mt, no .tmp or .bak left" "proj tempo 133.0|" "$(grep '^proj ' <<<"$out")|$(ls "$sd/Workspace" | grep -E 'project\.mt\.(tmp|bak)$')"
before="$(sha "$sd/Workspace/project.mt")"
out="$(FAULTS='open=project.mt.tmp' ui "$sd" "wait 500; tempo 140; wsave")"
expect "M1 a project.mt.tmp the card refuses: the old project.mt kept its bytes, no .tmp left" "$before|" "$(sha "$sd/Workspace/project.mt")|$(ls "$sd/Workspace" | grep -E 'project\.mt\.tmp$')"
mv "$sd/Workspace/project.mt" "$sd/Workspace/project.mt.bak"
out="$(ui "$sd" "wait 500; proj")"
expect "M2 project.mt only at .bak (a cut replace): the Workspace opens the old project" "proj tempo 133.0" "$(grep '^proj ' <<<"$out")"
out="$(ui "$sd" "wait 500; tempo 127; projsave Projects M3")"
mv "$sd/Projects/M3/project.mt" "$sd/Projects/M3/project.mt.bak"
out="$(ui "$sd" "wait 500; tempo 90; openproj Projects M3; proj")"
expect "M3 Open of a project whose project.mt is only at .bak opens it" "openproj ok status 0|proj tempo 127.0" "$(grep '^openproj' <<<"$out")|$(grep '^proj ' <<<"$out")"
# M4 (Neon 3, review 2.1 1212): a pattern left only at its .bak by a cut replace comes back when the pattern is switched to (loadWorkspacePatternNow
#    tested exists() before the read that recovers, and cleared the pattern instead)
sd="$WORK/m4"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"; ui "$sd" "wait 500; setstep 0 0 60 0 0 0 0 0; dirty; pattern 2; wsave" >/dev/null
mv "$sd/Workspace/patterns/pattern_01.mtp" "$sd/Workspace/patterns/pattern_01.mtp.bak" 2>/dev/null
out="$(ui "$sd" "wait 500; pattern 1; step 0 0")"
expect "M4 a pattern only at .bak loads back on a pattern switch, the file is back at its name" "step 0 0 note 60|present" \
    "$(grep -m1 '^step 0 0' <<<"$out" | cut -d' ' -f1-5)|$([ -f "$sd/Workspace/patterns/pattern_01.mtp" ] && echo present || echo absent)"
sd="$WORK/mt"
out="$(FAULTS='open=project.mt.tmp' ui "$sd" "wait 500; tap Song; wait 400; tempo 141; wsave; wait 200; poke popuplines")"
expect "E1 a failed Workspace save on the Song screen says the project is not saved" "popuplines 'Project not saved' 'card error or file full'" "$(grep '^popuplines' <<<"$out")"

sd="$WORK/wpatch"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; wsaveall; poke popuplines")"
expect "W0 the whole Workspace save of a fresh card writes the synth patch, no popup" "wsaveall idle 1|present|popuplines none" "$(grep '^wsaveall' <<<"$out")|$([ -s "$sd/Workspace/0.patch" ] && echo present || echo absent)|$(grep '^popuplines' <<<"$out")"
rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(FAULTS='open=Workspace/0.patch' ui "$sd" "wait 500; patchdirty 0; wsaveall; poke popuplines")"
expect "W1 the whole Workspace save with an edited synth patch the card refuses says the project is not saved" "wsaveall idle 1|popuplines 'Project not saved' 'card error or file full'" "$(grep '^wsaveall' <<<"$out")|$(grep '^popuplines' <<<"$out")"

rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(FAULTS='open=Workspace/0.patch,open=Init.patch' ui "$sd" "wait 500; wsaveall; poke popuplines")"
expect "W2 an Init patch the card did not take at the load is written again by the next save, which says the project is not saved" "wsaveall idle 1|popuplines 'Project not saved' 'card error or file full'" "$(grep '^wsaveall' <<<"$out")|$(grep '^popuplines' <<<"$out")"

sd="$WORK/sample"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(ui "$sd" "wait 500; seimport 2 4000; poke popuplines")"
expect "E2 the sample editor's Apply writes the instrument, no popup" "seimport started 1 error 0|present|popuplines none" "$(grep '^seimport' <<<"$out")|$([ -s "$sd/Workspace/instruments/instrument_03.pti" ] && echo present || echo absent)|$(grep '^popuplines' <<<"$out")"
rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
out="$(FAULTS='open=instrument_03.pti' ui "$sd" "wait 500; seimport 2 4000; poke popuplines")"
expect "E3 the Apply with an instrument file the card refuses says the sample is not saved" "seimport started 1|popuplines 'Sample not saved' 'card error or file full'" "$(grep -o '^seimport started [01]' <<<"$out")|$(grep '^popuplines' <<<"$out")"

# X rows: the notice must be DRAWN, not only raised (review 2.1 r9 row 4 on the unit). popuplines reads the popup state, and the state said "Sample not
# saved" while no pixel of it ever reached the screen: the same pass of Interface::commonThingsUpdate that raised it took the file manager's progress
# box ("Importing sample...", "Saving...") down, and that is the same text control. px runs a script, shoots the frame 300 ms after its last command
# and again 12 s later when the notice has timed out: the two frames differ when the notice was on the screen.
#   X1  Save As the card does not finish (the S2 read only pattern file) draws the notice
#   X2  the sample editor's import (seimport) with an instrument file the card refuses draws it
#   X3  the real Sample Editor page: Apply, then leave the page with a card that refuses the instrument file (the open fault; a non-empty
#       directory at the name no longer fails the save: the new file is written to <file>.tmp and renamed over it)
#   X4  the same page with a full card (host_simcard.cpp write=: the file takes 20,000 B and no more, a short write as FatFs f_write answers it)
#   X5  X3, then the card takes the file again: the next leave writes the instrument and the page is not stuck (the file is a regular file)
#   B1  a start on a card that takes no write at all (the Workspace is empty, a new project cannot be written either) reaches the pattern
#       editor on the default project (r10: the start screen retried the new project for ever, the unit never reached the UI or the console)
#   B2  the first autosave of that unit draws the not saved notice
#   C1  a Workspace autosave the card refused on the Song screen (a screen that never clears a file manager error) leaves the file manager
#       idle, and the next autosave, once the card takes writes again, writes the project (r10: the error status stayed for good and every
#       later autosave was dropped in silence, the Workspace never got the change)
#   X8  the Sample Recorder's save whose file open the card refuses (recsave of a take, open fault on its wav) draws the notice too
#       (r10: RecordingSave::saveRecordedSound returned false and the caller had no popup of its own)
#   X6  the Sample Recorder's save (recsave) of a take the card stops taking half way (a full card) draws it
#   X7  the Song screen's Workspace save the card refuses draws it (no progress box there: this one was always drawn)
px() { rm -f "$WORK/pxA.png" "$WORK/pxB.png"; ui "$1" "$2; wait 300; shot $WORK/pxA.png; wait 12000; shot $WORK/pxB.png" >/dev/null
       if [ -s "$WORK/pxA.png" ] && ! cmp -s "$WORK/pxA.png" "$WORK/pxB.png"; then echo drawn; else echo none; fi; }
newcard() { sd="$WORK/$1"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"; }
ED='wait 500; sampletonehz 0 441 8000; instr 0; tap SampleEdit; wait 800; tap F8; wait 300; tap F6; wait 500; enc 5; wait 300; tap F8; wait 6000;'
newcard x1; ui "$sd" "wait 500; instr 48; dirty; wait 15000; projsave Projects S1" >/dev/null
pat="$(ls "$sd/Projects/S1/patterns/"*.mtp 2>/dev/null | head -1)"; chmod a-w "$pat" "$sd/Projects/S1/patterns"
expect "X1 the Save As with a read only pattern file draws the notice" drawn "$(px "$sd" "wait 500; projsave Projects S1")"
chmod u+w "$pat" "$sd/Projects/S1/patterns"
newcard x2; expect "X2 the sample import the card refuses draws the notice" drawn "$(FAULTS='open=instrument_03.pti' px "$sd" "wait 500; seimport 2 4000")"
newcard x3; expect "X3 Sample Editor, a card that refuses the instrument file: the notice is drawn" drawn \
    "$(px "$sd" "$ED cardfaults open=instrument_01.pti; tap Pattern")"
newcard x4; expect "X4 Sample Editor, a full card: the notice is drawn" drawn "$(FAULTS='write=instrument_01.pti@20000' px "$sd" "$ED tap Pattern")"
# X9 (r4 1212, poly-devround-210-r4-1212 finding 1): a growing edit the card cannot finish must not destroy the instrument file that is on the card.
#    Before the fix the Apply wrote the header and the sample into instrument_NN.pti in place, the full card cut it and the old copy was gone
#    (44,682 B became 90,112 B on the unit). The new file is written to <file>.tmp and takes the place of the old one only when complete.
#   X9a the first Apply of 4,000 frames writes the instrument
#   X9b a bigger Apply (40,000 frames) on a card that takes 20,000 B of the file: the sample is not saved, the old file kept its bytes and
#       size, no .tmp is left
#   X9c the card takes writes again: the next Apply writes the 40,000 frames (the file is bigger than the 20,000 B of the full card)
newcard x9; pti="$sd/Workspace/instruments/instrument_03.pti"
out="$(ui "$sd" "wait 500; seimport 2 4000")"
x9before="$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
expect "X9a the first Apply writes the instrument (header and 8,000 B of sample)" "error 0|yes" "$(grep -o 'error [01]' <<<"$out")|$([ "$(wc -c <"$pti" 2>/dev/null || echo 0)" -gt 8000 ] && echo yes || echo no)"
out="$(ui "$sd" "wait 500; cardfaults write=instrument_03.pti@20000; seimport 2 40000; poke popuplines")"
expect "X9b a growing Apply on a full card: not saved, the old instrument file kept its bytes and size, no .tmp left" \
    "popuplines 'Sample not saved' 'card error or file full'|$x9before|" \
    "$(grep '^popuplines' <<<"$out")|$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')|$(ls "$sd/Workspace/instruments" | grep -E '\.tmp$|\.bak$')"
out="$(ui "$sd" "wait 500; seimport 2 40000")"
expect "X9c the card takes writes again: the next Apply writes the whole sample" "yes|" \
    "$([ "$(wc -c <"$pti" 2>/dev/null || echo 0)" -gt 70000 ] && echo yes || echo no)|$(ls "$sd/Workspace/instruments" | grep -E '\.tmp$|\.bak$')"
newcard x5; ui "$sd" "$ED cardfaults open=instrument_01.pti; tap Pattern; wait 3000; cardfaults -; tap Pattern; wait 4000" >/dev/null
expect "X5 the card takes the file again: the next leave writes the instrument (a regular file, more than the 20,000 B of a full card)" "file|yes" \
    "$([ -f "$sd/Workspace/instruments/instrument_01.pti" ] && echo file || echo other)|$([ "$(wc -c <"$sd/Workspace/instruments/instrument_01.pti" 2>/dev/null || echo 0)" -gt 100000 ] && echo yes || echo no)"
newcard x6; expect "X6 the Sample Recorder save a full card cuts short draws the notice" drawn \
    "$(FAULTS='write=rtest@20000' px "$sd" "wait 500; tap SampleRec; wait 800; tap Rec; wait 800; poke recfill 40000; tap Rec; wait 800; poke recsave rtest 1")"
newcard x8; expect "X8 the Sample Recorder save the card refuses to open draws the notice" drawn \
    "$(FAULTS='open=rtest' px "$sd" "wait 500; tap SampleRec; wait 800; tap Rec; wait 800; poke recfill 40000; tap Rec; wait 800; poke recsave rtest 1")"
newcard b1; out="$(FAULTS='write=Workspace@0' UI_TIMEOUT=60 ui "$sd" "wait 3000; fm; proj")"
expect "B1 a start on a card that takes no write reaches the UI on the default project" "fm status 0 op 0|proj tempo 130.0" "$(grep -m1 '^fm status' <<<"$out")|$(grep -m1 '^proj tempo' <<<"$out")"
newcard b2; expect "B2 that unit's autosave draws the notice" drawn "$(FAULTS='write=Workspace@0' UI_TIMEOUT=90 px "$sd" "wait 3000; tempo 150; wait 10600")"
newcard c1; ui "$sd" "wait 500; tap Song; wait 400; tempo 133; wsave; wait 1500" >/dev/null
c0="$(cksum <"$sd/Workspace/project.mt")"
out="$(UI_TIMEOUT=90 ui "$sd" "wait 500; tap Song; wait 400; chmod 555 Workspace; tempo 150; wait 12000; fm; chmod 755 Workspace; wait 12000; fm")"; chmod 755 "$sd/Workspace" 2>/dev/null
expect "C1 the refused autosave leaves the file manager idle, the next one writes the project" "fm status 0 op 0|changed" \
    "$(grep -m1 '^fm status' <<<"$out")|$([ "$(cksum <"$sd/Workspace/project.mt")" != "$c0" ] && echo changed || echo same)"
newcard x7; ui "$sd" "wait 500; tap Song; wait 400; tempo 140; wsave; wait 1500" >/dev/null   # a first clean save seeds the card (as E1 has)
expect "X7 the Song screen Workspace save the card refuses draws the notice" drawn "$(FAULTS='open=project.mt.tmp' px "$sd" "wait 500; tap Song; wait 400; tempo 141; wsave")"

sd="$WORK/stream"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
ui "$sd" "wait 500; samplestereo 0 441 882 8000 save stream; instr 0; dirty; wait 8000" >/dev/null
out="$(ui "$sd" "wait 500; instrinfo 0; projsave Projects T1; poke popuplines")"
expect "S5 setup: instrument 1 streams and the first Save As ends saved" "stream 1|projsave Projects/T1 started 1 idle 1 (status 0)|popuplines none" "$(grep -m1 '^instrinfo 0 active' <<<"$out" | grep -o 'stream [01]')|$(saved "$out")|$(grep '^popuplines' <<<"$out")"
# open T1 back: the Workspace keeps a header only instrument_01.pti (392 B) and the sample streams from T1's own file, so the next
# Save As takes the streamed copy of ProjectSave::copyInstruments (a full Workspace file takes the plain copyFile)
out="$(ui "$sd" "wait 500; projopen Projects T1; wait 3000; instrinfo 0")"
expect "S5 setup: after Open the sample streams from the project file" "stream 1|392" "$(grep -m1 '^instrinfo 0 active' <<<"$out" | grep -o 'stream [01]')|$(wc -c <"$sd/Workspace/instruments/instrument_01.pti" | tr -d ' ')"
out="$(FAULTS="read=T1/instruments/${STREAM_PTI:-1 .pti}@300000" ui "$sd" "wait 500; instr 0; dirty; wait 3000; projsave Projects T2; poke popuplines")"
expect "S5 a streamed sample the card stops reading in the copy: the Save As says the project is not saved" "popuplines 'Project not saved' 'card error or file full'" "$(grep '^popuplines' <<<"$out")"

# Astra 02 (review 2.1 1212): the plain Save of an opened project whose sample streams from its own .pti, with only a pattern changed
#   S6  the instrument folder listing fails (list= rule, SdDir::createInstrumentsList kListError): the save says not saved and the
#       streamed .pti keeps its PCM (before the fix the list was dropped, the file removed and rewritten as a 392 B header)
#   S7  the next plain Save with the card well again ends saved and the .pti still holds the PCM
newcard s6; ui "$sd" "wait 500; samplestereo 0 441 882 8000 save stream; instr 0; dirty; wait 8000" >/dev/null
ui "$sd" "wait 500; projsave Projects T1" >/dev/null
pti="$(ls "$sd/Projects/T1/instruments/"*.pti 2>/dev/null | head -1)"
before="$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
out="$(ui "$sd" "wait 500; projopen Projects T1; wait 3000; instrinfo 0; cardfaults list=T1/instruments; dirty; tempo 141; projsave Projects T1; poke popuplines")"
expect "S6 a failed instrument listing in the Save: not saved, the streamed .pti kept its PCM" "stream 1|popuplines 'Project not saved' 'card error or file full'|$before" \
    "$(grep -m1 '^instrinfo 0 active' <<<"$out" | grep -o 'stream [01]')|$(grep '^popuplines' <<<"$out")|$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
out="$(ui "$sd" "wait 500; projopen Projects T1; wait 3000; dirty; tempo 142; projsave Projects T1; poke popuplines")"
expect "S7 the card well again: the plain Save ends saved, the .pti kept its PCM" "projsave Projects/T1 started 1 idle 1 (status 0)|popuplines none|$before" \
    "$(saved "$out")|$(grep '^popuplines' <<<"$out")|$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"

# Astra 01 (review 2.1 1212): an opened project whose instrument does not fit in the sample memory (a smaller pool, as a project of an
# older or bigger unit has) shows the slot empty, but the slot is not deleted
#   A1  the plain Save after that Open keeps the project .pti (before the fix the slot was taken as deleted and its file removed)
#   A2  the next boot loads the same Workspace, the slot still does not fit, and the Save still keeps the file
#   A3  an instrument the user deletes in that state is removed by the Save, as before
newcard a1; ui "$sd" "wait 500; samplestereo 0 441 882 8000 save gran; playmode 0 7; instr 0; dirty; wait 8000; projsave Projects A1" >/dev/null
pti="$(ls "$sd/Projects/A1/instruments/"*.pti 2>/dev/null | head -1)"
before="$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
out="$(ui "$sd" "wait 500; poolmax 300000; projopen Projects A1; wait 2000; instrinfo 0; dirty; tempo 141; projsave Projects A1; poke popuplines")"
expect "A1 a slot that does not fit at Open: shown empty, the Save keeps its project .pti" "active 0|projsave Projects/A1 started 1 idle 1 (status 0)|$before" \
    "$(grep -m1 '^instrinfo 0 active' <<<"$out" | grep -o 'active [01]')|$(saved "$out")|$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
out="$(ui "$sd" "wait 500; poolmax 300000; wsave; wait 1000; dirty; tempo 142; projsave Projects A1; poke popuplines")"
out="$(ui "$sd" "wait 500; poolmax 300000; dirty; tempo 143; projsave Projects A1; poke popuplines")"
expect "A2 the next boot with the same pool: the Save still keeps the project .pti" "projsave Projects/A1 started 1 idle 1 (status 0)|$before" "$(saved "$out")|$(sha "$pti")|$(wc -c <"$pti" 2>/dev/null | tr -d ' ')"
out="$(ui "$sd" "wait 500; poolmax 300000; projopen Projects A1; wait 2000; instrdel 0; wait 1000; dirty; tempo 144; projsave Projects A1; poke popuplines")"
expect "A3 the user deletes that slot: the Save removes its project .pti" "instrdel 0 started 1|projsave Projects/A1 started 1 idle 1 (status 0)|0" \
    "$(grep '^instrdel' <<<"$out")|$(saved "$out")|$(ls "$sd/Projects/A1/instruments/"*.pti 2>/dev/null | wc -l | tr -d ' ')"

# Tracker+ and Mini only (the original Tracker reads through OpenPatchStore, which recovers): a slot file of the Workspace left at its .bak
# by a replace cut short (fileReplace.h) is moved back before the closed lib opens it (Synth_patchfx_imx.inc). Before the fix the lib found
# no file, the slot dropped out of the Patch FX bank and the next save of the slot left the old .bak behind.
#   B1  slot 3 of the first synth part saved: the bank has it
#   B2  the slot file is only Workspace/0-3.patch.bak: the next start has slot 3 again, the file is back at its name, no .bak left
if [ "$NAME" != og ]; then
    sd="$WORK/slotbak"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    out="$(ui "$sd" "wait 500; instr 64; tap Params; wait 1500; poke slotfill 0 3 50; wait 300; poke slotstate 0")"
    expect "B1 slot 3 saved: the bank has it" "1" "$(grep '^slotstate part 0 ' <<<"$out" | tail -1 | awk '{print $7}' | cut -c4)"
    before="$(sha "$sd/Workspace/0-3.patch")"
    mv "$sd/Workspace/0-3.patch" "$sd/Workspace/0-3.patch.bak"
    out="$(ui "$sd" "wait 500; instr 64; tap Params; wait 1500; poke slotstate 0")"
    expect "B2 only 0-3.patch.bak: the bank has slot 3 again, the file is back, no .bak" "1|$before|" \
        "$(grep '^slotstate part 0 ' <<<"$out" | tail -1 | awk '{print $7}' | cut -c4)|$(sha "$sd/Workspace/0-3.patch")|$(ls "$sd/Workspace" | grep -E '\.bak$')"
fi

echo
if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
