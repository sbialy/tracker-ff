#!/bin/bash
# grv_sim.sh
#
# Groove tables (m8g-groove, core/source/groove_format.h, mtSequencer_groove.inc): 16 grooves of 16 entries, the length of a step in 48ths of a
# step, a groove per track (mtff track.N.grv) and the GRV step FX (id 56). On the real UI and sequencer code (ui_shot) on the Mac, host only.
# The MIDI log method of snap_fx_sim.sh: "midilog 1" prints every note sent, with the audio time t in ms. A step note N is sent as MIDI note N + 24
# on MIDI instrument 48. At the default tempo a step is 115.4 ms, an entry unit 2.40 ms. "grv G e0 .. e15" fills groove G, "grvsel T G" picks it
# for track T, "grvfx" prints the latch and the step length of every track.
# Rules: no groove (none selected, or an empty groove) plays exactly as without the feature, a groove moves the next step by its entry,
# 0 skips a step without time, the GRV FX switches the groove from its step on and the latch ends with the pass, the old per track swing
# (groove T V) is untouched. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
BUILD="$ROOT/build/ui-shot${SAN:+-san}"
BIN="${UI_SHOT_BIN:-$BUILD/ui_shot}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/grv_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$BUILD"
[ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$BUILD.make.log" 2>&1 || { tail -30 "$BUILD.make.log"; exit 2; }

GRV=56
fails=0; checks=0
expect() { checks=$((checks+1)); if [ "$2" = "$3" ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      expected: %s\n      got:      %s\n' "$1" "$2" "$3"; fi; }
run() { ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$WORK/$1" "wait 500; $2" 2>"$WORK/$1.err"; }
# note numbers in play order, and the onset times in ms relative to the first note, rounded to 10 ms bins of 2.4: "N@T N@T"
onsets() { grep '^midi on' | awk '{ if (n == 0) t0 = $8; printf "%s%s@%d", (n++ ? " " : ""), $3, int(($8 - t0) + 0.5) }'; }
# every onset within TOL ms of the expected list ("N@T N@T"): prints "ok" or the two lists
near() { awk -v ex="$2" -v tol="${3:-4}" 'BEGIN { n = split(ex, e, " "); tol += 0 } { m = split($0, g, " ") } END { ok = (m == n); for (i = 1; ok && i <= n; i++) { split(e[i], a, "@"); split(g[i], b, "@"); if (a[1] != b[1] || (b[2] + 0) < (a[2] + 0) - tol || (b[2] + 0) > (a[2] + 0) + tol) ok = 0 } print ok ? "ok" : "no" }' <<<"$1"; }
chk() { r=$(near "$2" "$3" "${4:-4}"); if [ "$r" = ok ]; then expect "$1" ok ok; else expect "$1" "$3" "$2"; fi; }
PLAY() { echo "audio 1; midilog 1; tap Play; wait $1; tap Play; wait 200; midilog 0"; }
# steps 0..3 of track 0 with notes 50 52 53 55 on MIDI instrument 48, optional GRV FX value $1 on step 0
S4() { echo "instr 48; setstep 0 0 50 48 ${1:+$GRV $1} 0 0; setstep 0 1 52 48 0 0 0 0; setstep 0 2 53 48 0 0 0 0; setstep 0 3 55 48 0 0 0 0"; }
first4() { head -4; }

# 1. no groove: the plain grid, 115.7 ms a step
out=$(run plain "$(S4); $(PLAY 700)")
chk "no groove: four steps on the 116 ms grid" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@116 77@232 79@348" 5

# 2. an empty groove selected (and a filled one that no track uses) changes nothing
out=$(run empty "$(S4); grv 2 48 48 48 48 48 48 48 48 48 48 48 48 48 48 48 48; grvsel 0 5; $(PLAY 700)")
chk "empty groove 5 selected, groove 2 unused: the plain grid" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@116 77@232 79@348" 5

# 3. shuffle 64 32 64 32 ...: the odd step starts 64 / 48 of a step after the even one
SH="64 32 64 32 64 32 64 32 64 32 64 32 64 32 64 32"
out=$(run shuf "$(S4); grv 1 $SH; grvsel 0 1; $(PLAY 700)")
chk "groove 1 = 64 32: steps at 0, 154, 232, 386 ms" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@154 77@232 79@386" 5

# 4. 0 skips a step without time: 48 0 48 48 -> step 1 never plays, step 2 follows step 0 at once
out=$(run skip "$(S4); grv 3 48 0 48 48 48 48 48 48 48 48 48 48 48 48 48 48; grvsel 0 3; $(PLAY 700)")
chk "groove 3 = 48 0 48 48: step 1 skipped, 74 77 79 at 0, 116, 232 ms" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 77@116 79@232" 5

# 5. a long step: 96 48 48 48 -> the second note a whole two steps late
out=$(run longs "$(S4); grv 4 96 48 48 48 48 48 48 48 48 48 48 48 48 48 48 48; grvsel 0 4; $(PLAY 800)")
chk "groove 4 = 96 48 ..: second note at 232 ms" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@232 77@348 79@464" 5

# 6. the GRV step FX: value 1 on step 0 picks groove 1 from that step (its own length too), 0 turns it off again on step 2
out=$(run fx "grv 1 $SH; $(S4 1); setstep 0 2 53 48 $GRV 0 0 0; $(PLAY 700)")
chk "GRV 1 on step 0, GRV 0 on step 2: 74@0 76@154 77@232 (step 2 plain) 79@348" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@154 77@232 79@348" 5
out=$(run fxlatch "grv 1 $SH; $(S4 1); $(PLAY 700); grvfx")
expect "the latch ends with Stop: every track back on the project setting (255)" "grvfx 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48 255/48" "$(grep '^grvfx' <<<"$out" | sed 's#/[0-9]*#/48#g; s#^\(grvfx\) \(.*\)#\1 \2#' | sed 's#255/48#255/48#g')"

# 7. the GRV FX with the groove empty plays plain
out=$(run fxempty "$(S4 9); $(PLAY 700)")
chk "GRV 9 on an empty groove: the plain grid" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@116 77@232 79@348" 5

# 8. the old per track swing is untouched: groove 50 delays the odd steps by half a step (m8g-groove adds no change when no groove table is set)
out=$(run swing "$(S4); groove 0 50; $(PLAY 700)")
chk "swing 50 on track 0, no groove table: 74 at 0, 76 at 174, 77 at 232, 79 at 406" "$(first4 <<<"$(onsets <<<"$out" | tr ' ' '\n')" | tr '\n' ' ' | sed 's/ $//')" "74@0 76@174 77@232 79@406" 5
out2=$(run swing2 "$(S4); groove 0 50; grv 6 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; $(PLAY 700)")
expect "a filled groove nobody selected leaves the swing run identical" "$(onsets <<<"$out")" "$(onsets <<<"$out2")"

# 9. a groove on one track does not touch another: track 1 keeps the grid
out=$(run twotr "$(S4); setstep 1 0 60 49 0 0 0 0; setstep 1 1 62 49 0 0 0 0; grv 1 $SH; grvsel 0 1; $(PLAY 700)")
chk "track 1 (channel 2) stays plain: 84 and 86 116 ms apart" "$(grep '^midi on' <<<"$out" | awk '$6 == 2 && n < 2 { if (n == 0) t0 = $8; printf "%s%s@%d", (n++ ? " " : ""), $3, int($8 - t0 + 0.5) }')" "84@0 86@116" 5

echo
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; exit 0; else echo "RESULT: RED ($fails failing of $checks)"; exit 1; fi
