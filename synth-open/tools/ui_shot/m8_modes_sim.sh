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
#   pscale every pitch site of an Oscillator note counts in its cycleScale: glide limits (Scan and reverse kernels), Tune and Finetune FX
#   wrap   a step longer than the loop wraps modulo the loop length (forward and reverse loop kernels)
#   oscx   Oscillator extras (Oscillator Rev 11, Oscillator Pingpong 12, Osc retrig Keep): on a rising ramp cycle Oscillator reads it up, Rev down, Pingpong out
#          and back (slope), C5 is 523.25 Hz in all three, 8 notes in a row go on in the cycle phase with Keep (sine cycle, bit 23 of wavetableCurrentWindow, phasecont: the prediction
#          of a note from the sound before it) and start another phase on every note with Restart (the default, also with Repitch Steps in the high byte), the new modes never read past Loop End (seam rows)
#          Oscillator Rev on a 84 and a 16 frame cycle (and C6, and with the Reverse step FX before or after the note-on) keeps C5 at 523.25 Hz (the
#          wrap of the reverse ring is by L - 1 and the cycle scale counts that ring, review 2.1 Neon 21), Keep on a Pingpong way back on a 12 frame cycle (Neon 32)
#   bpm    Repitch BPM (G14, Repitch row left of Off, bit 22 + the high byte): the sample loops Start..End at tempo / BPM, at most 8x, the note ignored,
#          the direction from the play mode, a tempo change mid note follows (the M8 REP.BPM, BPM.REV, BPM.PP renders of m8sim M3, 1 % tolerance)
#          and the Finetune step FX after a tempo change mid note (review 2.1 Neon 28: the Finetune part and the pitch scale follow the tempo)
#   bpmrt  the Repitch row keys on the BPM side and a Save As / Open round trip of the value (.pti)
#   vtrk   the velocity tracking of a sample instrument takes the step volume (percent, 100 = full) on the 0..127 scale of instrMods.h: a full step
#          adds no offset (review 2.1 Astra 25, 100 played 21 % of the tracking range below the unset one)
#   tfx    a Tempo step FX (15, value 30 = 60 BPM) at step 0 of a Repitch Steps note holds for as long as the pattern plays (natural pitch at 60 BPM under a 120 BPM
#          project tempo, no revert at 2.3 s: r4 1212 device finding 3). The tempo FX ends only with the STOP key (Sequencer::stop resets tempoFx,
#          core/source/mtSequencer.cpp:2060) or a Tempo FX with a value of 4 or less (:2201). The device "revert after 2.3 s and 3.3 s" was the
#          scripted console `stop` at secs - 1.6 s of the capture (4 s -> 2.4 s, 5 s -> 3.4 s), by design
#   ONLY="rev ppr osc rep mid st fxrev scan seam glide pscale wrap senv noprep oscx bpm bpmrt vtrk tail tfx"  KEEP=DIR (keep the WAVs there)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-${BIN:-$ROOT/build/ui-shot-pm/ui_shot}}"   # BIN from the env: microtune_p3_imx_sim.sh PLUS|MINI m8_modes_sim.sh
WORK="${2:-$(mktemp -d "${TMPDIR:-/tmp}/m8_modes_sim.XXXXXX")}"
mkdir -p "$WORK"
[ -x "$BIN" ] || { echo "m8_modes_sim.sh: no ui_shot at $BIN (make -C synth-open/tools/ui_shot OUT=$ROOT/build/ui-shot-pm)" >&2; exit 2; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
ONLY="${ONLY:-rev ppr osc rep mid st fxrev scan seam glide pscale wrap senv noprep oscx bpm bpmrt vtrk tail tfx}"
KEEP="${KEEP:-}"
CHK() { python3 -I "$HERE/m8_modes_check.py" "$@"; }
checks=0; fails=0
# the enum values of the modes (core/source/mtStructs.h)
SS=0; LF=1; PP=3; SSR=8; PPR=9; OSC=10; OSCR=11; OSCP=12
# step FX ids (core/source/mtSequencer.h strFxConsts)
FX_FINE=34; FX_TUNE=40

# render NAME TEMPO SETUP...: instrument 0 from SETUP, one note C5 at step 0 of a 64 step pattern, SECS of audio into $WORK/NAME.wav
STEPFX="-1 0 -1 0"
render() {
    local name="$1" tempo="$2" setup="$3" secs="${4:-1500}" note="${5:-60}" sd="$WORK/sd_$1"
    rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    timeout 300 "$BIN" "$sd" "wait 500; $setup; tap Pattern; wait 300; tempo $tempo; plen 64; setstep 0 0 $note 0 $STEPFX${XSTEPS:+; $XSTEPS}; audio 1; wav $WORK/$name.wav; tap Play; ${MID:-wait 1}; wait $secs; tap Play; wav off" > "$WORK/$name.log" 2>&1 \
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
if has tfx; then
    LONG="samplecres 0 176400 441 0"
    # 16 steps of a 4 s sample: natural speed at 60 BPM (4 s, 441 Hz), double speed at the 120 BPM project tempo. Playing for 3 s, nothing stops it
    STEPFX="15 30 -1 0" render tfx-play 120 "$LONG; instrmode 0 $SS steps=16" 3000
    out=$(CHK freqwin "$WORK/tfx-play.wav" 0.1 0.6 441 2); verdict "Tempo FX 60 BPM at step 0: 441 Hz at the start" $? "$out"
    out=$(CHK freqwin "$WORK/tfx-play.wav" 2.3 2.9 441 2); verdict "Tempo FX 60 BPM at step 0: still 441 Hz at 2.3 to 2.9 s (no revert while playing)" $? "$out"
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
        timeout 300 "$BIN" "$sd" "wait 500; samplecres 0 65535 67.328244 1; instrmode 0 $SM lp1=20000 lp2=20655 sp=$sp; tap SamplePlay; wait 400; shot $WORK/sc-ui-$sp.png" > "$WORK/sc-ui-$sp.log" 2>&1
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
if has pscale; then
    # An Oscillator note's pitch is its note pitch times the cycleScale of the note-on (loop length x 523.25 / 44100): every pitch site counts in those
    # units (review 2.1 findings 3 and R2-6). The glide limits used the bare key table (the top key about 30), so a 2000 frame cycle (cycleScale 23.7)
    # gliding from C5 to C6 stopped at 666 Hz, and the Tune and Finetune FX added a bare key step to a scaled pitch (Tune +12 gave 590 Hz)
    L2K="samplecres 0 65535 22.05 0; snapzero 0; instrmode 0 $OSC lp1=0 lp2=2000"
    render ps-glup 120 "$L2K glide=100; setstep 0 4 72 0 -1 0 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-glup.wav" 0.8 1.3 1046.5 1.5); verdict "Pitch scale: a long cycle Oscillator glides from C5 up to C6 (1046.5 Hz, the glide limit is the top key in the note's units)" $? "$out"
    render ps-glrev 120 "$L2K glide=100; setstep 0 4 72 0 26 1 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-glrev.wav" 0.8 1.3 1046.5 1.5); verdict "Pitch scale: the same glide on a reversed note (Reverse FX, the reverse loop kernel) reaches C6" $? "$out"
    L655="samplecres 0 65535 67.2958 0; instrmode 0 $OSC lp1=0 lp2=655"
    render ps-tune 120 "$L655; setstep 0 4 -1 0 $FX_TUNE 36 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-tune.wav" 0.8 1.3 1046.5 1.5); verdict "Pitch scale: the Tune FX +12 on a sounding Oscillator note plays C6 (1046.5 Hz)" $? "$out"
    render ps-fine 120 "$L655; setstep 0 4 -1 0 $FX_FINE 200 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-fine.wav" 0.8 1.3 554.37 1.5); verdict "Pitch scale: the Finetune FX +100 (value 200) on a sounding Oscillator note plays C#5 (554.37 Hz)" $? "$out"
    # the Pingpong kernels clamp a glide with the same limits (review 2.1 Neon 2): the raw top key stopped an Oscillator Pingpong glide on a long cycle short of C6
    render ps-glpp 120 "samplecres 0 65535 22.05 0; snapzero 0; instrmode 0 $OSCP lp1=0 lp2=2000 glide=100; setstep 0 4 72 0 -1 0 -1 0" 1400 60
    render ps-glpp-ctl 120 "samplecres 0 65535 22.05 0; snapzero 0; instrmode 0 $OSCP lp1=0 lp2=2000" 1400 72
    PPHZ=1046.5
    out=$(CHK freqwin "$WORK/ps-glpp-ctl.wav" 0.8 1.3 $PPHZ 1.5); verdict "Pitch scale: an Oscillator Pingpong note at C6 plays C6 (control for the glide rows)" $? "$out"
    out=$(CHK freqwin "$WORK/ps-glpp.wav" 0.8 1.3 $PPHZ 1.5); verdict "Pitch scale: an Oscillator Pingpong glide from C5 up to C6 arrives at the C6 pitch (the Pingpong kernel limit counts in the cycleScale)" $? "$out"
    render ps-glpprev 120 "samplecres 0 65535 22.05 0; snapzero 0; instrmode 0 $OSCP lp1=0 lp2=2000 glide=100; setstep 0 4 72 0 26 1 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-glpprev.wav" 0.8 1.3 $PPHZ 1.5); verdict "Pitch scale: the same Oscillator Pingpong glide reversed (Reverse FX, the Pingpong reverse kernel) arrives at the C6 pitch" $? "$out"
    # the control: a Loop Forward note with the same Tune FX (pitch unit 1) still plays an octave up from its 441 Hz
    render ps-lf 120 "samplecres 0 65535 441 0; instrmode 0 $LF lp1=0 lp2=65000; setstep 0 4 -1 0 $FX_TUNE 36 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/ps-lf.wav" 0.8 1.3 882 1.5); verdict "Pitch scale: the Tune FX +12 on a Loop Forward note (control) plays 882 Hz" $? "$out"
