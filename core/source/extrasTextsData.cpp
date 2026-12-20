// The text tenant's data and its one entry (ext_hooks.texts, extrasTexts.h). In the release image of the original Tracker (FEATURE_TEXT_MODULE) this
// file and mtRandomNameTabs.cpp are linked into /Plugins/Ext/extras-abi<major>.plg (synth-open/modit/extras.ld), everywhere else into the image.
#include "extrasTexts.h"

#include "ext_tenants.h"
#include "mtRandomNameTabs.h"
#include "Themes.h"
#include "LiberationSans-Bold_14_L4.h"
#include "LiberationSans-Bold_17_L4.h"
#include "LiberationSans-Regular_12_L4.h"
#include "LiberationSans-Regular_14_L4.h"
#include "LiberationSans-Regular_17_L4.h"

#if defined(FW_TRIM) && defined(FEATURE_SYNTH_OPEN)
#define FXDESC_Z_DATA
#include "core/interfaceFxDescZData.h"   // the deflated fx description texts (synth-open/tools/fxdesc_deflate.py)
#endif

// The credits page (cConfigEditor::showCreditsControls)
static const char creditsText[] = {
    "Polyend Tracker Community Edition (CE)"
    "\nLicensed under the MIT License"
    "\n(No Wholesale Commercial Clones; see LICENSE)."
#ifdef FEATURE_SYNTH_OPEN
    "\n"
    "\ntracker-ff 2.1.1: unofficial community firmware,"
    "\nnot affiliated with Polyend."
    "\nSynth engines: OpenTracker (Apache-2.0),"
    "\ngithub.com/sandlbn/polyend-tracker-re"
    "\nand opentracker-synths (MIT),"
    "\ngithub.com/opentracker-fw/opentracker-synths"
#endif
    "\n"
    "\nAll provided demo projects and samples are under a CC BY-NC 4.0 license."
    "\n"
    "\nMore licenses can be found at github.com/polyend/tracker-ce"
    "\nand polyend.com/licenses"
    "\n\n\n\n\n\n\n\n\n\n\n\n\n"
    "Sandroid was here ;)"
};


// Config help texts (configMenuDefs.h references them, cConfigEditor::itemEditorOpen resolves them)
static const char padLayDesc[] = {
    "For the first (leftmost) column in the Note popup, this value sets how many semitones higher "
    "should each note in the row above be compared to the row below. For example, "
    "a value of 3 will make the note above the Root the 4th note of the scale (1 + 3), "
    "the note two rows above the Root the 7th note (1 + 3 + 3), and so on. "
    "Use this setting to customise your Note popup for more convenient note selection. "
};

static const char hexModeDesc[] = { "Enable the throwback hex goodness: pattern step numbers start with "
                             "00 and use sixteen digits (A means 10, B means 11, and so "
                             "on all the way to F which means 15). This allows for easy alignment "
                             "with music: your music bars will always start with pattern "
                             "steps 00, 10, 20, 30, ... Each bar's quarternote beat steps end with "
                             "the digits ..0, ..4, ..8, and ..C. " };

