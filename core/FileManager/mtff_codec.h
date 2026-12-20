// project.mtff: the Tracker FF settings of a project that the binary project.mt has no room for. Plain text next to project.mt (in
// Workspace/ and in the project folder). No file system here: the codec is plain C++, the file rules are templates over the same small
// file operations type as plug_sidecar_io.h (which this header reuses: replace through .tmp and .bak, fetch after an interrupted
// replace, copy, the SidecarState rules, the path limits), so tools/plug_mtff_test.cpp runs the very code of the firmware on an
// in-memory card that fails or loses power at any step. Design: ref/mtff-sidecar-design.md (phase 1: this file, the strum.ramp key).
//
//   tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960
//                              required first line, written first on every save. 1 = the FORMAT version (below), ff= the Tracker FF
//                              version that wrote the file (A.B.C, mtStructs.h CORE_VER), build= its git sha (BUILD_ID, at most 8
//                              letters or digits), cap= the largest file that build reads (kMtffMax). The three tokens are optional
//                              and a reader ignores tokens it does not know: a bare "tffproj 1" (a dev build before the header) is
//                              format 1 written by an unknown build. A format above kMtffMajor is a file this build must not touch
//                              (kUnreadable). See "Versions" below
//   mt 3a51c2e0 2324           stamp: the CRC32 and size the project.mt held when this file was written (see below)
//   strum.ramp 100             Strum ramp depth 0..100 percent (strum_ramp.h). No line = 0 = off: the project sounds as it did
//                              before the setting existed. Not written at 0 (a value equal to the old behaviour is never written)
//   fx.slots 4                 the project uses FX3 and FX4 of every pattern step (core/source/fx34.h, one pattern_NN.mtx sidecar per pattern).
//                              Only the value 4 means on. No line = off = 2 FX slots, as every firmware before. Written only when on, so a
//                              project that never switched it on has the file it had without the key. A project-wide key: it applies on a
//                              stale file too. Not CE compatible: stock and 1.3.x ignore the line and the sidecars and play slots 1/2 only
//   macro.mode 0               the macro depth mode (open_patchdata.h) that a patch ADDED to the project takes: 0 Add, 1 Scale. No line = the
//                              patches take what they always did (a new patch Scale, a loaded file its own field 100). Written only
//                              when set. The patches already in the project never change with it. Stock and 1.3.x keep the line
//   eng.ours 5                 the parts that play one of OUR open engines (ACD FAT VAP WTFM PERC of tracker-ff) instead of the closed library's, a bit
//                              per part (bit 0 = part 1). Tracker+ and Mini write it: project.mt and the part patch files carry the stock engine numbers
//                              (core/synth/synth_engineset.h), so the original and every older tracker-ff open the project with the engines it has built in,
//                              which are these. Written only when a part has one. The original keeps a bit as it read it while the part still plays ACD..PERC
//   eng.done 1                 the engine question of the original Tracker (OG) was answered for this project: a project.mt of the stock numbers with no
//                              eng.ours is asked once, "use our synths?". Yes writes eng.ours for the parts on ACD FAT VAP WTFM PERC, No writes only this line.
//                              A project that has either key is never asked. Format stays 1: older FF keeps the line and ignores it
//   tune.n 31                  the project tuning (core/source/mtTuning.h): notes per period 1..128. No line = 12. Written only when it is not 12.
//   tune.period 1901955        the period in 1e-3 cent (10000..4800000). No line = 1200000 (an octave). tune.root 60: the key of the 1/1
//                              (0..127), no line = 60. tune.hz 2616256: the Hz of the 1/1 in 1e-4 Hz, no line = 2616256 (261.6256 Hz). Each
//                              is written only when it is not the default, so a project in 12 EDO has the file it had without the keys. A build
//                              without the tuning keeps the lines (unknown lines) and plays the project in 12 EDO
//   tune.file NAME.scl         a Scala tuning (phase 2): the file the tuning came from, shown on the Scale file row. Only the name, the cents below
//                              are the tuning. tune.cents 701955 ...: the cents of the degrees 1..N-1 in 1e-3 cent (N - 1 values, strictly
//                              ascending, the last one below tune.period), tune.n is N and tune.period the last line of the file. Both lines
//                              are written only for a Scala tuning, so a project opens on another card without the file. A tune.cents that
//                              does not match tune.n and tune.period is ignored (the project then plays N equal steps). Older builds keep
//                              both lines (unknown lines) and play N equal steps of the period
//   tune.names ud              the note names of the tuning (phase 3): ups and downs (^C#4, vDb2) instead of degrees (17.2), for an EDO whose fifth
//                              names every degree. No line = degree names. Written only for ud. Older builds keep the line and show degrees
//   mpe.out 15                 MPE out (core/source/mtMpeOut.h): the MIDI instruments play through one MPE lower zone, master channel 1, this many
//                              member channels 2..(1+N), 1..15. No line = Off = the MIDI out as it always was. Written only when on. A build without
//                              MPE out keeps the line (unknown line) and plays the project as before
//   seed.take 42               the sequencer's random seed 1..255 (seeded random takes). No line = 0 = Off
//   pat.length 16              the length in steps (1..128) of a new or cleared pattern, a missing pattern file. No line = 32 steps as before
//   duck.send 3 60 50 50       send ducking (FEATURE_SEND_DUCK, duck_math.h): source, depth %, release, threshold. No line = off
//   track.3.groove -25         per track groove, -50..50 (Sequencer::kGrooveMax). Track numbers are 1..16. No line = 0
//   track.3.grv 2              groove table of the track (m8g-groove, core/source/groove_format.h): 1..16, no line = 0 = none (plain steps)
//   grv.4 3020603020...        groove 4 (1..16): 16 entries, 2 hex digits each, the length of the step in 48ths of a step (0 skips the step, 60 = 96 max).
//                              Written only for a groove with an entry set. Older builds keep both keys (unknown lines)
//   track.3.snap 2             scale snap of the track: 1 Nearest, 2 Down, 3 Up. No line = 0 = Off
//   track.3.follow 1 2         follow chord: the chord track (1..16) and the mode (1 Snap, 2 Transp, 3 Tr+Snap). No line = Off
//   track.1.pair 1             linked stereo pair (core/source/stereoPairs.h): tracks 1+2, only on the odd track 1 3 5 7 (3+4, 5+6, 7+8). Only
//                              the value 1 links. No line = no pair = every track mono, as every firmware before. A project-wide key
//                              like the track ones: it applies on a stale file too. Read BEFORE the instruments load (plug::pairsPreload),
//                              a project that holds a pair loads the right channel of its stereo .pti files
//   track.1.m8geq 6 80 10 0 800 10 -4 12000 10 [t1 t2 t3]   per track EQ (core/libs/Audio/track_eq.h), 3 bands of gain dB (-12..12), Hz (20..20000)
//                              and Q x10 (1..100), then the 3 band types (0 Low cut, 1 Low shelf, 2 Bell, 3 Band pass, 4 High shelf, 5 High cut,
//                              6 All pass), written only when one is not a Bell, tracks 1..8. At most TRACKEQ_MAX_ACTIVE bands may be on: a line
//                              with more keeps the first ones and turns the last off. Written only for a track that differs from the default (all flat, 80 / 800 / 12000 Hz, Q 1.0). A
//                              project-wide key like the track ones: it applies on a stale file too. A build without the EQ keeps the line
//   track.1.eqbank 3           the EQ bank the track uses instead of its own EQ (track_eq.h, gap fill G6): 1..16, tracks 1..8. No line = its own
//                              EQ (track.N.m8geq), as every firmware before. The EQ bank step FX (63) moves it while playing, Stop puts it back
//   eq.bank.3 6 80 10 0 800 10 -4 12000 10 [t1 t2 t3]   EQ bank 3 (1..16), the values of a track.N.m8geq line. Written only for a bank that
//                              differs from the default (flat). A build without banks (2.1) keeps both lines and plays every track's own EQ
//   pat.parts.mode 1           the Song screen plays the Parts list (1) instead of the playlist. No line = 0
//   pat.part.12 <32 hex> 16 2 1 0   Part 12 (1..255): the source pattern of each of the 16 tracks (hex bytes, 00 = track off), the
//                              length in steps, the passes (0 = End), flags and the baked pattern number (core/source/parts_format.h)
//   pat.start.12 <32 hex>      Part 12: the step of its source pattern where each of the 16 tracks starts to play (hex bytes 00..7f,
//                              00 = step 1). Written only for a Part that has a non-zero start, so a project that never used the
//                              field has the file it had without the key. No line = every start 0 = the Part plays as it always did.
//                              A build that does not know the key keeps the line (unknown line) and plays every track from step 1
//   pat.tsp.12 <32 hex>        Part 12: the transpose of each of the 16 tracks while the Part plays, -48..48 semitones as a signed hex byte
//                              (m8g-tsp, core/source/mtTranspose.h). Written only for a Part that has one. No line = 0 = as written
//   tsp.project -5             the project transpose, -48..48 semitones. No line = 0. A TSP step FX replaces it until the next Play
//   djf.knob 40                the DJ filter knob of the master bus (core/AudioEngine/djf_dsp.h), 0..255: below 128 a low-pass, above it a high-pass. No line =
//                              128 = the centre = off, the filter is out of the signal path. A DJF step FX replaces it while a pattern plays and Stop gives it back
//   djf.res 90                 the DJ filter resonance, 1..255. No line = 0
//   djf.type 1                 the DJ filter type (G13, DJT): 1 LP:BANDSTOP, 2 BANDSTOP:HP. No line = 0 = LP:HP, the default. A build without the key keeps the line
//   modfx.type 2               the base ModFX type of the master bus (core/libs/Audio/modfx_core.h): 1 Phaser, 2 Flanger, 3 Comb. No line = 0 = Chorus. An FX 62
//                              step latches another type, the project starts from this one
//   modfx.send 30              the base ModFX send of every sample track, 1..100 (the unit of FX 61). No line = 0 = no send. An FX 61 step sets the send of its
//                              note, the next note without FX 61 goes back to this one. A build without the keys keeps the lines (unknown lines)
//   tsp.skip 000000000000ff000000   instruments that ignore every transpose (drums), 18 hex digits = 9 bytes, bit i of the bytes from the
//                              first = instrument i (0 based). Slot bound: a stale file parks it. No line = none
//   tbl.3 12 1 4 0cff0000...   Table 3 (1..16, core/source/tables_format.h): tic (uSteps per row, 4..192, or 0 per trigger, 252/253/254 octave/velocity/note map, 255 tempo free), Loop 1 / Once 0, length in rows
//                              (1..16), then the rows up to the last one that is not empty, 8 hex digits each: N (int8, 80 = empty), V
//                              (percent, ff = empty), FX id, FX value. Written only for a table that differs from the empty default
//   learn.map 23 1 20 100      MIDI learn (core/source/midiLearn.h): the CC number that arrives, the fixed CC number it acts as (1 = filter cutoff,
//                              71..78 track volumes, the Project Settings > MIDI learn page names the rest), the value the target gets for an
//                              incoming 0 and for 127, each 0..127 (lo above hi turns the knob around). One line per mapping, at most 128 lines
//                              in list order. A bad line and a 129th are dropped. Written only for a project that has a mapping. Project wide, applies
//                              on a stale file too. Older builds keep the lines (unknown lines) and the CC keeps its fixed meaning
//   tbl2.3 0000000000f01a...   Table 3: the 2nd and 3rd FX of its rows, 8 hex digits per row up to the last row that has one: type and value of
//                              FX 2, type and value of FX 3 (00 = none, f0 = HOP: the value is count * 16 + row, row 0..15, count 0 = for
//                              ever, tables_format.h). Written only for a table that has one, so a project without them has the file it
//                              had. A build that does not know the key keeps the line and plays the first FX of each row only
//   instr.5.drive 2            instrument 5 (1..48) overdrive stage runs the Fold shape (1 Sin, 2 Fold, 3 Wrap, Clip = no line). Slot-bound
//   instr.5.table 3            instrument 5 (1..67, the instrument index + 1) starts table 3 on every sequenced note. Written only when
//                              set. A slot-bound key: a stale file parks it (the instrument may be another one now)
//   synth.2.auto.1 1 2 6 0 50 50 10 500 500   Tracker+ and Mini only (MTFF_SYNTH_AUTO): the Synth Automation slot 1..4 of synth part 1..3, the
//                              ModSlot of .patch field 64 (open_patchdata.h) in the order type (1 LFO, 2 Env), shape 0..10, speed 0..28, part
//                              destination 0..3 (0 Pan, 1 Gain, 2 Reverb send, 3 Delay send, field 64 version 2 kind kPart), amount -100..100
//                              %, sustain %, attack, decay, release ms, then 1 for an LFO with Retrig (absent = Free). The original Tracker keeps the slots in the patch of the part
//                              (field 64 of its .patch file, no project.mtff key), the stock parts of Tracker+ / Mini have no patch. Written
//                              only for a slot that is not Off, so a project without automation has the file it had. A project-wide key:
//                              applies on a stale file too (the part numbers never move). An original Tracker keeps the line (unknown line)
//   <anything else>            a line this build does not know: kept, byte exact, in file order, after the known lines
//
// Since features-140 this is the ONE per project file of Tracker FF next to plugins.txt (the master inserts). The seed, scale snap and
// ducking used to be lines of plugins.txt, the groove, follow chord and Parts files of their own (groove.txt, follow.txt, parts).
// None of those ever shipped (1.4.0 is not released), so nothing reads them any more.
//
// Stale check. The project.mt already holds its own CRC32 in its last four bytes. This file stores the CRC and the size of the
// project.mt it was written with. At load they are compared with the ones of the project.mt just read: equal = the project.mt is
// still the one this file belongs to. Different = something else wrote it (stock firmware, an older FF, a Mac tool). The rule is benign
// on purpose (a power cut between the two writes of one Workspace save also looks stale):
//   project-wide keys (strum.ramp)         apply as they are, nothing a stock firmware does to the .mt changes their meaning
//   track.N keys (groove, snap, follow)    always apply: track numbers never move (fixed anchor), nothing a stock firmware does to the
//                                          .mt renumbers a track (user decision 2026-11-13)
//   pat. keys (Parts, pat.start.N)        always apply (user decision 2026-11-18, replaces the parking of 2026-11-13): pattern numbers
//                                          are fixed anchors like track numbers. A Part keeps naming pattern N whatever another firmware
//                                          did to it: an edited pattern plays as edited. A Part cell that names a pattern the project no
//                                          longer has (1.3.x can delete one) is blanked (track off, which plays the empty steps a missing
//                                          pattern played anyway) by the caller, mtffBlankMissing, and host.txt says so
//   slot-bound keys (part. instr.)         would apply only when the slot they belong to is unchanged. This build writes none of them and
//                                          has no anchor test (design phase 2), so on a stale file it parks every line of those
//                                          namespaces: the line is renamed parked.<key>, kept in the file, applied by nobody, and the load
//                                          says so in one status line
//   no mt line (a file written by hand)    cannot be checked: not stale
// After a load the next save writes a fresh stamp.
//
// Versions (ref/mtff-version.md). Two numbers, with different jobs:
//   format   the integer after "tffproj". Bumped ONLY when a key this build writes changes its meaning or the file layout changes in a
//            way an older reader would misapply. A file of a higher format is read by nobody older: kUnreadable, nothing applied, the
//            file never overwritten or removed (so an older build cannot damage it), one status line says so. A new key is NOT a bump
//   writer   the ff= token, the Tracker FF version that last wrote the file. Every save rewrites it with the version of the build
//            that saves (last writer wins), unknown lines kept. A file of a newer writer in the same format is read: known keys apply,
//            unknown ones are kept byte exact, one status line says "written by FF x.y.z". A file with no ff= (a dev build) is
//            writer unknown (0)
// mtffMigrate (the one place for upgrade steps) is called after every successful read with both versions.
//
// A project with no setting that differs from the old behaviour and no kept line has no file at all (write gives 0, the caller removes
// the file), exactly as a project of a firmware without this file.
#pragma once

