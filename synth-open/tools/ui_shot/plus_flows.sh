#!/bin/bash
# plus_flows.sh [plus|mini|both]   (ref/ff-imx-port-plan.md P4)
# One .flow per FF feature on the Tracker+ / Mini sim: Project Settings page, 4 FX flip, Parts arrange and play, Follow chord,
# Scale snap, Master Inserts (Plus: Shift + Saturation, Mini: the Menu popup's Inserts mode), Play stop lock (Plus: Config key, Mini: Menu box 7),
# synth patch value (Mini: Menu box 1, F8, Mid, the + / - keys),
# the Patch and Morph FX (P12). Every flow ends on a state read: an expect peek, or the poke trace poke_ok checks (P8). Replays flows/*.flow with the devtools mirror replay.ts against this tree's BRIDGE=1 plus or mini ui_shot (build it first: plus_smoke.sh
# or mini_smoke.sh does). Host only. Exit 0 when every replay held. FLOWS=GLOB runs only the flows whose file name matches (e.g. '*_order*').
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
. "$HERE/smoke_defaults.sh"
WHICH="${1:-both}"
if [ -z "${DEVTOOLS_DIR:-}" ]; then
    for d in "$HOME/prj/poly-devtools/.wt/main" "$HOME/prj/poly-devtools/.wt/rel141-int"; do
        [ -f "$d/tools/mirror/replay.ts" ] && { DEVTOOLS_DIR="$d"; break; }
    done