fi
if has wrap; then
    # A step longer than the loop (review 2.1 finding 13): an 11 frame loop played at note 118 (28.5 frames a sample) left the loop after one
    # subtraction of its length, ran on to the sample's end and ended the note after about 85 ms. The wrap is a modulo now, the note loops for the
    # whole 1.5 s. The Reverse step FX variant runs the reverse loop kernel (it starts at the End point and runs down into the loop)
    TINY="samplecres 0 65535 441 0; snapzero 0; instrmode 0 $LF lp1=1000 lp2=1011"
    render wr-fwd 120 "$TINY" 1500 118
    out=$(CHK dur "$WORK/wr-fwd.wav" 1.5 12); verdict "Wrap: an 11 frame Loop Forward loop at note 118 keeps looping (sound for the whole 1.5 s)" $? "$out"
    STEPFX="26 1 -1 0" render wr-rev 120 "$TINY" 1500 118
    out=$(CHK dur "$WORK/wr-rev.wav" 1.5 12); verdict "Wrap: the same loop reversed by the Reverse FX keeps looping" $? "$out"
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
    seamrow sm-osc-rev "Oscillator Rev" 11 60 "$NOFX" ""
    seamrow sm-osc-pp "Oscillator Pingpong" 12 60 "$NOFX" ""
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
if has oscx; then
    # a rising ramp, 655 frames a cycle (-10000..+10000), the loop is the first cycle: the direction of the read is the sign of the steps
    RAMP="samplecres 0 65535 0 5"
    for m in "ox-fwd $OSC" "ox-rev $OSCR" "ox-pp $OSCP"; do set -- $m; render $1 120 "$RAMP; instrmode 0 $2 lp1=0 lp2=655" 1200 60; done
    out=$(CHK slope "$WORK/ox-fwd.wav" 0.1 1.1 0.97 1); verdict "Oscillator reads the ramp cycle up" $? "$out"
    out=$(CHK slope "$WORK/ox-rev.wav" 0.1 1.1 0 0.03); verdict "Oscillator Rev reads the ramp cycle down" $? "$out"
    out=$(CHK slope "$WORK/ox-pp.wav" 0.1 1.1 0.4 0.6); verdict "Oscillator Pingpong reads the ramp cycle out and back" $? "$out"
    out=$(CHK freq "$WORK/ox-fwd.wav" 523.25 1.5); verdict "Oscillator C5 is 523.25 Hz (control)" $? "$out"
    out=$(CHK freq "$WORK/ox-rev.wav" 523.25 1.5); verdict "Oscillator Rev C5 is 523.25 Hz" $? "$out"
    out=$(CHK freq "$WORK/ox-pp.wav" 523.25 1.5); verdict "Oscillator Pingpong C5 is 523.25 Hz (the round trip is the period)" $? "$out"
    # a short cycle played slowly steps less than a frame per sample, so the reverse read lands on the loop start often. It used to wrap onto the last
    # frame of the loop (period L - 1, review 2.1 Neon finding 21): +21 cents at 84 frames, +111 cents at 16. The forward one is the control
    for cy in "84 525" "16 2756.25"; do
        set -- $cy
        render ox-cyc$1-fwd 120 "samplecres 0 65535 $2 0; instrmode 0 $OSC lp1=0 lp2=$1" 1200 60
        render ox-cyc$1-rev 120 "samplecres 0 65535 $2 0; instrmode 0 $OSCR lp1=0 lp2=$1" 1200 60
        out=$(CHK freq "$WORK/ox-cyc$1-fwd.wav" 523.25 0.4); verdict "Oscillator C5 on a $1 frame cycle is 523.25 Hz (control)" $? "$out"
        out=$(CHK freq "$WORK/ox-cyc$1-rev.wav" 523.25 0.4); verdict "Oscillator Rev C5 on a $1 frame cycle is 523.25 Hz (the wrap at the loop start keeps the period)" $? "$out"
    done
    # the same ring with a step of several frames (C6 of the 84 frame cycle) and with the Reverse step FX on a forward Oscillator note
    render ox-cyc84-rev-c6 120 "samplecres 0 65535 525 0; instrmode 0 $OSCR lp1=0 lp2=84" 1200 72
    out=$(CHK freq "$WORK/ox-cyc84-rev-c6.wav" 1046.5 0.4); verdict "Oscillator Rev C6 on a 84 frame cycle is 1046.5 Hz" $? "$out"
    STEPFX="26 1" render ox-cyc84-fxrev 120 "samplecres 0 65535 525 0; instrmode 0 $OSC lp1=0 lp2=84 ep=200" 1200 60
    out=$(CHK freqwin "$WORK/ox-cyc84-fxrev.wav" 0.3 1.1 523.25 0.4); verdict "Oscillator with the Reverse step FX on a 84 frame cycle is 523.25 Hz" $? "$out"
    # the Reverse step FX on a later step turns the sounding note over: the pitch stays C5 (the units move with the ring of the reverse kernel)
    XSTEPS="setstep 0 4 -1 0 26 1 -1 0" render ox-cyc84-fxmid 120 "samplecres 0 65535 525 0; instrmode 0 $OSC lp1=0 lp2=84" 1200 60
    out=$(CHK freqwin "$WORK/ox-cyc84-fxmid.wav" 0.05 0.45 523.25 0.4); lo=$?; out2=$(CHK freqwin "$WORK/ox-cyc84-fxmid.wav" 0.7 1.1 523.25 0.4); ro=$?
    verdict "Oscillator on a 84 frame cycle, the Reverse step FX on a later step: 523.25 Hz before and after the turn" $((lo + ro)) "$out / $out2"
    # the Start point is ignored by the new modes too (a Start after the loop still sounds)
    render ox-rev-start 120 "$RAMP; instrmode 0 $OSCR lp1=0 lp2=655 sp=40000" 1200 60
    out=$(CHK slope "$WORK/ox-rev-start.wav" 0.1 1.1 0 0.03); verdict "Oscillator Rev ignores the Start point" $? "$out"
    # 8 notes on 8 steps, a sine cycle at 65.4 cycles a step: Restart starts the cycle at 0 (a jump of thousands against the sound of the note before), Keep goes on
    SINE="samplecres 0 65535 67.2958 0"
    X8="setstep 0 1 60 0 $STEPFX; setstep 0 2 60 0 $STEPFX; setstep 0 3 60 0 $STEPFX; setstep 0 4 60 0 $STEPFX; setstep 0 5 60 0 $STEPFX; setstep 0 6 60 0 $STEPFX; setstep 0 7 60 0 $STEPFX"
    for m in "fwd $OSC" "rev $OSCR" "pp $OSCP"; do
        set -- $m
        XSTEPS="$X8" render ok-$1-restart 120 "$SINE; instrmode 0 $2 lp1=0 lp2=655" 1200 60
        XSTEPS="$X8" render ok-$1-keep 120 "$SINE; instrmode 0 $2 lp1=0 lp2=655 keep=1" 1200 60
        out=$(CHK phasecont "$WORK/ok-$1-restart.wav" 523.25 0.3 99); verdict "Osc retrig Restart ($1): every one of 7 retriggers starts another cycle phase" $? "$out"
        out=$(CHK phasecont "$WORK/ok-$1-keep.wav" 523.25 0 0.05); verdict "Osc retrig Keep ($1): every one of 7 retriggers goes on in the cycle phase" $? "$out"
    done
    # r3 device round OS1: Keep on a 335 frame cycle (the template Oscillator) at 128 BPM, G3: one glitch in 7 retriggers on the unit (a step of 2.4 times the
    # slope, 12 ms before the 6th retrigger, not systematic). The host runs 7 of 7 splices at 0.00 on 22 tempo and pitch pairs: this row keeps that scenario
    XSTEPS="setstep 0 1 43 0 $STEPFX; setstep 0 2 43 0 $STEPFX; setstep 0 3 43 0 $STEPFX; setstep 0 4 43 0 $STEPFX; setstep 0 5 43 0 $STEPFX; setstep 0 6 43 0 $STEPFX; setstep 0 7 43 0 $STEPFX" \
        render ok335-keep 128 "samplecres 0 65535 131.6418 0; instrmode 0 $OSC lp1=0 lp2=335 keep=1" 1200 43
    out=$(CHK phasecont "$WORK/ok335-keep.wav" 196.0 0 0.05); verdict "Osc retrig Keep on a 335 frame cycle, G3 at 128 BPM: every one of 7 retriggers goes on in the cycle phase" $? "$out"
    # Keep on a 12 frame cycle (review 2.1 Neon finding 32): Keep with a Pingpong note on its way back set the fraction of the position with the wrong
    # sign (up to a whole frame), which the backward kernel reads as a position on the other side of the frame for the first few samples. On a short
    # cycle that is a splice error of 0.016 (a carry over is 0.007 at most, the Pingpong turn itself, the 655 frame rows above cannot see either).
    # The Pingpong cycle of this length sounded 9.1 % above C5 (the round trip is 2 (L - 1) frames, the tail group rows), its splice prediction was
    # searched around 523.25 x 12 / 11 Hz. The cycle scale counts the ring now, so it is C5 like the forward one
    for m in "fwd $OSC 523.25" "pp $OSCP 523.25"; do
        set -- $m
        XSTEPS="$X8" render ok12-$1-keep 120 "samplecres 0 65535 3675 0; instrmode 0 $2 lp1=0 lp2=12 keep=1" 1200 60
        out=$(CHK phasecont "$WORK/ok12-$1-keep.wav" $3 0 0.01); verdict "Osc retrig Keep ($1) on a 12 frame cycle: every one of 7 retriggers goes on in the cycle phase (splice error under 0.01)" $? "$out"
    done
    # the Repitch Steps byte (and what a Wavetable leaves behind) is not Keep
    XSTEPS="$X8" render ok-steps 120 "$SINE; instrmode 0 $OSC lp1=0 lp2=655 steps=255 wtwin=262143" 1200 60
    out=$(CHK phasecont "$WORK/ok-steps.wav" 523.25 0.3 99); verdict "Steps 255 and a wavetable position in the field are still Restart" $? "$out"
    # Keep with the Scan kernel (the Wavetable Position LFO moves the window, a crossfade of 64 samples at every move: the prediction is 0.06 off at most, Restart is over 1.6)
    XSTEPS="$X8" render ok-scan-keep 120 "$SINE; instrmode 0 $OSC lp1=0 lp2=655 ep=60000 keep=1; wtenv 0 amount=100 loop=1 speed=8" 1200 60
    out=$(CHK phasecont "$WORK/ok-scan-keep.wav" 523.25 0 0.2); verdict "Osc retrig Keep with a scanning window: the cycle phase goes on" $? "$out"
