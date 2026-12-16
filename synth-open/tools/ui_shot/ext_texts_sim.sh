#!/bin/bash
# ext_texts_sim.sh: the text tenant of /Plugins/Ext/extras.plg (ext_abi.h EXT_SUB_TEXTS, core/source/extrasTexts.h) on the ui_shot host.
# EXT_BIN is the EXTHOOKS=1 binary (the release flavour: the random name tables, the FX descriptions, the credits and the long Config help reached
# through ext_hooks.texts, the real loader rules on a staged card), PLAIN_BIN is the plain sim (the same data resident, as on Tracker+ and Mini).
# The `texts` command of ui_shot_main.cpp asks for a random name (a new project's name), the description of FX 1, the Notes layout help and opens
# the credits page. Rows:
#   X1  extras.plg present (a 52 KB stand-in of the real file's size): a random word name, the FX description, the help and the credits, the hook is set
#   X2  no extras.plg: a plain name, no FX description, blank help, the credits fallback page, the hook stays null, no crash
#   X3  a round 1 extras.plg (no sub-slot table): refused, the same as X2
#   X4  the resident data (plain sim) gives the very name, texts and credits page the module gave in X1
#   X5  the credits page with the file is not the page without it
# Prints the first ask's wall time (the file load in the sim: read and rules, not the unit's SD time). "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
EXT_BIN="${EXT_BIN:-$ROOT/build/ui-shot-ext/ui_shot}"
PLAIN_BIN="${PLAIN_BIN:-$ROOT/build/ui-shot/ui_shot}"
[ -x "$EXT_BIN" ] && [ -x "$PLAIN_BIN" ] || { echo "needs EXT_BIN (EXTHOOKS=1) and PLAIN_BIN ui_shot binaries"; exit 2; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/ext_texts.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
fails=0; checks=0
pass() { checks=$((checks+1)); printf 'ok    %s\n' "$1"; }
fail() { checks=$((checks+1)); fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "${2:-}"; }
# (the card file is extras-abi3.plg, the file of the extras ABI (no image id in it))
# the stand-in file of make_host_module.py with the size of the real extras.plg: 52,000 B of text in one sub-slot (a copy of the script run from
# its own folder, its table patched, never written into the tree)
sed -e 's/text, data, bss = 512, 64, 128/text, data, bss = 52000, 64, 128/' -e 's/subs = \[(0, 1024)\] + \[(1024, 0)\] \* 5/subs = [(0, 52224)] + [(52224, 0)] * 5/' \
    -e 's/region, 1024) + b"".join/region, 52224) + b"".join/' "$HERE/../modit/make_host_module.py" > "$HERE/../modit/_ext_texts_big.py"
python3 -I "$HERE/../modit/_ext_texts_big.py" "$WORK/big.plg"; rc=$?
rm -f "$HERE/../modit/_ext_texts_big.py"
[ "$rc" = 0 ] || { echo "stand-in file failed"; exit 2; }
python3 -I "$HERE/../modit/make_host_module.py" "$WORK/round1.plg" --no-table
# card NAME [FILE | none]
card() { local sd="$WORK/$1"; mkdir -p "$sd"; if [ "$2" != none ]; then mkdir -p "$sd/Plugins/Ext"; cp "$2" "$sd/Plugins/Ext/extras-abi3.plg"; fi; echo "$sd"; }   # the sim image id is 0: its file name
runsim() { ASAN_OPTIONS=detect_leaks=0 "$1" "$2" "wait 500; tap Config; wait 800; texts; shot $3" 2>&1 | grep -E '^texts '; }
expect() { if grep -qE "$2" <<<"$3"; then pass "$1"; else fail "$1" "got: $(tr '\n' '|' <<<"$3")"; fi; }

o1=$(runsim "$EXT_BIN" "$(card x1 "$WORK/big.plg")" "$WORK/x1.png")
expect "X1 extras.plg: random name, FX description, help and credits from the module" "^texts name '[a-z]+[ -][a-z]+' first [0-9.]+ ms fx 1 help 1 credits [1-9][0-9]* hook set$" "$o1"
o2=$(runsim "$EXT_BIN" "$(card x2 none)" "$WORK/x2.png")
expect "X2 no extras.plg: plain name, no FX description, blank help, no credits blob, hook null" "^texts name 'Untitled' first [0-9.]+ ms fx 0 help 0 credits 0 hook null$" "$o2"
o3=$(runsim "$EXT_BIN" "$(card x3 "$WORK/round1.plg")" "$WORK/x3.png")
expect "X3 round 1 extras.plg: refused, the same as no file" "^texts name 'Untitled' first [0-9.]+ ms fx 0 help 0 credits 0 hook null$" "$o3"
o4=$(runsim "$PLAIN_BIN" "$(card x4 none)" "$WORK/x4.png")
expect "X4 resident data (plain sim): the texts are there" "^texts name '[a-z]+[ -][a-z]+' first [0-9.]+ ms fx 1 help 1 credits [1-9][0-9]* hook resident$" "$o4"
n1=$(sed -n "s/^texts name '\([^']*\)'.*/\1/p" <<<"$o1"); n4=$(sed -n "s/^texts name '\([^']*\)'.*/\1/p" <<<"$o4")
c1=$(sed -n 's/.* credits \([0-9]*\) .*/\1/p' <<<"$o1"); c4=$(sed -n 's/.* credits \([0-9]*\) .*/\1/p' <<<"$o4")
if [ -n "$n1" ] && [ "$n1" = "$n4" ] && [ "$c1" = "$c4" ]; then pass "X4 module and resident data give the same name ($n1) and credits size ($c1 B)"; else fail "X4 same data" "module '$n1' $c1, resident '$n4' $c4"; fi
# X6 to X9: the Liberation Sans font set and the Whiteout and Anniversary themes are in the text tenant. disp = the background of the theme the display uses (default 000000, Whiteout 4b4b4b, Anniversary 000000 but its own colours: compared with the resident run)
runft() { ASAN_OPTIONS=detect_leaks=0 "$1" "$2" "wait 500; tap Config; wait 800; font 1; theme 1; theme 2; theme 0; font 0" 2>&1 | grep -E '^(font|theme) '; }
f1=$(runft "$EXT_BIN" "$(card x6 "$WORK/big.plg")"); f2=$(runft "$EXT_BIN" "$(card x7 none)"); f4=$(runft "$PLAIN_BIN" "$(card x8 none)")
if grep -q '^font 1 ok 1 current 1' <<<"$f1" && grep -q '^theme 1 ok 1 current 1 .*disp 4b4b4b' <<<"$f1" && grep -q '^theme 2 ok 1 current 2 ' <<<"$f1"; then pass "X6 extras.plg: Font 2, Whiteout and Anniversary apply"; else fail "X6 with the file" "$(tr '\n' '|' <<<"$f1")"; fi
if grep -q '^font 1 ok 0 current 0' <<<"$f2" && grep -q '^theme 1 ok 0 current 0 ' <<<"$f2" && grep -q '^theme 2 ok 0 current 0 ' <<<"$f2" && grep -q 'disp 000000' <<<"$(grep '^theme 1' <<<"$f2")"; then pass "X7 no extras.plg: Font 2 and the two themes fall back (Roboto Mono, default theme), no crash"; else fail "X7 without the file" "$(tr '\n' '|' <<<"$f2")"; fi
if grep -q '^font 1 ok 1 current 1' <<<"$f4" && grep -q '^theme 1 ok 1 current 1 .*disp 4b4b4b' <<<"$f4"; then pass "X8 resident data (plain sim): Font 2 and Whiteout apply"; else fail "X8 plain sim" "$(tr '\n' '|' <<<"$f4")"; fi
if [ -f "$WORK/x1.png" ] && [ -f "$WORK/x2.png" ] && ! cmp -s "$WORK/x1.png" "$WORK/x2.png"; then pass "X5 the credits page differs with and without the file"; else fail "X5 credits page" "x1.png and x2.png missing or equal"; fi
printf 'first ask (the extras.plg load in the sim): %s\n' "$(sed -n 's/.* first \([0-9.]*\) ms.*/\1 ms/p' <<<"$o1") with the file, $(sed -n 's/.* first \([0-9.]*\) ms.*/\1 ms/p' <<<"$o2") without"
[ -n "${KEEP:-}" ] && cp "$WORK"/*.png "$KEEP"/ 2>/dev/null

if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