#include "plug_sidecar_io.h"

#include "../libs/Audio/duck_math.h"
#include "../source/parts_format.h"
#include "../source/tables_format.h"
#include "../source/groove_format.h"
#include "../source/instrMods.h"
#include "../source/mtTuning.h"
#include "../source/mtScala.h"
#include "../source/midiLearn.h"
#include "../source/mtTranspose.h"
#include "../libs/Audio/track_eq.h"

namespace plug
{

constexpr int kMtffTracks = 16;           // kAllTracks
constexpr int kSnapTracks = 16;          // tracks of the scale snap (core/source/scales.h kScaleSnapTracks)
constexpr int kSnapModes = 4;            // Off, Nearest, Down, Up (scales.h ScaleSnapMode)
constexpr int kMtffMax = 40960;          // bytes of the whole file: one read buffer. The budget (plug_mtff_test prints it): 255 Parts of 59 bytes
                                         // with a pat.start line (47 B) and a pat.tsp line (45 B) on every Part is 38,750 B on its own, 16 full
                                         // tables with 3 FX per row add about 4.5 KB (43,243 B together), 128 learn.map lines about 2 KB, 67
                                         // instr.N.mods lines about 2.9 KB, 16 grooves about 0.6 KB. So the longest project does NOT fit: mtffWrite
                                         // then gives -1 (the put helpers latch the overflow, sc::over) and the save fails, the card keeps the last
                                         // file whole (poly-neon-review-210 finding 1, before that the text was cut at the cap and the keys written
                                         // last were lost). A larger file is not read (kUnreadable). 1.4.0 before pat.start read 20,480 B: a file
                                         // larger than that (255 Parts, most with starts) is no file to it. Raising the cap makes such a file
                                         // unreadable to 1.4.1 to 2.1.0 (cap 40,960), so it stays
#ifdef MTFF_SYNTH_AUTO
constexpr int kMtffAutoParts = 3;        // synth.N.auto.K: the stock synth parts (kSynthParts) ...
constexpr int kMtffAutoSlots = 4;        // ... and the slots of a part (open_patchdata.h kModSlots), partAuto.h static_asserts both
#endif
constexpr int kMtffMajor = 1;            // "tffproj 1": the format version of this build (see Versions above)
constexpr int kMtffBuildLen = 8;         // longest build= token
constexpr const char* kMtffName = "project.mtff";

// A Tracker FF build: the version A.B.C and its git sha. valid false = unknown (a file with no ff= token, a build that did not say)
struct MtffId
{
    uint8_t major, minor, patch;
    bool valid;
    char build[kMtffBuildLen + 1];   // "" = none
};

// What mtffMigrate is told: a format version and the packed FF version of the build that wrote it (0 = unknown)
struct MtffVersion
{
    uint16_t format;
    uint32_t ff;   // (major << 16) | (minor << 8) | patch
};

#ifdef MTFF_SYNTH_AUTO
// One Synth Automation slot as the file has it: the run fields of a part destination slot (open_modrun.h ModRun), type 0 = Off = nothing written
struct MtffAutoSlot
{
    uint8_t type;      // 0 Off, 1 LFO, 2 Env (ModType)
    uint8_t shape;     // 0..10 (5..10 and trig: a line a 2.1.0 build skips, the slot stays Off there)
    uint8_t trig;      // 0 Free, 1 Retrig, written as a 10th number only when 1
    uint8_t speed;     // 0..28
    uint8_t dest;      // 0 Pan, 1 Gain, 2 Reverb send, 3 Delay send
    int8_t amount;     // -100..100 %
    uint8_t sustain;   // %
    uint16_t attack;   // ms
    uint16_t decay;
    uint16_t release;
};
#endif

struct Mtff
{
    uint8_t depth;     // strum.ramp, 0..100, absent 0
    uint8_t seed;      // seed.take, 0 Off
    uint8_t patLen;    // pat.length, 1..128 steps of a new pattern, absent 0 = the default 32 (analogueegg 900289aa, not in the .mt)
    uint8_t fxSlots;   // fx.slots, 4 = FX3 and FX4 on, 0 = off (absent)
    uint8_t macroMode; // macro.mode, 1 = Add, 2 = Scale for a patch added to the project, 0 = each patch as before (absent)
    uint8_t engDone;   // eng.done 1: the OG question was answered (see above), absent 0
    bool engAsk;       // not a key: mtffMigrate found a file of a build before the engine switch (no eng.ours, no eng.done), the OG asks once
    uint8_t engOurs;   // eng.ours, bit p = part p plays one of our open engines (synth_engineset.h), absent 0 = the stock engines
    DuckParams duck;   // duck.send, source 0 = off
    // The project tuning (core/source/mtTuning.h). Every field is 0 when absent = the default 12 notes of 1200 cents, 1/1 on key 60 at 261.6256 Hz
    uint8_t mpeOut;        // mpe.out 1..15: member channels of the MPE out zone, absent 0 = Off
    uint8_t tuneN;         // tune.n 1..128: notes per period
    uint8_t tuneRoot1;     // tune.root + 1 (key 0..127 of the 1/1)
    uint32_t tunePeriodMc; // tune.period in 1e-3 cent (10000..4800000)
    uint32_t tuneHzE4;     // tune.hz in 1e-4 Hz (80000..40000000)
    // The Scala degrees (tune.cents, tune.file): the live tables of core/source/mtTuning.h, set by the caller (like parts, kept by every clear). nullptr
    // = this build keeps no scale (the two lines are read as nothing and not written back)
    uint32_t* tuneDeg;     // 128 entries, deg[0] = 0, deg[1..tuneN - 1] = tune.cents
    char* tuneName;        // tuning::kNameMax bytes, tune.file
    uint8_t tuneScl;       // 1 = a valid tune.cents was read (or is to be written)
    uint8_t tuneNames;     // tune.names ud: 1 = ups and downs note names (phase 3), 0 = degree names
    int8_t groove[kMtffTracks];        // track.N.groove, -50..50
    uint8_t snap[kMtffTracks];         // track.N.snap, 0 Off .. kSnapModes - 1
    uint8_t followMode[kMtffTracks];   // track.N.follow: 0 Off, 1 Snap, 2 Transp, 3 Tr+Snap
    uint8_t followSource[kMtffTracks]; // ... and the chord track 0..15
    int8_t tspProject;                 // tsp.project, -48..48, absent 0
    uint8_t tspSkip[tsp::kSkipBytes];  // tsp.skip, bit per instrument, absent all 0
    int16_t djfKnob;                   // djf.knob minus the centre 128, -128..127, absent 0 = centre = off
    uint8_t djfRes;                    // djf.res 0..255, absent 0
    uint8_t djfType;                   // djf.type 0..2, absent 0 = LP:HP
    uint8_t modfxType;                 // modfx.type 0..3, absent 0 = Chorus
    uint8_t modfxSend;                 // modfx.send 0..100, absent 0 = no send
    uint8_t eqMask;                    // track.N.m8geq: bit t = the track has a line (tracks 1..8), the three bands below. absent 0 = the default EQ (flat)
    int8_t eqGain[8][3];               // dB -12..12, a value past it is clamped (track_eq.h clamps again, and holds the 2 active bands cap)
    uint16_t eqFreq[8][3];             // Hz
    uint8_t eqQ[8][3];                 // Q x10
    uint8_t eqType[8][3];              // band type (track_eq.h Type), absent = Bell (2)
    uint8_t eqPick[8];                 // track.N.eqbank: 0 its own EQ, 1..16 a bank (tracks 1..8)
    trackeq::Params* eqBanks;          // the eq.bank.N lines (the 16 live banks, track_eq.h g_bankParams): set by the caller, kept by every clear,
                                       // a clear puts every bank back to the default. nullptr = no banks in this build: the lines stay as unknown lines
    uint8_t pairs;                     // track.N.pair: bit k = the pair of tracks 2k+1 and 2k+2 is linked (stereoPairs.h), absent 0
    parts::List* parts;                // where the pat.part. lines go (read) and come from (write). Not part of the state this struct
                                       // owns: set by the caller, kept by every clear. nullptr = this build has no Parts, the lines are
                                       // then not owned and are kept as unknown lines
    grooves::Store* grooves;           // the track.N.grv and grv.N lines (the live groove store). nullptr = no grooves in this build: the lines
                                       // are kept as unknown lines
    instrmods::Store* mods;            // instr.N.mods (instrMods.h, the live store): set by the caller, kept by every clear. nullptr = the
                                       // lines are kept as unknown lines
    tables::Pool* tables;              // the same for the tbl. and instr.N.table lines (the live table pool). nullptr = no tables in
                                       // this build: the lines are kept as unknown lines
    midilearn::List* learn;            // the same for the learn.map lines (the live MIDI learn list, core/source/midiLearn.h). nullptr = this
                                       // build has no MIDI learn: the lines are kept as unknown lines
#ifdef MTFF_SYNTH_AUTO
    MtffAutoSlot synthAuto[kMtffAutoParts][kMtffAutoSlots];   // synth.N.auto.K, every slot Off when absent
#endif
    bool hasStamp;     // the file has an mt line
    uint32_t crc;      // the stamp: CRC32 of the project.mt as it was when the file was written
    uint32_t size;     // ... and its size
    uint16_t parked;   // lines parked by the last load (stale file, slot-bound keys), 0 when none
    bool stale;        // the last load found the stamp different from the project.mt's
    bool newer;        // the file is of a higher major than this build: nothing applied, nothing written
    // The header of the file the last read found (all zero without a file). The caller sets self (like parts) and every clear keeps it
    uint16_t format;   // the format version of the file: 1 for a bare "tffproj 1", 0 = nothing was read
    MtffId writer;     // ff= and build=, valid false when the file has no ff= token
    uint32_t writerCap;   // cap=, 0 when absent
    MtffId self;       // the build that runs this code, written as the header of every save. Not valid: the header is the bare "tffproj <major>"
};

// What the last read of a project.mt (or the write of one) said: the CRC32 in its last four bytes and its size
struct MtStamp
{
    uint32_t crc, size;
    bool valid;
};

namespace mtff
{
inline bool isKey(const char* p, const char* e, const char* key)
{
    const size_t n = strlen(key);
    return size_t(e - p) >= n && memcmp(p, key, n) == 0 && (size_t(e - p) == n || p[n] == ' ' || p[n] == '\r');
}
// The namespaces of keys that belong to a movable slot of the .mt (synth part, instrument). track. and pat. are not: track and pattern
// numbers never move, so a stale file still applies them
inline bool slotBound(const char* p, const char* e)
{
    static const char* const kNs[] = {"part.", "instr.", "tsp.skip"};
    for (const char* ns : kNs)
    {
        const size_t n = strlen(ns);
        if (size_t(e - p) > n && memcmp(p, ns, n) == 0) return true;
    }
    return false;
}
inline const char* lineEnd(const char* p, const char* end)
{
    while (p < end && *p != '\n') p++;
    return p;
}
inline bool getU(const char* p, const char* e, uint32_t& v)
{
    v = 0;
    int k = 0;
    for (; p < e && *p >= '0' && *p <= '9' && k < 10; p++, k++) v = v * 10u + uint32_t(*p - '0');
    while (p < e && (*p == ' ' || *p == '\r')) p++;
    return k > 0 && p == e && k < 10;
}
// The next decimal number of a line: leading spaces skipped, at most 9 digits. False: no digits there
inline bool nextU(const char*& q, const char* e, uint32_t& v)
{
    while (q < e && *q == ' ') q++;
    v = 0;
    int k = 0;
    for (; q < e && *q >= '0' && *q <= '9' && k < 10; q++, k++) v = v * 10u + uint32_t(*q - '0');
    return k > 0 && k < 10;
}
inline bool atEnd(const char* q, const char* e)
{
    while (q < e && (*q == ' ' || *q == '\r')) q++;
    return q == e;
}
// "track.<1..16>.": t is 0 based, rest points behind the second dot
inline bool trackKey(const char* p, const char* e, int& t, const char*& rest)
{
    if (e - p < 9 || memcmp(p, "track.", 6) != 0) return false;
    const char* q = p + 6;
    int v = 0, d = 0;
    for (; q < e && *q >= '0' && *q <= '9' && d < 2; q++, d++) v = v * 10 + (*q - '0');
    if (!d || q >= e || *q != '.' || v < 1 || v > kMtffTracks) return false;
    t = v - 1;
    rest = q + 1;
    return true;
}
// "<ns><1..255> " (ns = "pat.part." or "pat.start."): idx is 1 based, rest points at the value
inline bool partKey(const char* p, const char* e, int& idx, const char*& rest, const char* ns = "pat.part.")
{
    const size_t nl = strlen(ns);
    if (size_t(e - p) < nl + 2 || memcmp(p, ns, nl) != 0) return false;
    const char* q = p + nl;
    int v = 0, d = 0;
    for (; q < e && *q >= '0' && *q <= '9' && d < 4; q++, d++) v = v * 10 + (*q - '0');
    if (!d || q >= e || *q != ' ' || v < 1 || v > parts::kMax) return false;
    idx = v;
    rest = q + 1;
    return true;
}
// A line this build writes itself (it regenerates it from its state): everything else is kept as it is. withParts: the build has the
// "<ns><1..max><sep>": idx the number, rest after the separator
inline bool numKey(const char* p, const char* e, const char* ns, int max, char sep, int& idx, const char*& rest)
{
    const size_t nl = strlen(ns);
    if (size_t(e - p) < nl + 2 || memcmp(p, ns, nl) != 0) return false;
    const char* q = p + nl;
    int v = 0, d = 0;
    for (; q < e && *q >= '0' && *q <= '9' && d < 3; q++, d++) v = v * 10 + (*q - '0');
    if (!d || q >= e || *q != sep || v < 1 || v > max) return false;
    idx = v;
    rest = q + 1;
    return true;
}
#ifdef MTFF_SYNTH_AUTO
// "synth.<1..3>.auto.<1..4> ": p and s 0 based, rest points at the value
inline bool autoKey(const char* p, const char* e, int& part, int& slot, const char*& rest)
{
    if (e - p < 17 || memcmp(p, "synth.", 6) != 0 || p[6] < '1' || p[6] > '0' + kMtffAutoParts || memcmp(p + 7, ".auto.", 6) != 0 || p[13] < '1' ||
        p[13] > '0' + kMtffAutoSlots || p[14] != ' ')
        return false;
    part = p[6] - '1';
    slot = p[13] - '1';
    rest = p + 15;
    return true;
}
// An optionally signed decimal number: leading spaces skipped
inline bool nextS(const char*& q, const char* e, int32_t& v)
{
    while (q < e && *q == ' ') q++;
    const bool neg = q < e && *q == '-';
    if (q < e && *q == '-') q++;
    uint32_t u;
    if (!nextU(q, e, u) || u > 100000u) return false;
    v = neg ? -int32_t(u) : int32_t(u);
    return true;
}
#endif
inline bool tableKey(const char* p, const char* e, int& idx, const char*& rest)
{
    return numKey(p, e, "tbl.", tables::kTables, ' ', idx, rest);
}
inline bool grooveKey(const char* p, const char* e, int& idx, const char*& rest)
{
    return numKey(p, e, "grv.", grooves::kGrooves, ' ', idx, rest);
}
inline bool tableMoreKey(const char* p, const char* e, int& idx, const char*& rest)
{
    return numKey(p, e, "tbl2.", tables::kTables, ' ', idx, rest);
}
inline bool bindKey(const char* p, const char* e, int& idx, const char*& rest)
{
    const char* r;
    if (!numKey(p, e, "instr.", tables::kInstruments, '.', idx, r) || !isKey(r, e, "table")) return false;
    rest = r + 5;
    return true;
}
// Parts list. A well formed key only, a line like track.99.groove or track.3.groove2 is somebody else's and is kept. withTables: the
// build has the table pool (tbl. and instr.N.table lines)
// "instr.<1..48>.mods ": rest points at the values
inline bool modsKey(const char* p, const char* e, int& idx, const char*& rest)
{
    const char* r;
    if (!numKey(p, e, "instr.", instrmods::kInstr, '.', idx, r) || !isKey(r, e, "mods")) return false;
    rest = r + 4;
    return true;
}
// "instr.<1..48>.mod.<1..4> ": rest points at the values (G10 free slot), slot 0 based
inline bool modSlotKey(const char* p, const char* e, int& idx, int& slot, const char*& rest)
{
    const char* r;
    if (!numKey(p, e, "instr.", instrmods::kInstr, '.', idx, r)) return false;
    int k;
    const char* q;
    if (!numKey(r, e, "mod.", instrmods::kFree, ' ', k, q)) return false;
    slot = k - 1;
    rest = q;
    return true;
}
// "instr.<1..48>.drive ": rest points at the mode (G4 Drive mode, 1 Sin, 2 Fold, 3 Wrap)
inline bool driveKey(const char* p, const char* e, int& idx, const char*& rest)
{
    const char* r;
    if (!numKey(p, e, "instr.", instrmods::kInstr, '.', idx, r) || !isKey(r, e, "drive")) return false;
    rest = r + 5;
    return true;
}
// The values of a track.N.m8geq or eq.bank.N line from q: 3 x (gain Hz Q), then the 3 band types (optional, a line of the first EQ round has
// none: Bell). Gains past 12 dB, Hz past 65535 and Q past 255 are clamped (track_eq.h clamps again and holds the cap). False: not well formed
inline bool eqValues(const char* q, const char* e, trackeq::Params& p)
{
    uint32_t ty[3] = { 2, 2, 2 };
    for (int i = 0; i < 3; i++)
    {
        while (q < e && *q == ' ') q++;
        const bool neg = q < e && *q == '-';
        if (q < e && (*q == '-' || *q == '+')) q++;
        uint32_t a = 0, f = 0, qq = 0;
        if (!(nextU(q, e, a) && nextU(q, e, f) && nextU(q, e, qq))) return false;
        const int gg = a > 12u ? 12 : int(a);
        p.gain[i] = int8_t(neg ? -gg : gg);
        p.freq[i] = uint16_t(f > 65535u ? 65535u : f);
        p.q[i] = uint8_t(qq > 255u ? 255u : qq);
    }
    if (!atEnd(q, e))
        for (int i = 0; i < 3; i++)
            if (!nextU(q, e, ty[i])) return false;
    if (!atEnd(q, e)) return false;
    for (int i = 0; i < 3; i++) p.type[i] = uint8_t(ty[i] > 6u ? 2u : ty[i]);
    return true;
}
inline bool owned(const char* p, const char* e, bool withParts, bool withTables = false, bool withLearn = false, bool withGrooves = false, bool withMods = false,
                  bool withEqBanks = false)
{
    if (withEqBanks)
    {
        int i;
        const char* r;
        if (numKey(p, e, "eq.bank.", trackeq::kBanks, ' ', i, r)) return true;
        if (trackKey(p, e, i, r) && isKey(r, e, "eqbank")) return true;
    }
    if (withMods)
    {
        int i;
        const char* r;
        int k;
        if (modsKey(p, e, i, r) || driveKey(p, e, i, r) || modSlotKey(p, e, i, k, r)) return true;
    }
    if (withLearn && isKey(p, e, "learn.map")) return true;
    if (withGrooves)
    {
        int g;
        const char* gr;
        if (grooveKey(p, e, g, gr)) return true;
        int gt;
        if (trackKey(p, e, gt, gr) && isKey(gr, e, "grv")) return true;
    }
    if (withTables)
    {
        int i;
        const char* r;
        if (tableKey(p, e, i, r) || tableMoreKey(p, e, i, r) || bindKey(p, e, i, r)) return true;
    }
    if (isKey(p, e, "tffproj") || isKey(p, e, "mt") || isKey(p, e, "strum.ramp") || isKey(p, e, "seed.take") || isKey(p, e, "pat.length") || isKey(p, e, "duck.send") ||
        isKey(p, e, "fx.slots") || isKey(p, e, "mpe.out") ||
        isKey(p, e, "tune.n") || isKey(p, e, "tune.period") || isKey(p, e, "tune.root") || isKey(p, e, "tune.hz") || isKey(p, e, "tune.file") ||
        isKey(p, e, "tune.cents") || isKey(p, e, "tune.names") ||
        isKey(p, e, "macro.mode") || isKey(p, e, "eng.ours") || isKey(p, e, "eng.done") ||
        isKey(p, e, "tsp.project") || isKey(p, e, "tsp.skip") ||
        isKey(p, e, "djf.knob") || isKey(p, e, "djf.res") || isKey(p, e, "djf.type") || isKey(p, e, "modfx.type") || isKey(p, e, "modfx.send"))
        return true;
    int t, idx;
    const char* r;
#ifdef MTFF_SYNTH_AUTO
    if (autoKey(p, e, t, idx, r)) return true;
#endif
    if (trackKey(p, e, t, r)) return isKey(r, e, "groove") || isKey(r, e, "snap") || isKey(r, e, "follow") || isKey(r, e, "pair") || isKey(r, e, "m8geq");
    if (!withParts) return false;
    return isKey(p, e, "pat.parts.mode") || partKey(p, e, idx, r) || partKey(p, e, idx, r, "pat.start.") || partKey(p, e, idx, r, "pat.tsp.");
}
inline int hexVal(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1));
}
// ---- the header line (first line, see Versions above)
inline uint32_t pack(const MtffId& id)
{
    return id.valid ? (uint32_t(id.major) << 16) | (uint32_t(id.minor) << 8) | id.patch : 0u;
}
// "A.B.C" with each part 0..255 and nothing after it
inline bool parseVer(const char* p, const char* e, MtffId& id)
{
    uint32_t v[3];
    for (int i = 0; i < 3; i++)
    {
        v[i] = 0;
        int k = 0;
        for (; p < e && *p >= '0' && *p <= '9' && k < 4; p++, k++) v[i] = v[i] * 10u + uint32_t(*p - '0');
        if (k == 0 || v[i] > 255u || (i < 2 && (p >= e || *p++ != '.'))) return false;
    }
    if (p != e) return false;
    id.major = uint8_t(v[0]);
    id.minor = uint8_t(v[1]);
    id.patch = uint8_t(v[2]);
    id.valid = true;
    return true;
}
// The first line "tffproj <format> [name=value ...]": format and the tokens this build knows into m (ff=, build=, cap=). A token it does
// not know, or a known one that does not parse, is skipped: the file then reads as written by an unknown build. False: not a
// project.mtff line
inline bool parseHead(const char* p, const char* e, Mtff& m)
{
    if (e - p < 8 || memcmp(p, "tffproj ", 8) != 0) return false;
    p += 8;
    uint32_t major = 0;
    int k = 0;
    for (; p < e && *p >= '0' && *p <= '9' && k < 10; p++, k++) major = major * 10u + uint32_t(*p - '0');
    if (k == 0 || k >= 10 || (p < e && *p != ' ' && *p != '\r')) return false;
    m.format = uint16_t(major > 65535u ? 65535u : major);
    while (p < e)
    {
        if (*p == ' ' || *p == '\r')
        {
            p++;
            continue;
        }
        const char* t = p;
        while (p < e && *p != ' ' && *p != '\r') p++;
        const size_t n = size_t(p - t);
        uint32_t v;
        if (n > 3 && memcmp(t, "ff=", 3) == 0)
        {
            MtffId id;
            memset(&id, 0, sizeof(id));
            if (parseVer(t + 3, p, id)) m.writer = id;
        }
        else if (n > 6 && memcmp(t, "build=", 6) == 0)
        {
            int b = 0;
            for (const char* q = t + 6; q < p && b < kMtffBuildLen; q++)
            {
                const char c = *q;
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) break;
                m.writer.build[b++] = c;
            }
            m.writer.build[b] = 0;
        }
        else if (n > 4 && memcmp(t, "cap=", 4) == 0 && getU(t + 4, p, v))
            m.writerCap = v;
    }
    if (!m.writer.valid) m.writer.build[0] = 0;   // a sha with no version says nothing
    return true;
}
}   // namespace mtff