fi
if has bpm; then
    # Repitch BPM (G14, the M8 REP.BPM, BPM.REV, BPM.PP, m8sim evidence/m3_repitch): a 1 s 440 Hz sine loops at tempo / BPM, 12 of 12 M8 runs within 1 %
    # of 440 x tempo / BPM over BPM 40/80/C0/FF hex and 60/120/240 BPM, the speed stops at 8x (BPM 00, 01, 08 all 3,520 Hz, 10 hex 3,298 Hz), the note is ignored
    S1="samplecres 0 44100 440 0"
    for t in 60 120 240; do
        for f in 64 128 192 255; do
            hz=$(python3 -I -c "print('%.2f' % (440 * $t / $f))")
            render bpm-$t-$f $t "$S1; instrmode 0 $SS bpm=$f" 1500
            out=$(CHK freq "$WORK/bpm-$t-$f.wav" $hz 1); verdict "Repitch $f BPM at $t BPM plays $hz Hz (440 x $t / $f)" $? "$out"
        done
    done
    for f in 0 1 8 16; do
        case $f in 16) hz=3300;; *) hz=3520;; esac
        render bpm-cap-$f 120 "$S1; instrmode 0 $SS bpm=$f" 1500
        out=$(CHK freq "$WORK/bpm-cap-$f.wav" $hz 1); verdict "Repitch $f BPM at 120 BPM plays $hz Hz (the speed stops at 8x)" $? "$out"
    done
    render bpm-note 120 "$S1; instrmode 0 $SS bpm=128" 1500 72
    out=$(CHK freq "$WORK/bpm-note.wav" 412.5 1); verdict "Repitch BPM ignores the note (C6 plays 412.5 Hz as C5 does)" $? "$out"
    # a 0.25 s sample on 1-Shot loops for the whole 1.5 s capture
    render bpm-loop 120 "samplecres 0 11025 440 0; instrmode 0 $SS bpm=120" 1500
    out=$(CHK dur "$WORK/bpm-loop.wav" 1.5 6); verdict "Repitch BPM on 1-Shot loops Start..End (0.25 s sample, 1.5 s of sound)" $? "$out"
    # the direction comes from the play mode: 1-Shot and Loop Forward read the ramp up, 1-Shot Rev and Loop Backward down, both Pingpong modes out and back
    RAMP="samplecres 0 6550 0 5"
    for m in "ss $SS up" "lf $LF up" "ssr $SSR down" "lb 2 down" "pp $PP pp" "ppr $PPR pp"; do
        set -- $m
        render bpm-dir-$1 120 "$RAMP; instrmode 0 $2 bpm=120" 1300
        case $3 in up) lo=0.97; hi=1;; down) lo=0; hi=0.03;; pp) lo=0.4; hi=0.6;; esac
        out=$(CHK slope "$WORK/bpm-dir-$1.wav" 0.1 1.1 $lo $hi); verdict "Repitch BPM on mode $2 ($1) reads the ramp $3" $? "$out"
    done
    for m in "ssr $SSR" "pp $PP"; do
        set -- $m
        render bpm-hz-$1 120 "$S1; instrmode 0 $2 bpm=128" 1500
        out=$(CHK freq "$WORK/bpm-hz-$1.wav" 412.5 1); verdict "Repitch BPM backwards / out and back ($1) keeps the speed (412.5 Hz)" $? "$out"
    done
    # a tempo change while the note sounds (the M8 TPO in a held note: 220 to 441 Hz): 128 BPM at 60 BPM = 206.25 Hz, then 120 BPM = 412.5 Hz
    MID="wait 250; tempo 120" render bpm-mid 60 "$S1; instrmode 0 $SS bpm=128" 1500
    out=$(CHK freqwin "$WORK/bpm-mid.wav" 0.02 0.2 206.25 1); verdict "Repitch BPM mid note: 206.25 Hz at 60 BPM" $? "$out"
    out=$(CHK freqwin "$WORK/bpm-mid.wav" 0.45 1.0 412.5 1); verdict "Repitch BPM mid note: 412.5 Hz after the tempo goes to 120, no retrigger" $? "$out"
    # at the cap a faster tempo changes nothing: 16 BPM at 120 = 7.5x (3,300 Hz), at 240 the cap 8x (3,520 Hz)
    MID="wait 250; tempo 240" render bpm-midcap 120 "$S1; instrmode 0 $SS bpm=16" 1500
    out=$(CHK freqwin "$WORK/bpm-midcap.wav" 0.02 0.2 3300 1); verdict "Repitch BPM mid note: 16 BPM at 120 plays 3,300 Hz" $? "$out"
    out=$(CHK freqwin "$WORK/bpm-midcap.wav" 0.45 1.0 3520 1); verdict "Repitch BPM mid note: at 240 the 8x cap holds (3,520 Hz)" $? "$out"
    # a linked stereo pair: R keeps its 2:1 ratio (120 BPM sample at 240 BPM: 2x)
    render bpm-st 240 "pair 1; samplecres 0 22050 441 0 882; instrmode 0 $SS bpm=120" 1500
    out=$(CHK freq "$WORK/bpm-st.wav" 882 1); lo=$?; out2=$(M8CH=1 CHK freq "$WORK/bpm-st.wav" 1764 1); ro=$?
    verdict "stereo Repitch BPM: L 882 Hz, R 1764 Hz" $((lo + ro)) "$out / $out2"
    # Repitch BPM with Glide and Finetune (review 2.1 Neon 1): the speed of the note is its own pitch, the Glide of an earlier note stays out. The
    # control (no Glide) at 120 BPM / 128 plays 412.5 Hz, Finetune +100 is one semitone up (x 1.0595 = 437.0 Hz), -100 one down (x 0.9439 = 389.4 Hz).
    # Two notes, C5 then C6 with a 100 ms Glide: the second one used to read the Glide's old pitch for the speed (462.4 Hz with +100)
    for fi in 0 100 -100; do
        case $fi in 0) hz=412.5;; 100) hz=437.0;; *) hz=389.4;; esac
        render bpm-gl$fi 120 "$S1; instrmode 0 $SS bpm=128 glide=100 fine=$fi; setstep 0 4 72 0 -1 0 -1 0" 1400 60
        out=$(CHK freqwin "$WORK/bpm-gl$fi.wav" 0.8 1.3 $hz 1); verdict "Repitch BPM with Glide and Finetune $fi: the second note plays $hz Hz" $? "$out"
    done
    render bpm-nogl100 120 "$S1; instrmode 0 $SS bpm=128 fine=100; setstep 0 4 72 0 -1 0 -1 0" 1400 60
    out=$(CHK freqwin "$WORK/bpm-nogl100.wav" 0.8 1.3 437.0 1); verdict "Repitch BPM with Finetune +100 and no Glide plays 437.0 Hz (control)" $? "$out"
    # a tempo change while a Repitch BPM note sounds, then the Finetune step FX (review 2.1 Neon finding 28): the tempo scaled the pitch but not the
    # Finetune part of it (finetunePitchControl) nor the pitch scale the FX works in, so the FX took the wrong amount out of the pitch and put the wrong
    # amount in. Tempo 60 -> 120 at 0.25 s, the Finetune FX on step 6 (about 0.9 s). The FX value is 100 + cents (100 = none, 200 = +100 cents).
    # (a) Finetune +100 on the instrument, the FX removes it: 437.0 Hz, then 412.5 Hz. (b) no Finetune, the FX adds +100 cents: 412.5 Hz, then 437.0 Hz
    FXV_NONE=100; FXV_UP=200
    for tc in "a 100 $FXV_NONE 437.0 412.5" "b 0 $FXV_UP 412.5 437.0"; do
        set -- $tc
        XSTEPS="setstep 0 6 -1 0 $FX_FINE $3 -1 0" MID="wait 250; tempo 120" render bpm-ft$1 60 "$S1; instrmode 0 $SS bpm=128 fine=$2" 1500
        out=$(CHK freqwin "$WORK/bpm-ft$1.wav" 0.4 0.7 $4 1); verdict "Repitch BPM mid note (tempo 60 -> 120), Finetune $2: $4 Hz before the Finetune FX" $? "$out"
        out=$(CHK freqwin "$WORK/bpm-ft$1.wav" 1.05 1.35 $5 1); verdict "Repitch BPM mid note (tempo 60 -> 120), Finetune $2 and the Finetune FX $3: $5 Hz after it" $? "$out"
        # the control: the same at 120 BPM from the start (no tempo change)
        XSTEPS="setstep 0 6 -1 0 $FX_FINE $3 -1 0" render bpm-ft$1-c 120 "$S1; instrmode 0 $SS bpm=128 fine=$2" 1500
        out=$(CHK freqwin "$WORK/bpm-ft$1-c.wav" 0.2 0.65 $4 1); verdict "Repitch BPM at 120 BPM, Finetune $2: $4 Hz before the Finetune FX (control)" $? "$out"
        out=$(CHK freqwin "$WORK/bpm-ft$1-c.wav" 0.95 1.4 $5 1); verdict "Repitch BPM at 120 BPM, Finetune $2 and the Finetune FX $3: $5 Hz after it (control)" $? "$out"
    done
