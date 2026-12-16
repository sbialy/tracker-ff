#!/bin/bash
# groove_rows_sim.sh [PNG_DIR]
#
# The Groove column (F3) of the Track Settings page (synth-open/track_ui.cpp, the groove store is core/interface/configEditor/configMenu_groove.inc): one row per track, Off or a built-in preset
# (Triplet, Push, Drag, Skip, Humanize) or Custom (a groove of project.mtff that is no preset). Picking a preset writes it into a groove slot
# (grv.G of project.mtff) and points the track at it (track.N.grv). The slot: one that already holds the same table, else the highest empty
# slot no track points at. On the ui_shot host build of this tree.
#
# Sections:
#   K  keys: Master x4 (Track Settings), Down T, F3 picks the Groove column, enc V (the Project Settings Groove group is gone, this page is the only home)
#   S  save: the Workspace project.mtff has track.N.grv and grv.G for the picked preset, Off drops the track line and keeps the table
#   T  timing: MIDI note times of track 1 under each preset (same method as groove_sim.sh section G)
#   U  user lines: a project.mtff with a hand written grv line keeps it, the row shows Custom, a preset goes to another slot, Custom comes back
#   P  stale stamp: grv lines of a project.mtff whose mt stamp does not match project.mt still apply (track numbers never move)
#
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing of m)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"  # UI_SHOT_BIN: a prebuilt binary of this flavour, no make (run_tests)
PNG_DIR="${1:-}"
[ -n "$PNG_DIR" ] && mkdir -p "$PNG_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/groove_rows_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/$1" "$2" 2>"$WORK/$1.err"; }
shot() { [ -n "$PNG_DIR" ] && echo "shot $PNG_DIR/$1.png" || echo "wait 1"; }

# the Track Settings page: four Master taps from the Pattern editor, the page opens on the cursor track (row 0)
GROUP="tap Master; wait 500; tap Master; wait 500; tap Master; wait 500; tap Master; wait 700"
# pick TRACK VALUE (track 0 based, value 0 Off 1 Triplet 2 Push 3 Drag 4 Skip 5 Humanize 6 Custom): from the group's first row, back to it after
# one encoder event of V steps (the page applies every step at once, so a preset reached through detents would leave the table of the one it passed in a slot)
pick() { echo "tap Down $1; wait 100; tap F3; wait 200; enc $2; wait 100; tap Up $1; wait 100"; }
# back to the pattern: the Workspace autosave runs from there
LEAVE="tap Pattern; wait 800"
GL() { grep -E '^(track\.[0-9]+\.grv|grv\.)' "$WORK/$1/Workspace/project.mtff" 2>/dev/null | paste -sd'|' -; }

# ---------------------------------------------------------------------------------------------------------------- K / S
echo "-- K/S: the rows and the saved lines"
run k0 "wait 500; tap Pattern; wait 1000; $GROUP; $(shot groove-rows); $(pick 2 1); $(shot groove-triplet); grv; grv 16; $LEAVE; dirty; wait 8000" > "$WORK/k0.out"
expect "K0 Track 3 = Triplet points track 3 at slot 16" "grv 0 0 16 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv 0' "$WORK/k0.out")"
expect "K1 slot 16 holds the Triplet table (64 32 pairs)" "grv 16 64 32 64 32 64 32 64 32 64 32 64 32 64 32 64 32" "$(grep '^grv 16' "$WORK/k0.out")"
expect "S0 the Workspace project.mtff carries the track and groove lines" "track.3.grv 16|grv.16 40204020402040204020402040204020" "$(GL k0)"
run k1 "wait 500; tap Pattern; wait 1000; $GROUP; $(pick 0 2); $(pick 1 2); $(pick 4 3); $(pick 5 4); $(pick 6 5); grv; $LEAVE; dirty; wait 8000" > "$WORK/k1.out"
expect "K2 two tracks on Push share one slot, Drag Skip Humanize take the next free slots down" "grv 16 16 0 0 15 14 13 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/k1.out" | head -1)"
EXP="$(printf '%s\n' 'track.1.grv 16' 'track.2.grv 16' 'track.5.grv 15' 'track.6.grv 14' 'track.7.grv 13' 'grv.13 30322e312f332d31302f322e31302f30' \
    'grv.14 40404000404040004040400040404000' 'grv.15 342c342c342c342c342c342c342c342c' 'grv.16 2c342c342c342c342c342c342c342c34' | LC_ALL=C sort | paste -sd'|' -)"