// Project Settings help: MIDI learn, Tuning (Scale file, Note names) and MPE out (configMenu_projpage.inc holds the references)
static const char learnSlotDesc[] = {
    "The mapping the rows below edit, 1 to 128. The number after the last mapping is a new one: set CC in or press Learn to make it. "
    "A mapping turns the CC that arrives into the CC of its target, scaled from Min to Max. The CC in settings of Config > MIDI apply."
};
static const char learnInDesc[] = {
    "The CC number that arrives, 0 to 127. The CC no longer does what its fixed number does (the mixer, instrument and sample pages answer fixed CC numbers). "
    "On a new mapping this makes it."
};
static const char learnArmDesc[] = {
    "Learn: set to Move a knob, then move a knob or fader of the controller. Its CC number becomes CC in of this mapping and the mapping is made when it was new. "
    "Leaving the page ends it."
};
static const char learnTargetDesc[] = {
    "What the CC moves. The track, delay, reverb and line in volumes of the Mixer, and the parameters of the instrument that is selected: sample or synth "
    "instrument by its type. Custom keeps a target that this list does not name."
};
static const char learnRangeDesc[] = {
    "The value the target gets when the knob is at its bottom (Min) and at its top (Max), 0 to 127 of the full range. Max below Min turns the knob around."
};
static const char learnDeleteDesc[] = {
    "Deletes this mapping, the ones after it move up."
};
static const char tuneFileDesc[] = {
    "A Scala tuning file (.scl) from the card folder /Tunings: just intonation, Bohlen-Pierce or any scale of up to 128 notes. Pick EDO to go back "
    "to equal steps. The file's note count and period replace Notes/period and Period, the 1/1 key and 1/1 Hz stay. The project keeps a copy of the "
    "scale, so it opens on a card without the file. Only while the sequencer is stopped. A file that is not a valid Scala scale is refused with the reason."
};
static const char tuneNamesDesc[] = {
    "How the notes of a tuning are named. Degrees: the degree and the octave (17.2), for every tuning. Ups+downs: C D E F G A B from the fifth of the "
    "tuning, # and b for the sharp and flat, ^ one step up and v one step down (^C#4, vDb2). Only for an equal division of the octave with a fifth that "
    "names every degree (17, 19, 22, 24, 26, 27, 29, 31, 33, 34, 36, 38, 39, 41 and a few more). A Scala file keeps degrees."
};
static const char mpeOutDesc[] = {
    "Off sends the MIDI instruments as always, one channel each. A number puts them in one MPE zone: master channel 1 and that many member channels from 2, "
    "a channel per sounding note, so every note of a chord has its own pitch bend (a tuning plays in tune on an MPE synth). The instrument "
    "channels no longer pick the wire channel. The receiver must be MPE, pitch bend range 48."
};