// Clears every setting of m. The Parts list the caller pointed it at is emptied too. m.parts and m.self (set by the caller) are kept.
inline void mtffClear(Mtff& m)
{
    parts::List* const pl = m.parts;
    tables::Pool* const tp = m.tables;
    midilearn::List* const ml = m.learn;
    grooves::Store* const gp = m.grooves;
    instrmods::Store* const ms = m.mods;
    trackeq::Params* const eb = m.eqBanks;
    const MtffId self = m.self;
    uint32_t* const td = m.tuneDeg;
    char* const tn = m.tuneName;
    memset(&m, 0, sizeof(m));
    m.parts = pl;
    m.tables = tp;
    m.learn = ml;
    m.grooves = gp;
    m.mods = ms;
    m.eqBanks = eb;
    m.self = self;
    m.tuneDeg = td;
    m.tuneName = tn;
    if (td) memset(td, 0, tuning::kMaxN * sizeof(uint32_t));
    if (tn) memset(tn, 0, tuning::kNameMax);
    if (pl) memset(pl, 0, sizeof(*pl));
    if (tp) tables::poolClear(*tp);
    if (ml) memset(ml, 0, sizeof(*ml));
    if (gp) memset(gp, 0, sizeof(*gp));
    if (ms) instrmods::clear(*ms);
    if (eb)
        for (int k = 0; k < trackeq::kBanks; k++) eb[k] = trackeq::kDefault;
}

