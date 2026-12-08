#!/bin/bash
# m8_modes_sim.sh [UI_SHOT_BIN [OUT_DIR]]
#
# The three M8 style sample play modes on the real audio engine of the host build (the firmware's own AudioPlayMemory, the sequencer and the
# master chain, no device). Every scenario renders a few notes to a WAV (the firmware's audio callback, 44,117.647 Hz clock) and
# m8_modes_check.py measures it:
#   rev    1-Shot Rev (enum 8) is 1-Shot read backwards: the level envelope of a crescendo sample is the time reverse of the 1-Shot one
#   ppr    Pingpong Rev (9) starts at the end of the loop side (loud first 10 ms for a crescendo), Pingpong (3) starts quiet
#   osc    Oscillator (10): a one cycle loop plays at the note pitch (C5 523.25 Hz, C6 1046.5 Hz), the Start point is ignored (a Loop Forward note
#          with the Start after the loop is refused and silent, the oscillator one sounds), the output is periodic
#   rep    Repitch (Steps in the high byte of wavetableCurrentWindow): a 0.5 s sample set to 4 steps lasts 0.5 s at 120 BPM, 0.25 s at 240, 1 s at 60,
#          8 steps at 120 last 1 s, and the pitch follows (441 Hz source: 441 Hz, 882 Hz, 220.5 Hz). Reverse and Pingpong also take it
#   mid    a tempo change while a Repitch note sounds: 220.5 Hz at 60 BPM, then 441 Hz after the change to 120 BPM, the note ends early
#   st     a stereo sample (L 441 Hz, R 882 Hz) in 1-Shot Rev, Pingpong Rev, Oscillator and Repitch: R keeps its own pitch ratio to L and its length
#   fxrev  the step FX Reverse on a 1-Shot Rev instrument plays forward (the XOR), on a 1-Shot one it plays backwards
#   scan   Oscillator Scan (the Wavetable Position slot moves the loop window across Loop Start..End in whole cycles): an unmodulated Oscillator
#          renders the same bytes as the build before the Scan (sha256 of three renders and of an instrument with the leftovers of a Wavetable,
#          GOLD_* below), the envelope sweeps the window (the level of a crescendo sample follows it), the pitch stays 523.25 Hz while it
#          sweeps, the window stops at End, a DC step between two cycles is crossfaded (no jump over 4000), the Position step FX and the LFO move
#          the window, and the sample page of an Oscillator instrument has no Start (SCAN_MUTANT=<name> breaks one input, the row of it must go RED:
#          ident noenv pitch noclamp step nofx nolfo start)
#   seam   no loop mode reads past Loop End (Loop Forward, Backward, Pingpong, Pingpong Rev, Oscillator and the Reverse step FX variants): a sample whose
#          neighbouring cycles differ by a DC step, the loop is one cycle, the raw output has no spike (rawstep). A ui_shot built from 70fa395a is RED on all 8
#   noprep an Oscillator on a raw recording (cycles that do not close at the loop length): no burst above 5 kHz at the loop seam, static and Scan
#   glide  Oscillator Scan with Glide: the window sweeps while the pitch glides from C5 to C6 (a gliding Oscillator note stayed at Loop Start before)
# Ends with "RESULT: GREEN (n checks)" or "RESULT: RED (n failing of m)".  Needs the modes of the build in the binary (rows of absent modes fail).
#   ONLY="rev ppr osc rep mid st fxrev scan seam glide senv noprep"  KEEP=DIR (keep the WAVs there)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-$ROOT/build/ui-shot-pm/ui_shot}"
WORK="${2:-$(mktemp -d "${TMPDIR:-/tmp}/m8_modes_sim.XXXXXX")}"
mkdir -p "$WORK"
[ -x "$BIN" ] || { echo "m8_modes_sim.sh: no ui_shot at $BIN (make -C synth-open/tools/ui_shot OUT=$ROOT/build/ui-shot-pm)" >&2; exit 2; }
ONLY="${ONLY:-rev ppr osc rep mid st fxrev scan seam glide senv noprep}"
KEEP="${KEEP:-}"
CHK() { python3 -I "$HERE/m8_modes_check.py" "$@"; }
checks=0; fails=0
# the enum values of the modes (core/source/mtStructs.h)
SS=0; LF=1; PP=3; SSR=8; PPR=9; OSC=10