// Config help texts of the Project Settings page, the Project group, Groove, MIDI and the pattern rows (moved out of the image to keep
// the original Tracker under its flash end, the rows hold an EXTRAS_TEXT_REF)
static const char cfg_fxSlotsDesc[] = {
  "Gives every pattern step two more FX slots, FX3 and FX4. Off keeps their data on the card but does not play it. "
  "Not compatible with stock CE and firmware 1.3.x, which play slots 1 and 2 only. Only while the sequencer is stopped."
};
static const char cfg_strumVolDesc[] = {
  "How much the notes of a strummed chord fall in volume, in the order they sound. 0 % is an even strum, 100 % the full ramp. "
  "The Strum FX keeps its own speed and direction."
};
static const char cfg_patLenDesc[] = {
  "How many steps a new pattern has, 1 to 128. It applies to a pattern that is cleared, a pattern that is created and a pattern file that is missing. "
  "Patterns that already exist keep their length. 32 is the default. Saved with the project."
};
static const char cfg_macroModeDesc[] = {
  "The macro depth mode of a synth patch that is added to the project: a new patch, an Init after a Model change and a patch loaded "
  "from the library. Add moves a parameter by the Amount of its whole range, Scale by the room to its end. "
  "Per patch keeps what each patch does today. Patches already in the project never change."
};
static const char cfg_transposeDesc[] = {
  "Moves every note of the project by this many semitones, -48 to 48: samples, synths and MIDI instruments alike. The pattern keeps the notes you wrote. "
  "A TSP step FX replaces it until the next Play, a Part adds its own track transpose. Saved with the project."
};
static const char cfg_scaleSnapDesc[] = {
  "Notes of this track are moved to the Notes scale and Root note of this page while they play. "
  "Nearest takes the closest scale note (a tie goes down), Down the one at or below, Up the one at or above. "
  "The pattern keeps the notes you wrote. The Chromatic scale changes nothing."
};
static const char cfg_pairDesc[] = {
  "Links two tracks to one stereo voice: the odd track plays a stereo sample on both outputs, the even track stays silent and keeps "
  "its pattern data. Mixer, mute and Performance act on the pair as one. Only while the sequencer is stopped."
};
static const char cfg_tuneNDesc[] = {
  "Notes per period, 1 to 128. 12 is the usual tuning. 19, 22, 24 or 31 give an equal division of the octave with that many keys: pads, "
  "MIDI keys and pattern notes play the next degree on the next key. "
#ifdef PLATFORM_IMX
  "Applies to sample tracks and to synth tracks on plugin engines (the stock synth engines, PERC and T-Type stay as they are). "
#else
  "Applies to sample and synth tracks (PERC and T-Type stay as they are). "
#endif
  "Only while the sequencer is stopped. Not 12: note names show the degree and octave (17.2), Scale snap works in the degrees of the tuning."
};
static const char cfg_tunePeriodDesc[] = {
  "The size of the period in cents: 2/1 is the octave (1200). 3/1 (1902) with 13 notes is Bohlen-Pierce. Custom is a value that is not in "
  "the list: set it with the four Period rows below (1901.955 is 19, 1, 95, 5). Only while the sequencer is stopped."
};
static const char cfg_tunePerDesc[] = {
  "One digit group of the period in cents: 100 cents (0 to 48), cents (0 to 99), 0.01 cent (0 to 99), 0.001 cent (0 to 9). The period is the sum, "
  "1901.955 is 19, 1, 95, 5. 10 cents is the least and 4800 the most. Only while the sequencer is stopped."
};
static const char cfg_tuneHzFineDesc[] = {
  "One digit group of the 1/1 frequency in Hz: 100 Hz (0 to 40), Hz (0 to 99), 0.01 Hz (0 to 99), 0.0001 Hz (0 to 99). The frequency is the sum, "
  "264.0000 Hz is 2, 64, 0, 0. 8 Hz is the least and 4000 Hz the most. Only while the sequencer is stopped."
};
static const char cfg_tuneRootDesc[] = {
  "The key that holds the 1/1: the key that plays the 1/1 Hz below, and degree 0 of the names. 60 is the middle key. "
  "A project in a tuning shows 128 keys, move this to choose where the window of the period sits. Only while the sequencer is stopped."
};
static const char cfg_tuneHzDesc[] = {
  "The frequency of the 1/1 in Hz. 261.6256 is the pitch of key 60 today, so the default leaves every sound as it is. "
  "Sample tracks play a sample at its recorded pitch on the 1/1 key when this is 261.6256. Custom is a value that is not in the list: set it "
  "with the four Hz rows below. Only while the sequencer is stopped."
};
static const char cfg_eqBankDesc[] = {
  "The EQ the track plays: Own (its own three bands) or one of the 16 EQ banks of the project, which any track may share. The band rows above "
  "edit the EQ picked here. The EQ bank step FX switches the bank while playing, Stop goes back to this one."
};
static const char cfg_eqTrackDesc[] = {
  "The track the EQ rows below edit. A track EQ works on the track voice before its filter, so the dry signal and both sends carry it. A linked stereo pair "
  "(Stereo pairs) has one EQ: the second track edits the first. Not on the synth parts."
};
static const char cfg_moveProjDesc[] = {
  "The project settings of this group (Notes scale, Root note, Notes layout, Pattern divider, Anti-aliasing, Limiter mode, Sends mode, "
  "Extra headroom, Snap to zero) are on the Project Settings page now, with the other settings of the project. "
  "The File screen opens it with F7. Press the button to open it from here. Performance presets moved to General."
};
static const char cfg_kDesc[] = {
  "How the steps of this track are timed. Triplet is a 2 to 1 shuffle, Push plays every second step early, Drag late, Skip leaves out "
  "every 4th step, Humanize moves the steps of a bar a little. Custom is a groove of the project file. A bar keeps its length. A Groove FX overrides it."
};
static const char cfg_programInDesc[] = {
  "A MIDI Program Change on USB or MIDI In jack. Synth slot: program 1 to 16 on channel 1 to 3 picks bank slot 1 to 16 of Synth 1 to 3 (the Patch FX slot), on the Synth play page the slot of the side on that channel. "
  "Pattern: program 0 to 127 on any channel picks Pattern 1 to 128, queued for the next pattern boundary while playing and at once when stopped."
};
static const char cfg_midiGlideDesc[] = {
  "What a Glide FX (G) does on a MIDI or synth note. Legato: the new note starts before the old one ends, so a mono synth glides or keeps its envelope. Bend: a pitch bend ramp from the old pitch to the new one (MIDI only). Glide 0 and chords do nothing. Off: as stock."
};
static const char cfg_randomSeedDesc[] = {
    "Makes the random decisions of the sequencer repeat. With a seed (1 to 255) the Chance, Random note, "
    "Random value, Random volume, Random instrument, random Roll and Arp direction and Random play mode "
    "decisions are the same on every playback from the same position. Off: every playback differs. "
    "The seed is saved with the project."
};
static const char cfg_recJoinDesc[] = {
    "On: notes you play together while recording join one step as a MIDI Chord when they form an exact chord on a synth or MIDI instrument, every other note goes to the next armed free track. Drum kits (PERC, T-Type) and sample instruments never join. Off: no chords are built, notes go to the next armed free track as before 2.0."
};
static const char cfg_patternVmDesc[] = {
    "Marks: the volume and micro-move of a step show as a small bar and tick in the cell and as numbers in the title bar for the cursor step, four tracks stay on screen. "
    "Columns: V and m get their own columns in every track, three tracks fit on screen. Both are read only here, edit them in the Mic/Vol view (press Note twice)."
};