// Fills m (cleared first). False when the text is not a project.mtff (no first line "tffproj <digits>"). A higher major reads as
// true with m.newer set and nothing else applied. slotBound false: the pat. lines (Parts) are not applied (no load does that since
// 2026-11-18: a stale file applies them too, the tests still use it). The track.
// lines always apply.
inline bool mtffRead(const char* b, int len, Mtff& m, bool slotBound = true)
{
    mtffClear(m);
    const char* const end = b + len;
    const char* p = b;
    const char* e = mtff::lineEnd(p, end);
    if (!mtff::parseHead(p, e, m)) return false;
    if (m.format > uint16_t(kMtffMajor))
    {
        m.newer = true;
        return true;
    }
    for (p = e + 1; p < end; p = e + 1)
    {
        e = mtff::lineEnd(p, end);
        int t, idx;
        const char* r;
        uint32_t v;
        if (mtff::isKey(p, e, "strum.ramp"))
        {
            if (e - p > 11 && mtff::getU(p + 11, e, v)) m.depth = uint8_t(v > 100u ? 100u : v);
        }
        else if (mtff::isKey(p, e, "seed.take"))
        {   // anything but 1..255 is Off
            const char* q = p + 9;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 255) m.seed = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "pat.length"))
        {   // 1..128 and not 32 (the default is the absent key), anything else is the default
            const char* q = p + 10;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 128 && v != 32) m.patLen = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "tsp.project"))
        {   // -48..48 semitones, a value that does not parse or is out of range leaves the project untransposed
            const char* q = p + 11;
            while (q < e && *q == ' ') q++;
            const bool neg = q < e && *q == '-';
            if (neg) q++;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= uint32_t(tsp::kMax)) m.tspProject = int8_t(neg ? -int(v) : int(v));
        }
        else if (mtff::isKey(p, e, "djf.knob"))
        {   // 0..255 and not 128 (the centre is the absent key), anything else is the centre
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= 255 && v != 128) m.djfKnob = int16_t(int(v) - 128);
        }
        else if (mtff::isKey(p, e, "djf.res"))
        {   // 1..255, anything else is 0
            const char* q = p + 7;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 255) m.djfRes = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "djf.type"))
        {   // 1..2, anything else is LP:HP
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 2) m.djfType = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "modfx.type"))
        {   // 1..3, anything else is Chorus
            const char* q = p + 10;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 3) m.modfxType = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "modfx.send"))
        {   // 1..100, anything else is no send
            const char* q = p + 10;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 100) m.modfxSend = uint8_t(v);
        }
        else if (slotBound && mtff::isKey(p, e, "tsp.skip"))
        {   // 18 hex digits, a line that is not well formed leaves every instrument transposing
            const char* q = p + 8;
            while (q < e && *q == ' ') q++;
            uint8_t sk[tsp::kSkipBytes];
            bool ok = e - q >= 2 * tsp::kSkipBytes && (e - q == 2 * tsp::kSkipBytes || q[2 * tsp::kSkipBytes] == '\r');
            for (int i = 0; ok && i < tsp::kSkipBytes; i++)
            {
                const int hi = mtff::hexVal(q[2 * i]), lo = mtff::hexVal(q[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                sk[i] = uint8_t(hi * 16 + lo);
            }
            if (ok) memcpy(m.tspSkip, sk, sizeof(sk));
        }
        else if (mtff::isKey(p, e, "fx.slots"))
        {   // only 4 means on, anything else leaves the project at 2 FX slots
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e)) m.fxSlots = v == 4 ? 4 : 0;
        }
        else if (mtff::isKey(p, e, "mpe.out"))
        {   // 1..15 members, anything else is Off
            const char* q = p + 7;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 15) m.mpeOut = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "tune.n"))
        {   // 1..128, 12 and anything else is the default (the line is then dropped, a value equal to the old behaviour is never kept)
            const char* q = p + 6;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 128 && v != 12) m.tuneN = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "tune.names"))
        {   // "ud" is the only value that is kept, anything else (including deg) is the default
            const char* q = p + 10;
            while (q < e && *q == ' ') q++;
            if (e - q >= 2 && q[0] == 'u' && q[1] == 'd' && (e - q == 2 || q[2] == ' ' || q[2] == '\r')) m.tuneNames = 1;
        }
        else if (mtff::isKey(p, e, "tune.root"))
        {
            const char* q = p + 9;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= 127 && v != 60) m.tuneRoot1 = uint8_t(v + 1);
        }
        else if (mtff::isKey(p, e, "tune.period"))
        {
            const char* q = p + 11;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 10000 && v <= 4800000 && v != 1200000) m.tunePeriodMc = v;
        }
        else if (mtff::isKey(p, e, "tune.hz"))
        {
            const char* q = p + 7;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 80000 && v <= 40000000 && v != 2616256) m.tuneHzE4 = v;
        }
        else if (m.tuneDeg && mtff::isKey(p, e, "tune.file"))
        {   // the name: the rest of the line, a name that does not fit is no name
            const char* q = p + 9;
            while (q < e && *q == ' ') q++;
            const char* t = e;
            while (t > q && (t[-1] == '\r' || t[-1] == ' ')) t--;
            if (m.tuneName && t - q < tuning::kNameMax)
            {
                memcpy(m.tuneName, q, size_t(t - q));
                m.tuneName[t - q] = 0;
            }
        }
        else if (m.tuneDeg && mtff::isKey(p, e, "tune.cents"))
        {   // N - 1 values, 1e-3 cent. More than 127 or a value that does not parse: no scale (the check after the loop)
            const char* q = p + 10;
            int c = 0;
            bool ok = true;
            for (;;)
            {
                while (q < e && *q == ' ') q++;
                if (q >= e || *q == '\r') break;
                if (!mtff::nextU(q, e, v) || c >= tuning::kMaxN - 1) { ok = false; break; }
                m.tuneDeg[++c] = v;
            }
            m.tuneScl = ok ? uint8_t(c + 1) : 0;   // count + 1: 0 = none (a line with no value is N = 1: tuneScl 1)
        }
        else if (mtff::isKey(p, e, "macro.mode"))
        {   // 0 Add, 1 Scale, anything else leaves each patch as it was
            const char* q = p + 10;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= 1) m.macroMode = uint8_t(v + 1);
        }
        else if (mtff::isKey(p, e, "eng.ours"))
        {   // a bit per part (3 parts), a bad value leaves every part on the stock engines
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 7) m.engOurs = uint8_t(v);
        }
        else if (mtff::isKey(p, e, "eng.done"))
        {
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v == 1) m.engDone = 1;
        }
        else if (mtff::isKey(p, e, "duck.send"))
        {   // four numbers, a missing or too large one leaves ducking off
            uint32_t d[4];
            const char* q = p + 9;
            int k = 0;
            for (; k < 4 && mtff::nextU(q, e, d[k]) && d[k] <= 255; k++) {}
            const DuckParams dp = k == 4 ? DuckParams{uint8_t(d[0]), uint8_t(d[1]), uint8_t(d[2]), uint8_t(d[3])} : DuckParams{0, 0, 0, 0};
            if (k == 4 && mtff::atEnd(q, e) && d[0] >= 1 && duckValid(dp)) m.duck = dp;
        }
        else if (mtff::isKey(p, e, "mt"))
        {
            const char* q = p + 3;
            uint32_t crc, size;
            if (e - p > 3 && sc::getHex(q, e, crc) && q < e && *q++ == ' ' && mtff::getU(q, e, size))
            {
                m.hasStamp = true;
                m.crc = crc;
                m.size = size;
            }
        }
