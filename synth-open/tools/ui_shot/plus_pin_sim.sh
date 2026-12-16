#!/bin/bash
# plus_pin_sim.sh [SIM]   (delta round 2, findings 5 6 8 10 13)  SIM FIGURES ONLY, no device
# The sample slot pin of Tracker+ (patch field 101, plug_files_imx.h kSamplePin) on the real UI code and the real oxide.plg / alco.plg in the
# plus_synth guest (PlugSynthVoice.cpp under Unicorn, plugsmp and wavepin pokes). Every row has its own card folder:
#   P1  a CE root pick (OXIDE/Tape_C3.wav under /System/Synths/Samples) on a card that also has /Waves/Tape_C3.wav: the pick plays the CE file,
#       the patch saved with it plays the CE file again when it is reopened (finding 5, the pinned path is read in its own root)
#   P2  a patch pinned to Keys.wav (Tape File 2 when saved) reopened on a card whose /Waves list has Drum.wav at 2: the row reads Keys and the part
#       plays Keys. On a card without Keys.wav the row reads "? Keys" (finding 6)
#   P3  that patch on the card without Keys.wav, then Keys.wav copied onto the card: the part plays it a few seconds later (finding 8, retry)
#   P4  a patch with no field 101 at the value the part already plays: the part pins the file again (finding 8, cache hit pin)
#   P5  initPatch and an engine change clear the pin, an ALCO save writes no field 101 (finding 10)
#   P7  the library browser's Cancel after a preview pinned to another file at the same Tape File value: the part plays and pins the open
#       slot's file again, not the preview's (finding 10)
#   P8  two OXIDE parts at the same Tape File value pinned to two files: each row names its own part's file (review 2.1 r9)
#   P9  a Patch FX slot with another Tape File value drives the part (the step applies it, rawvals "applied 1"): the open slot keeps its pin and the
#       slot's value neither drops it nor pins a file of its own (finding 10, imxPinHeld in Synth_auto_imx.inc)
#   P6  an MK66 ALCO patch with two field 101 refs (A File and B File) loaded and saved on Tracker+ keeps both byte for byte (finding 13)
# SIM: a plus or mini console bridge ui_shot (default build/ui-shot-plus-console-bridge/ui_shot, the Mini one is build/ui-shot-mini-console-bridge/ui_shot). HARNESS (default the build's plus-synth/harness.elf)
# is the guest, PLUG_CARD the folder with oxide.plg and alco.plg (default KIT_SYNTH).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="${1:-$ROOT/build/ui-shot-plus-console-bridge/ui_shot}"
[ -x "$BIN" ] || { echo "plus_pin_sim: no $BIN (build the plus console bridge sim first)" >&2; exit 2; }
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"   # absolute: every run starts from the work dir
HARN="${HARNESS:-$(dirname "$BIN")/plus-synth/harness.elf}"
[ -s "$HARN" ] || { echo "plus_pin_sim: no guest harness $HARN (set HARNESS)" >&2; exit 2; }
PLG="${PLUG_CARD:-${KIT_SYNTH:-}}"
[ -s "$PLG/oxide.plg" ] && [ -s "$PLG/alco.plg" ] || { echo "plus_pin_sim: SKIP (no oxide.plg and alco.plg in PLUG_CARD)"; exit 0; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/plus_pin_sim.XXXXXX")"
[ "${KEEP:-0}" = 1 ] && echo "work $WORK" || trap 'rm -rf "$WORK"' EXIT
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { fails=$((fails + 1)); printf 'FAIL  %s\n' "$1"; }
expect() { if [ "$2" = "$3" ]; then ok "$1"; else fail "$1"; printf '      expected: %s\n      got:      %s\n' "$2" "$3"; fi; }

wav() {   # wav PATH VALUE: 2,000 frames of 16 bit mono at 44.1 kHz, every frame VALUE (the first sample tells the files apart)
    mkdir -p "$(dirname "$1")"
    python3 -I -c 'import sys,wave,struct
w = wave.open(sys.argv[1], "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(struct.pack("<h", int(sys.argv[2])) * 2000); w.close()' "$1" "$2"
}
card() {  # card DIR: the two plugins only
    rm -rf "$1"; mkdir -p "$1/Plugins/Synth"
    cp "$PLG"/oxide.plg "$PLG"/oxide.plgi "$PLG"/alco.plg "$PLG"/alco.plgi "$1/Plugins/Synth/" 2>/dev/null
}
sim() {   # sim NAME CARD SCRIPT: poke answers in NAME.out
    rm -f "$WORK/$1" "$WORK/$1.out"
    (cd "$WORK" && UISHOT_POKE="$WORK/$1" UISHOT_PLUS_SYNTH="$HARN" ASAN_OPTIONS=detect_leaks=0 timeout 300 "$BIN" "$2" "$3" >"$WORK/$1.log" 2>&1) \
        || { echo "      ($1: ui_shot exited, log tail:)"; tail -3 "$WORK/$1.log"; }
    touch "$WORK/$1.out"
}
last() { grep "^$2" "$WORK/$1.out" | tail -1; }   # last NAME PREFIX: the last poke answer of that kind
s0() { last "$1" "plugsmp 0 " | awk '{print $10}'; }   # the first sample of part 0's slot
pinpath() { last "$1" "wavepin part 0 " | awk '{print $9}'; }
OXIDE='instr 64; tap Params; wait 1500; pickmodel OXIDE; wait 500'
ALCO='instr 64; tap Params; wait 1500; pickmodel ALCO; wait 500'
LOAD() { echo "$OXIDE; poke synthlib load 0 $1; wait 1500"; }
# a copy of PATCH without field 101 (top level, length delimited, tag 0xAA 0x06)
strip101() {
    python3 -I - "$1" "$2" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
def var(i):
    n = s = 0
    while True:
        b = d[i]; i += 1; n |= (b & 0x7f) << s; s += 7
        if b < 0x80: return n, i
o, i = b'', 0
while i < len(d):
    s = i; tag, i = var(i); wt = tag & 7
    if wt == 0: _, i = var(i)
    elif wt == 2: ln, i = var(i); i += ln
    elif wt == 5: i += 4
    elif wt == 1: i += 8
    else: sys.exit('bad wire type')
    if tag >> 3 != 101: o += d[s:i]
open(sys.argv[2], 'wb').write(o)
PY
}
refs101() {   # refs101 PATCH: every field 101 of the file as param:index:path, one line
    python3 -I - "$1" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
def var(b, i):
    n = s = 0
    while True:
        c = b[i]; i += 1; n |= (c & 0x7f) << s; s += 7
        if c < 0x80: return n, i
out, i = [], 0
while i < len(d):
    tag, i = var(d, i); wt = tag & 7
    if wt == 0: _, i = var(d, i); continue
    if wt == 5: i += 4; continue
    if wt == 1: i += 8; continue
    ln, i = var(d, i); body = d[i:i + ln]; i += ln
    if tag >> 3 != 101: continue
    f, j = {}, 0
    while j < len(body):
        t, j = var(body, j)
        if t & 7 == 0: f[t >> 3], j = var(body, j)
        else: l2, j = var(body, j); f[t >> 3] = body[j:j + l2].decode(); j += l2
    out.append('%s:%s:%s' % (f.get(1, '-'), f.get(3, '-'), f.get(2, '-')))
print(' '.join(out) if out else 'none')
PY
}

# P1 finding 5: list idx 1 /Waves/Tape_C3.wav (s0 100), idx 2 the CE OXIDE/Tape_C3.wav (s0 20000)
C="$WORK/c1"; card "$C"; wav "$C/Waves/Tape_C3.wav" 100; wav "$C/System/Synths/Samples/OXIDE/Tape_C3.wav" 20000
sim p1a "$C" "$OXIDE; poke synthparam 0 Tape_File 2; wait 1500; poke plugsmp 0; poke wavepin 0; poke synthlib save 0 PIN1; wait 500"
expect "P1 the CE root pick plays the CE file, not /Waves/Tape_C3.wav (first sample)" "20000" "$(s0 p1a)"
expect "P1 the pick pins the CE entry's path" "OXIDE/Tape_C3.wav" "$(pinpath p1a)"
# R1 card layout: this card has /System, so the save goes to /System/Synths/Patches (the old /Patches only when there is no system root)
expect "P1 the patch saved with the pick holds the pin" "29:2:OXIDE/Tape_C3.wav" "$(refs101 "$C/System/Synths/Patches/OXIDE/PIN1.patch" 2>/dev/null)"
sim p1b "$C" "$(LOAD PIN1); poke plugsmp 0; poke wavepin 0"
expect "P1 the reopened patch reads its pinned CE path in the CE root (first sample)" "20000" "$(s0 p1b)"

# P2 finding 6: saved on Bass (300) Keys (400), reopened on Bass Drum (500) Keys, then on Bass Drum
C="$WORK/c2"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Keys.wav" 400
sim p2a "$C" "$OXIDE; poke synthparam 0 Tape_File 2; wait 1500; poke plugsmp 0; poke synthlib save 0 PIN2; wait 500"
expect "P2 Tape File 2 plays Keys.wav on the saving card" "400" "$(s0 p2a)"
expect "P2 the saved patch pins Keys.wav" "29:2:Keys.wav" "$(refs101 "$C/Patches/OXIDE/PIN2.patch" 2>/dev/null)"
D="$WORK/c2b"; card "$D"; wav "$D/Waves/Bass.wav" 300; wav "$D/Waves/Drum.wav" 500; wav "$D/Waves/Keys.wav" 400
mkdir -p "$D/Patches/OXIDE"; cp "$C/Patches/OXIDE/PIN2.patch" "$D/Patches/OXIDE/"
sim p2b "$D" "$(LOAD PIN2); poke plugsmp 0; poke synthfmt 0 Tape_File 2; poke synthfmt 0 Tape_File 3"
expect "P2 on a card with Drum.wav at 2 the part plays the pinned Keys.wav" "400" "$(s0 p2b)"
expect "P2 the Tape File row names the pinned file, not entry 2 of this card" "synthfmt part 0 Tape File 2 = Keys" "$(last p2b 'synthfmt part 0 Tape File 2 ')"
expect "P2 another value of the row still names its list entry" "synthfmt part 0 Tape File 3 = Keys" "$(last p2b 'synthfmt part 0 Tape File 3 ')"
E="$WORK/c2c"; card "$E"; wav "$E/Waves/Bass.wav" 300; wav "$E/Waves/Drum.wav" 500; wav "$E/Src/Keys.wav" 400
mkdir -p "$E/Patches/OXIDE"; cp "$C/Patches/OXIDE/PIN2.patch" "$E/Patches/OXIDE/"
# P3 finding 8: the same run copies Keys.wav onto the card after the failed load
sim p3 "$E" "$(LOAD PIN2); poke plugsmp 0; poke synthfmt 0 Tape_File 2; poke cardcp /Src/Keys.wav /Waves/Keys.wav; wait 4000; poke plugsmp 0"
expect "P2 the pinned file is not on this card: the row reads ? Keys" "synthfmt part 0 Tape File 2 = ? Keys" "$(last p3 'synthfmt part 0 Tape File 2 ')"
expect "P3 the failed load leaves the slot empty" "plugsmp 0 frames 0" "$(grep '^plugsmp 0 ' "$WORK/p3.out" | head -1 | awk '{print $1, $2, $3, $4}')"
expect "P3 Keys.wav copied onto the card: the part loads it again and plays it (first sample)" "400" "$(s0 p3)"

# P8 review 2.1 r9: two OXIDE parts at Tape File 2 with two pinned files (part 0 the reopened PIN2 on Keys.wav, part 1 a pick of entry 2 of this
# card, Drum.wav): each part's row names its own file (the label lookup took the first part's pin for both)
sim p8 "$D" "$(LOAD PIN2); tap Pattern; wait 500; instr 65; tap Params; wait 1500; pickmodel OXIDE; wait 500; poke synthparam 1 Tape_File 2; wait 1500; poke plugsmp 0; poke plugsmp 1; poke synthfmt 0 Tape_File 2; poke synthfmt 1 Tape_File 2"
expect "P8 part 1 plays its own pick, Drum.wav (first sample)" "500" "$(last p8 'plugsmp 1 ' | awk '{print $10}')"
expect "P8 part 0's Tape File row names its pinned Keys" "synthfmt part 0 Tape File 2 = Keys" "$(last p8 'synthfmt part 0 Tape File 2 ')"
expect "P8 part 1's Tape File row at the same value names its own Drum" "synthfmt part 1 Tape File 2 = Drum" "$(last p8 'synthfmt part 1 Tape File 2 ')"

# P4 finding 8: patch B (no field 101, Tape File 2) loaded while the part already plays entry 2: the cache hit pins it
C="$WORK/c4"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Keys.wav" 400
mkdir -p "$C/Patches/OXIDE"; strip101 "$WORK/c2/Patches/OXIDE/PIN2.patch" "$C/Patches/OXIDE/NOPIN.patch"
expect "P4 the patch without field 101" "none" "$(refs101 "$C/Patches/OXIDE/NOPIN.patch")"
sim p4 "$C" "$OXIDE; poke synthparam 0 Tape_File 2; wait 1500; poke synthlib load 0 NOPIN; wait 1500; poke wavepin 0; poke synthlib save 0 B2; wait 500"
expect "P4 the loaded patch at the value the slot holds gets the pin again" "Keys.wav" "$(pinpath p4)"
expect "P4 so its next save keeps the file" "29:2:Keys.wav" "$(refs101 "$C/Patches/OXIDE/B2.patch" 2>/dev/null)"

# P5 finding 10: initPatch and an engine change clear the pin, ALCO writes no field 101
C="$WORK/c5"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Keys.wav" 400
sim p5 "$C" "$OXIDE; poke synthparam 0 Tape_File 2; wait 1500; poke wavepin 0; poke synthlib init 0; poke wavepin 0; poke synthlib save 0 INI; wait 300; poke synthparam 0 Tape_File 2; wait 1500; poke wavepin 0; pickmodel ALCO; wait 1500; poke wavepin 0; poke synthlib save 0 AL; wait 500"
expect "P5 the pick pins Keys.wav" "wavepin part 0 param 29 index 2 path Keys.wav written 1" "$(grep '^wavepin part 0 ' "$WORK/p5.out" | sed -n 1p)"
# right after Init, before the engine's next service could drop it by the value: the pin is gone and the Init patch saves without it
expect "P5 initPatch clears the pin" "-" "$(grep '^wavepin part 0 ' "$WORK/p5.out" | sed -n 2p | awk '{print $9}')"
expect "P5 the patch saved right after Init has no field 101" "none" "$(refs101 "$C/Patches/OXIDE/INI.patch" 2>/dev/null)"
expect "P5 the engine change to ALCO clears the pin, ALCO writes none" "path - written 0" "$(grep '^wavepin part 0 ' "$WORK/p5.out" | sed -n 4p | awk '{print $8, $9, $10, $11}')"
expect "P5 the ALCO patch has no field 101" "none" "$(refs101 "$C/Patches/ALCO/AL.patch" 2>/dev/null)"

# P6 finding 13: an MK66 ALCO patch with A File (param 71, AKWF_0001/AKWF_0051.wav) and B File (param 72, Keys.wav) refs
C="$WORK/c6"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Keys.wav" 400
sim p6a "$C" "$ALCO; poke synthlib save 0 BASE; wait 500"
python3 -I - "$C/Patches/ALCO/BASE.patch" "$C/Patches/ALCO/TWO.patch" <<'PY'
import sys
def var(n):
    o = b''
    while True:
        b = n & 0x7f; n >>= 7
        if n: o += bytes([b | 0x80])
        else: return o + bytes([b])
def ref(param, path, idx):
    sub = b'\x08' + var(param) + b'\x12' + var(len(path)) + path + b'\x18' + var(idx)
    return var((101 << 3) | 2) + var(len(sub)) + sub
open(sys.argv[2], 'wb').write(open(sys.argv[1], 'rb').read() + ref(71, b"AKWF_0001/AKWF_0051.wav", 51) + ref(72, b"Keys.wav", 2))
PY
sim p6b "$C" "$ALCO; poke synthlib load 0 TWO; wait 1500; poke synthlib save 0 KEPT; wait 500"
expect "P6 the MK66 ALCO patch saved on Tracker+ keeps both refs" "71:51:AKWF_0001/AKWF_0051.wav 72:2:Keys.wav" "$(refs101 "$C/Patches/ALCO/KEPT.patch" 2>/dev/null)"

# P7 finding 10: K2 (Tape File 2, Keys.wav) is open and in its Workspace file under a name the library does not have (an edit), the browser
# previews BP (Tape File 2 too, pinned to Bass.wav), Cancel
C="$WORK/c7"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Keys.wav" 400
sim p7a "$C" "$OXIDE; poke synthparam 0 Tape_File 2; wait 1500; poke synthlib save 0 K2; wait 500"
python3 -I - "$C/Patches/OXIDE/K2.patch" "$C/Patches/OXIDE/BP.patch" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
i = d.rfind(b'\xaa\x06')                       # the pin is the last field the save wrote
sub = b'\x08\x1d\x12\x08Bass.wav\x18\x02'     # param 29, Bass.wav, index 2
open(sys.argv[2], 'wb').write(d[:i] + b'\xaa\x06' + bytes([len(sub)]) + sub)
PY
expect "P7 the preview patch BP pins Bass.wav at Tape File 2" "29:2:Bass.wav" "$(refs101 "$C/Patches/OXIDE/BP.patch" 2>/dev/null)"
sim p7b "$C" "$(LOAD K2); poke synthlib ws 0; poke plugsmp 0; poke synthlib load 0 BP; poke wavepin 0; poke synthlib revert 0 Edited; poke wavepin 0; wait 1500; poke plugsmp 0"
expect "P7 the preview takes its own pin" "Bass.wav" "$(grep '^wavepin part 0 ' "$WORK/p7b.out" | sed -n 1p | awk '{print $9}')"
expect "P7 Cancel brings the open patch's pin back" "Keys.wav" "$(grep '^wavepin part 0 ' "$WORK/p7b.out" | sed -n 2p | awk '{print $9}')"
expect "P7 and the part plays Keys.wav after Cancel (first sample)" "400" "$(s0 p7b)"

# P9 finding 10: Patch FX slot 1 holds Tape File 1024 (slotfill 100: no such file), the open slot 0 has Tape File 2 (Drum.wav on this card, pinned).
# A step with the Patch FX (46) slot 1 applies it: with imxPinHeld the pin stays as the open slot has it, without it the engine's next service finds the
# value moved on and drops the stored path (the same pin the P5 Init row reads as "-")
C="$WORK/c9"; card "$C"; wav "$C/Waves/Bass.wav" 300; wav "$C/Waves/Drum.wav" 500; wav "$C/Waves/Keys.wav" 400
sim p9 "$C" "audio 1; $OXIDE; poke slotfill 0 1 100; poke synthparam 0 Tape_File 2; wait 1500; poke wavepin 0; poke rawvals 0; setstep 0 0 48 64 46 1 0 0; tap Play; wait 1500; poke wavepin 0; poke rawvals 0; tap Play"
expect "P9 the open slot pins Drum.wav before the Patch FX" "Drum.wav" "$(grep '^wavepin part 0 ' "$WORK/p9.out" | sed -n 1p | awk '{print $9}')"
expect "P9 no Patch FX slot drives the part yet" "-1" "$(grep '^rawvals part 0 ' "$WORK/p9.out" | sed -n 1p | awk '{print $7}')"
expect "P9 the step applied the Patch FX slot (the slot's values drive the part)" "1" "$(grep '^rawvals part 0 ' "$WORK/p9.out" | sed -n 2p | awk '{print $7}')"
expect "P9 while the slot drives the part the open slot's pin stays" "Drum.wav" "$(grep '^wavepin part 0 ' "$WORK/p9.out" | sed -n 2p | awk '{print $9}')"

if [ "$fails" = 0 ]; then echo "RESULT: GREEN"; exit 0; else echo "RESULT: RED ($fails failing)"; exit 1; fi