const void* textsOp(uint32_t id, uint32_t* bytes)
{
    switch (id)
    {
    case EXTRAS_TEXT_NAME1: *bytes = sizeof(randomNameWord1TabDeflated); return randomNameWord1TabDeflated;
    case EXTRAS_TEXT_NAME2: *bytes = sizeof(randomNameWord2TabDeflated); return randomNameWord2TabDeflated;
#if defined(FW_TRIM) && defined(FEATURE_SYNTH_OPEN)
    case EXTRAS_TEXT_FXDESC: *bytes = sizeof(kFxDescZ); return kFxDescZ;
#endif
    case EXTRAS_TEXT_CREDITS: *bytes = sizeof(creditsText); return creditsText;
    case EXTRAS_TEXT_PADLAY: *bytes = sizeof(padLayDesc); return padLayDesc;
    case EXTRAS_TEXT_HEXMODE: *bytes = sizeof(hexModeDesc); return hexModeDesc;
    case EXTRAS_TEXT_LEARN_SLOT: *bytes = sizeof(learnSlotDesc); return learnSlotDesc;
    case EXTRAS_TEXT_LEARN_IN: *bytes = sizeof(learnInDesc); return learnInDesc;
    case EXTRAS_TEXT_LEARN_ARM: *bytes = sizeof(learnArmDesc); return learnArmDesc;
    case EXTRAS_TEXT_LEARN_TARGET: *bytes = sizeof(learnTargetDesc); return learnTargetDesc;
    case EXTRAS_TEXT_LEARN_RANGE: *bytes = sizeof(learnRangeDesc); return learnRangeDesc;
    case EXTRAS_TEXT_LEARN_DELETE: *bytes = sizeof(learnDeleteDesc); return learnDeleteDesc;
    case EXTRAS_TEXT_TUNE_FILE: *bytes = sizeof(tuneFileDesc); return tuneFileDesc;
    case EXTRAS_TEXT_TUNE_NAMES: *bytes = sizeof(tuneNamesDesc); return tuneNamesDesc;
    case EXTRAS_TEXT_MPE_OUT: *bytes = sizeof(mpeOutDesc); return mpeOutDesc;
    // fontsData2 of core/libs/NewDisplay/display.cpp, same order
    case EXTRAS_TEXT_FONT2_0: *bytes = sizeof(LiberationSans_Regular_14_L4_deflated); return LiberationSans_Regular_14_L4_deflated;
    case EXTRAS_TEXT_FONT2_1: *bytes = sizeof(LiberationSans_Regular_17_L4_deflated); return LiberationSans_Regular_17_L4_deflated;
    case EXTRAS_TEXT_FONT2_2: *bytes = sizeof(LiberationSans_Bold_14_L4_deflated); return LiberationSans_Bold_14_L4_deflated;
    case EXTRAS_TEXT_FONT2_3: *bytes = sizeof(LiberationSans_Bold_17_L4_deflated); return LiberationSans_Bold_17_L4_deflated;
    case EXTRAS_TEXT_FONT2_4: *bytes = sizeof(LiberationSans_Regular_12_L4_deflated); return LiberationSans_Regular_12_L4_deflated;
    case EXTRAS_TEXT_THEME_WHITEOUT: *bytes = sizeof(Theme); return &themeWhiteout;
    case EXTRAS_TEXT_THEME_ANNIVERSARY: *bytes = sizeof(Theme); return &themeAnniversary;
    case EXTRAS_TEXT_H_FX_SLOTS: *bytes = sizeof(cfg_fxSlotsDesc); return cfg_fxSlotsDesc;
    case EXTRAS_TEXT_H_STRUM_VOL: *bytes = sizeof(cfg_strumVolDesc); return cfg_strumVolDesc;
    case EXTRAS_TEXT_H_PAT_LEN: *bytes = sizeof(cfg_patLenDesc); return cfg_patLenDesc;
    case EXTRAS_TEXT_H_MACRO_MODE: *bytes = sizeof(cfg_macroModeDesc); return cfg_macroModeDesc;
    case EXTRAS_TEXT_H_TRANSPOSE: *bytes = sizeof(cfg_transposeDesc); return cfg_transposeDesc;
    case EXTRAS_TEXT_H_SCALE_SNAP: *bytes = sizeof(cfg_scaleSnapDesc); return cfg_scaleSnapDesc;
    case EXTRAS_TEXT_H_PAIR: *bytes = sizeof(cfg_pairDesc); return cfg_pairDesc;
    case EXTRAS_TEXT_H_TUNE_N: *bytes = sizeof(cfg_tuneNDesc); return cfg_tuneNDesc;
    case EXTRAS_TEXT_H_TUNE_PERIOD: *bytes = sizeof(cfg_tunePeriodDesc); return cfg_tunePeriodDesc;
    case EXTRAS_TEXT_H_TUNE_PER: *bytes = sizeof(cfg_tunePerDesc); return cfg_tunePerDesc;
    case EXTRAS_TEXT_H_TUNE_HZ_FINE: *bytes = sizeof(cfg_tuneHzFineDesc); return cfg_tuneHzFineDesc;
    case EXTRAS_TEXT_H_TUNE_ROOT: *bytes = sizeof(cfg_tuneRootDesc); return cfg_tuneRootDesc;
    case EXTRAS_TEXT_H_TUNE_HZ: *bytes = sizeof(cfg_tuneHzDesc); return cfg_tuneHzDesc;
    case EXTRAS_TEXT_H_EQ_BANK: *bytes = sizeof(cfg_eqBankDesc); return cfg_eqBankDesc;
    case EXTRAS_TEXT_H_EQ_TRACK: *bytes = sizeof(cfg_eqTrackDesc); return cfg_eqTrackDesc;
    case EXTRAS_TEXT_H_MOVE_PROJ: *bytes = sizeof(cfg_moveProjDesc); return cfg_moveProjDesc;
    case EXTRAS_TEXT_H_GROOVE: *bytes = sizeof(cfg_kDesc); return cfg_kDesc;
    case EXTRAS_TEXT_H_PROGRAM_IN: *bytes = sizeof(cfg_programInDesc); return cfg_programInDesc;
    case EXTRAS_TEXT_H_MIDI_GLIDE: *bytes = sizeof(cfg_midiGlideDesc); return cfg_midiGlideDesc;
    case EXTRAS_TEXT_H_RANDOM_SEED: *bytes = sizeof(cfg_randomSeedDesc); return cfg_randomSeedDesc;
    case EXTRAS_TEXT_H_REC_JOIN: *bytes = sizeof(cfg_recJoinDesc); return cfg_recJoinDesc;
    case EXTRAS_TEXT_H_PATTERN_VM: *bytes = sizeof(cfg_patternVmDesc); return cfg_patternVmDesc;
    default: *bytes = 0; return nullptr;
    }
}