fi
if has tail; then
    # --- A. Repitch Steps and the Finetune step FX (the same bug as review 2.1 Neon 28 in BPM mode): the note-on and the tempo change scaled the pitch by the
    # Steps ratio but not the Finetune part of it (finetunePitchControl) nor the pitch scale the Finetune FX works in. 24 steps over the 65,535 frames of a
    # sample of 890.2 Hz play it at x 0.2477 at 60 BPM (220.5 Hz), x 0.4954 at 120 BPM (441 Hz): the ratio is never 1, so the units of the FX matter at every tempo. The Finetune FX value is 100 + cents (100 = none, 200 = +100 cents, one semitone, x 1.0595)
    ST2="samplecres 0 65535 890.2 0"
    ST2L="$ST2; instrmode 0 $SS steps=24"
    # (1) a steady tempo of 60 BPM, FX on step 6 (1.5 s): (a) Finetune +100 on the instrument, the FX removes it. (b) none, the FX adds +100 cents
    for tc in "a 100 100 233.6 220.5" "b 0 200 220.5 233.6"; do
        set -- $tc
        XSTEPS="setstep 0 6 -1 0 $FX_FINE $3 -1 0" render st-ft$1-60 60 "$ST2L fine=$2" 2800
        out=$(CHK freqwin "$WORK/st-ft$1-60.wav" 0.6 1.3 $4 1); verdict "Repitch Steps at 60 BPM, Finetune $2: $4 Hz before the Finetune FX" $? "$out"
        out=$(CHK freqwin "$WORK/st-ft$1-60.wav" 1.7 2.3 $5 1); verdict "Repitch Steps at 60 BPM, Finetune $2 and the Finetune FX $3: $5 Hz after it" $? "$out"
    done
    # (2) the tempo goes 60 -> 120 at 0.25 s, the FX on step 6 (about 0.9 s): (a) 467.2 Hz then 441 Hz, (b) 441 Hz then 467.2 Hz. 120 BPM from the start is the control
    for tc in "a 100 100 467.2 441" "b 0 200 441 467.2"; do
        set -- $tc
        XSTEPS="setstep 0 6 -1 0 $FX_FINE $3 -1 0" MID="wait 250; tempo 120" render st-ft$1-chg 60 "$ST2L fine=$2" 1900
        out=$(CHK freqwin "$WORK/st-ft$1-chg.wav" 0.4 0.7 $4 1); verdict "Repitch Steps mid note (tempo 60 -> 120), Finetune $2: $4 Hz before the Finetune FX" $? "$out"
        out=$(CHK freqwin "$WORK/st-ft$1-chg.wav" 1.05 1.35 $5 1); verdict "Repitch Steps mid note (tempo 60 -> 120), Finetune $2 and the Finetune FX $3: $5 Hz after it" $? "$out"
        XSTEPS="setstep 0 6 -1 0 $FX_FINE $3 -1 0" render st-ft$1-c 120 "$ST2L fine=$2" 1400
        out=$(CHK freqwin "$WORK/st-ft$1-c.wav" 0.2 0.6 $4 1); verdict "Repitch Steps at 120 BPM, Finetune $2: $4 Hz before the Finetune FX (control)" $? "$out"
        out=$(CHK freqwin "$WORK/st-ft$1-c.wav" 0.95 1.35 $5 1); verdict "Repitch Steps at 120 BPM, Finetune $2 and the Finetune FX $3: $5 Hz after it (control)" $? "$out"
    done
    # --- B. Oscillator Pingpong on a short cycle: the kernel turns on the L - 1 positions of its ring (reflection at Loop Start + 0.5 and Loop End - 0.5), so the
    # round trip is 2 (L - 1) frames and the note played sharp by L / (L - 1) (+6.7 % at 16 frames, +0.15 % at 655). The ring stays L - 1 (the reverse kernel never
    # reads Loop End), the cycle scale counts it. C5 is 523.25 Hz on any length, also with the Reverse step FX (the Pingpong reverse kernel)
    for cy in "16 2756.25" "84 525" "655 67.2958"; do
        set -- $cy
        render pp-cyc$1 120 "samplecres 0 65535 $2 0; instrmode 0 $OSCP lp1=0 lp2=$1" 1200 60
        STEPFX="26 1" render pp-cyc$1-fx 120 "samplecres 0 65535 $2 0; instrmode 0 $OSCP lp1=0 lp2=$1" 1200 60
        out=$(CHK freq "$WORK/pp-cyc$1.wav" 523.25 0.05); verdict "Oscillator Pingpong C5 on a $1 frame cycle is 523.25 Hz" $? "$out"
        out=$(CHK freq "$WORK/pp-cyc$1-fx.wav" 523.25 0.05); verdict "Oscillator Pingpong C5 on a $1 frame cycle with the Reverse step FX is 523.25 Hz" $? "$out"
    done
    render pp-cyc84-c6 120 "samplecres 0 65535 525 0; instrmode 0 $OSCP lp1=0 lp2=84" 1200 72
    out=$(CHK freq "$WORK/pp-cyc84-c6.wav" 1046.5 0.05); verdict "Oscillator Pingpong C6 on a 84 frame cycle is 1046.5 Hz" $? "$out"
    # --- C. Osc retrig Keep on a loop of 0 and of 1 frame (nothing to keep: the guards of the phase code) and the Reverse step FX turning a gliding Oscillator
    # note over (syncOscRing moves the units of the glide with the ring). A loop of 0 or 1 frame plays a constant: the notes must not blow up, 8 notes in a row
    SINE="samplecres 0 65535 67.2958 0"
    X8="setstep 0 1 60 0 $STEPFX; setstep 0 2 60 0 $STEPFX; setstep 0 3 60 0 $STEPFX; setstep 0 4 60 0 $STEPFX; setstep 0 5 60 0 $STEPFX; setstep 0 6 60 0 $STEPFX; setstep 0 7 60 0 $STEPFX"
    for m in "0 0" "1 1"; do
        set -- $m
        for md in "fwd $OSC" "rev $OSCR" "pp $OSCP"; do
            set -- $m $md
            XSTEPS="$X8" render ok-l$1-$3-keep 120 "$SINE; instrmode 0 $4 lp1=0 lp2=$2 keep=1" 1200 60
            out=$(CHK finite "$WORK/ok-l$1-$3-keep.wav"); verdict "Osc retrig Keep ($3) on a loop of $1 frame(s): 8 notes render, no blow up" $? "$out"
        done
    done
    # the glide from C5 to C6 over 400 ms (a step at 0.5 s), the Reverse step FX on the next step (0.625 s) turns the note over in the middle of it.
    # Oscillator: forward at first, reverse after. Oscillator Rev: reverse at first, forward after. 523.25 Hz before the glide, 1046.5 Hz at its end
    for m in "fwdrev $OSC" "revfwd $OSCR"; do
        set -- $m
        XSTEPS="setstep 0 4 72 0 -1 0 -1 0; setstep 0 5 -1 0 26 1 -1 0" render gl84-$1 120 "samplecres 0 65535 525 0; instrmode 0 $2 lp1=0 lp2=84 glide=400" 1500 60
        out=$(CHK freqwin "$WORK/gl84-$1.wav" 0.2 0.45 523.25 0.4); lo=$?; out2=$(CHK freqwin "$WORK/gl84-$1.wav" 1.05 1.45 1046.5 0.4); ro=$?
        verdict "Oscillator ($1) on a 84 frame cycle, the Reverse step FX turns it over while it glides C5 to C6: 523.25 Hz before, 1046.5 Hz after" $((lo + ro)) "$out / $out2"
    done