#ifdef MTFF_SYNTH_AUTO
        else if (mtff::autoKey(p, e, t, idx, r))
        {   // type shape speed dest amount sustain attack decay release: a line that is not well formed or out of range leaves the slot Off
            const char* q = r;
            uint32_t ty, sh, sp, de, su, at, dc, re, tr = 0;
            int32_t am;
            if (mtff::nextU(q, e, ty) && mtff::nextU(q, e, sh) && mtff::nextU(q, e, sp) && mtff::nextU(q, e, de) && mtff::nextS(q, e, am) &&
                mtff::nextU(q, e, su) && mtff::nextU(q, e, at) && mtff::nextU(q, e, dc) && mtff::nextU(q, e, re) &&
                (mtff::atEnd(q, e) || (mtff::nextU(q, e, tr) && tr <= 1u && mtff::atEnd(q, e))) && ty >= 1 &&
                ty <= 2 && sh < 11u && sp < 29u && de < 4u && am >= -100 && am <= 100 && su <= 100u && at <= 10000u && dc <= 10000u && re <= 10000u)
            {
                MtffAutoSlot& a = m.synthAuto[t][idx];
                a.type = uint8_t(ty);
                a.shape = uint8_t(sh);
                a.trig = uint8_t(tr);
                a.speed = uint8_t(sp);
                a.dest = uint8_t(de);
                a.amount = int8_t(am);
                a.sustain = uint8_t(su);
                a.attack = uint16_t(at);
                a.decay = uint16_t(dc);
                a.release = uint16_t(re);
            }
        }