fi
[ -f "${DEVTOOLS_DIR:-/x}/tools/mirror/replay.ts" ] || { echo "plus_flows: DEVTOOLS_DIR must hold tools/mirror/replay.ts" >&2; exit 2; }
[ "${SMOKE_PRINT_DEFAULTS:-0}" = 1 ] && { echo "plus_flows defaults: DEVTOOLS_DIR=$DEVTOOLS_DIR"; exit 0; }
case "$WHICH" in plus) MS="plus";; mini) MS="mini";; both) MS="plus mini";; *) echo "usage: plus_flows.sh [plus|mini|both]" >&2; exit 2;; esac
fails=0
# *_inserts flows (P6 r4, P8): a card with the pinned dirt.plg in /Plugins/Master (engines/external.py, effects-os, sha256 checked, or DIRT_PLG=FILE),
# the sim traces both insert slots to a poke file (UISHOT_TRACE_INSERTS, host_poke.cpp) and the flow passes only when insert 1 ran Dirt
INS_CARD="${TMPDIR:-/tmp}/plus_flows_card.$$"
stage_inserts() {
    [ -s "$INS_CARD/Plugins/Master/dirt.plg" ] && return 0
    local fx="${TMPDIR:-/tmp}/plus_flows_fx.$$"
    rm -rf "$INS_CARD" "$fx"; mkdir -p "$INS_CARD/Plugins/Master" "$fx"
    if [ -n "${DIRT_PLG:-}" ]; then cp "$DIRT_PLG" "$INS_CARD/Plugins/Master/dirt.plg"
    else python3 -I "$ROOT/engines/external.py" fetch "$fx" --from-local --set effects-os >/dev/null && cp "$fx/dirt.plg" "$INS_CARD/Plugins/Master/dirt.plg"; fi
    rm -rf "$fx"
    [ -s "$INS_CARD/Plugins/Master/dirt.plg" ]
}
# *_logos flows (P7): a card with pluck.plg and alco.plg and their .plgi logos in /Plugins/Synth (LOGO_CARD, default the OG emu card), the sim
# traces the logo slots to a poke file (UISHOT_TRACE_LOGOS, host_poke.cpp)
LOGO_SRC="${LOGO_CARD:-$HOME/prj/poly/build/emu/card-200/Plugins/Synth}"
LOGO_CARD_DIR="${TMPDIR:-/tmp}/plus_flows_logos.$$"
# *_order.flow: a card with an empty /Plugins folder (the order file can be written, replay.ts adds the emu card's engines), and the head of
# the list the flow ends on: DIRT hidden and gone,
# WTFM hidden but at the top because Synth 1 of the default project plays it (the MK66 rule, docs/synth_order.md 4)
ORDER_CARD="${TMPDIR:-/tmp}/plus_flows_order.$$"
SPLAY_CARD="${TMPDIR:-/tmp}/plus_flows_splay.$$"
DEV_CARD="${TMPDIR:-/tmp}/plus_flows_dev.$$"
ORDER_EXPECT=${ORDER_EXPECT:-WTFM|ACD|FAT|VAP|PERC|CHIP}
# *_units flows (P7 polish): the value text PLK's Pick Pos shows at its default on the MK66 (OG emu synthfmt)
UNITS_EXPECT="${UNITS_EXPECT:-Pick Pos = 35%}"
stage_logos() {
    [ -s "$LOGO_CARD_DIR/Plugins/Synth/alco.plgi" ] && return 0
    rm -rf "$LOGO_CARD_DIR"; mkdir -p "$LOGO_CARD_DIR/Plugins/Synth"
    cp "$LOGO_SRC/pluck.plg" "$LOGO_SRC/pluck.plgi" "$LOGO_SRC/alco.plg" "$LOGO_SRC/alco.plgi" "$LOGO_CARD_DIR/Plugins/Synth/" 2>/dev/null
}
# *_scrollplug flows (engine-scroll freeze, Round 4): a card with every engine plugin of LOGO_SRC (the release kit's .plg and .plgi, the pinned
# Mini card has none), the flow's own order: line writes /Plugins/synth-order.txt
SCROLL_CARD_DIR="${TMPDIR:-/tmp}/plus_flows_scroll.$$"
stage_scroll() {
    rm -rf "$SCROLL_CARD_DIR"; mkdir -p "$SCROLL_CARD_DIR/Plugins/Synth"
    cp "$LOGO_SRC"/*.plg "$LOGO_SRC"/*.plgi "$SCROLL_CARD_DIR/Plugins/Synth/" 2>/dev/null
    [ -s "$SCROLL_CARD_DIR/Plugins/Synth/phz.plg" ] && [ -s "$SCROLL_CARD_DIR/Plugins/Synth/ju6.plg" ] && [ -s "$SCROLL_CARD_DIR/Plugins/Synth/fm4.plg" ]
}
# every other flow (KIT=1, the default): a card with the release kit's Plugins/Synth (LOGO_SRC .plg and .plgi, without chip.plg: the IMX image
# refuses it, package_release.sh --imx leaves it out), so the flows meet the unit's heap with the card engines loaded (the IMX heap model of
# host_imxheap.cpp ends a run that freezes the unit with a FREEZE line, printed with the FAIL). KIT=0: no card, replay.ts installs the pinned set
KIT_CARD_DIR="${TMPDIR:-/tmp}/plus_flows_kit.$$"
stage_kit() {
    [ -s "$KIT_CARD_DIR/Plugins/Synth/phz.plg" ] && return 0
    rm -rf "$KIT_CARD_DIR"; mkdir -p "$KIT_CARD_DIR/Plugins/Synth"
    cp "$LOGO_SRC"/*.plg "$LOGO_SRC"/*.plgi "$KIT_CARD_DIR/Plugins/Synth/" 2>/dev/null
    rm -f "$KIT_CARD_DIR/Plugins/Synth/chip.plg" "$KIT_CARD_DIR/Plugins/Synth/chip.plgi"
    [ -s "$KIT_CARD_DIR/Plugins/Synth/phz.plg" ]
}
# *_wave* flows (parity R4 rows 7 and 20): the logo card plus /Waves with three small wave files (two cycles of 600 frames, 16 bit mono, names that sort
# a_very_long_wave_file_name_zz < alpha < zeta). WAVES=0 stages the card without /Waves (the rows must stay hidden)
WAVE_CARD_DIR="${TMPDIR:-/tmp}/plus_flows_waves.$$"
stage_waves() {
    stage_logos || return 1
    rm -rf "$WAVE_CARD_DIR"; cp -R "$LOGO_CARD_DIR" "$WAVE_CARD_DIR" || return 1
    [ "$1" = nowaves ] && return 0
    mkdir -p "$WAVE_CARD_DIR/Waves"
    python3 -I - "$WAVE_CARD_DIR/Waves" <<'PY'
import math, struct, sys, wave
d = sys.argv[1]
def put(name, f):
    w = wave.open(d + '/' + name, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
    w.writeframes(b''.join(struct.pack('<h', int(32000 * f(i / 600.0))) for i in range(600))); w.close()
put('alpha.wav', lambda t: math.sin(2 * math.pi * t))
put('a_very_long_wave_file_name_zz.wav', lambda t: 2 * (t % 1.0) - 1)
put('zeta.wav', lambda t: 1.0 if (t % 1.0) < 0.5 else -1.0)
PY
}
# mini_keys_ok FLOW: a flow that runs on the Mini sim presses only keys of the Mini panel (devtools keys.ts MINI_PANEL_KEYS: F1-F8, Note Instr
# Vol Fx Play Rec Insert Delete Copy Shift, the d-pad, Mid Menu Fn1-4 Plus10 Plus1 Minus1 Minus10), no pad and no enc step, also not through the
# snippets that press Plus keys (boot-to-pattern, goto-*, select-*). The sim takes every key id, so a Plus key would pass on the Mini (P8)
MINI_OK='F[1-8]|Note|Instr|Vol|Fx|Play|Rec|Insert|Delete|Copy|Shift|Up|Down|Left|Right|Mid|Menu|Fn[1-4]|Plus10|Plus1|Minus1|Minus10'
mini_keys_ok() {
    local bad
    bad=$(grep -nE '^[[:space:]]*(tap|tap-if|press|release|hold)[[:space:]]' "$1" | grep -vE "^[0-9]+:[[:space:]]*(tap|tap-if|press|release|hold)[[:space:]]+(${MINI_OK})([[:space:]]|$)")
    bad+=$(grep -nE '^[[:space:]]*(pad|enc)[[:space:]]|^[[:space:]]*use[[:space:]]+(boot-to-pattern|goto-|select-)' "$1")
    [ -z "$bad" ] && return 0
    echo "$bad" | head -3; echo "not a Mini key or step"; return 1
}
# poke_ok FLOW OUT: the poke read that ends a traced flow (host_poke.cpp traces)
#   *_inserts   insert 1 ran Dirt
#   *_playlock  the play state went 1 then 0 and nothing else: the second Play did not stop the pattern, Shift + Play did
#   *_logos     the last logo line: PLK has a list and an editor slot in RAM_G, ALCO a list slot ("logos n=N NAME:stored:list:editor ...")
#   *_grid      the last section tile line of the patch editor grid (synthgrid line): ten tiles, Combine and Sub among them, each with a label
#               and an icon (P7 polish 2, ALCO)
#   *_units     the last value text of the selected patch editor parameter (synthtext line) is the MK66 text UNITS_EXPECT (P7 polish)
#   *_patch     one parameter of the patch editor, the last three value changes went up, then down, and the value ends above where it started
#   *_vary      the Vary amount reaches 20, then the values of Synth 1 move away (F4) and end where they were at 20 (Shift + F4) (P12)
#   *_morphtarget  the Morph target of Synth 1 went 1, 2, 3 and nothing else, the last heading is "Slot 0  Morph 3:" (P12, Shift + encoder on the slot place on Tracker+, Shift + Right on the Mini)
#   *_follow    one track's Follow chord mode went Snap, Transp, Tr+Snap, Off (1 2 3 0) and no other track changed
#   *_parts     in this order the Parts view came up, Build went on, the list grew to 2 Parts, then Part 1 played from Arrange with Part 1
#               selected, and the flow ends stopped in Arrange with 2 Parts in the list
#   *_partstart (R5 M1) the start step of track 1 of Part 1 went 1, 2, 3, 2 (held track + Shift + Down / Down / Down / Up on the Mini) and no other track moved
#   *_partpads  (R5 M2) the Mini note keyboard on the Parts page: pattern 37 on track 1 (F1), Bank 3 and pattern 97 (Shift + F3), Length 3 bars = 48 steps (Shift + F3 after Oct-),
#               start step 32 of the held track 1 (Shift + F3 with F1 held), the poke read is the Parts trace
#   *_chordpads (R5 M3) step 1 of track 1 (synth instrument 64, Fx slot 14:0 = MIDI Chord) got the chord 14:5 (maj) from F1 + F5 + F8 held on the Mini note keyboard, which stayed open on the Fx key
#   *_splaykeys (R5 M4) the Synth play page with the Mini note keyboard: a held note, and after Oct+ a held note an octave above it (two cells a+12 seen held)
#   *_features  Play stop lock went on once (0 -> 1) and stays on (the rows hidden without /.develop are plus_hidden_features.sh, the replay card always has it)
#   *_order     the Model list as drawn (orderLine): the edit mode showed ACD|FAT|VAP|-WTFM|-DIRT|PERC|CHIP (PERC moved below DIRT, DIRT and
#               WTFM hidden, the card's plugin engines follow), the list ends out of the edit mode starting ORDER_EXPECT with no DIRT. The
#               list out of the edit mode is read from /Plugins/synth-order.txt of the card (replay.ts plays on a copy of it), so its order
#               proves the file was written: without it the default order ACD|FAT|VAP|WTFM|PERC|DIRT|CHIP comes back (P12 round 6)
#   *_splay     the Synth play page (splayLine): open with the MIDI in mode of the page (5) and the voices only on part A (Synth 1), a held
#               cell (note:1), then an open line with no cell, and the last line closed with the MIDI in mode back to 0 (P12 round 7)
#   *_tablerel  (parity R4 row 32, UISHOT_TRACE_PLUGPART) after the MIDI note off of a live note on Synth 1 playing ALCO the table still ran while the part
#               sounded (act 1, mask 0001), then both ended: the Table follows the release tail of a plugin engine
#   *_bendtable (parity R4 row 11, UISHOT_TRACE_PLUGPART) the table rows' volumes 50 and 25 reached the plugin part (tgain) and went back to 100, the
#               Synth play page set the part's bend range to Bend 7 (bend 700) and back to 2 (200) on leaving
#   *_plugtape  (parity R4 row 30, UISHOT_TRACE_PLUGPART) a Tape W on the note step of Synth 1 playing ALCO put the part into the run-down (tmode 1) while it
#               sounded and ended with the voice silent
#   *_waves     (parity R4 row 7, UISHOT_TRACE_SYNTHTEXT) ALCO on a card with /Waves: the A File row is listed and reads the file name (zeta)
#   *_macrowave (parity R4 row 20, macropick) the macro target list of ALCO holds the 2 wave file parameters
#   *_nowaves   same card without /Waves: the A File row is hidden
#   *_view      (parity R4 row 14, UISHOT_TRACE_SYNTHVIEW) the patch editor of Synth 1 playing ALCO drew the engine's cycle view (shown 1, points not all zero)
#   *_tables    track 1 ran table 1 on Synth 1 (instrument 64) from row 0 into a later row, and no table runs at the end (IMX round 2)
#   *_partauto  Synth 1's Pan and Reverb send went +40 / +30 with the store mask 5 and came back to the base. The replay runs with --wav
#               (an offline replay without it never starts the audio callback, so updateSynthAuto never runs) and the pokes come 7 s and 9 s after
#               the first pattern screen (the console boot ends about 6 s after it, no audio block runs before that) (IMX round 3)
#   *_autoparam / *_automacro (parity R2 row 1) slot 1 of Synth 1 drives the engine param Shape 1 / the macro M1 of the stock patch, the value
#               moves between the synthauto reads and is back at its base after Off. Shape 1 starts at 0.5 (synthparam poke) so the LFO clamps on
#               neither side and the base check tells a restore from a clamp. The --wav callback of this replay ends about 28 s after the
#               pattern screen (T= of the reads), so Off must come before that or the release block never runs
#   *_synthauto the Synth Automation page (IMX round 3): slot 1 of Synth 1 went to an LFO on Part Pan (slot0 1:0), the engine took the Pan
#               destination (engine mask bit 0) with at least two different Pan values, and at the end slot 1 is Off, the store mask 0, the
#               engine mask 0 and the Pan back where it was before the slot went on. Replayed with --wav (the LFO runs in the audio callback)
#   *_chance    (IMX round 4, UISHOT_TRACE_FFSTATE) the Chance 0 % note never reached the synth part, the plain note and the COND note did (>= 2 each), the run ended stopped
#   *_tape      the voice of track 1 started, stopped on the Tape step while the pattern still ran (pl 1) and started again on a later pass
#   *_plen      track 1 was cut to 4 steps (tlen 3,31,31) and sounded at least 3 times as often as track 2
#   *_seed      with seed 7 the first 5 note ons of two Plays came in the same order (both takes seen, the seed stays 7)
#   *_duck      send ducking on Synth 1 (source 11) at 80 % pulled the duck gain below 300 permille (dgmin) with the source 11 and depth 80 kept
#   *_playmodes the play modes 1-Shot Rev, Pingpong Rev and Oscillator (pm 8 9 10) each started the voice (a start while that mode was set), the Oscillator voice still sounded 1.5 s after the time a 1-Shot Rev voice lasts (it loops), the 1-Shot Rev voice lasted > 0.8 s and a 1-Shot with Repitch Steps 4 lasted under 0.8 of that
#   *_missing   (parity R1 row 5) the setup stored engine 99 on Synth 1, saved and reopened the project (fmsave + fmopen ran), the flow asserts the popup and the page
#   *_strumq    (parity R1 row 8) the Strum ramp depth the IMX host answers to the PLUG_EXT_STRUM query (strumq lines): 100, then 90, never NULL (-1) after it was seen
#   *_strumid   (parity R1 row 9) the sounding voices of Synth 1 (PLK, 4 voices) and those with a sequencer note id (strumid lines): a strummed 3 note chord reaches 3 and 3
#   *_splaycfg  (parity R1 row 12) the card holds /Features/synthplay.cfg with "bend 7": the page opens with Bend 7 (splaypage), turns it to 8 and the file says 8 (splaycfg)
#   *_develop   (parity R1 rows 23 and 24) the card holds /.develop: Developer mode and Demo start are listed on Config > Features and switched on (featrows lines): 1 1 0 0 1, then 1 1 1 0 1, then 1 1 1 1 1
#   *_ab        the A/B mode of the page: as *_splay with part B on (partb > 0) and 4 voices on each side of the pair (the stock pool)
poke_ok() {
    case "$1" in
        *_strumq.flow) awk '/^strumq /{v=$2; if (v==100) a=1; if (a && v==90) b=1; if (a && v==-1) bad=1; last=v} END{exit !(a && b && !bad && last==90)}' "$2" 2>/dev/null && return 0
            echo "poke: the PLUG_EXT_STRUM query did not answer 100 and then 90";;
        *_strumid.flow) awk '/^strumid /{if ($2>=3 && $3==$2) ok=1; if ($2>=3 && $3<$2) bad=1} END{exit !(ok && !bad)}' "$2" 2>/dev/null && return 0
            echo "poke: not every voice of the strummed chord carries the note id of its step";;
        *_splaycfg.flow) awk '/^splaypage /{pg=pg $2 ","} /^splaycfg /{cf=cf $2 ","} END{exit !(pg ~ /7,8,$/ && cf ~ /7,8,$/)}' "$2" 2>/dev/null && return 0
            echo "poke: the page did not open with Bend 7 from the card file and write Bend 8 back";;
        *_develop.flow) awk '/^featrows /{r=r $2 $3 $4 $5 $6 ","} END{exit !(r ~ /11001,11101,11111,$/)}' "$2" 2>/dev/null && return 0
            echo "poke: the Developer mode and Demo start rows were not listed and switched on";;
        *_missing.flow) grep -q "^fmopen .* started=1" "$2" 2>/dev/null && return 0
            echo "poke: the setup did not save and reopen the project with the Missing engine";;
        *_chance.flow) awk '/^ffstate /{n=split($9, e, ","); delete c; for (i=1; i<=n; i++) {split(e[i], kv, ":"); c[kv[1]]=kv[2]} last=$3; ok=(c[48]==0 && c[50]>=2 && c[52]>=2 && $11 ~ /^4:0,/)}
                END{exit !(ok && last==0)}' "$2" 2>/dev/null && return 0
            echo "poke: the Chance 0 % note sounded, or the plain and COND notes did not sound twice";;
        *_tape.flow) awk '/^ffstate /{split($21, st, ","); split($23, pl, ","); if (st[1]>=1 && !a) a=1; if (a==1 && pl[1]==0 && $3==1) {a=2; s=st[1]} if (a==2 && st[1]>s && $3==1) b=1}
                END{exit !b}' "$2" 2>/dev/null && return 0
            echo "poke: the voice of track 1 did not stop on the Tape step and start again on a later pass";;
        *_plen.flow) awk '/^ffstate /{n=split($9, e, ","); delete c; for (i=1; i<=n; i++) {split(e[i], kv, ":"); c[kv[1]]=kv[2]} t=$7; a=c[48]+0; b=c[50]+0}
                END{exit !(t ~ /^3,31,31$/ && b>=2 && a>=3*b)}' "$2" 2>/dev/null && return 0
            echo "poke: track 1 is not cut to 4 steps (3,31,31) or did not sound 3 times as often as track 2";;
        *_seed.flow) awk '/^ffstate /{n=split($9, e, ","); delete c; for (i=1; i<=n; i++) {split(e[i], kv, ":"); c[kv[1]]=kv[2]}
                if ($3==1 && pp==0) play++; pp=$3
                for (k=48; k<56; k++) if (c[k]+0 > o[k]+0 && play>=1 && play<=2) {cnt[play]++; if (cnt[play]<=5) seq[play]=seq[play] k " "}
                for (k=48; k<56; k++) o[k]=c[k]; sd=$5}
                END{exit !(play==2 && cnt[1]>=5 && cnt[2]>=5 && seq[1]==seq[2] && sd==7)}' "$2" 2>/dev/null && return 0
            echo "poke: the first 5 note ons of the two seeded Plays differ, or a Play did not come, or the seed is not 7";;
        *_duck.flow) awk '/^ffstate /{split($13, d, ","); g=$15; sd=d[1]; dp=d[2]} END{exit !(g<300 && sd==11 && dp==80)}' "$2" 2>/dev/null && return 0
            echo "poke: the duck gain never went below 300 permille with source 11 (Synth 1) at 80 %";;
        *_playmodes.flow) awk '/^ffstate /{split($23, pl, ","); pm=$17; rs=$19; t=$NF; sub(/^T=/, "", t); t+=0
                if (pl[1]==1 && pp==0) {on[pm]=1; ton=t; mon=pm; rson=rs} if (pl[1]==0 && pp==1) {dur[mon]=t-ton; if (mon==0 && rson>0) rdur=t-ton}
                if (pl[1]==1 && mon==10 && dur[8]>0 && t-ton>dur[8]+1500) loop=1; pp=pl[1]}
                END{exit !(on[8] && on[9] && on[10] && loop && dur[8]>800 && rdur>0 && rdur<0.8*dur[8])}' "$2" 2>/dev/null && return 0
            echo "poke: 1-Shot Rev, Pingpong Rev and Oscillator did not each start the voice or Repitch Steps stayed 0";;
        *_splay.flow) awk '/^splay /{if ($3==1 && $5==5 && $11>0 && $12==0 && $13==0) o=1; if (o && $3==1 && $0 ~ / cells .*[0-9]+:1/) h=1;
                if (h && $3==1 && $0 ~ / cells$/) e=1; l3=$3; l5=$5} END{exit !(o && h && e && l3==0 && l5==0)}' "$2" 2>/dev/null && return 0
            echo "poke: the page did not open voiced on part A, sound a held note, let go of it and close";;
        *_ab.flow) awk '/^splay /{if ($3==1 && $5==5 && $9>0 && $11==4 && $12==4) o=1; if (o && $3==1 && $0 ~ / cells .*[0-9]+:1/) h=1;
                if (h && $3==1 && $0 ~ / cells$/) e=1; l3=$3; l5=$5} END{exit !(o && h && e && l3==0 && l5==0)}' "$2" 2>/dev/null && return 0
            echo "poke: the page did not open with B on and 4 + 4 voices, sound a held note, let go of it and close";;
        *_inserts.flow) grep -q ' 1=running:Dirt' "$2" 2>/dev/null && return 0; echo "poke: insert 1 never ran Dirt";;
        *_playlock.flow) [ "$(sed -n 's/^playing \([01]\) .*/\1/p' "$2" 2>/dev/null | tr -d '\n')" = 10 ] && return 0; echo "poke: play state is not 1 then 0";;
        *_logos.flow) awk '/^logos /{l=$0} END{if (l !~ / PLK:[0-9]+:[0-9]+:[0-9]+( |$)/ || l !~ / ALCO:[0-9]+:[0-9]+:-?[0-9]+( |$)/) exit 1}' "$2" 2>/dev/null \
                && return 0; echo "poke: PLK list + editor logo or ALCO list logo not in RAM_G";;
        *_grid.flow) awk '/^synthgrid /{l=$0} END{n=split(l, t, / \| /); if (l !~ /^synthgrid n=10 / || n != 11 || l !~ /:Combine\/[0-9]+( |$)/ \
                || l !~ /:Sub\/[0-9]+( |$)/) exit 1; for (i = 2; i <= n; i++) if (t[i] ~ /:\// || t[i] ~ /\/-1$/) exit 1}' "$2" 2>/dev/null \
                && return 0; echo "poke: the ALCO grid is not ten tiles each with a label and an icon";;
        *_units.flow) [ "$(sed -n 's/^synthtext pos [0-9]* id [0-9]* //p' "$2" 2>/dev/null | tail -1)" = "$UNITS_EXPECT" ] && return 0
            echo "poke: the selected parameter does not read '$UNITS_EXPECT'";;
        *_patch.flow) awk '/^synthval /{pos=$3; id=$5; n[pos" "id]++; v[pos" "id, n[pos" "id]]=$NF; last=pos" "id}
                END{k=last; c=n[k]; if (c < 5) exit 1; a=v[k,c-4]; b=v[k,c-1]; e=v[k,c]; exit !(b>a && e<b && e>a)}' "$2" 2>/dev/null && return 0
            echo "poke: the patch value did not go up then down";;
        # parity R3 row 6: the edited value (b, above a non-zero base a) is the value the patch editor shows after the Model list step away and back
        *_modelkeep.flow) awk '/^synthval /{k=$3" "$5; n[k]++; if (n[k]==1) a[k]=$NF; if ($NF+0>b[k]+0) b[k]=$NF; last=k; e=$NF}
                END{k=last; exit !(n[k]>=3 && a[k]+0>0 && b[k]+0>a[k]+0 && e==b[k])}' "$2" 2>/dev/null && return 0
            echo "poke: the edited patch value (above its non-zero Init base) is not the value after the step away and back";;
        # parity R3 row 3: A = slot 0's M1 table and automation slot 1, B = slot 1's. The Patch FX (steps 1 and 17) switches A B A ..., Program in 1 then 0 gives B then A
        *_ptfxcfg.flow) awk '/^ptcfg part 0 /{st=($9 ~ /^0:[0-9]+:2:0.3$/ && $11=="0:-1") ? "A" : (($9 ~ /^1:[0-9]+:5:0.6$/ && $11 ~ /^1:[0-9]+$/ && $7==1) ? "B" : "X")
                if (st!=ls) s=s st; ls=st; if (pg!="") {pr=pr pg st; pg=""}} /^progin 1 /{pg=$3}
                END{nb=gsub(/B/, "B", s); exit !(s ~ /^A(BA)+$/ && nb>=3 && pr=="1B0A")}' "$2" 2>/dev/null && return 0
            echo "poke: the Patch FX and Program in did not switch the M1 table and automation slot 1 of Synth 1 between slot 0 and slot 1 (A B A)";;
        *_morphtarget.flow) [ "$(sed -n 's/^morph part 0 target \([0-9]*\) .*/\1/p' "$2" 2>/dev/null | uniq | tr '\n' ' ')" = "1 2 3 " ] \
            && [[ "$(grep '^morph part 0 ' "$2" 2>/dev/null | tail -1)" == 'morph part 0 target 3 heading label Slot 0  Morph 3:'* ]] && return 0
            echo "poke: the Morph target of Synth 1 did not go 1, 2, 3 with the heading Slot 0  Morph 3:";;
        *_vary.flow) grep '^vary part 0 ' "$2" 2>/dev/null | awk '{p[NR]=$5; h[NR]=$7} END{if (NR < 3) exit 1; k=0; for (i=1; i<=NR; i++) if (p[i]==20 && !k) k=i;
                if (!k) exit 1; moved=0; for (i=k; i<=NR; i++) if (h[i]!=h[k]) moved=1; exit !(moved && h[NR]==h[k] && p[NR]==20)}' && return 0
            echo "poke: the amount did not reach 20 or the values did not move and come back";;
        *_follow.flow) [ "$(awk '/^follow track /{t[$3]=1; m=m $5} END{n=0; for (k in t) n++; print n ":" m}' "$2" 2>/dev/null)" = 1:1230 ] && return 0
            echo "poke: follow mode of one track is not Snap, Transp, Tr+Snap, Off";;
        *_partstart.flow) awk '/^parts /{if ($7==1 && $9==1 && $3>=1) {split($15, a, ","); split($17, b, ","); if (a[1]==1) s1=1; if (a[1]==2) s2=1; if (a[1]==3) s3=1; if (a[1]==2 && s3) back=1; l=$15; lp=$17; if (a[2]+a[3]+a[4]>0) other=1}}
                END{exit !(s1 && s2 && s3 && back && l=="2,0,0,0" && lp ~ /^[1-9][0-9]*,/ && !other)}' "$2" 2>/dev/null && return 0
            echo "poke: the start step of track 1 did not go 1, 2, 3, 2 with the other tracks at 0";;
        *_partpads.flow) awk '/^parts /{if ($7==1 && $9==1 && $3>=1) {split($17, b, ","); split($15, a, ","); if (b[1]==37) p37=1; if (p37 && b[1]==97) p97=1; if (p97 && $19==48) l48=1; if (l48 && a[1]==32) s32=1; l=$19; ls=a[1]; lp=b[1]}}
                END{exit !(p37 && p97 && l48 && s32 && lp==97 && ls==32 && l==48)}' "$2" 2>/dev/null && return 0
            echo "poke: the keyboard did not give track 1 pattern 37, then 97 (Bank 3), Length 48 (3 bars) and start step 32 (bar 3 with the track held)";;
        *_chordpads.flow) awk '/^step0 /{if ($5==64 && $7=="14:0,0:0" && $9==1) o=1; if (o && $3>0 && $7=="14:5,0:0") w=1; l=$7; lk=$9} END{exit !(o && w && lk==1 && l=="14:5,0:0")}' "$2" 2>/dev/null && return 0
            echo "poke: the Mini keyboard did not stay open on the MIDI Chord cell, or the held C E G did not write maj (14:5) into step 1";;
        *_splaykeys.flow) awk '/^splay /{if ($3==1 && $0 ~ / cells /) {i=index($0, " cells "); r=substr($0, i+7); n=split(r, t, " "); for (k=1; k<=n; k++) {split(t[k], kv, ":"); if (kv[2]==1) seen[kv[1]]=1}} lo=$3} END{ok=0; for (a in seen) if ((a+12) in seen) ok=1; exit !(ok && lo==0)}' "$2" 2>/dev/null && return 0
            echo "poke: the note keyboard did not hold one note and one an octave above it on the Synth play page, or the page did not close";;
        *_parts.flow) awk '/^parts /{if ($7==1) v=1; if (v && $9==1) b=1; if (b && $3==2) c=1; if (c && $9==0 && $5==0 && $13==0) p=1; lc=$3; lb=$9; lp=$13}
                END{exit !(p && lc==2 && lb==0 && lp==-1)}' "$2" 2>/dev/null && return 0
            echo "poke: Parts list is not view, Build, 2 Parts, Arrange at Part 1, Part 1 played, stopped";;
        *_features.flow) [ "$(sed -n 's/^playstoplock \([01]\) .*/\1/p' "$2" 2>/dev/null | tr -d '\n')" = 1 ] && return 0
            echo "poke: Play stop lock did not go on once";;
        *_order.flow) local last; last=$(grep '^order ' "$2" 2>/dev/null | tail -1 | sed 's/.* rows //')
            grep -qE '^order label label Edit list\|.* rows ACD\|FAT\|VAP\|-WTFM\|-DIRT\|PERC\|CHIP(\||$)' "$2" 2>/dev/null \
            && [[ "$last|" == "$ORDER_EXPECT|"* ]] && [[ "|$last|" != *"|DIRT|"* ]] && return 0
            echo "poke: the edit mode did not show ACD|FAT|VAP|-WTFM|-DIRT|PERC|CHIP or the list does not start $ORDER_EXPECT without DIRT";;
        *_tablerel.flow) awk '/^trackmidi off/{o=1} o && /^plugpart /{if ($3==1 && $15!="0000") run=1; if ($3==0 && run) tail=1; last=$15; la=$3}
                END{exit !(o && run && tail && last=="0000" && la==0)}' "$2" 2>/dev/null && return 0
            echo "poke: the table did not run on through the release tail of the plugin voice and end with it";;
        *_bendtable.flow) awk '/^plugpart /{if ($9==50) a=1; if ($9==25) b=1; if (a && b && $9==100) c=1; if ($5==700) o=1; if (o && $5==200) e=1; lg=$9; lb=$5}
                END{exit !(a && b && c && o && e && lg==100 && lb==200)}' "$2" 2>/dev/null && return 0
            echo "poke: the plugin part did not take the table volumes 50 and 25 back to 100 and the page Bend 7 (700) back to 2 (200)";;
        *_plugtape.flow) awk '/^plugpart /{if ($11==1 && $3==1) a=1; if (a && $11==0 && $3==0) b=1}
                END{exit !(a && b)}' "$2" 2>/dev/null && return 0
            echo "poke: the plugin part did not run down (tmode 1 while sounding) on the Tape step and end silent";;
        *_waves.flow) awk '/^synthtext /{if ($5==71 && $0 ~ /A File = zeta/) ok=1} END{exit !ok}' "$2" 2>/dev/null && return 0
            echo "poke: the A File row of ALCO did not read the card's file name zeta";;
        *_macrowave.flow) awk '/^macropick /{if ($3>60 && $5==2) ok=1} END{exit !ok}' "$2" 2>/dev/null && return 0
            echo "poke: the macro target list did not hold the two wave file parameters of ALCO";;
        *_nowaves.flow) awk '/^synthtext /{if ($5==71) bad=1; if ($3==1 && $0 ~ /Unison/) ok=1} END{exit !(ok && !bad)}' "$2" 2>/dev/null && return 0
            echo "poke: a card without /Waves still listed the A File row";;
        *_view.flow) awk '/^synthview /{if ($3==1 && $5!=0) ok=1; last=$3} END{exit !(ok && last==1)}' "$2" 2>/dev/null && return 0
            echo "poke: the patch editor did not show the cycle view of ALCO (shown 1 with points)";;
        *_tables.flow) awk '/^tablerun /{split($4, a, /[=\/]/); if (a[2]==1 && a[4]==64 && a[3]==0) s=1; if (s && a[2]==1 && a[4]==64 && a[3]>0) w=1; last=a[2]; lm=$3}
                END{exit !(s && w && last==0 && lm=="0000")}' "$2" 2>/dev/null && return 0
            echo "poke: track 1 did not run table 1 on Synth 1 from row 0 into a later row and stop";;
        *_partauto.flow) awk '/^partauto part 0 /{split($9, v, ","); if ($5==0 && !g) {bp=v[1]; br=v[3]} if ($5==5) {g=1; dp=v[1]-bp; dr=v[3]-br; if (dp>39.9 && dp<40.1 && dr>29.9 && dr<30.1) on=1}
                lm=$5; lp=v[1]; lr=v[3]} END{exit !(on && lm==0 && lp==bp && lr==br)}' "$2" 2>/dev/null && return 0
            echo "poke: Synth 1 Pan and Reverb send did not move by +40 and +30 and come back";;
        *_autoparam.flow) awk '/^synthauto part 0 /{s=$4; sub(/^slots_/, "", s); split(s, c, ","); split(c[1], f, ":"); split($10, w, /[=\/]/)
                if (f[1] == 0 && !on) {base=w[2]; base_set=1}
                if (f[1] == 1 && f[2] == 0 && f[4] == 4) {on=1; split($6, v, "="); if (n == 0 || v[2] != first) {if (n == 0) first=v[2]; else moved=1}; n++}
                if (on && f[1] == 0) {back=(w[2] == base)}}
                END{exit !(base_set && on && moved && back)}' "$2" 2>/dev/null && return 0
            echo "poke: slot 1 did not drive the engine param Shape 1 (LFO kind 0 dest 4 moving, back at its base after Off)";;
        *_automacro.flow) awk '/^synthauto part 0 /{s=$4; sub(/^slots_/, "", s); split(s, c, ","); split(c[1], f, ":"); split($12, w, "=")
                if (f[1] == 0 && !on) {base=w[2]; base_set=1}
                if (f[1] == 1 && f[2] == 1 && f[4] == 0) {on=1; split($8, v, /[=\/:]/); if (n == 0) {k0=v[2]; t0=v[4]} else {if (v[2] != k0) km=1; if (v[4] != t0) tm=1}; n++}
                if (on && f[1] == 0) {b=(base == -9999 ? 0 : base); back=((w[2] - b) * (w[2] - b) < 1e-6)}}
                END{exit !(base_set && on && km && tm && back)}' "$2" 2>/dev/null && return 0
            echo "poke: slot 1 did not drive M1 (LFO kind 1 dest 0, knob and first target moving, knob back at the stored CC after Off, an unset knob is CC 0)";;
        *_synthauto_save.flow) awk '/^partauto part 0 /{n++; s=$19; split(s, c, ","); if (c[1] == "1:0:2:6:50:50:10:500:500") {if (!set) set=n; else if (clr && !back) back=n} else if (set && c[1] ~ /^0:-1:/) clr=n}
                /^partauto part 2 /{last=$19} END{split(last, d, ","); exit !(set && clr && back && d[4] == "2:3:0:0:-35:80:20:1500:250" && d[1] ~ /^0:-1:/ && d[2] ~ /^0:-1:/)}' "$2" 2>/dev/null && return 0
            echo "poke: slot 1 of Synth 1 (LFO on Pan) and slot 4 of Synth 3 (Envelope on Delay) did not come back field for field after save, Off and open";;
        *_synthauto.flow) awk '/^partauto part 0 /{split($9, v, ","); if (!seen && $17 ~ /^0:/) {bp=v[1]; seen=1}
                if ($17 == "1:0" && $11 % 2 == 1) {on=1; p[v[1]]=1} ls=$17; lm=$5; le=$11; lp=v[1]}
                END{n=0; for (k in p) n++; exit !(seen && on && n >= 2 && ls ~ /^0:/ && lm == 0 && le == 0 && lp == bp)}' "$2" 2>/dev/null && return 0
            echo "poke: slot 1 of Synth 1 did not run an LFO on Pan (moving values) and come back Off with the Pan at its base";;
        *) return 0;;
    esac
    tail -12 "$2" 2>/dev/null; return 1
}
for m in $MS; do
    BIN="${UI_SHOT_BIN:-$ROOT/build/ui-shot-$m-console-bridge/ui_shot}"
    [ -x "$BIN" ] || { echo "plus_flows: no $BIN" >&2; exit 2; }
    for f in "$HERE"/flows/*.flow; do
        case "$(basename "$f")" in plus_only_*) [ "$m" = plus ] || continue;; mini_only_*) [ "$m" = mini ] || continue;; esac   # keys the Mini maps differently (P8)
        [ -z "${FLOWS:-}" ] || [[ "$(basename "$f")" == $FLOWS ]] || continue   # FLOWS=GLOB: only the flows whose file name matches
        extra=(); poke=""; trace=""
        case "$(basename "$f")" in
            *_inserts.flow)
                stage_inserts || { printf 'FAIL  %s %s (no dirt.plg for the card)\n' "$m" "$(basename "$f")"; fails=$((fails+1)); continue; }
                trace=UISHOT_TRACE_INSERTS; extra=(--card "$INS_CARD");;
            *_logos.flow|*_units.flow|*_grid.flow)
                stage_logos || { printf 'FAIL  %s %s (no pluck/alco .plg + .plgi in %s)\n' "$m" "$(basename "$f")" "$LOGO_SRC"; fails=$((fails+1)); continue; }
                trace=UISHOT_TRACE_LOGOS; extra=(--card "$LOGO_CARD_DIR")
                case "$(basename "$f")" in *_units.flow) trace=UISHOT_TRACE_SYNTHTEXT;; *_grid.flow) trace=UISHOT_TRACE_SYNTHGRID;; *_view.flow) trace=UISHOT_TRACE_SYNTHVIEW;; esac;;
            *_view.flow|*_waves.flow|*_nowaves.flow|*_macrowave.flow)
                case "$(basename "$f")" in *_nowaves.flow) w=nowaves;; *) w=waves;; esac
                stage_waves $w || { printf 'FAIL  %s %s (no pluck/alco .plg + .plgi in %s)\n' "$m" "$(basename "$f")" "$LOGO_SRC"; fails=$((fails+1)); continue; }
                trace=UISHOT_TRACE_SYNTHVIEW; extra=(--card "$WAVE_CARD_DIR")
                case "$(basename "$f")" in *_waves.flow|*_nowaves.flow|*_macrowave.flow) trace=UISHOT_TRACE_SYNTHTEXT;; esac;;
            *_scrollplug.flow)
                stage_scroll || { printf 'FAIL  %s %s (no phz/ju6/fm4 .plg in %s)\n' "$m" "$(basename "$f")" "$LOGO_SRC"; fails=$((fails+1)); continue; }
                extra=(--card "$SCROLL_CARD_DIR");;
            *_missing.flow|*_strumq.flow) trace=UISHOT_TRACE_PARITY;;
            *_splaycfg.flow) trace=UISHOT_TRACE_PARITY; rm -rf "$SPLAY_CARD"; mkdir -p "$SPLAY_CARD/Features"; printf 'synthplay 1\nbend 7\n' > "$SPLAY_CARD/Features/synthplay.cfg"; extra=(--card "$SPLAY_CARD" --wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;
            *_develop.flow) trace=UISHOT_TRACE_PARITY; rm -rf "$DEV_CARD"; mkdir -p "$DEV_CARD"; : > "$DEV_CARD/.develop"; extra=(--card "$DEV_CARD");;
            *_strumid.flow) trace=UISHOT_TRACE_PARITY; extra=(--wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;
            *_playlock.flow) trace=UISHOT_TRACE_PLAY;;
            *_patch.flow|*_modelkeep.flow) trace=UISHOT_TRACE_SYNTHVAL;;
            *_morphtarget.flow) trace=UISHOT_TRACE_MORPH;;
            *_ptfxcfg.flow) trace=UISHOT_TRACE_PARITY; extra=(--wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;
            *_vary.flow) trace=UISHOT_TRACE_VARY;;
            *_splay.flow|*_ab.flow|*_splaykeys.flow) trace=UISHOT_TRACE_SPLAY;;
            *_follow.flow) trace=UISHOT_TRACE_FOLLOW;;
            *_parts.flow|*_partstart.flow|*_partpads.flow) trace=UISHOT_TRACE_PARTS;;
            *_chordpads.flow) trace=UISHOT_TRACE_STEP0;;
            *_features.flow) trace=UISHOT_TRACE_FEATURES;;
            *_order.flow) rm -rf "$ORDER_CARD"; mkdir -p "$ORDER_CARD/Plugins"; trace=UISHOT_TRACE_ORDER; extra=(--card "$ORDER_CARD");;
            *_tables.flow) trace=UISHOT_TRACE_TABLES;;
            *_tablerel.flow|*_bendtable.flow|*_plugtape.flow)
                stage_logos || { printf 'FAIL  %s %s (no pluck/alco .plg + .plgi in %s)\n' "$m" "$(basename "$f")" "$LOGO_SRC"; fails=$((fails+1)); continue; }
                trace=UISHOT_TRACE_PLUGPART; extra=(--card "$LOGO_CARD_DIR" --wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;
            *_chance.flow|*_tape.flow|*_plen.flow|*_seed.flow|*_duck.flow|*_playmodes.flow) trace=UISHOT_TRACE_FFSTATE; extra=(--wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;
            *_partauto.flow|*_synthauto.flow|*_synthauto_save.flow|*_autoparam.flow|*_automacro.flow) trace=UISHOT_TRACE_PARTAUTO; extra=(--wav "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav");;   # --wav turns the audio callback on (engine.update)
        esac
        [ -n "$trace" ] && { poke="${TMPDIR:-/tmp}/plus_flows_poke.$$"; rm -f "$poke" "$poke.out"; }
        # the setup of a flow, written to the poke file before the sim starts ("pat MS" lines wait for the pattern screen after the boot project load, host_poke.cpp)
        case "$(basename "$f")" in
            *_chordpads.flow) printf '%s\n' 'pat 7000 lastinstr 64' 'pat 7000 stepnote 0 0 48 64' 'pat 7000 ffset stepfx 0 0 0 14 0' > "$poke";;
            *_missing.flow) printf '%s\n' 'pat 500 ptype 0 99' 'pat 1000 fmsave - P5M' 'pat 6000 fmopen - P5M' > "$poke";;
            *_strumq.flow) printf '%s\n' 'pat 0 lastinstr 0' > "$poke";;
            *_splaycfg.flow) printf '%s\n' 'pat 0 lastinstr 0' > "$poke";;
            *_strumid.flow) printf '%s\n' 'pat 500 ptype 0 18' 'pat 500 pvoices 0 4' 'pat 1000 fmsave - P9S' 'pat 6000 fmopen - P9S' 'pat 11000 lastinstr 64' 'pat 11000 stepnote 0 0 48 64' \
                'pat 11000 ffset stepfx 0 0 0 14 8' 'pat 11000 ffset stepfx 0 0 1 47 10' > "$poke";;
            *_chance.flow) printf '%s\n' 'pat 7000 lastinstr 64' 'pat 7000 stepnote 0 0 48 64' 'pat 7000 stepnote 1 0 50 64' 'pat 7000 stepnote 2 0 52 64' \
                'pat 7000 ffset stepfx 0 0 0 4 0' 'pat 7000 ffset stepfx 2 0 0 48 0' > "$poke";;
            *_tape.flow) printf '%s\n' 'pat 7000 ffset sample 0 1' 'pat 7000 stepnote 0 0 48 0' 'pat 7000 ffset stepfx 0 4 0 50 8' > "$poke";;
            *_plen.flow) printf '%s\n' 'pat 7000 lastinstr 64' 'pat 7000 stepnote 0 0 48 64' 'pat 7000 stepnote 1 0 50 64' 'pat 7000 ffset tlen 0 3' > "$poke";;
            *_seed.flow) { printf '%s\n' 'pat 7000 lastinstr 64' 'pat 7000 ffset seed 7'; for i in 0 1 2 3 4 5 6 7; do printf 'pat 7000 stepnote 0 %d %d 64\npat 7000 ffset stepfx 0 %d 0 4 50\n' $i $((48 + i)) $i; done; } > "$poke";;
            *_duck.flow) printf '%s\n' 'pat 7000 lastinstr 64' 'pat 7000 stepnote 0 0 48 64' 'pat 7000 stepnote 0 4 48 64' 'pat 7000 stepnote 0 8 48 64' \
                'pat 7000 ffset duck 11 80 30 10' > "$poke";;
            *_playmodes.flow) printf '%s\n' 'pat 7000 stepnote 0 0 48 0' 'pat 7000 ffset sample 0 8' 'pat 12800 ffset sample 0 9' 'pat 15800 ffset sample 0 10' \
                'pat 23500 ffset sample 0 0 4' > "$poke";;
            *_tables.flow) printf '%s\n' 'pat 0 lastinstr 64' 'pat 0 stepnote 0 0 48 64' 'pat 0 table 1 4 1 4' 'pat 0 table row 1 0 0 255 0 0' 'pat 0 table row 1 1 2 255 0 0' \
                'pat 0 table row 1 2 -1 255 0 0' 'pat 0 table row 1 3 1 255 0 0' > "$poke";;
            *_tablerel.flow) printf '%s\n' 'pat 0 lastinstr 64' 'pat 0 stepnote 0 0 48 64' 'pat 0 table 1 4 1 4' 'pat 0 table row 1 0 0 255 0 0' 'pat 0 table row 1 1 2 255 0 0' \
                'pat 0 table row 1 2 -1 255 0 0' 'pat 0 table row 1 3 1 255 0 0' 'pat 0 table bind 64 1' 'pat 21000 trackmidi on 0 48' 'pat 22000 trackmidi off 0' > "$poke";;
            *_bendtable.flow) printf '%s\n' 'pat 0 lastinstr 64' 'pat 0 stepnote 0 0 48 64' 'pat 0 table 1 4 1 4' 'pat 0 table row 1 0 2 50 0 0' 'pat 0 table row 1 1 0 100 0 0' \
                'pat 0 table row 1 2 -1 25 0 0' 'pat 0 table row 1 3 1 100 0 0' 'pat 0 table bind 64 1' 'pat 12500 synthset 5 7' 'pat 27300 trackmidi on 0 48' 'pat 28300 trackmidi off 0' > "$poke";;
            *_plugtape.flow) printf '%s\n' 'pat 0 lastinstr 64' 'pat 0 stepnote 0 0 48 64' 'pat 0 ffset stepfx 0 0 0 50 8' > "$poke";;
            *_view.flow|*_waves.flow|*_macrowave.flow) printf '%s\n' 'pat 22000 synthparam 0 A_Wave 10' 'pat 22500 synthparam 0 A_File 3' > "$poke";;
            # the page walks the picker to Part Pan first (8 Down taps, parity R2), it is done about 24 s after the pattern screen
            *_synthauto_save.flow) printf '%s\n' 'pat 25000 partauto 2 slot 3 2 0 0 3 -35 80 20 1500 250' 'pat 26000 fmsave - SA1' 'pat 30000 partauto 0 slot 0 off' \
                'pat 30000 partauto 2 slot 3 off' 'pat 32000 fmopen - SA1' 'pat 44000 partauto 2' > "$poke";;
            *_autoparam.flow|*_automacro.flow) { printf '%s\n' 'pat 0 synthauto 0 watch 4 0' 'pat 1000 synthparam 0 Shape_1 0.5'; for t in $(seq 3000 400 26000); do printf 'pat %d synthauto 0\n' "$t"; done; } > "$poke";;
            # parity R3 row 3: slots 0 and 1 of Synth 1 get other M1 tables and automation, the project is saved and opened again (the bank reads the
            # slot files), then steps 1 (Patch 1) and 17 (Patch 0) get their notes, Play runs them, then Program in 1 and 0
            *_ptfxcfg.flow) { printf '%s\n' 'pat 1000 slotcfg 0 1 5 60 1' 'pat 1500 slotcfg 0 0 2 30 -1' 'pat 2000 fmsave - PC3' 'pat 5000 fmopen - PC3' 'pat 9000 rawvals 0' \
                'pat 9000 stepnote 0 0 48 64' 'pat 9000 ffset stepfx 0 0 0 46 1' 'pat 9000 stepnote 0 16 48 64' 'pat 9000 ffset stepfx 0 16 0 46 0'
                for t in $(seq 8000 250 27000); do printf 'pat %d ptcfg 0\n' "$t"; [ $((t % 1000)) = 0 ] && printf 'pat %d playing\n' "$t"; done
                printf '%s\n' 'pat 28000 progin 1 1' 'pat 28500 ptcfg 0' 'pat 29000 progin 1 0' 'pat 29500 ptcfg 0'; } > "$poke";;
            *_partauto.flow) printf '%s\n' 'pat 7000 partauto 0 0 40' 'pat 7000 partauto 0 2 30' 'pat 9000 partauto 0 0 off' 'pat 9000 partauto 0 2 off' > "$poke";;
        esac
        if [ "${KIT:-1}" = 1 ] && [ ${#extra[@]} = 0 ]; then
            stage_kit || { printf 'FAIL  %s %s (no kit .plg in %s)\n' "$m" "$(basename "$f")" "$LOGO_SRC"; fails=$((fails+1)); continue; }
            extra=(--card "$KIT_CARD_DIR")
        fi
        if [ "$m" = mini ] && ! mini_keys_ok "$f"; then printf 'FAIL  %s %s\n' "$m" "$(basename "$f")"; fails=$((fails+1)); continue; fi
        # a replay that dies on the console's own 60 s "_advance" timeout (a loaded host, load 20+ while other suites run) is run once more, any
        # other failure (a failed expect, a crash, a trace that poke_ok refuses) is red at once, and so is a second timeout (IMX round 4)
        run_flow() {
            [ -z "$poke" ] || rm -f "$poke.out"
            (cd "$DEVTOOLS_DIR/tools/mirror" && { [ -z "$poke" ] || export "$trace=1" UISHOT_POKE="$poke"; } \
                && bun replay.ts "$f" --target sim --model "$m" --offline --ui "$BIN" ${SHOTS:+--shots "$SHOTS/$m-$(basename "$f" .flow)"} ${extra[@]+"${extra[@]}"} >"${TMPDIR:-/tmp}/plus_flows.$$.log" 2>&1)
        }
        run_flow || { grep -q 'timeout after 60000 ms: _advance' "${TMPDIR:-/tmp}/plus_flows.$$.log" 2>/dev/null && { printf 'retry %s %s (the 60 s _advance timeout, once)\n' "$m" "$(basename "$f")"; run_flow; }; }
        rc=$?
        # the sim can still append its last poke line (a page closing at the end of the replay) after replay.ts returns: wait until the
        # file holds still for 300 ms, 3 s at most, before poke_ok reads it (mini_only_ab failed 1 run in 4 on the missing close line)
        if [ -n "$poke" ]; then
            prev=-1; for _ in $(seq 10); do cur=$({ wc -c < "$poke.out"; } 2>/dev/null || echo 0); [ "$cur" = "$prev" ] && break; prev=$cur; sleep 0.3; done
        fi
        [ -z "${KEEP_LOG:-}" ] || cp "${TMPDIR:-/tmp}/plus_flows.$$.log" "$KEEP_LOG/$m-$(basename "$f" .flow).log" 2>/dev/null   # KEEP_LOG=DIR: keep every replay log
        [ -z "${KEEP_POKE:-}" ] || [ -z "$poke" ] || cp "$poke.out" "$KEEP_POKE/$m-$(basename "$f" .flow).out" 2>/dev/null   # KEEP_POKE=DIR: keep every poke read
        if [ $rc = 0 ] && { [ -z "$poke" ] || poke_ok "$(basename "$f")" "$poke.out"; }; then
            printf 'ok    %s %s\n' "$m" "$(basename "$f")"
        else
            tail -5 "${TMPDIR:-/tmp}/plus_flows.$$.log"; grep -m1 '^FREEZE: ' "${TMPDIR:-/tmp}/plus_flows.$$.log" | sed 's/^/        /'
            printf 'FAIL  %s %s\n' "$m" "$(basename "$f")"; fails=$((fails+1))
        fi
    done
done
rm -rf "$WAVE_CARD_DIR" "${TMPDIR:-/tmp}/plus_flows_partauto.$$.wav" "${TMPDIR:-/tmp}/plus_flows.$$.log" "$INS_CARD" "$LOGO_CARD_DIR" "$SCROLL_CARD_DIR" "$KIT_CARD_DIR" "$ORDER_CARD" "$SPLAY_CARD" "$DEV_CARD" "${TMPDIR:-/tmp}/plus_flows_poke.$$" "${TMPDIR:-/tmp}/plus_flows_poke.$$.out"
[ "$fails" = 0 ] && echo "plus_flows: GREEN" || { echo "plus_flows: RED ($fails)"; exit 1; }