expect "S1 the saved lines of K2 (Push 2c34, Drag 342c, Skip 404040 00, Humanize)" "$EXP" "$(GL k1 | tr '|' '\n' | LC_ALL=C sort | paste -sd'|' -)"
sums="$(grep -o '^grv\.[0-9]* [0-9a-f]*' "$WORK/k1/Workspace/project.mtff" | python3 -I -c 'import sys; print(" ".join(str(sum(bytes.fromhex(l.split()[1]))) for l in sys.stdin))')"
expect "S2 every saved groove sums to 768 uSteps (16 plain steps)" "768 768 768 768" "$sums"
run k1 "wait 500; $GROUP; $(pick 0 -2); grv; $LEAVE; dirty; wait 8000" > "$WORK/k1b.out"
expect "S3 Off on track 1: its line goes, track 2 stays on Push, the table stays" "track.2.grv 16|grv.16 2c342c342c342c342c342c342c342c34" "$(GL k1 | grep -o 'track.2.grv 16\|grv.16 [0-9a-f]*' | paste -sd'|' -)"
expect "S4 track 1 has no line any more" "0" "$(grep -c '^track\.1\.grv' "$WORK/k1/Workspace/project.mtff")"
run k1 "wait 500; grv" > "$WORK/k1c.out"
expect "S5 after a power cycle the picks are back" "grv 0 16 0 0 15 14 13 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/k1c.out" | head -1)"
run k1 "wait 500; $GROUP; wait 300; $(shot groove-rows-set)" > /dev/null
expect "S6 the rows show the store on the next open (screen shot taken)" "ok" "$( [ -z "$PNG_DIR" ] || [ -s "$PNG_DIR/groove-rows-set.png" ] && echo ok || echo missing)"