fi
if has vtrk; then
    # the velocity tracking of a step volume (percent, 0..100, -1 = none): a full step (100) is as loud as the unset one (127) in instrMods.h, no offset.
    # Velocity to Finetune +100 %: the offset is (velocity - 127) / 127 x 100 cents, so an explicit 100 played 21 cents low (a 1.2 % lower pitch)
    for vv in -1 100 50; do
        case $vv in 50) hz=427.6;; *) hz=440;; esac   # volume 50 % = velocity 64: (64 - 127) / 127 x 100 = -49.6 cents
        render vt$vv 120 "samplecres 0 44100 440 0; instrmode 0 $LF lp1=0 lp2=65000; modamt 0 7 100; setstep 0 0 60 0 -1 0 -1 0 $vv" 1400 60
        out=$(CHK freqwin "$WORK/vt$vv.wav" 0.1 1.3 $hz 0.4); verdict "Velocity tracking: step volume $vv with Velocity to Finetune +100 % plays $hz Hz" $? "$out"
    done
fi
if has bpmrt; then
    # the row and the project: Params > Effects (F8), F6 is Repitch, Down from Off goes to the BPM side (0 BPM, 1 BPM, 2 BPM), Up back, Delete is Off.
    # The value lives in the .pti (bit 22 and the high byte of wavetableCurrentWindow): Save As, back to Off, Open brings 2 BPM back
    sd="$WORK/sd_bpmrt"; rm -rf "$sd"; mkdir -p "$sd/Plugins/Master" "$sd/Plugins/Synth"
    timeout 300 "$BIN" "$sd" "wait 500; seimport 0 44100; instr 0; tap Params; wait 500; tap F8; wait 500; tap F6; repitch 0; tap Down; repitch 0; tap Down; tap Down; wait 300; repitch 0; shot $WORK/bpm_row.png; fmclear; saveproj Projects Gbpm; fmclear; tap Up; tap Up; tap Up; repitch 0; fmclear; openproj Projects Gbpm; repitch 0; tap Pattern; wait 300; instr 0; tap Params; wait 500; tap F8; wait 500; tap F6; tap Delete; repitch 0; tap Up; tap Up; wait 300; repitch 0; shot $WORK/steps_row.png" > "$WORK/bpmrt.log" 2>&1 || { echo "ui_shot failed (bpmrt)"; tail -3 "$WORK/bpmrt.log"; }
    mapfile -t R < <(grep '^repitch 0 ' "$WORK/bpmrt.log" | sed 's/^repitch 0 mode [0-9]* value \([-0-9]*\).*/\1/')
    verdict "Repitch row starts Off" "$([ "${R[0]:-x}" = 0 ]; echo $?)" "value ${R[0]:-none}"
    verdict "Down from Off is 0 BPM (value -1)" "$([ "${R[1]:-x}" = -1 ]; echo $?)" "value ${R[1]:-none}"
    verdict "two more Down: 2 BPM (value -3)" "$([ "${R[2]:-x}" = -3 ]; echo $?)" "value ${R[2]:-none}"
    verdict "three Up: Off again" "$([ "${R[3]:-x}" = 0 ]; echo $?)" "value ${R[3]:-none}"
    verdict "Open of the saved project brings 2 BPM back (.pti round trip)" "$([ "${R[4]:-x}" = -3 ]; echo $?)" "$(grep -E '^(saveproj|openproj)' "$WORK/bpmrt.log" | tr '\n' ' ')value ${R[4]:-none}"
    verdict "Delete on the row is Off" "$([ "${R[5]:-x}" = 0 ]; echo $?)" "value ${R[5]:-none}"
    verdict "Up from Off is Steps as before (2 steps)" "$([ "${R[6]:-x}" = 2 ]; echo $?)" "value ${R[6]:-none}"
    [ -n "$KEEP" ] && { mkdir -p "$KEEP"; cp "$WORK"/bpm_row.png "$WORK"/steps_row.png "$KEEP/" 2>/dev/null; }
fi
if [ "$fails" -eq 0 ]; then echo "RESULT: GREEN ($checks checks)"; else echo "RESULT: RED ($fails failing of $checks)"; exit 1; fi
