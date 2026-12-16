#!/bin/bash
# fx_microtune_sim.sh
#
# Micro-tune step FX (M) on synth parts and MIDI tracks, ported from z3phyr2 99e90c98 + 579e2976 (the half range and the bend reset in endAllFx).
# Real sequencer, real player code, plain ui_shot on the Mac, host only. Pitch = zero crossings of the master blocks ("audiostat lrdump"), as in
# microtune_synth_sim.sh. FX id 34 (Micro-tune), value 0..198 with 99 = no detune.
#   F1  ACD on synth part 1: M 198 over M 99 is +1 semitone, the sample domain's fine tune at +100. The original's open parts have a 1 st wheel
#       (full range), Tracker+ and Mini a 2 st wheel (half range, z3phyr2 99e90c98): the same pitch on all three (run on PLUS and MINI with
#       microtune_p3_imx_sim.sh PLUS fx_microtune_sim.sh). The CHIP plugin engine on the bridge builds is fx_microtune_chip_sim.sh
#   F3  M 0 is -1 semitone (the other end)
#   F4  the bend does not stick: a pattern played with M 198, stopped, then the same note without the FX plays at its own pitch
#   F5  MIDI track: M 198 / M 0 send pitch bend +-4000 (unchanged), the stop after an M FX bend sends bend 0 on the bent channel only
# Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
SAN="${SAN:-}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/fx_microtune_sim.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
if [ -z "${BIN:-}" ]; then
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot${SAN:+-san}/ui_shot}"
    [ -n "${UI_SHOT_BIN:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" ${SAN:+SAN=$SAN} >"$WORK/make.log" 2>&1 || { tail -30 "$WORK/make.log"; exit 2; }
fi
[ -x "$BIN" ] || { echo "fx_microtune_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "$HERE/ui_shot_fresh.sh"; ui_shot_fresh "$BIN" "$ROOT"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
fails=0; checks=0
check() { checks=$((checks+1)); if [ "$2" = ok ]; then printf 'ok    %s\n' "$1"; else fails=$((fails+1)); printf 'FAIL  %s\n      %s\n' "$1" "$2"; fi; }
near() { awk -v a="$1" -v b="$2" -v tol="${3:-0.01}" 'BEGIN {d = a - b; if (d < 0) d = -d; exit !(b > 0 && d <= b * tol)}'; }
M=34
# play NAME "setup" "first pass script (before the measured pass)" "step script of the measured pass" -> $WORK/NAME.lr
play() {
    local sd="$WORK/$1"; rm -rf "$sd"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; $2 audio 1; $3 $4 audiostat 1; tap Play; wait 600; tap Play; audiostat 0; audiostat lrdump" \
        2>"$WORK/$1.err" >"$WORK/$1.raw"
    grep -E '^lr ' "$WORK/$1.raw" >"$WORK/$1.lr"
}
hz() { awk '$4 > 300 {v++; if (v > 5) {z += $8; n++}} END {printf "%.2f", n ? z / 2 / (n * 128 / 44117.647) : 0}' "$WORK/$1.lr"; }
ratio() { awk -v a="$(hz "$1")" -v b="$(hz "$2")" 'BEGIN {printf "%.4f", (a > 0) ? b / a : 0}'; }
SYN="instr 64; poke voicecount 0 1;"
st() { echo "setstep 0 0 60 $1 $M $2 0 0;"; }
nofx() { echo "setstep 0 0 60 $1 0 0 0 0;"; }
play f1-ref "$SYN" "" "$(nofx 64)"; play f1-up "$SYN" "" "$(st 64 198)"; play f3-dn "$SYN" "" "$(st 64 0)"
# PLAT (PLUS or MINI, set by microtune_p3_imx_sim.sh): the plain Tracker+ / Mini sim keeps the OPEN synth stack with its 1 st wheel (no closed lib,
# only the plus pin with BRIDGE=1 has the stock 2 st wheel), so the halved M range reads +-0.5 st there. The device value is +-1 st on the 2 st wheel
# (synthPlayRouter.cpp kLibBendSemis). The OG's range is the full one on its 1 st wheel
if [ -n "${PLAT:-}" ]; then st_up=0.5; else st_up=1; fi
semi=$(awk -v s=$st_up 'BEGIN {printf "%.4f", 2 ^ (s / 12)}'); semid=$(awk -v s=$st_up 'BEGIN {printf "%.4f", 2 ^ (-s / 12)}')
r1=$(ratio f1-ref f1-up); r3=$(ratio f1-ref f3-dn)
if near "$r1" "$semi" 0.012; then check "F1 synth part: M 198 is +1 semitone ($r1, want $semi)" ok; else check "F1 synth part M 198" "want $semi got $r1 ($(hz f1-ref) Hz -> $(hz f1-up) Hz)"; fi
if near "$r3" "$semid" 0.012; then check "F3 synth part: M 0 is -1 semitone ($r3, want $semid)" ok; else check "F3 synth part M 0" "want $semid got $r3"; fi
# F4: M 198 pattern, stop, the same note without the FX
play f4 "$SYN" "$(st 64 198) tap Play; wait 300; tap Play; wait 200;" "$(nofx 64)"
r4=$(ratio f1-ref f4)
if near "$r4" 1.0 0.01; then check "F4 after a pattern with M 198 the plain note plays at its own pitch ($r4)" ok; else check "F4 bend does not stick" "ratio to the reference $r4"; fi
# F5: MIDI track (instrument 48)
mid="$WORK/mid"; rm -rf "$mid"
"$BIN" "$mid" "wait 500; instr 48; audio 1; midilog 1; setstep 0 0 48 48 $M 198 0 0; tap Play; wait 300; tap Play; wait 100; setstep 0 0 48 48 $M 0 0 0; tap Play; wait 300; tap Play; wait 100; midilog 0" >"$WORK/mid.out" 2>"$WORK/mid.err"
check "F5a MIDI track M 198 sends bend +4000" "$([ "$(grep -c '^midi pb 4000 ch 1 ' "$WORK/mid.out")" -ge 1 ] && echo ok || echo "$(grep '^midi pb' "$WORK/mid.out" | head -4 | tr '\n' ' ')")"
check "F5b MIDI track M 0 sends bend -4000" "$([ "$(grep -c '^midi pb -4000 ch 1 ' "$WORK/mid.out")" -ge 1 ] && echo ok || echo none)"
extra=""; for c in $(seq 2 16); do grep -q "^midi pb 0 ch $c " "$WORK/mid.out" && extra="$extra $c"; done
check "F5c the stop after an M FX bend sends bend 0 on the bent channel 1 and on no other channel" "$([ -z "$extra" ] && grep -q '^midi pb 0 ch 1 ' "$WORK/mid.out" && echo ok || echo "ch 1 centre missing or centre on:$extra")"
# F6: the CHIP plugin engine (chip.plg, Thumb code under Unicorn on the BRIDGE=1 ui_shot, bridge_env.sh): M 198 is +1 semitone there too. SKIP without the
# bridge environment, chip.plg (PLG_DIR) or on the PLUS / MINI runs (the plugin's own wheel is the part of the stock stack there, see above)
if [ -z "${PLAT:-}" ] && [ -f "$HERE/bridge_env.sh" ]; then
    . "$HERE/bridge_env.sh"
    plg="${PLG_DIR:-}"
    if [ -z "$plg" ]; then for d in "$ROOT/build/chip-plugin" "$ROOT/build/tests/modules" "$HOME/prj/poly/build/poly-merge-oscscan-env-21/plugdir"; do [ -f "$d/chip.plg" ] && { plg="$d"; break; }; done; fi
    if [ -f "$plg/chip.plg" ] && bridge_env "$ROOT"; then
        BB="$ROOT/build/ui-shot-bridge"; mkdir -p "$BB"
        [ -n "${UI_SHOT_BIN_BRIDGE:-}" ] || make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" "${BRIDGE_ARGS[@]}" OUT="$BB" >"$BB.make.log" 2>&1 || { tail -30 "$BB.make.log"; exit 2; }
        BBIN="${UI_SHOT_BIN_BRIDGE:-$BB/ui_shot}"
        PICK='tap Params; wait 1500; tap Down; wait 3300; tap Down; wait 3300'
        cplay() {   # NAME "step script"
            local sd="$WORK/$1"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"; cp "$plg/chip.plg" "$sd/Plugins/Synth/"; [ -f "$plg/chip.plgi" ] && cp "$plg/chip.plgi" "$sd/Plugins/Synth/"
            "$BBIN" "$sd" "wait 800; instr 64; $PICK; poke voicecount 0 1; $2 audio 1; audiostat 1; tap Play; wait 700; tap Play; audiostat 0; audiostat lrdump" 2>"$WORK/$1.err" >"$WORK/$1.raw"
            grep -E '^lr ' "$WORK/$1.raw" >"$WORK/$1.lr"
        }
        cplay f6-ref "$(nofx 64)"; cplay f6-up "$(st 64 198)"; cplay f6-dn "$(st 64 0)"
        c1=$(ratio f6-ref f6-up); c2=$(ratio f6-ref f6-dn)
        if near "$c1" "$(awk 'BEGIN {printf "%.4f", 2 ^ (1 / 12)}')" 0.015; then check "F6 CHIP plugin engine: M 198 is +1 semitone ($c1)" ok; else check "F6 CHIP M 198" "got $c1 ($(hz f6-ref) Hz -> $(hz f6-up) Hz)"; fi
        if near "$c2" "$(awk 'BEGIN {printf "%.4f", 2 ^ (-1 / 12)}')" 0.015; then check "F6 CHIP plugin engine: M 0 is -1 semitone ($c2)" ok; else check "F6 CHIP M 0" "got $c2"; fi
    else
        echo "SKIP  F6 CHIP plugin engine (no bridge environment or no chip.plg, set PLG_DIR)"
    fi
fi
errs=$(cat "$WORK"/*.err 2>/dev/null | grep -c "ERROR: AddressSanitizer\|runtime error" | tr -d ' ')
check "no sanitizer report in any run" "$([ "$errs" = 0 ] && echo ok || echo "$errs reports")"
echo; echo "$checks checks"
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN"; exit 0; fi
echo "RESULT: RED ($fails failing)"; exit 1