#endif
        else if (mtff::trackKey(p, e, t, r))
        {
            const char* q = r;
            if (mtff::isKey(r, e, "groove"))
            {   // -50..50, a value past it is clamped, a line that is no number is skipped
                q += 6;
                while (q < e && *q == ' ') q++;
                const bool neg = q < e && *q == '-';
                if (q < e && (*q == '-' || *q == '+')) q++;
                if (mtff::nextU(q, e, v) && mtff::atEnd(q, e))
                {
                    const int g = v > 50u ? 50 : int(v);
                    m.groove[t] = int8_t(neg ? -g : g);
                }
            }
            else if (m.grooves && mtff::isKey(r, e, "grv"))
            {
                q += 3;
                if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= uint32_t(grooves::kGrooves)) m.grooves->sel[t] = uint8_t(v);
            }
            else if (mtff::isKey(r, e, "snap"))
            {
                q += 4;
                if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v < uint32_t(kSnapModes)) m.snap[t] = uint8_t(v);
            }
            else if (mtff::isKey(r, e, "pair"))
            {   // tracks 1 3 5 7 (t 0 2 4 6) only, only the value 1
                q += 4;
                if ((t & 1) == 0 && t < 8 && mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v == 1) m.pairs = uint8_t(m.pairs | (1u << (t >> 1)));
            }
            else if (mtff::isKey(r, e, "m8geq"))
            {   // 3 x (gain Hz Q) [3 types], tracks 1..8, a line that is not well formed leaves the track at the default
                q += 5;
                trackeq::Params pp;
                if (t < 8 && mtff::eqValues(q, e, pp))
                {
                    m.eqMask = uint8_t(m.eqMask | (1u << t));
                    for (int i = 0; i < 3; i++)
                    {
                        m.eqType[t][i] = pp.type[i];
                        m.eqGain[t][i] = pp.gain[i];
                        m.eqFreq[t][i] = pp.freq[i];
                        m.eqQ[t][i] = pp.q[i];
                    }
                }
            }
            else if (mtff::isKey(r, e, "eqbank"))
            {   // 1..16, tracks 1..8, a build without banks keeps the line
                q += 6;
                if (t < 8 && mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= uint32_t(trackeq::kBanks)) m.eqPick[t] = uint8_t(v);
            }
            else if (mtff::isKey(r, e, "follow"))
            {
                uint32_t src, mode;
                q += 6;
                if (mtff::nextU(q, e, src) && mtff::nextU(q, e, mode) && mtff::atEnd(q, e) && src >= 1 && src <= uint32_t(kMtffTracks) &&
                    src - 1 != uint32_t(t) && mode >= 1 && mode <= 3)
                {
                    m.followSource[t] = uint8_t(src - 1);
                    m.followMode[t] = uint8_t(mode);
                }
            }
        }
        else if (m.eqBanks && mtff::numKey(p, e, "eq.bank.", trackeq::kBanks, ' ', idx, r))
        {   // a line that is not well formed leaves the bank at the default
            trackeq::Params pp;
            if (mtff::eqValues(r, e, pp)) m.eqBanks[idx - 1] = pp;
        }
        else if (m.tables && mtff::tableKey(p, e, idx, r))
        {   // tic loop len, then the rows (8 hex digits each, at most 16). A line that is not well formed leaves the table empty
            const char* q = r;
            uint32_t tic, loop, len;
            bool ok = mtff::nextU(q, e, tic) && mtff::nextU(q, e, loop) && mtff::nextU(q, e, len) && loop <= 1 && len >= 1 &&
                      len <= uint32_t(tables::kRows);
            while (ok && q < e && *q == ' ') q++;
            const char* h = q;
            while (ok && q < e && *q != ' ' && *q != '\r') q++;
            const int digits = int(q - h);
            ok = ok && mtff::atEnd(q, e) && digits % (2 * tables::kRowBytes) == 0 && digits <= 2 * tables::kRowBytes * tables::kRows;
            tables::Table tb;
            tables::tableClear(tb);
            for (int i = 0; ok && i < digits / 2; i++)
            {
                const int hi = mtff::hexVal(h[2 * i]), lo = mtff::hexVal(h[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                reinterpret_cast<uint8_t*>(&tb.row[i / tables::kRowBytes])[i % tables::kRowBytes] = uint8_t(hi * 16 + lo);
            }
            if (ok)
            {
                for (tables::Row& row : tb.row) row = tables::rowSanitize(row);
                tb.tic = tables::clampTic(tic);
                tb.loop = uint8_t(loop);
                tb.len = uint8_t(len);
                memcpy(tb.more, m.tables->table[idx - 1].more, sizeof(tb.more));   // a tbl2 line that came first stays
                m.tables->table[idx - 1] = tb;
            }
        }
        else if (m.learn && mtff::isKey(p, e, "learn.map"))
        {   // IN OUT LO HI, each 0..127, a bad line or a 129th line is dropped
            uint32_t d[4];
            const char* q = p + 9;
            int k = 0;
            for (; k < 4 && mtff::nextU(q, e, d[k]) && d[k] < 128; k++) {}
            if (k == 4 && mtff::atEnd(q, e)) midilearn::set(*m.learn, m.learn->n, midilearn::Map{uint8_t(d[0]), uint8_t(d[1]), uint8_t(d[2]), uint8_t(d[3])});
        }
        else if (m.grooves && mtff::grooveKey(p, e, idx, r))
        {   // 16 entries of 2 hex digits: a line that is not exactly that leaves the groove empty. An entry past 96 is clamped
            const char* q = r;
            while (q < e && *q == ' ') q++;
            const char* h = q;
            while (q < e && *q != ' ' && *q != '\r') q++;
            uint8_t row[grooves::kEntries];
            bool ok = int(q - h) == 2 * grooves::kEntries && mtff::atEnd(q, e);
            for (int i = 0; ok && i < grooves::kEntries; i++)
            {
                const int hi = mtff::hexVal(h[2 * i]), lo = mtff::hexVal(h[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                const int b = hi * 16 + lo;
                row[i] = uint8_t(b > grooves::kEntryMax ? grooves::kEntryMax : b);
            }
            if (ok) memcpy(m.grooves->tab[idx - 1], row, sizeof(row));
        }
        else if (m.mods && mtff::modsKey(p, e, idx, r))
        {   // eight amounts -100..100 and the LFO variants 0..4095. A line that does not parse in full is skipped (the instrument stays Off)
            const char* q = r;
            int32_t a[instrmods::kAmt];
            bool ok = true;
            for (int k = 0; k < instrmods::kAmt && ok; k++)
            {
                while (q < e && *q == ' ') q++;
                const bool neg = q < e && *q == '-';
                if (neg) q++;
                ok = mtff::nextU(q, e, v) && v <= 100u;
                a[k] = neg ? -int32_t(v) : int32_t(v);
            }
            ok = ok && mtff::nextU(q, e, v) && v <= 0xFFFu && mtff::atEnd(q, e);
            if (ok)
            {
                for (int k = 0; k < instrmods::kAmt; k++) m.mods->amt[idx - 1][k] = int8_t(a[k]);
                m.mods->lfo[idx - 1] = uint16_t(v & 0xFFFu);   // 2 bits per slot, the Amp slot (bits 0-1) too since the volshapes round
            }
        }
        else if (int k; m.mods && mtff::modSlotKey(p, e, idx, k, r))
        {   // type dest amount p1..p5: type 0..6 (6 = Trig env, G11), dest 0..14, amount -100..100, params 0..255. A line that does not parse in full is skipped (the slot stays Off)
            const char* q = r;
            uint32_t t = 0, d = 0, pv[5] = {0, 0, 0, 0, 0};
            bool ok = mtff::nextU(q, e, t) && t < instrmods::kTCount && mtff::nextU(q, e, d) && d < instrmods::kDCount;
            while (ok && q < e && *q == ' ') q++;
            const bool neg = ok && q < e && *q == '-';
            if (neg) q++;
            ok = ok && mtff::nextU(q, e, v) && v <= 100u;
            const int a = neg ? -int(v) : int(v);
            for (int j = 0; j < 5 && ok; j++) ok = mtff::nextU(q, e, pv[j]) && pv[j] <= 255u;
            if (ok && mtff::atEnd(q, e))
                m.mods->slot[idx - 1][k] = instrmods::Slot{uint8_t(t), uint8_t(d), int8_t(a), {uint8_t(pv[0]), uint8_t(pv[1]), uint8_t(pv[2]), uint8_t(pv[3]), uint8_t(pv[4])}};
        }
        else if (m.mods && mtff::driveKey(p, e, idx, r))
        {   // the Drive mode 1..3. Anything else (0, 4 and up, text) leaves the instrument on Clip
            const char* q = r;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1u && v <= instrmods::kDriveMax) m.mods->drive[idx - 1] = uint8_t(v);
        }
        else if (m.tables && mtff::tableMoreKey(p, e, idx, r))
        {   // the 2nd and 3rd FX of the rows: 8 hex digits per row (type, value, type, value), at most 16 rows. Not well formed: ignored
            const char* q = r;
            while (q < e && *q == ' ') q++;
            const char* h = q;
            while (q < e && *q != ' ' && *q != '\r') q++;
            const int digits = int(q - h);
            bool ok = mtff::atEnd(q, e) && digits % (2 * tables::kMoreBytes) == 0 && digits <= 2 * tables::kMoreBytes * tables::kRows;
            tables::Fx more[tables::kRows][tables::kExtraFx];
            memset(more, 0, sizeof(more));
            for (int i = 0; ok && i < digits / 2; i++)
            {
                const int hi = mtff::hexVal(h[2 * i]), lo = mtff::hexVal(h[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                reinterpret_cast<uint8_t*>(more)[i] = uint8_t(hi * 16 + lo);
            }
            if (ok) memcpy(m.tables->table[idx - 1].more, more, sizeof(more));
        }
        else if (m.tables && mtff::bindKey(p, e, idx, r))
        {   // the table of an instrument, 1..16 (0 or anything else: none)
            const char* q = r;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v <= uint32_t(tables::kTables)) m.tables->bind[idx - 1] = uint8_t(v);
        }
        else if (slotBound && m.parts && mtff::isKey(p, e, "pat.parts.mode"))
        {
            const char* q = p + 14;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e)) m.parts->mode = v == 1 ? 1 : 0;
        }
        else if (slotBound && m.parts && mtff::partKey(p, e, idx, r))
        {   // 32 hex digits, then length, passes, flags and the baked pattern
            parts::Part pt;
            memset(&pt, 0, sizeof(pt));
            bool ok = e - r > 33;
            for (int i = 0; ok && i < 16; i++)
            {
                const int hi = mtff::hexVal(r[2 * i]), lo = mtff::hexVal(r[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                pt.src[i] = uint8_t(hi * 16 + lo);
            }
            const char* q = r + 32;
            uint32_t len, rep, fl, bk;
            ok = ok && mtff::nextU(q, e, len) && mtff::nextU(q, e, rep) && mtff::nextU(q, e, fl) && mtff::nextU(q, e, bk) &&
                 mtff::atEnd(q, e) && fl <= 255 && bk <= 255;
            if (ok)
            {
                pt.length = uint8_t(len > parts::kMaxLength ? parts::kMaxLength : len);
                pt.repeats = uint8_t(rep > parts::kMaxRepeats ? parts::kMaxRepeats : rep);
                pt.flags = uint8_t(fl);
                pt.baked = uint8_t(bk);
                m.parts->part[idx - 1] = pt;
                if (m.parts->count < idx) m.parts->count = uint16_t(idx);
            }
        }
        else if (slotBound && m.parts && mtff::partKey(p, e, idx, r, "pat.start."))
        {   // 32 hex digits: the start step of each track (0..127). A line that is not well formed leaves the Part's starts at 0
            uint8_t st[parts::kTracks];
            bool ok = e - r >= 32 && (e - r == 32 || r[32] == '\r');
            for (int i = 0; ok && i < 16; i++)
            {
                const int hi = mtff::hexVal(r[2 * i]), lo = mtff::hexVal(r[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                st[i] = uint8_t(hi * 16 + lo > parts::kMaxStart ? parts::kMaxStart : hi * 16 + lo);
            }
            if (ok) memcpy(m.parts->start[idx - 1], st, sizeof(st));
        }
        else if (slotBound && m.parts && mtff::partKey(p, e, idx, r, "pat.tsp."))
        {   // 32 hex digits: the transpose of each track as a signed byte, clamped to -48..48. A line that is not well formed leaves them 0
            int8_t tv[parts::kTracks];
            bool ok = e - r >= 32 && (e - r == 32 || r[32] == '\r');
            for (int i = 0; ok && i < 16; i++)
            {
                const int hi = mtff::hexVal(r[2 * i]), lo = mtff::hexVal(r[2 * i + 1]);
                ok = hi >= 0 && lo >= 0;
                tv[i] = int8_t(tsp::clampShift(int8_t(hi * 16 + lo)));
            }
            if (ok) memcpy(m.parts->tsp[idx - 1], tv, sizeof(tv));
        }
    }
    if (m.tuneDeg)
    {   // tune.cents is a Scala tuning only when it matches tune.n and tune.period (the values of the line, N - 1 of them, strictly ascending,
        // below the period): anything else plays as N equal steps, as a build without the key would
        const int n = m.tuneN ? m.tuneN : 12;
        const uint32_t per = m.tunePeriodMc ? m.tunePeriodMc : tuning::kDefPeriodMc;
        const bool ok = m.tuneScl == n && scala::validTable(m.tuneDeg, n, per);
        m.tuneScl = ok ? 1 : 0;
        if (!ok)
        {
            memset(m.tuneDeg, 0, tuning::kMaxN * sizeof(uint32_t));
            if (m.tuneName) memset(m.tuneName, 0, tuning::kNameMax);
        }
    }
    return true;
}

// Only the eng.ours of a project.mtff text, without an Mtff (304 B of RAM that Tracker+ and Mini do not have to spare): what mtffRead would put in
// m.engOurs. 0 when the text is not a project.mtff, is of a newer format (nothing of it applies) or has no good eng.ours line (the last good one counts)
inline uint8_t mtffEngOurs(const char* b, int len)
{
    const char* const end = b + len;
    const char* p = b;
    const char* e = mtff::lineEnd(p, end);
    if (e - p < 8 || memcmp(p, "tffproj ", 8) != 0) return 0;
    uint32_t major = 0;
    int k = 0;
    for (p += 8; p < e && *p >= '0' && *p <= '9' && k < 10; p++, k++) major = major * 10u + uint32_t(*p - '0');
    if (k == 0 || k >= 10 || (p < e && *p != ' ' && *p != '\r')) return 0;
    if (major > uint32_t(kMtffMajor)) return 0;
    uint8_t r = 0;
    for (p = e + 1; p < end; p = e + 1)
    {
        e = mtff::lineEnd(p, end);
        uint32_t v;
        if (mtff::isKey(p, e, "eng.ours"))
        {
            const char* q = p + 8;
            if (mtff::nextU(q, e, v) && mtff::atEnd(q, e) && v >= 1 && v <= 7) r = uint8_t(v);   // a bad later line leaves the earlier one, as mtffRead
        }
    }
    return r;
}

inline bool tspSkipAny(const Mtff& m)
{
    for (int i = 0; i < tsp::kSkipBytes; i++)
        if (m.tspSkip[i]) return true;
    return false;
}

namespace mtff
{
// a track with a bank pick, or a bank that is not the default (the banks are only written when the build has them)
inline bool eqAny(const Mtff& m)
{
    if (!m.eqBanks) return false;
    for (int t = 0; t < 8; t++)
        if (m.eqPick[t] != 0) return true;
    for (int k = 0; k < trackeq::kBanks; k++)
        if (!trackeq::isDefault(m.eqBanks[k])) return true;
    return false;
}
}   // namespace mtff

// Does m hold any setting that differs from the old behaviour
inline bool mtffAny(const Mtff& m)
{
    bool any = m.depth != 0 || m.seed != 0 || m.patLen != 0 || m.fxSlots != 0 || m.macroMode != 0 || m.engOurs != 0 || m.engDone != 0 || m.tspProject != 0 || tspSkipAny(m) || m.djfKnob != 0 || m.djfRes != 0 || m.djfType != 0 || m.modfxType != 0 || m.modfxSend != 0 || m.mpeOut != 0 || m.tuneN != 0 || m.tuneRoot1 != 0 || m.tunePeriodMc != 0 || m.tuneHzE4 != 0 || m.tuneScl != 0 || m.tuneNames != 0 || m.pairs != 0 || m.eqMask != 0 || mtff::eqAny(m) || m.duck.source != 0 || (m.parts && m.parts->count > 0) ||
               (m.tables && tables::poolAny(*m.tables)) || (m.learn && m.learn->n != 0) ||
               (m.grooves && grooves::any(*m.grooves));
    for (int i = 0; m.mods && i < instrmods::kInstr; i++) any = any || instrmods::instrAny(*m.mods, i);
    for (int t = 0; t < kMtffTracks; t++) any = any || m.groove[t] != 0 || m.snap[t] != 0 || m.followMode[t] != 0;
#ifdef MTFF_SYNTH_AUTO
    for (int pt = 0; pt < kMtffAutoParts; pt++)
        for (int k = 0; k < kMtffAutoSlots; k++) any = any || m.synthAuto[pt][k].type != 0;
#endif
    return any;
}

// The file text for m followed by the lines of raw (the file as it was read) that this build does not own, in order. Returns the
// text length, 0 when no file is needed (nothing set and no kept line), -1 when it would not fit cap. The result never has more than
// cap bytes.
inline int mtffWrite(const Mtff& m, const char* raw, int rawN, char* out, int cap)
{
    // pass 1: what raw keeps
    int kept = 0;
    const char* const end = raw + rawN;
    const bool withParts = m.parts != nullptr;
    const bool withTables = m.tables != nullptr;
    const bool withLearn = m.learn != nullptr;
    const bool withGrooves = m.grooves != nullptr;
    const bool withMods = m.mods != nullptr;
    const bool withEqBanks = m.eqBanks != nullptr;
    for (const char* p = raw; p < end;)
    {
        const char* e = mtff::lineEnd(p, end);
        if (e > p && !mtff::owned(p, e, withParts, withTables, withLearn, withGrooves, withMods, withEqBanks)) kept += int(e - p) + 1;
        p = e + 1;
    }
    if (!mtffAny(m) && kept == 0) return 0;
    if (cap < 64) return -1;
    // the header, first on every save: the format, then who wrote it (the tokens a reader may ignore)
    int n = sc::putStr(out, 0, cap, "tffproj ");
    n = sc::putU(out, n, cap, uint32_t(kMtffMajor));
    if (m.self.valid)
    {
        n = sc::putStr(out, n, cap, " ff=");
        n = sc::putU(out, n, cap, m.self.major);
        n = sc::putStr(out, n, cap, ".");
        n = sc::putU(out, n, cap, m.self.minor);
        n = sc::putStr(out, n, cap, ".");
        n = sc::putU(out, n, cap, m.self.patch);
        if (m.self.build[0])
        {
            n = sc::putStr(out, n, cap, " build=");
            n = sc::putStr(out, n, cap, m.self.build);
        }
        n = sc::putStr(out, n, cap, " cap=");
        n = sc::putU(out, n, cap, uint32_t(kMtffMax));
    }
    n = sc::putStr(out, n, cap, "\n");
    auto num = [&](const char* key, uint32_t v) {
        n = sc::putStr(out, n, cap, key);
        n = sc::putU(out, n, cap, v);
        n = sc::putStr(out, n, cap, "\n");
    };
    // the values of a track.N.m8geq or eq.bank.N line: 3 x (gain Hz Q), the 3 types only when a band is not a Bell, then the end of the line
    auto eqLine = [&](const int8_t* gain, const uint16_t* freq, const uint8_t* q, const uint8_t* type) {
        for (int i = 0; i < 3; i++)
        {
            const int g = gain[i];
            n = sc::putStr(out, n, cap, g < 0 ? "-" : "");
            n = sc::putU(out, n, cap, uint32_t(g < 0 ? -g : g));
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, freq[i]);
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, q[i]);
            n = sc::putStr(out, n, cap, i < 2 ? " " : "");
        }
        if (type[0] != 2 || type[1] != 2 || type[2] != 2)
            for (int i = 0; i < 3; i++)
            {
                n = sc::putStr(out, n, cap, " ");
                n = sc::putU(out, n, cap, type[i]);
            }
        n = sc::putStr(out, n, cap, "\n");
    };
    auto track = [&](int t, const char* name) {   // "track.<t+1>.<name> "
        n = sc::putStr(out, n, cap, "track.");
        n = sc::putU(out, n, cap, uint32_t(t + 1));
        n = sc::putStr(out, n, cap, ".");
        n = sc::putStr(out, n, cap, name);
        n = sc::putStr(out, n, cap, " ");
    };
    if (m.hasStamp)
    {
        n = sc::putStr(out, n, cap, "mt ");
        n = sc::putHex(out, n, cap, m.crc);
        n = sc::putStr(out, n, cap, " ");
        n = sc::putU(out, n, cap, m.size);
        n = sc::putStr(out, n, cap, "\n");
    }
    if (m.depth) num("strum.ramp ", m.depth);
    if (m.seed) num("seed.take ", m.seed);
    if (m.patLen) num("pat.length ", m.patLen);
    if (m.djfKnob != 0) num("djf.knob ", uint32_t(int(m.djfKnob) + 128));
    if (m.djfRes) num("djf.res ", m.djfRes);
    if (m.djfType) num("djf.type ", m.djfType);
    if (m.modfxType) num("modfx.type ", m.modfxType);
    if (m.modfxSend) num("modfx.send ", m.modfxSend);
    if (m.tspProject)
    {
        n = sc::putStr(out, n, cap, m.tspProject < 0 ? "tsp.project -" : "tsp.project ");
        n = sc::putU(out, n, cap, uint32_t(m.tspProject < 0 ? -m.tspProject : m.tspProject));
        n = sc::putStr(out, n, cap, "\n");
    }
    if (tspSkipAny(m))
    {
        n = sc::putStr(out, n, cap, "tsp.skip ");
        for (int k = 0; k < tsp::kSkipBytes && n <= cap; k++)
        {
            n = sc::putByte(out, n, cap, m.tspSkip[k]);
        }
        n = sc::putStr(out, n, cap, "\n");
    }
    if (m.fxSlots) num("fx.slots ", 4);
    if (m.macroMode) num("macro.mode ", m.macroMode - 1u);
    if (m.engOurs) num("eng.ours ", m.engOurs);
    if (m.engDone) num("eng.done ", 1);
    if (m.mpeOut) num("mpe.out ", m.mpeOut);
    if (m.tuneN) num("tune.n ", m.tuneN);
    if (m.tuneRoot1) num("tune.root ", m.tuneRoot1 - 1u);
    if (m.tunePeriodMc) num("tune.period ", m.tunePeriodMc);
    if (m.tuneHzE4) num("tune.hz ", m.tuneHzE4);
    if (m.tuneNames) n = sc::putStr(out, n, cap, "tune.names ud\n");
    if (m.tuneScl && m.tuneDeg)
    {   // a Scala tuning: the name and the cents of degrees 1..N - 1 (N = tune.n, 12 when absent). The copy is what plays, the file is only where it came from
        if (m.tuneName && m.tuneName[0])
        {
            n = sc::putStr(out, n, cap, "tune.file ");
            n = sc::putStr(out, n, cap, m.tuneName);
            n = sc::putStr(out, n, cap, "\n");
        }
        n = sc::putStr(out, n, cap, "tune.cents");
        for (int i = 1; i < (m.tuneN ? m.tuneN : 12); i++)
        {
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, m.tuneDeg[i]);
        }
        n = sc::putStr(out, n, cap, "\n");
    }
    if (m.duck.source != 0)
    {
        const DuckParams d = duckClamp(m.duck);
        n = sc::putStr(out, n, cap, "duck.send ");
        n = sc::putU(out, n, cap, d.source);
        n = sc::putStr(out, n, cap, " ");
        n = sc::putU(out, n, cap, d.depth);
        n = sc::putStr(out, n, cap, " ");
        n = sc::putU(out, n, cap, d.release);
        n = sc::putStr(out, n, cap, " ");
        n = sc::putU(out, n, cap, d.thresh);
        n = sc::putStr(out, n, cap, "\n");
    }
    for (int t = 0; t < kMtffTracks; t++)
    {
        if (m.groove[t] != 0)
        {
            track(t, "groove");
            n = sc::putStr(out, n, cap, m.groove[t] < 0 ? "-" : "");
            n = sc::putU(out, n, cap, uint32_t(m.groove[t] < 0 ? -m.groove[t] : m.groove[t]));
            n = sc::putStr(out, n, cap, "\n");
        }
        if (m.grooves && m.grooves->sel[t] != 0 && m.grooves->sel[t] <= grooves::kGrooves)
        {
            track(t, "grv");
            n = sc::putU(out, n, cap, m.grooves->sel[t]);
            n = sc::putStr(out, n, cap, "\n");
        }
        if (m.snap[t] != 0 && m.snap[t] < kSnapModes)
        {
            track(t, "snap");
            n = sc::putU(out, n, cap, m.snap[t]);
            n = sc::putStr(out, n, cap, "\n");
        }
        if ((t & 1) == 0 && t < 8 && ((m.pairs >> (t >> 1)) & 1u) != 0)
        {
            track(t, "pair");
            n = sc::putStr(out, n, cap, "1\n");
        }
        if (t < 8 && ((m.eqMask >> t) & 1u) != 0)
        {
            track(t, "m8geq");
            eqLine(m.eqGain[t], m.eqFreq[t], m.eqQ[t], m.eqType[t]);
        }
        if (t < 8 && m.eqBanks && m.eqPick[t] >= 1 && m.eqPick[t] <= trackeq::kBanks)
        {
            track(t, "eqbank");
            n = sc::putU(out, n, cap, m.eqPick[t]);
            n = sc::putStr(out, n, cap, "\n");
        }
        if (m.followMode[t] >= 1 && m.followMode[t] <= 3 && m.followSource[t] < kMtffTracks && m.followSource[t] != t)
        {
            track(t, "follow");
            n = sc::putU(out, n, cap, uint32_t(m.followSource[t] + 1));
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, m.followMode[t]);
            n = sc::putStr(out, n, cap, "\n");
        }
    }
    if (m.parts && m.parts->count > 0)
    {
        const parts::List& pl = *m.parts;
        if (pl.mode == 1) n = sc::putStr(out, n, cap, "pat.parts.mode 1\n");
        const int count = pl.count > parts::kMax ? parts::kMax : pl.count;
        for (int i = 0; i < count; i++)
        {
            const parts::Part& pt = pl.part[i];
            n = sc::putStr(out, n, cap, "pat.part.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, " ");
            for (int k = 0; k < parts::kTracks && n <= cap; k++)
            {
                n = sc::putByte(out, n, cap, pt.src[k]);
            }
            const uint8_t f[4] = {pt.length, pt.repeats, pt.flags, pt.baked};
            for (int k = 0; k < 4; k++)
            {
                n = sc::putStr(out, n, cap, " ");
                n = sc::putU(out, n, cap, f[k]);
            }
            n = sc::putStr(out, n, cap, "\n");
        }
        // the start steps, only of the Parts that have one (a project that never used them has no such line)
        for (int i = 0; i < count; i++)
        {
            const uint8_t* st = pl.start[i];
            bool any = false;
            for (int k = 0; k < parts::kTracks; k++) any = any || st[k] != 0;
            if (!any) continue;
            n = sc::putStr(out, n, cap, "pat.start.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, " ");
            for (int k = 0; k < parts::kTracks && n <= cap; k++)
            {
                n = sc::putByte(out, n, cap, st[k]);
            }
            n = sc::putStr(out, n, cap, "\n");
        }
        // the transpose of the tracks, only of the Parts that have one
        for (int i = 0; i < count; i++)
        {
            const int8_t* tv = pl.tsp[i];
            bool any = false;
            for (int k = 0; k < parts::kTracks; k++) any = any || tv[k] != 0;
            if (!any) continue;
            n = sc::putStr(out, n, cap, "pat.tsp.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, " ");
            for (int k = 0; k < parts::kTracks && n <= cap; k++)
            {
                const uint8_t b = uint8_t(tv[k]);
                n = sc::putByte(out, n, cap, b);
            }
            n = sc::putStr(out, n, cap, "\n");
        }
    }
#ifdef MTFF_SYNTH_AUTO
    for (int pt = 0; pt < kMtffAutoParts; pt++)
    {
        for (int k = 0; k < kMtffAutoSlots; k++)
        {
            const MtffAutoSlot& a = m.synthAuto[pt][k];
            if (a.type < 1 || a.type > 2) continue;
            n = sc::putStr(out, n, cap, "synth.");
            n = sc::putU(out, n, cap, uint32_t(pt + 1));
            n = sc::putStr(out, n, cap, ".auto.");
            n = sc::putU(out, n, cap, uint32_t(k + 1));
            const uint32_t f[4] = {a.type, a.shape, a.speed, a.dest};
            for (uint32_t x : f)
            {
                n = sc::putStr(out, n, cap, " ");
                n = sc::putU(out, n, cap, x);
            }
            n = sc::putStr(out, n, cap, a.amount < 0 ? " -" : " ");
            n = sc::putU(out, n, cap, uint32_t(a.amount < 0 ? -int(a.amount) : int(a.amount)));
            const uint32_t g[4] = {a.sustain, a.attack, a.decay, a.release};
            for (uint32_t x : g)
            {
                n = sc::putStr(out, n, cap, " ");
                n = sc::putU(out, n, cap, x);
            }
            if (a.trig && a.type == 1)
            {
                n = sc::putStr(out, n, cap, " 1");
            }
            n = sc::putStr(out, n, cap, "\n");
        }
    }
#endif
    if (m.learn)
    {   // learn.map IN OUT LO HI, in list order
        for (int i = 0; i < m.learn->n; i++)
        {
            const midilearn::Map& k = m.learn->m[i];
            n = sc::putStr(out, n, cap, "learn.map ");
            n = sc::putU(out, n, cap, k.in);
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, k.out);
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, k.lo);
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, k.hi);
            n = sc::putStr(out, n, cap, "\n");
        }
    }
    if (m.grooves)
    {   // the grooves with an entry set, all 16 entries
        for (int g = 0; g < grooves::kGrooves; g++)
        {
            const uint8_t* row = m.grooves->tab[g];
            if (grooves::rowEmpty(row)) continue;
            n = sc::putStr(out, n, cap, "grv.");
            n = sc::putU(out, n, cap, uint32_t(g + 1));
            n = sc::putStr(out, n, cap, " ");
            for (int k = 0; k < grooves::kEntries && n <= cap; k++)
            {
                n = sc::putByte(out, n, cap, row[k]);
            }
            n = sc::putStr(out, n, cap, "\n");
        }
    }
    if (m.eqBanks)
        for (int k = 0; k < trackeq::kBanks; k++)
        {   // the EQ banks that differ from the default (flat)
            const trackeq::Params& b = m.eqBanks[k];
            if (trackeq::isDefault(b)) continue;
            n = sc::putStr(out, n, cap, "eq.bank.");
            n = sc::putU(out, n, cap, uint32_t(k + 1));
            n = sc::putStr(out, n, cap, " ");
            eqLine(b.gain, b.freq, b.q, b.type);
        }
    if (m.tables)
    {   // the tables that differ from the empty default, then the instruments that name a table
        const tables::Pool& tp = *m.tables;
        for (int i = 0; i < tables::kTables; i++)
        {
            const tables::Table& tb = tp.table[i];
            if (tables::tableEmpty(tb)) continue;
            n = sc::putStr(out, n, cap, "tbl.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, tb.tic);
            n = sc::putStr(out, n, cap, tb.loop ? " 1 " : " 0 ");
            n = sc::putU(out, n, cap, tb.len);
            const int rows = tables::usedRows(tb);
            if (rows) n = sc::putStr(out, n, cap, " ");
            for (int k = 0; k < rows * tables::kRowBytes && n <= cap; k++)
            {
                const uint8_t b = reinterpret_cast<const uint8_t*>(&tb.row[k / tables::kRowBytes])[k % tables::kRowBytes];
                n = sc::putByte(out, n, cap, b);
            }
            n = sc::putStr(out, n, cap, "\n");
            const int more = tables::usedMoreRows(tb);
            if (more)
            {   // the 2nd and 3rd FX: only a table that has one writes the line, a project without them has the file it had
                n = sc::putStr(out, n, cap, "tbl2.");
                n = sc::putU(out, n, cap, uint32_t(i + 1));
                n = sc::putStr(out, n, cap, " ");
                for (int k = 0; k < more * tables::kMoreBytes && n <= cap; k++)
                {
                    const uint8_t b = reinterpret_cast<const uint8_t*>(tb.more)[k];
                    n = sc::putByte(out, n, cap, b);
                }
                n = sc::putStr(out, n, cap, "\n");
            }
        }
        for (int i = 0; i < tables::kInstruments; i++)
        {
            if (!tp.bind[i] || tp.bind[i] > tables::kTables) continue;
            n = sc::putStr(out, n, cap, "instr.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, ".table ");
            n = sc::putU(out, n, cap, tp.bind[i]);
            n = sc::putStr(out, n, cap, "\n");
        }
    }
    for (int i = 0; m.mods && i < instrmods::kInstr; i++)
    {   // instr.N.mods, only an instrument with an amount or a new LFO shape
        if (!instrmods::modsAny(*m.mods, i)) continue;
        n = sc::putStr(out, n, cap, "instr.");
        n = sc::putU(out, n, cap, uint32_t(i + 1));
        n = sc::putStr(out, n, cap, ".mods");
        for (int k = 0; k < instrmods::kAmt; k++)
        {
            const int a = m.mods->amt[i][k];
            n = sc::putStr(out, n, cap, a < 0 ? " -" : " ");
            n = sc::putU(out, n, cap, uint32_t(a < 0 ? -a : a));
        }
        n = sc::putStr(out, n, cap, " ");
        n = sc::putU(out, n, cap, m.mods->lfo[i]);
        n = sc::putStr(out, n, cap, "\n");
    }
    for (int i = 0; m.mods && i < instrmods::kInstr; i++)
        for (int k = 0; k < instrmods::kFree; k++)
        {   // instr.N.mod.K, only a slot that is not Off
            const instrmods::Slot& x = m.mods->slot[i][k];
            if (x.type == instrmods::kTOff) continue;
            n = sc::putStr(out, n, cap, "instr.");
            n = sc::putU(out, n, cap, uint32_t(i + 1));
            n = sc::putStr(out, n, cap, ".mod.");
            n = sc::putU(out, n, cap, uint32_t(k + 1));
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, x.type);
            n = sc::putStr(out, n, cap, " ");
            n = sc::putU(out, n, cap, x.dest);
            n = sc::putStr(out, n, cap, x.amount < 0 ? " -" : " ");
            n = sc::putU(out, n, cap, uint32_t(x.amount < 0 ? -x.amount : x.amount));
            for (int j = 0; j < 5; j++)
            {
                n = sc::putStr(out, n, cap, " ");
                n = sc::putU(out, n, cap, x.p[j]);
            }
            n = sc::putStr(out, n, cap, "\n");
        }
    for (int i = 0; m.mods && i < instrmods::kInstr; i++)
    {   // instr.N.drive, only a mode other than Clip
        if (m.mods->drive[i] < 1 || m.mods->drive[i] > instrmods::kDriveMax) continue;
        n = sc::putStr(out, n, cap, "instr.");
        n = sc::putU(out, n, cap, uint32_t(i + 1));
        n = sc::putStr(out, n, cap, ".drive ");
        n = sc::putU(out, n, cap, m.mods->drive[i]);
        n = sc::putStr(out, n, cap, "\n");
    }
    if (n > cap || n + kept > cap) return -1;   // n > cap: a put above did not fit (sc::over), the text is cut: never a file
    for (const char* p = raw; p < end;)
    {
        const char* e = mtff::lineEnd(p, end);
        if (e > p && !mtff::owned(p, e, withParts, withTables, withLearn, withGrooves, withMods, withEqBanks))
        {
            memcpy(out + n, p, size_t(e - p));
            n += int(e - p);
            out[n++] = '\n';
        }
        p = e + 1;
    }
    return n;
}

// A stale file: rename every slot-bound line to parked.<line>. The new text goes to tmp (tmpCap bytes) and back to raw (cap bytes).
// Returns the number of lines parked (0 when nothing needed it, or when the result would not fit: the lines stay as they are, which
// is harmless, no build applies them).
inline int mtffPark(char* raw, int& rawN, int cap, char* tmp, int tmpCap)
{
    const char* const end = raw + rawN;
    int parked = 0, n = 0;
    for (const char* p = raw; p < end;)
    {
        const char* e = mtff::lineEnd(p, end);
        if (mtff::slotBound(p, e))
        {
            parked++;
            n += 7;
        }
        n += int(e - p) + (e < end ? 1 : 0);
        p = e + 1;
    }
    if (!parked || n > cap || n > tmpCap) return 0;
    int at = 0;
    for (const char* p = raw; p < end;)
    {
        const char* e = mtff::lineEnd(p, end);
        if (mtff::slotBound(p, e))
        {
            memcpy(tmp + at, "parked.", 7);
            at += 7;
        }
        memcpy(tmp + at, p, size_t(e - p));
        at += int(e - p);
        if (e < end) tmp[at++] = '\n';
        p = e + 1;
    }
    memcpy(raw, tmp, size_t(at));
    rawN = at;
    return parked;
}

// ---- versions: the API and the one place for upgrade steps

// The format version of the file the last read found: 1 for a bare "tffproj 1", 0 when no file was read
inline int mtffFormatVersion(const Mtff& m)
{
    return m.format;
}
// The Tracker FF version that wrote the file the last read found, (major << 16) | (minor << 8) | patch, 0 = unknown (no file, or a
// header with no ff= token: a dev build before the header existed)
inline uint32_t mtffWriterVersion(const Mtff& m)
{
    return mtff::pack(m.writer);
}
// The version of this build in the same packing
inline uint32_t mtffSelfVersion(const Mtff& m)
{
    return mtff::pack(m.self);
}

// UPGRADE AND DOWNGRADE STEPS GO HERE. Called once after every successful read of a project.mtff (never for a missing file, a file
// of a higher format, a foreign file or a failed open copy), with what the file's header said and what this build is. m holds the
// settings as just read (the keys this build knows, applied afterwards by the caller): a step edits m, and the next save writes the
// result under the header of this build. Lines this build does not know are not in m, they are carried by the raw text.
//   file.format  1 for a bare "tffproj 1"            ours.format  kMtffMajor
//   file.ff      0 = written by an unknown build      ours.ff      0 = this build did not say its version
// file.ff < ours.ff is an upgrade (the file is older), file.ff > ours.ff a downgrade (a newer build wrote it, same format). Example
// of a step: if (file.ff && file.ff < packed(1, 5, 0)) { m.something = convertedFromOldMeaning; }
// 1.4.0 is the first build that writes a header: it has no step. MTFF_MIGRATE_PROBE lets tests see the calls.
// 2.1.0 (engine switch, core/synth/synth_engineset.h): a file of an older build says nothing about the engine of a part. On Tracker+ and Mini that
// means the stock engines, which is right and needs no step. The original has the same engines built in as "ours", so it asks once (engAsk, the
// popup of Interface) and the answer is written as eng.ours / eng.done. The format number stays 1: no older build refuses the file
constexpr uint32_t kMtffEngSwitchFf = (2u << 16) | (1u << 8);
inline void mtffMigrate(Mtff& m, const MtffVersion& file, const MtffVersion& ours)
{
    (void)ours;
    if (file.ff < kMtffEngSwitchFf && m.engOurs == 0 && m.engDone == 0) m.engAsk = true;
#ifdef MTFF_MIGRATE_PROBE
    MTFF_MIGRATE_PROBE(m, file, ours);
#endif
}

// ---- the file rules (the plugins.txt rules of plug_sidecar_io.h, for this codec)

// Project load: the file at path into raw (rawN bytes), m filled. The state is plug_sidecar_io.h's: kNone no file, kLoaded read, kForeign
// a file that is no project.mtff (read as empty), kUnreadable a card error, a file over cap or a file of a higher major (never
// overwritten or removed, applies nothing).
// fetched() runs once the card read is over and before m is touched: m may point at live stores (tables, grooves, mods, learn, tuning)
// that the audio interrupt reads, the firmware masks it there and unmasks after the load step (R2-15). The clear is after it.
struct MtffNoLock
{
    void operator()() const {}
};
template <class Fs, class Fetched = MtffNoLock>
SidecarState mtffLoad(Fs& fs, const char* path, char* raw, int cap, Mtff& m, int& rawN, Fetched fetched = {})
{
    rawN = 0;
    int n = 0;
    const Presence pr = sidecarFetch(fs, path, raw, cap, n);
    fetched();
    mtffClear(m);
    switch (pr)
    {
        case Presence::kAbsent: return SidecarState::kNone;
        case Presence::kPresent: break;
        default: return SidecarState::kUnreadable;
    }
    if (n > 0 && mtffRead(raw, n, m))
    {
        if (m.newer) return SidecarState::kUnreadable;
        rawN = n;
        return SidecarState::kLoaded;
    }
    mtffClear(m);
    return SidecarState::kForeign;
}

// Workspace load after an open: mtffLoad, the stale flag of the project open's failed copy (cleared here) and the check against the
// stamp of the project.mt just read (have: it is known). A stale file parks its slot-bound lines (part. instr., none of them a key this
// build reads) and applies the rest, the Parts too (m.stale tells the caller to run mtffBlankMissing). tmp: scratch for that (tmpCap).
template <class Fs, class Fetched = MtffNoLock>
SidecarState mtffLoadStep(Fs& fs, const char* wsPath, char* raw, int cap, Mtff& m, int& rawN, bool& openStale, const MtStamp& stamp,
                          char* tmp, int tmpCap, Fetched fetched = {})
{
    SidecarState st = mtffLoad(fs, wsPath, raw, cap, m, rawN, fetched);
    if (openStale)
    {
        mtffClear(m);
        rawN = 0;
        openStale = false;
        return SidecarState::kStale;
    }
    if (st == SidecarState::kLoaded && m.hasStamp && stamp.valid && (m.crc != stamp.crc || m.size != stamp.size))
    {
        // slot-bound lines never apply on a stale file: parked (a rename). The only one this build reads is instr.N.table (the table
        // bindings, cleared below), the rest of m stays as read: the project-wide, track., pat. and tbl. keys apply
        const int parked = mtffPark(raw, rawN, cap, tmp, tmpCap);
        if (m.tables) memset(m.tables->bind, 0, sizeof(m.tables->bind));   // instr.N.table is slot-bound: parked, never applied
        if (m.mods) instrmods::clear(*m.mods);   // instr.N.mods too
        memset(m.tspSkip, 0, sizeof(m.tspSkip));   // tsp.skip too: parked, so the stale mask is neither applied nor written back (R2-7)
        m.stale = true;
        m.parked = uint16_t(parked);
    }
    if (st == SidecarState::kLoaded)
        mtffMigrate(m, MtffVersion{m.format, mtffWriterVersion(m)}, MtffVersion{uint16_t(kMtffMajor), mtffSelfVersion(m)});
    return st;
}

// A stale file's Parts (mtffLoadStep set m.stale): every cell that names a pattern the project no longer has is blanked (0 = the
// track is off), nothing else of the Part changes. has(pattern) true when the pattern file is there (a card error must answer true:
// nothing is blanked on a doubt), each pattern asked once. dropped(part, track, pattern) for the log, part and track from 0. Returns
// the cells blanked
template <class Has, class Dropped> int mtffBlankMissing(parts::List& l, Has has, Dropped dropped)
{
    uint32_t asked[8] = {}, gone[8] = {};
    int n = 0;
    for (int i = 0; i < int(l.count) && i < parts::kMax; i++)
        for (int t = 0; t < parts::kTracks; t++)
        {
            const uint8_t pat = l.part[i].src[t];
            if (!pat) continue;
            const uint32_t bit = 1u << (pat & 31);
            if (!(asked[pat >> 5] & bit))
            {
                asked[pat >> 5] |= bit;
                if (!has(pat)) gone[pat >> 5] |= bit;
            }
            if (!(gone[pat >> 5] & bit)) continue;
            l.part[i].src[t] = 0;
            n++;
            dropped(i, t, pat);
        }
    return n;
}

// Workspace save: the file when there is something to say, none otherwise. st is what the load found (updated). A blocked state
// touches nothing (true when there is nothing to save, false when there is), except a file of a higher format (m.newer): the save
// succeeds and the file stays as it is, the settings of this build are dropped (the caller says so). Unchanged text is not written
// again. tmp (tmpCap, at most cap) takes the new text. False: the card did not take it or the text does not fit, the settings are not
// on the card.
template <class Fs>
bool mtffSave(Fs& fs, const char* path, const Mtff& m, SidecarState& st, char* raw, int& rawN, int cap, char* tmp, int tmpCap)
{
    const int n = mtffWrite(m, raw, rawN, tmp, tmpCap < cap ? tmpCap : cap);
    if (n < 0) return false;
    if (sidecarBlocked(st)) return n == 0 || (st == SidecarState::kUnreadable && m.newer);   // newer format: file kept, edits dropped
    if (n == 0)
    {
        if (st == SidecarState::kForeign) return true;   // not ours, nothing of ours to store: kept
        if (st == SidecarState::kNone)                   // the card said there is none and this build wrote none since
        {
            rawN = 0;
            return true;
        }
        if (!sidecarRemove(fs, path)) return false;
        st = SidecarState::kNone;
        rawN = 0;
        return true;
    }
    if (st == SidecarState::kLoaded && n == rawN && memcmp(tmp, raw, size_t(n)) == 0) return true;   // as the card has it
    if (!sidecarReplace(fs, path, tmp, n)) return false;
    memcpy(raw, tmp, size_t(n));
    rawN = n;
    st = SidecarState::kLoaded;
    return true;
}

// Project save (after the Workspace save): the Workspace file to the project folder, as sidecarProjectStep. `has`: the Workspace
// state has something to store (mtffWrite != 0).
template <class Fs> bool mtffProjectStep(Fs& fs, const char* wsPath, const char* projectPath, bool has, SidecarState st, char* buf, int cap)
{
    if (st == SidecarState::kStale) return !has;
    return sidecarCopy(fs, wsPath, projectPath, buf, cap, sidecarBlocked(st));
}

}   // namespace plug