# ---------------------------------------------------------------------------------------------------------------- T
echo "-- T: timing of track 1 under each preset (MIDI note times, percent of a step late against the plain run)"
NOTES=""; for i in 0 1 2 3 4 5 6 7; do NOTES="$NOTES setstep 0 $i $((60+i)) 63 0 0 0 0;"; done
PLAY="tap Play; wait 1500; tap Play; wait 300"
times() { run "$1" "audio 1; wait 500; tap Pattern; wait 1000; $NOTES $2 tap Pattern; wait 800; midilog 1; $PLAY" | grep '^midi on' | awk '{printf "%s=%s ", $3, $8} END {print ""}'; }
delays() {
    local a b
    a="$(times "$1" "$2")"; b="$(times "${1}ref" "")"
    python3 -I - "$a" "$b" <<'EOF'
import sys
def parse(s):
    d = {}
    for kv in s.split():
        n, t = kv.split("=")
        d.setdefault(int(n), float(t))
    return d
a, r = parse(sys.argv[1]), parse(sys.argv[2])
steps = sorted(r)
period = (r[steps[6]] - r[steps[0]]) / 6.0
a0, r0 = a[steps[0]], r[steps[0]]   # from the first note: the groove runs spend more script time before Play
print(" ".join(("%d" % round(((a[n] - a0) - (r[n] - r0)) / period * 100)) if n in a else "x" for n in steps))
EOF
}
near() {
    python3 -I - "$1" "$2" <<'EOF'
import sys
e, g = sys.argv[1].split(), sys.argv[2].split()
ok = len(e) == len(g) and e and all((x == "x" and y == "x") or (x != "x" and y != "x" and abs(int(x) - int(y)) <= 4) for x, y in zip(e, g))
print("ok" if ok else "off")
EOF
}
expectnear() { checks=$((checks+1)); local r; r="$(near "$2" "$3")"; if [ "$r" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s (+-4, x = not played)\n      got:      %s\n' "$1" "$2" "$3"; fi; }
expectnear "T1 Triplet: odd steps a third of a step late (64/32)" "0 33 0 33 0 33 0 33" "$(delays t1 "$GROUP; $(pick 0 1)")"
expectnear "T2 Push: odd steps 8 percent early (44/52)" "0 -8 0 -8 0 -8 0 -8" "$(delays t2 "$GROUP; $(pick 0 2)")"
expectnear "T3 Drag: odd steps 8 percent late (52/44)" "0 8 0 8 0 8 0 8" "$(delays t3 "$GROUP; $(pick 0 3)")"
expectnear "T4 Skip: steps 4 and 8 are not played, three steps fill the beat (0 +33 +67)" "0 33 67 x 0 33 67 x" "$(delays t4 "$GROUP; $(pick 0 4)")"
expectnear "T5 Humanize: the 16 step shape (cumulative 0 0 4 0 2 0 6 0)" "0 0 4 0 2 0 6 0" "$(delays t5 "$GROUP; $(pick 0 5)")"
expectnear "T6 Off after a preset plays plain" "0 0 0 0 0 0 0 0" "$(delays t6 "$GROUP; $(pick 0 1); $(pick 0 -1)")"

# ---------------------------------------------------------------------------------------------------------------- U
echo "-- U: a user's own grv lines are kept"
run u0 "wait 300" > /dev/null
MT="$(grep '^mt ' "$WORK/u0/Workspace/project.mtff" 2>/dev/null || true)"
printf 'tffproj 1\n%s\ntrack.1.grv 1\ngrv.1 50105010501050105010501050105010\n' "$MT" > "$WORK/u0/Workspace/project.mtff"
run u0 "wait 500; $GROUP; $(shot groove-custom); grv; $(pick 0 -5); $(pick 1 1); grv; $LEAVE; dirty; wait 8000" > "$WORK/u0.out"
expect "U0 the hand written groove 1 loads (track 1 on slot 1)" "grv 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u0.out" | head -1)"
expect "U1 Custom to Triplet (enc -5) on track 1 and Triplet on track 2: both on slot 16, slot 1 kept" "grv 16 16 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u0.out" | sed -n 2p)"
expect "U2 the saved file keeps grv.1 as written" "1" "$(grep -c '^grv\.1 50105010501050105010501050105010$' "$WORK/u0/Workspace/project.mtff")"
run u0 "wait 500; $GROUP; $(pick 0 5); grv" > "$WORK/u1.out"
expect "U3 on a later visit track 1 has no own groove to go back to: Custom (enc +5 from Triplet) does not apply, the track stays on Triplet" "grv 16 16 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u1.out" | head -1)"
run u2 "wait 300" > /dev/null
MT="$(grep '^mt ' "$WORK/u2/Workspace/project.mtff" 2>/dev/null || true)"
printf 'tffproj 1\n%s\ntrack.1.grv 1\ngrv.1 50105010501050105010501050105010\n' "$MT" > "$WORK/u2/Workspace/project.mtff"
run u2 "wait 500; $GROUP; $(pick 0 -5); $(pick 1 1); grv; $(pick 0 5); $(pick 1 5); grv" > "$WORK/u2.out"
expect "U4a Custom to Triplet (track 1) and Off to Triplet (track 2): both on slot 16" "grv 16 16 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u2.out" | sed -n 1p)"
expect "U4b the page remembers the user's slot: track 1 steps back to Custom (+5) and is on its own groove 1 again" "grv 1 16 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u2.out" | sed -n 2p)"
expect "U4c negative control: track 2 never was on a Custom groove, +5 does not apply and it stays on Triplet (slot 16)" "16" "$(grep '^grv ' "$WORK/u2.out" | sed -n 2p | awk '{print $3}')"
run u3 "wait 300" > /dev/null
MT="$(grep '^mt ' "$WORK/u3/Workspace/project.mtff" 2>/dev/null || true)"
printf 'tffproj 1\n%s\ntrack.1.grv 1\ngrv.1 50105010501050105010501050105010\n' "$MT" > "$WORK/u3/Workspace/project.mtff"
run u3 "wait 500; $GROUP; $(pick 0 -6); grv; $(pick 0 6); grv" > "$WORK/u3.out"
expect "U4d Custom to Off clears the pick, and Off to Custom (+6) goes back to groove 1" "grv 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0|grv 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv ' "$WORK/u3.out" | sed -n 1,2p | paste -sd'|' -)"

# ---------------------------------------------------------------------------------------------------------------- P
echo "-- P: a stale project.mt stamp"
run p0 "wait 300" > /dev/null
printf 'tffproj 1\nmt 12345678 2324\ntrack.2.grv 16\ngrv.16 40204020402040204020402040204020\n' > "$WORK/p0/Workspace/project.mtff"
run p0 "wait 500; grv; grv 16; $GROUP; $(shot groove-stale)" > "$WORK/p0.out"
expect "P0 stale stamp: track.2.grv applies" "grv 0 16 0 0 0 0 0 0 0 0 0 0 0 0 0 0" "$(grep '^grv 0' "$WORK/p0.out")"
expect "P1 stale stamp: grv.16 applies" "grv 16 64 32 64 32 64 32 64 32 64 32 64 32 64 32 64 32" "$(grep '^grv 16' "$WORK/p0.out")"
expect "P2 the host.txt status says the settings applied, nothing parked" "1|0" "$(grep -c 'changed outside FF, settings applied' "$WORK/p0/Plugins/host.txt" 2>/dev/null)|$(grep -c 'parked' "$WORK/p0/Plugins/host.txt" 2>/dev/null)"

echo
if [ "$fails" = 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; fi
echo "RESULT: RED ($fails failing of $checks)"; exit 1