# render NAME TEMPO SETUP...: instrument 0 from SETUP, one note C5 at step 0 of a 64 step pattern, SECS of audio into $WORK/NAME.wav
STEPFX="-1 0 -1 0"
render() {
    local name="$1" tempo="$2" setup="$3" secs="${4:-1500}" note="${5:-60}" sd="$WORK/sd_$1"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    UI_SHOT_FATFS_REOPEN=1 timeout 300 "$BIN" "$sd" "wait 500; $setup; tap Pattern; wait 300; tempo $tempo; plen 64; setstep 0 0 $note 0 $STEPFX; audio 1; wav $WORK/$name.wav; tap Play; ${MID:-wait 1}; wait $secs; tap Play; wav off" > "$WORK/$name.log" 2>&1 \
        || { echo "ui_shot failed ($name)"; tail -3 "$WORK/$name.log"; }
}
verdict() {   # verdict NAME RC OUTPUT
    checks=$((checks + 1))
    if [ "$2" -eq 0 ]; then echo "ok    $1: $3"; else echo "FAIL  $1: $3"; fails=$((fails + 1)); fi
    [ -n "$KEEP" ] && { mkdir -p "$KEEP"; cp "$WORK"/*.wav "$KEEP/" 2>/dev/null; }
}
has() { case " $ONLY " in *" $1 "*) return 0;; esac; return 1; }

CRES="samplecres 0 8000 441 1"
if has rev; then
    render rev-fwd 120 "$CRES"
    render rev-rev 120 "$CRES; instrmode 0 $SSR"
    out=$(CHK mirror "$WORK/rev-fwd.wav" "$WORK/rev-rev.wav"); verdict "1-Shot Rev mirrors 1-Shot" $? "$out"
    out=$(CHK startlevel "$WORK/rev-rev.wav" 0.7 1.01); verdict "1-Shot Rev starts at the loud end" $? "$out"
    out=$(CHK startlevel "$WORK/rev-fwd.wav" 0 0.25); verdict "1-Shot starts at the quiet end" $? "$out"
fi
if has ppr; then
    LOOPS="lp1=16384 lp2=49152"
    render ppr-fwd 120 "$CRES; instrmode 0 $PP $LOOPS"
    render ppr-rev 120 "$CRES; instrmode 0 $PPR $LOOPS"
    out=$(CHK startlevel "$WORK/ppr-rev.wav" 0.7 1.01); verdict "Pingpong Rev starts at the loud end" $? "$out"
    out=$(CHK startlevel "$WORK/ppr-fwd.wav" 0 0.25); verdict "Pingpong starts at the quiet end" $? "$out"
    # the loop runs on past the 0.18 s sample length: the sound lasts the whole 1.5 s capture
    out=$(CHK dur "$WORK/ppr-rev.wav" 1.5 12); verdict "Pingpong Rev keeps looping" $? "$out"
fi
if has osc; then
    # one cycle of 655 frames in a 65535 frame sample (one frame per point): 44100 / 655.35 Hz, flat level
    CYC="samplecres 0 65535 67.2958 0"
    render osc-c5 120 "$CYC; instrmode 0 $OSC lp1=0 lp2=655" 1200 60
    render osc-c6 120 "$CYC; instrmode 0 $OSC lp1=0 lp2=655" 1200 72
    render osc-start 120 "$CYC; instrmode 0 $OSC lp1=0 lp2=655 sp=40000" 1200 60
    render lf-start 120 "$CYC; instrmode 0 $LF lp1=0 lp2=655 sp=40000" 1200 60
    out=$(CHK freq "$WORK/osc-c5.wav" 523.25 1.5); verdict "Oscillator C5 is 523.25 Hz" $? "$out"
    out=$(CHK freq "$WORK/osc-c6.wav" 1046.5 1.5); verdict "Oscillator C6 is 1046.5 Hz" $? "$out"
    out=$(CHK freq "$WORK/osc-start.wav" 523.25 1.5); verdict "Oscillator ignores the Start point" $? "$out"
    out=$(CHK silent "$WORK/lf-start.wav"); verdict "Loop Forward with Start after the loop is refused (control)" $? "$out"
fi
if has rep; then
    HALF="samplecres 0 22050 441 0"
    CYC="samplecres 0 65535 67.2958 0"
    for t in 60 120 240; do
        case $t in 60) d=1.0; f=220.5;; 120) d=0.5; f=441;; 240) d=0.25; f=882;; esac
        render rep4-$t $t "$HALF; instrmode 0 $SS steps=4" 2200
        out=$(CHK dur "$WORK/rep4-$t.wav" $d 3); verdict "Repitch 4 steps at $t BPM lasts $d s" $? "$out"
        out=$(CHK freq "$WORK/rep4-$t.wav" $f 2); verdict "Repitch 4 steps at $t BPM plays $f Hz" $? "$out"
    done
    render rep8-120 120 "$HALF; instrmode 0 $SS steps=8" 2200
    out=$(CHK dur "$WORK/rep8-120.wav" 1.0 3); verdict "Repitch 8 steps at 120 BPM lasts 1 s" $? "$out"
    render rep-off 120 "$HALF; instrmode 0 $SS" 1500
    out=$(CHK dur "$WORK/rep-off.wav" 0.5 3); verdict "no Steps: the sample length (0.5 s)" $? "$out"
    render rep-rev 240 "$HALF; instrmode 0 $SSR steps=4" 1500
    out=$(CHK dur "$WORK/rep-rev.wav" 0.25 3); verdict "Repitch with 1-Shot Rev at 240 BPM lasts 0.25 s" $? "$out"
    render rep-osc 240 "$CYC; instrmode 0 $OSC lp1=0 lp2=655 steps=4" 1200 60
    out=$(CHK freq "$WORK/rep-osc.wav" 523.25 1.5); verdict "Oscillator ignores Steps" $? "$out"
fi
if has mid; then
    HALF="samplecres 0 22050 441 0"
    # 4 steps at 60 BPM = 1 s at 220.5 Hz, the tempo goes to 120 BPM 0.25 s in: the rest of the sample (0.75) lasts 0.375 s at 441 Hz
    MID="wait 250; tempo 120" render mid-up 60 "$HALF; instrmode 0 $SS steps=4" 2200
    out=$(CHK dur "$WORK/mid-up.wav" 0.625 15); verdict "tempo 60 -> 120 mid note: the note ends early (0.625 s)" $? "$out"
    out=$(CHK freqwin "$WORK/mid-up.wav" 0.02 0.2 220.5 2); verdict "mid note: 220.5 Hz before the change" $? "$out"
    out=$(CHK freqwin "$WORK/mid-up.wav" 0.35 0.55 441 2); verdict "mid note: 441 Hz after the change" $? "$out"
    # and down: 120 BPM = 0.5 s at 441 Hz, to 60 BPM 0.16 s in: the rest (0.68) lasts 0.68 s at 220.5 Hz
    MID="wait 160; tempo 60" render mid-down 120 "$HALF; instrmode 0 $SS steps=4" 2200
    out=$(CHK freqwin "$WORK/mid-down.wav" 0.02 0.12 441 2); verdict "tempo 120 -> 60 mid note: 441 Hz before the change" $? "$out"
    out=$(CHK freqwin "$WORK/mid-down.wav" 0.4 0.7 220.5 2); verdict "mid note: 220.5 Hz after the change down" $? "$out"
fi
if has st; then
    # stereo (a linked pair, as on the unit) 22050 frames: L 441 Hz, R 882 Hz. The right channel must keep the 2:1 pitch ratio and the left length in every new mode
    STE="pair 1; samplecres 0 22050 441 0 882"
    CYCST="pair 1; samplecres 0 65535 67.2958 0 134.5916"
    render st-ssr 120 "$STE; instrmode 0 $SSR" 1500
    out=$(CHK dur "$WORK/st-ssr.wav" 0.5 3); lo=$?; out2=$(M8CH=1 CHK dur "$WORK/st-ssr.wav" 0.5 3); ro=$?
    verdict "stereo 1-Shot Rev: L and R last 0.5 s" $((lo + ro)) "$out / $out2"
    out=$(M8CH=1 CHK freq "$WORK/st-ssr.wav" 882 2); verdict "stereo 1-Shot Rev: R plays 882 Hz" $? "$out"
    render st-ppr 120 "$STE; instrmode 0 $PPR lp1=16384 lp2=49152" 1500
    out=$(CHK freq "$WORK/st-ppr.wav" 441 3); lo=$?; out2=$(M8CH=1 CHK freq "$WORK/st-ppr.wav" 882 3); ro=$?
    verdict "stereo Pingpong Rev: L 441 Hz, R 882 Hz" $((lo + ro)) "$out / $out2"
    render st-osc 120 "$CYCST; instrmode 0 $OSC lp1=0 lp2=655" 1200 60
    out=$(CHK freq "$WORK/st-osc.wav" 523.25 1.5); lo=$?; out2=$(M8CH=1 CHK freq "$WORK/st-osc.wav" 1046.5 1.5); ro=$?
    verdict "stereo Oscillator: L 523.25 Hz, R (two cycles in the loop) 1046.5 Hz" $((lo + ro)) "$out / $out2"
    render st-rep 240 "$STE; instrmode 0 $SS steps=4" 1500
    out=$(CHK dur "$WORK/st-rep.wav" 0.25 4); lo=$?; out2=$(M8CH=1 CHK dur "$WORK/st-rep.wav" 0.25 4); ro=$?
    verdict "stereo Repitch 4 steps at 240 BPM: L and R last 0.25 s" $((lo + ro)) "$out / $out2"
    out=$(CHK freq "$WORK/st-rep.wav" 882 2); lo=$?; out2=$(M8CH=1 CHK freq "$WORK/st-rep.wav" 1764 2); ro=$?
    verdict "stereo Repitch: L 882 Hz, R 1764 Hz" $((lo + ro)) "$out / $out2"
fi
if has fxrev; then
    # step FX Reverse = FX type 26 value 1: 1-Shot plays backwards, 1-Shot Rev with the FX plays forward again
    STEPFX="26 1 -1 0" render fx-ss 120 "$CRES" 1500
    STEPFX="26 1 -1 0" render fx-ssr 120 "$CRES; instrmode 0 $SSR" 1500
    out=$(CHK startlevel "$WORK/fx-ss.wav" 0.7 1.01); verdict "1-Shot + FX Reverse starts at the loud end" $? "$out"
    out=$(CHK startlevel "$WORK/fx-ssr.wav" 0 0.25); verdict "1-Shot Rev + FX Reverse plays forward (quiet end first)" $? "$out"
fi
if has scan; then
    M="${SCAN_MUTANT:-}"
    # a crescendo sine of exactly 655 frames per period (44100 / 655 Hz): the level of the window is its position in the sample. FLAT: no
    # crescendo. DCS: a DC step of 10000 between neighbouring cycles
    CS="samplecres 0 65535 67.328244 1"; FLAT="samplecres 0 65535 67.328244 0"; DCS="samplecres 0 65535 67.328244 2"
    CYC="samplecres 0 65535 67.2958 0"
    L2=655; [ "$M" = ident ] && L2=656
    gold() {   # gold NAME WANT: the sha256 (16 hex) of the render NAME is what the build before the Scan rendered
        local got; got=$(shasum -a 256 "$WORK/$1.wav" | cut -c1-16)
        if [ "$got" = "$2" ]; then echo "sha $got"; return 0; fi
        echo "sha $got want $2"; return 1
    }
    # the sha256 of the three renders on d5f8ed3b (no Scan), made with the same ui_shot commands. The loop seam fix (the neighbour of the last frame
    # of the loop is its first frame, no read of Loop End) changed the first two at the seam only: 164 and 162 of 120,320 samples differ, by 284 and 199
    # at most (peak 24,885), the third (loop at the end of the sample, no seam read to fix) is byte equal to d5f8ed3b. GOLD_FLAT and GOLD_MID are the
    # renders of 70fa395a + the seam fix (the ones of the Scan build were 786c6d7734c65faa and 71f5f044086bd234). osc-noprep-20 leaves all three as they are: the
    # seam blend only starts where the loop makes a kink at its seam that the sample does not make at Loop Start (a sine cycle closes on itself)
    GOLD_FLAT=d7ae8e7ae163d14d; GOLD_MID=6c4b2e0cb1bdac85; GOLD_END=c83b5d12239a8ed8
    render sc-flat 120 "$CYC; instrmode 0 $OSC lp1=0 lp2=$L2" 1200 60
    render sc-mid 120 "$CS; instrmode 0 $OSC lp1=20000 lp2=$((20000 + L2))" 1200 48
    render sc-end 120 "$CS; instrmode 0 $OSC lp1=64000 lp2=64655" 1200 60
    render sc-old 120 "$CYC; instrmode 0 $OSC lp1=0 lp2=$L2 wtwin=7 wtn=37" 1200 60
    out=$(gold sc-flat $GOLD_FLAT); verdict "Scan: an unmodulated Oscillator renders the same as before (single cycle, C5)" $? "$out"
    out=$(gold sc-mid $GOLD_MID); verdict "Scan: an unmodulated Oscillator renders the same as before (crescendo, C3, loop in the middle)" $? "$out"
    out=$(gold sc-end $GOLD_END); verdict "Scan: an unmodulated Oscillator renders the same as before (loop at the end of the sample)" $? "$out"
    out=$(gold sc-old $GOLD_FLAT); verdict "Scan: an old Oscillator instrument with the leftovers of a Wavetable (position 7 of 37) renders the same" $? "$out"

    # the reference renders: a static Oscillator whose loop sits where a window of the Scan should stand (the first cycle, the last whole cycle
    # of the sample, the last whole cycle before End 32768). The levels of the Scan rows are fractions of these, so the gain of the chain cancels
    CE=64845; CH=15720
    render sc-r0 120 "$CS; instrmode 0 $OSC lp1=0 lp2=$L2" 1200 60
    render sc-rend 120 "$CS; instrmode 0 $OSC lp1=$CE lp2=$((CE + 655))" 1200 60
    render sc-rhalf 120 "$CS; instrmode 0 $OSC lp1=$CH lp2=$((CH + 655))" 1200 60
    SWEEP="wtenv 0 amount=100 delay=300 attack=1200 decay=0 sustain=100"; LP="lp1=0 lp2=$L2"
    [ "$M" = noenv ] && SWEEP="wtenv 0 amount=0"
    [ "$M" = pitch ] && LP="lp1=0 lp2=1310"
    render sc-sweep 120 "$CS; instrmode 0 $OSC $LP; $SWEEP" 2000 60
    out=$(CHK levelrel "$WORK/sc-sweep.wav" 0.0 0.25 "$WORK/sc-r0.wav" 0.9 1.1); verdict "Scan: the envelope delay keeps the window at Loop Start (first 0.25 s equal the static Loop Start render)" $? "$out"
    out=$(CHK levelrel "$WORK/sc-sweep.wav" 1.7 1.9 "$WORK/sc-rend.wav" 0.9 1.1); verdict "Scan: the envelope moves the window to the end of the sample (1.7 to 1.9 s equal the static render of the last cycle)" $? "$out"
    out=$(CHK levelspread "$WORK/sc-sweep.wav" 0.35 1.45 0.5); verdict "Scan: the level follows the window while it sweeps" $? "$out"
    out=$(CHK freqwin "$WORK/sc-sweep.wav" 0.6 1.0 523.25 1.5); verdict "Scan: 523.25 Hz in the first half of the sweep" $? "$out"
    out=$(CHK freqwin "$WORK/sc-sweep.wav" 1.2 1.6 523.25 1.5); verdict "Scan: 523.25 Hz late in the sweep (the pitch does not follow the window)" $? "$out"

    EP="ep=16384"; [ "$M" = noclamp ] && EP=""
    render sc-clamp 120 "$CS; instrmode 0 $OSC $LP $EP; wtenv 0 amount=100 attack=800 decay=0 sustain=100" 2000 60
    out=$(CHK levelrel "$WORK/sc-clamp.wav" 1.4 1.8 "$WORK/sc-rhalf.wav" 0.9 1.1); verdict "Scan: the window stops at End (1.4 to 1.8 s equal the static render of the last cycle before End)" $? "$out"

    # no jump at a window move (the loop of every window closes on itself, so the seam blend stays out of it): the DC of the cycle changes by 10000 and the output goes there in 64 samples (a hard switch jumps by the whole step, about 25000 at the output)
    render sc-dc 120 "$DCS; snapzero 0; instrmode 0 $OSC lp1=0 lp2=655; $SWEEP" 2000 60
    out=$(CHK maxstep "$WORK/sc-dc.wav" 0.1 1.6 4000); rc=$?
    if [ "$M" = step ]; then
        python3 -I - "$WORK/sc-dc-hard.wav" <<'PYEOF'
import math, struct, sys, wave
w = wave.open(sys.argv[1], 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
fr = bytearray()
for i in range(44100 * 2):
    v = int(4000 * math.sin(2 * math.pi * 523.25 * i / 44100) + (13500 if (i // 655) & 1 else -13500)) if i > 4410 else 0
    fr += struct.pack('<hh', v, v)
w.writeframes(bytes(fr)); w.close()
PYEOF
        out=$(CHK maxstep "$WORK/sc-dc-hard.wav" 0.1 1.6 4000); rc=$?
    fi
    verdict "Scan: a DC step between two cycles is crossfaded at a window move (no jump over 4000)" $rc "$out"

    FXS="22 100 -1 0"; [ "$M" = nofx ] && FXS="-1 0 -1 0"
    STEPFX="$FXS" render sc-fx 120 "$CS; instrmode 0 $OSC $LP" 1500 60
    out=$(CHK levelrel "$WORK/sc-fx.wav" 0.0 0.4 "$WORK/sc-rend.wav" 0.9 1.1); verdict "Scan: the Position step FX (100 %) puts the window at the end from the first cycle" $? "$out"

    # the Start row is gone: the Sample Playback page of an Oscillator looks the same at Start 0 and Start 15000 (a Loop Forward page does not)
    SM=$OSC; [ "$M" = start ] && SM=$LF
    for sp in 0 15000; do
        sd="$WORK/sd_sc-ui"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
        UI_SHOT_FATFS_REOPEN=1 timeout 300 "$BIN" "$sd" "wait 500; samplecres 0 65535 67.328244 1; instrmode 0 $SM lp1=20000 lp2=20655 sp=$sp; tap SamplePlay; wait 400; shot $WORK/sc-ui-$sp.png" > "$WORK/sc-ui-$sp.log" 2>&1
    done
    out=$(python3 -I "$HERE/png_diff.py" "$WORK/sc-ui-0.png" "$WORK/sc-ui-15000.png" 2>&1 | tail -1); [ "$out" = none ]; verdict "Scan: the Start marker and value are gone on the Sample Playback page (Start 0 and 15000 draw the same screen)" $? "differing pixels: $out"

    LFO="wtenv 0 amount=100 loop=1 speed=16"; [ "$M" = nolfo ] && LFO="wtenv 0 amount=0 loop=1 speed=16"
    render sc-lfo 120 "$CS; instrmode 0 $OSC $LP; $LFO" 2400 60
    out=$(CHK levelspread "$WORK/sc-lfo.wav" 0.2 2.2 0.25); verdict "Scan: the LFO of the Wavetable Position slot moves the window" $? "$out"
fi
if has glide; then
    # Oscillator Scan with Glide: C5 at step 0, C6 at step 4 (0.5 s) with 400 ms of Glide, the Wavetable Position envelope (attack 1200 ms) restarts at
    # the second note and sweeps the window while the pitch glides up (the window used to stay at Loop Start for a gliding Oscillator note)
    CS="samplecres 0 65535 67.328244 1"
    GL="$CS; instrmode 0 $OSC lp1=0 lp2=655 glide=400; wtenv 0 amount=100 delay=0 attack=3000 decay=0 sustain=100; setstep 0 4 72 0 -1 0 -1 0"
    GL0="$CS; instrmode 0 $OSC lp1=0 lp2=655 glide=400; setstep 0 4 72 0 -1 0 -1 0"
    render gl-scan 120 "$GL" 2000 60
    render gl-flat 120 "$GL0" 2000 60
    out=$(CHK levelspread "$WORK/gl-scan.wav" 0.55 0.9 0.15); verdict "Glide + Scan: the window sweeps while the pitch glides (level spread of 0.15 or more over the glide)" $? "$out"
    out=$(CHK levelspread "$WORK/gl-flat.wav" 0.55 0.9 0.15); rc=$?; [ $rc -ne 0 ] && rc=0 || rc=1
    verdict "Glide without a Position envelope: the window stays put (control, spread under 0.15)" $rc "$out"
    out=$(CHK freqwin "$WORK/gl-scan.wav" 0.52 0.56 575 6); verdict "Glide + Scan: the pitch starts to glide (575 Hz at 0.52 to 0.56 s)" $? "$out"
    out=$(CHK freqwin "$WORK/gl-scan.wav" 1.0 1.4 1046.5 1.5); verdict "Glide + Scan: the pitch arrives at C6 (1046.5 Hz)" $? "$out"
fi
if has senv; then
    # the Position envelope restarts from its start on every note of a legato line (Oscillator Scan): four C5 notes 0.5 s apart on a bright rise sample (the
    # harmonics 1..20 over the 100 cycles, so the spectral centroid of a window is its position). Attack 1 s is longer than the note, so the envelope never reaches
    # sustain: it used to restart from its level at the end of the previous note (note 2 started at the middle of the sweep, note 3 higher still). Every note must
    # sweep and start as bright as the first. The control (attack 300 ms, sustain reached, Release 0) restarted properly before and must still
    BR="samplecres 0 65535 67.328244 3; instrmode 0 $OSC lp1=0 lp2=655"
    NOTES="setstep 0 4 60 0 -1 0 -1 0; setstep 0 8 60 0 -1 0 -1 0; setstep 0 12 60 0 -1 0 -1 0"
    render se-long 120 "$BR; wtenv 0 amount=100 attack=1000 decay=0 sustain=100 release=0; $NOTES" 2300 60
    render se-short 120 "$BR; wtenv 0 amount=100 attack=300 decay=0 sustain=100 release=0; $NOTES" 2300 60
    out=$(CHK centroid "$WORK/se-long.wav" 0.5 4 0.0 0.05 0.40 0.49); verdict "Scan: every note of a legato line restarts the Position envelope (Attack 1 s over 0.5 s notes, early window as dark as note 1, late window 1.5 x brighter)" $? "$out"
    out=$(CHK centroid "$WORK/se-short.wav" 0.5 4 0.0 0.05 0.40 0.49); verdict "Scan: the same with the envelope in sustain (Attack 300 ms, control)" $? "$out"
fi
if has seam; then
    # Loop End is never read: a sample of cycles whose DC differs by 10000 from one to the next (DCS), the loop is the first cycle (0..655), so a read of
    # the first frame after the loop (the interpolation neighbour of the last frame, or a playhead on Loop End) is a spike of up to the whole step at
    # the output. The raw (no median) largest step stays far under it. C#5 (note 61): a fractional pitch, so the neighbour counts at every seam.
    # The Reverse step FX (26 1) and Pingpong Rev start at the End point (700) and run down into the loop, so those rows skip the first 0.1 s
    DCS="samplecres 0 65535 67.328244 2"
    SEAM=2500
    seamrow() {   # seamrow NAME LABEL MODE NOTE FX EP
        STEPFX="$5" render "$1" 120 "$DCS; snapzero 0; instrmode 0 $3 lp1=${LP1:-0} lp2=655 $6" 1200 "$4"
        out=$(CHK rawstep "$WORK/$1.wav" 0.1 1.1 $SEAM); verdict "Seam: $2 never reads past Loop End (raw step <= $SEAM)" $? "$out"
    }
    NOFX="-1 0 -1 0"; RFX="26 1 -1 0"
    seamrow sm-lf "Loop Forward" 1 61 "$NOFX" ""
    seamrow sm-lb "Loop Backward" 2 61 "$NOFX" ""
    seamrow sm-pp "Pingpong" 3 61 "$NOFX" ""
    seamrow sm-ppr "Pingpong Rev" 9 61 "$NOFX" "ep=700"
    seamrow sm-osc "Oscillator" 10 60 "$NOFX" ""
    seamrow sm-lf-r "Loop Forward + Reverse FX" 1 61 "$RFX" "ep=700"
    LP1=1 seamrow sm-lb-r "Loop Backward + Reverse FX" 2 61 "$RFX" "ep=700"
    seamrow sm-pp-r "Pingpong + Reverse FX" 3 61 "$RFX" "ep=700"
fi
if has noprep; then
    # An Oscillator on a raw recording, no prep: RAW (RISE 4) is three harmonics at 135.69 Hz (325 frames a cycle) read with a 335 frame loop, so the end
    # of the loop is 10 frames past the end of the cycle and does not meet its start: a jump of several normal steps at every wrap. The loop ends in a blend
    # into the frames one loop length earlier (play_memory_loop_forward.cpp scanRead), so the seam closes. jumpratio: the largest raw jump against the
    # 95th percentile one (base 6.6 static and 11.9 Scan, the blend 1.6 and 2.5). snapzero 0: the loop points stay where the row puts them
    RAW="samplecres 0 65535 135.69 4; snapzero 0"
    render np-static 120 "$RAW; instrmode 0 $OSC lp1=20120 lp2=20455" 1500 36
    out=$(CHK jumpratio "$WORK/np-static.wav" 0.1 1.2 ${NP_MAX:-2}); verdict "No prep: a static Oscillator loop on a raw recording has no jump at the seam" $? "$out"
    out=$(CHK freq "$WORK/np-static.wav" 130.81 1.5); verdict "No prep: the static Oscillator is still C3, 130.81 Hz (the loop length sets the pitch)" $? "$out"
    render np-scan 120 "$RAW; instrmode 0 $OSC lp1=295 lp2=630 ep=60000; wtenv 0 amount=100 loop=1 speed=8" 3000 36
    out=$(CHK jumpratio "$WORK/np-scan.wav" 0.1 2.8 ${NP_SCAN_MAX:-3.5}); verdict "No prep: the LFO Scan on a raw recording has no jump at the seam or at a window move" $? "$out"
fi
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; else echo "RESULT: RED ($fails failing of $checks)"; exit 1; fi
