
#ifndef INTERFACE_INTERFACEFXDESC_H_
#define INTERFACE_INTERFACEFXDESC_H_

// The release image (FW_TRIM + FEATURE_SYNTH_OPEN) keeps these texts deflated, interfaceFxDescZ.cpp (generated data by
// synth-open/tools/fxdesc_deflate.py from the table below, proof synth-open/tools/fxdesc_test.sh). Every other build uses the table.
#if !(defined(FW_TRIM) && defined(FEATURE_SYNTH_OPEN))

#ifdef FEATURE_SYNTH

const char* const fxDescriptions[FX_COUNT] = {
    // Sequencer::strFxConsts::enFxType::FX_TYPE_NONE,
    "Destination: Sample, Synth, MIDI \n\nIndicates that there's no effect used on the desired "
    "step.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_OFF,
    "Destination: Sample, Synth, MIDI \n\nToggle off the effect used on previous step.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME,
    "Destination: Sample, Synth, MIDI \n\n"
    "Sets the Volume of an Instrument. "
    "For MIDI instruments this sends the NOTE ON Velocity parameter. "
    "For Synth instruments sets the Macro 7. \n\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING,
    "Destination: Sample, Synth \n\n"
    "Sets the Panning of an Instrument or Synth.\n\n"
    "From -50 (L) to +50 (R).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MICROTUNING,
    "Destination: Sample, Synth, MIDI \n\nSets the microtuning adjustments. "
    "For MIDI instruments and Synths this sends the pitchbend message."
    "\n\n"
    "From -99 cents to +99 cents.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_GLIDE,
    "Destination: Sample \n\nSets the time it takes for the pitch of previous note to travel to "
    "the "
    "pitch of corresponding "
    "note."
    "\n"
    "\n"
    "From 0-49% (0-1s) \nto 50-100% (1-15s).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TEMPO,
    "Destination: Pattern"
    "\n\n"
    "Changes pattern tempo. Handy to create custom swings or grooves."
    "\n\n"
    "From 10 BPM to 400 BPM.\n"
    "Also includes TSTP value which stops the playback. TSTP value is excluded when Tempo FX is "
    "used in combination with Random FX Value (f).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SWING,
    "Destination: Pattern"
    "\n\n"
    "Changes pattern swing."
    "\n"
    "\n"
    "From 25% to 75%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MICROMOVE,
    "Destination: Sample, Synth, MIDI \n\nSlightly moves (nudges) forward the step position."
    "\n"
    "\n"
    "From 0% to 100%.",
    //	Sequencer::strFxConsts::enFxType::FX_TYPE_GATE_LENGTH,
    "Destination: Sample, Synth, MIDI \n\nSets length of note if you need shorter than step"
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_CHANCE,
    "Destination: Sample, Synth, MIDI \n\nSets a chance or condition for a step being played."
    "\n\n"
    "0-100: Probability %\n"
    "GL / !L: Group / Not Last\n"
    "1:1-6:6: Play N / Skip M\n"
    "S11-S66: Skip N / Play M\n"
    "1/8-8/8: Pass N of 8\n"
    "P01-P16: Pass N of 16",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_ROLL,
    "Destination: Sample, Synth, MIDI \n\nSets the type and value of the Roll (step divider) "
    "parameter."
    "\n"
    "\nFrom 0 to 16 for each Roll type."
    "\nR - regular Roll."
    "\nRv - decreasing volume Roll."
    "\nRV - increasing volume Roll."
    "\nRn - decreasing note Roll."
    "\nRN - increasing note Roll."
    "\nRR - random note Roll.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_ARP,
    "Destination: Synth, MIDI \n\nCombine with the Chord effect (0xx) to arpeggiate in the "
    "given tempo divider, either in raising /, falling \\, or "
    "random R pitches.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_NOTE,
    "Destination: Sample, Synth, MIDI \n\nSets the range of randomization for Note with each "
    "sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 100",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_INSTRUMENT,
    "Destination: Sample, Synth, MIDI "
    "\n\n"
    "Sets the range of randomization for Instrument, Synth or MIDI channel number with each "
    "sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 47",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VALUE,
    "Destination: Sample, Synth, MIDI \n\nSets the range of randomization for the FX that is in "
    "the "
    "same step with each sequencer pass. "
    "For example, if randomizer value is 10 and affected FX value is 100, the algorithm will pick "
    "the value from 90 to 110."
    "\n"
    "\n"
    "From +/- 0 to +/-255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VOLUME,
    "Destination: Sample, Synth, MIDI "
    "\n\n"
    "Sets the range of randomization for Volume (Sample), Velocity (MIDI) or Macro 7 (Synth) with "
    "each sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 100",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_REVERSE_PLAYBACK,
    "Destination: Sample \n\nChanges the playback direction of the sample."
    "\n"
    "\n"
    "Values: <<< and >>>.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION,
    "Destination: Sample \n\nIn relation to the chosen sample playback type - changes the position "
    "of: Sample start or "
    "Wavetable position or Granular position."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SAMPLE_SLICE,
    "Destination: Sample \n\nSets the slice number of a instrument with a Slice playback type."
    "\n"
    "\n"
    "From 1 to 48.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME_LFO,
    "Destination: Sample \n\nSets the LFO rate for instrument Volume. LFO is synced to project "
    "Tempo."
    "\n"
    "\n"
    "Values: 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; 316 (3/16); 1/6; 1/8; "
    "/12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING_LFO,
    "Destination: Sample "
    "\n\n"
    "Sets the LFO rate for instrument Panning."
    "\n\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LFO,
    "Destination: Sample \n\nSets the LFO rate for the selected Filter type. LFO is synced to "
    "project Tempo."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION_LFO,
    "Destination: Sample \n\nSets the LFO rate for the selected playback type (Wavetable, "
    "Granular). "
    "Position in respect "
    "to the project tempo (BPM)."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FINETUNE_LFO,
    "Destination: Sample \n\nSets the LFO rate for instrument Finetune. LFO is synced to project "
    "Tempo."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_OVERDRIVE,
    "Destination: Sample \n"
    "\n"
    "Sets the amount of instrument Overdrive.\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LOWPASS,
    "Destination: Sample \n"
    "\n"
    "Sets the cutoff amount of the instrument Low-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_BANDPASS,
    "Destination: Sample \n"
    "\n"
    "Sets the cutoff amount of the instrument Band-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_HIGHPASS,
    "Destination: Sample \n"
    "\n"
    "Sets the cutoff amount of the instrument High-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_DELAY_SEND,
    "Destination: Sample, Synth \n\nSets the amount of Delay send."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_REVERB_SEND,
    "Destination: Sample, Synth \n\nSets the amount of Reverb send."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_BIT_DEPTH,
    "Destination: Sample \n"
    "\n"
    "Sets the instrument bit depth."
    "\n"
    "\n"
    "From 4 bits to 16 bits.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TUNE,
    "Destination: Sample \n"
    "\n"
    "Sets the instrument tuning adjustments."
    "\n"
    "\n"
    "From -24 semitones \nto 24 semitones.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_UP,
    "Destination: Sample \n\nSets the slide up amount in steps of 1/16th a semitone."
    "\n"
    "\n"
    "From 0 to 255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_DOWN,
    "Destination: Sample \n\nSets the slide down amount in steps of 1/16th a semitone."
    "\n"
    "\n"
    "From 0 to 255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_AMP_ENV,
    "Destination: Sample \n\n"
    "Sets Volume Envelope Attack and Decay/Release times simultaneously.\n\n"
    "Value is represented as two hexadecimal digits (AR):\n"
    "First digit (A): Attack time (0: 0ms stab .. F: 8s rise).\n"
    "Second digit (R): Decay/Release time (0: 0ms .. F: 8s).\n"
    "In Wavetable mode, modulates speed and time warp.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_ENV,
    "Destination: Sample \n\n"
    "Sets Filter Envelope Attack and Decay/Release times simultaneously.\n\n"
    "Value is represented as two hexadecimal digits (AR):\n"
    "First digit (A): Attack time (0: 0ms stab .. F: 8s rise).\n"
    "Second digit (R): Decay/Release time (0: 0ms .. F: 8s).\n"
    "In Wavetable mode, modulates filter speed and time warp.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_GRANULAR_LENGTH,
    "Destination: Sample \n\n"
    "Sets the Grain Length for an Instrument in Granular Playback mode.\n\n"
    "0-50% maps 1ms to 100ms, 50-100% maps 100ms to 1000ms (clamped to sample length).\n\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_A,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to A in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 1."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_B,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to B in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 2."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_C,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to C in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 3."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_D,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to D in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 4."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_E,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to E in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 5."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_F,
    "Destination: MIDI, Synth \n\nSends MIDI CC number set to F in MIDI Instrument Parameters."
    "\n"
    "\n"
    "For Synth instruments sets the Macro 6."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MIDI_CHORD,
    "Destination: MIDI, Synth \n\nSends many MIDI notes or sets up Arp."
    "\n"
    "Numbers represent semitones above the base note."
    " For example, C-4 047 will play a major chord:"
    " C-4 (base note), E-4 (base+4), and G-4 (base+7)."
    "\nTry:"
    "\n027: Sus2   057: Sus4"
    "\n037: Min    047: Maj"
    "\n05C: Open4  07C: Open5"
    "\n0379: Min6  037A: Min7"
    "\n0479: Maj6  047A: Maj7"
    "\n047B: MajMaj7"
    "\nAfter 057B, inversions:"
    "\n038: Maj/1st  059: Maj/2nd"
    "\n049: Min/1st  058: Min/2nd",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_STRUM,
    "Destination: MIDI, Synth \n\nStrums the MIDI Chord in the other FX slot: the chord notes start one after another."
    "\n"
    "\n"
    "1 to 63: up, the lowest note first. 65 to 127: down, the highest first. Each unit is 2 ms between two notes"
    " (+10: 20 ms). 0 and 64: off.",
#ifdef FEATURE_SYNTH_OPEN
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_CHANGE,
    "Destination: Synth \n\nSwitches the Synth instrument to another patch slot of the project."
    "\n"
    "\n"
    "The value is the slot number from 0 to 15, as in the slot selector of the Synth screen. Slot 0 is the patch of the song."
    " A slot with no patch of this engine is ignored.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_MORPH,
    "Destination: Synth \n\nBlends the open patch slot with another slot of the project, from this step on."
    "\n"
    "\n"
    "0: the open slot, 100: the other slot, in between a mix. Number settings glide, switches and lists"
    " change at 50. The other slot is the Patch FX in the other FX column, else the Morph target"
    " (Synth screen, Shift + encoder on the slot).",
#elif defined(FEATURE_SYNTH_PATCHFX)
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_CHANGE,
    "Destination: Synth \n\nSwitches the Synth instrument to another patch slot of the project."
    "\n"
    "\n"
    "The value is the slot number from 0 to 15 (Synth screen, Shift + Up or Down). Slot 0 is the patch of the song."
    " A slot with no patch of this engine is ignored.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PATCH_MORPH,
    "Destination: Synth \n\nBlends the open patch slot with another slot of the project, from this step on."
    "\n"
    "\n"
    "0: the open slot, 100: the other slot, in between a mix. Number settings glide, switches and lists"
    " change at 50. The other slot is the Patch FX in the other FX column, else the Morph target"
    " (Synth screen, Shift + Left or Right, slot 1 until set).",
#endif
    // Sequencer::strFxConsts::enFxType::FX_TYPE_COND,
    "Destination: Sample, Synth, MIDI \n\nA condition for the other FX of the step. When it fails the note still plays, only the"
    " other FX of the step is skipped. Same values as Chance."
    "\n\n"
    "0-100: Probability %\n"
    "GL / !L: Group / Not Last\n"
    "1:1-6:6: Play N / Skip M\n"
    "S11-S66: Skip N / Play M\n"
    "1/8-8/8: Pass N of 8\n"
    "P01-P16: Pass N of 16",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TAPE,
    "Destination: Sample, Synth \n\nTape stop and tape start in one FX. Values 1-64 (W) slow the track down like a tape that is stopped:"
    " the pitch falls to a crawl and the sound fades out. Values 65-128 (Z) start the note like a tape that is switched on: it spins up from a standstill."
    "\n"
    "\n"
    "The run length is in quarters of a step (64 less than the value for a start): 4 is one step, 1 a quarter step, 64 sixteen steps. A stop on a step with a"
    " note runs down at once, on an empty step it stops what still sounds. A start needs a note."
#ifdef PLATFORM_IMX
    " A part on a built-in engine plays the note and ignores the Tape."
#endif
    ,
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SNAP,
    "Destination: Sample, Synth, MIDI \n\nSets the scale snap of the track from this step on, until the next Snap FX or the end of the pattern."
    " Then the track goes back to its Scale snap setting (Project Settings > Scale snap)."
    "\n"
    "\n"
    "0: off, 1: nearest scale note, 2: down, 3: up, 4: track (back to the Scale snap setting of the track). The note of this step is snapped too. The scale and the root note are the ones of"
    " Project Settings. Playback only, the pattern keeps the notes as written.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TABLE,
    "Destination: Sample, Synth \n\nStarts a table on the track: a sequence of up to 16 rows of transpose, volume and one FX, played"
    " at the speed of the table while the note sounds. On a step with a note the table starts with the note (instead of the table"
    " of the instrument), on an empty step it starts on the note that sounds."
    "\n"
    "\n"
    "1-16: the table, 0: stop the table of the track. Synth tracks take the transpose, the volume and the Panning, Send and CC A-F FX of a row."
#ifdef PLATFORM_IMX
    " A part on a built-in engine takes the transpose up to 2 semitones and not the volume."
#endif
    ,
    // Sequencer::strFxConsts::enFxType::FX_TYPE_NNA,
    "Destination: Synth \n\nNew note action of the note on this step: what happens to this note when the next note starts on the track, instead of the"
    " New note setting of the part (Synth page). Only this note, the other steps keep the setting of the part."
    "\n"
    "\n"
    "0: Release, 1: Continue (the note keeps sounding until the newest note of the track ends), 2: Cut, 3: Fade. Does nothing on sample and MIDI tracks."
#ifdef PLATFORM_IMX
    " A part on a built-in engine always keeps Release."
#endif
    ,
    // Sequencer::strFxConsts::enFxType::FX_TYPE_BREAK_PATTERN,
    "Destination: Pattern \n\n"
    "Breaks current pattern playback and jumps to the next pattern.",
};
#else
const char* const fxDescriptions[FX_COUNT] = {
    // Sequencer::strFxConsts::enFxType::FX_TYPE_NONE,
    "Destination: Sample, MIDI \n\nIndicates that there's no effect used on the desired "
    "step.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_OFF,
    "Destination: Sample, MIDI \n\nToggle off the effect used on previous step.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME,
    "Destination: Sample, MIDI \n\nSets the Volume of an Instrument. For MIDI instruments "
    "this sends the NOTE ON Velocity "
    "parameter. \n\nFrom 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING,
    "Destination: Sample \n\nSets the Panning of an Instrument.\n\nFrom -50 (L) to +50 (R).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MICROTUNING,
    "Destination: Sample, MIDI \n\nSets the microtuning adjustments."
    "\n"
    "\nFrom -99 cents to +99 cents."
    "\n"
    "\n"
    "For MIDI instruments sends pitchbend message.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_GLIDE,
    "Destination: Sample \n\nSets the time it takes for the pitch of previous note to travel to "
    "the "
    "pitch of corresponding "
    "note."
    "\n"
    "\n"
    "From 0-49% (0-1s) \nto 50-100% (1-15s).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TEMPO,
    "Destination: Pattern"
    "\n\n"
    "Changes pattern tempo. Handy to create custom swings or grooves."
    "\n"
    "\n"
    "From 10 BPM to 400 BPM.\n"
    "Also includes TSTP value which stops the playback. TSTP value is excluded when Tempo FX is "
    "used in combination with Random FX Value (f).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SWING,
    "Destination: Pattern"
    "\n\n"
    "Changes pattern swing."
    "\n"
    "\n"
    "From 25% to 75%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MICROMOVE,
    "Destination: Sample, MIDI \n\nSlightly moves (nudges) forward the step position."
    "\n"
    "\n"
    "From 0% to 100%.",
    //	Sequencer::strFxConsts::enFxType::FX_TYPE_GATE_LENGTH,
    "Destination: Sample, MIDI \n\nSets length of note if you need shorter than step"
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_CHANCE,
    "Destination: Sample, MIDI \n\nSets a chance or condition for a step being played."
    "\n\n"
    "0-100: Probability %\n"
    "GL / !L: Group / Not Last\n"
    "1:1-6:6: Play N / Skip M\n"
    "S11-S66: Skip N / Play M\n"
    "1/8-8/8: Pass N of 8\n"
    "P01-P16: Pass N of 16",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_ROLL,
    "Destination: Sample, MIDI \n\nSets the type and value of the Roll (step divider) "
    "parameter."
    "\n"
    "\nFrom 0 to 16 for each Roll type."
    "\nR - regular Roll."
    "\nRv - decreasing volume Roll."
    "\nRV - increasing volume Roll."
    "\nRn - decreasing note Roll."
    "\nRN - increasing note Roll."
    "\nRR - random note Roll.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_ARP,
    "Destination:  MIDI \n\nCombine with the Chord effect (0xx) to arpeggiate in the "
    "given tempo divider, either in raising /, falling \\, or "
    "random R pitches.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_NOTE,
    "Destination: Sample, MIDI \n\nSets the range of randomization for Note with each "
    "sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 100",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_INSTRUMENT,
    "Destination: Sample, MIDI \n\nSets the range of randomization for Instrument number "
    "with each sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 47",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VALUE,
    "Destination: Sample, MIDI \n\nSets the range of randomization for the FX that is in the "
    "same step with each sequencer pass. "
    "For example, if randomizer value is 10 and affected FX value is 100, the algorithm will pick "
    "the value from 90 to 110."
    "\n"
    "\n"
    "From +/- 0 to +/-255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_RANDOM_VOLUME,
    "Destination: Sample, MIDI \n\nSets the range of randomization for Volume with each "
    "sequencer pass."
    "\n"
    "\n"
    "From +/- 0 to +/- 100",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_REVERSE_PLAYBACK,
    "Destination: Sample \n\nChanges the playback direction of the sample."
    "\n"
    "\n"
    "Values: <<< and >>>.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION,
    "Destination: Sample \n\nIn relation to the chosen sample playback type - changes the position "
    "of: Sample start or "
    "Wavetable position or Granular position."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SAMPLE_SLICE,
    "Destination: Sample \n\nSets the slice number of a instrument with a Slice playback type."
    "\n"
    "\n"
    "From 1 to 48.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_VOLUME_LFO,
    "Destination: Sample \n\nSets the LFO rate for instrument Volume. LFO is synced to project "
    "Tempo."
    "\n"
    "\n"
    "Values: 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; 316 (3/16); 1/6; 1/8; "
    "/12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_PANNING_LFO,
    "Destination: Sample \n\nSets the LFO rate for Panning. LFO is synced to project Tempo."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LFO,
    "Destination: Sample \n\nSets the LFO rate for the selected Filter type. LFO is synced to "
    "project Tempo."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_POSITION_LFO,
    "Destination: Sample \n\nSets the LFO rate for the selected playback type (Wavetable, "
    "Granular). "
    "Position in respect "
    "to the project tempo (BPM)."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FINETUNE_LFO,
    "Destination: Sample \n\nSets the LFO rate for instrument Finetune. LFO is synced to project "
    "Tempo."
    "\n"
    "\n"
    "Values: 128; 96; 64; 48; 32; 24; 16; 12; 8; 6; 4; 3; 2; 3/2; 1; 3/4; 1/2; 3/8; 1/3; 1/4; "
    "316 (3/16); 1/6; 1/8; /12 (1/12); /16 (1/16); /24 (1/24); /32 (1/32); /48 (1/48); /64 (1/64).",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_OVERDRIVE,
    "Destination: Sample \n\nSets the amount of Overdrive."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_LOWPASS,
    "Destination: Sample \n\nSets the cutoff amount of the Low-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_BANDPASS,
    "Destination: Sample \n\nSets the cutoff amount of the Band-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_HIGHPASS,
    "Destination: Sample \n\nSets the cutoff amount of the High-pass Filter."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_DELAY_SEND,
    "Destination: Sample \n\nSets the amount of Delay send."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_REVERB_SEND,
    "Destination: Sample \n\nSets the amount of Reverb send."
    "\n"
    "\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_BIT_DEPTH,
    "Destination: Sample \n\nSets the bit depth."
    "\n"
    "\n"
    "From 4 bits to 16 bits.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TUNE,
    "Destination: Sample \n\nSets the tuning adjustments."
    "\n"
    "\n"
    "From -24 semitones \nto 24 semitones.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_UP,
    "Destination: Sample \n\nSets the slide up amount in steps of 1/16th a semitone."
    "\n"
    "\n"
    "From 0 to 255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SLIDE_DOWN,
    "Destination: Sample \n\nSets the slide down amount in steps of 1/16th a semitone."
    "\n"
    "\n"
    "From 0 to 255.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_AMP_ENV,
    "Destination: Sample \n\n"
    "Sets Volume Envelope Attack and Decay/Release times simultaneously.\n\n"
    "Value is represented as two hexadecimal digits (AR):\n"
    "First digit (A): Attack time (0: 0ms stab .. F: 8s rise).\n"
    "Second digit (R): Decay/Release time (0: 0ms .. F: 8s).\n"
    "In Wavetable mode, modulates speed and time warp.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_FILTER_ENV,
    "Destination: Sample \n\n"
    "Sets Filter Envelope Attack and Decay/Release times simultaneously.\n\n"
    "Value is represented as two hexadecimal digits (AR):\n"
    "First digit (A): Attack time (0: 0ms stab .. F: 8s rise).\n"
    "Second digit (R): Decay/Release time (0: 0ms .. F: 8s).\n"
    "In Wavetable mode, modulates filter speed and time warp.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_GRANULAR_LENGTH,
    "Destination: Sample \n\n"
    "Sets the Grain Length for an Instrument in Granular Playback mode.\n\n"
    "0-50% maps 1ms to 100ms, 50-100% maps 100ms to 1000ms (clamped to sample length).\n\n"
    "From 0% to 100%.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_A,
    "Destination: MIDI \n\nSends MIDI CC number set to A in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_B,
    "Destination: MIDI \n\nSends MIDI CC number set to B in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_C,
    "Destination: MIDI \n\nSends MIDI CC number set to C in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_D,
    "Destination: MIDI \n\nSends MIDI CC number set to D in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_E,
    "Destination: MIDI \n\nSends MIDI CC number set to E in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SEND_CC_F,
    "Destination: MIDI \n\nSends MIDI CC number set to F in MIDI Instrument Parameters."
    "\n"
    "\n"
    "From 0 to 127.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_MIDI_CHORD,
    "Destination: MIDI \n\nSends many MIDI notes or sets up Arp."
    "\n"
    "Numbers represent semitones above the base note."
    " For example, C-4 047 will play a major chord:"
    " C-4 (base note), E-4 (base+4), and G-4 (base+7)."
    "\nTry:"
    "\n027: Sus2   057: Sus4"
    "\n037: Min    047: Maj"
    "\n05C: Open4  07C: Open5"
    "\n0379: Min6  037A: Min7"
    "\n0479: Maj6  047A: Maj7"
    "\n047B: MajMaj7"
    "\nAfter 057B, inversions:"
    "\n038: Maj/1st  059: Maj/2nd"
    "\n049: Min/1st  058: Min/2nd",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_STRUM,
    "Destination: MIDI, Synth \n\nStrums the MIDI Chord in the other FX slot: the chord notes start one after another."
    "\n"
    "\n"
    "1 to 63: up, the lowest note first. 65 to 127: down, the highest first. Each unit is 2 ms between two notes"
    " (+10: 20 ms). 0 and 64: off.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_COND,
    "Destination: Sample, MIDI \n\nA condition for the other FX of the step. When it fails the note still plays, only the"
    " other FX of the step is skipped. Same values as Chance."
    "\n\n"
    "0-100: Probability %\n"
    "GL / !L: Group / Not Last\n"
    "1:1-6:6: Play N / Skip M\n"
    "S11-S66: Skip N / Play M\n"
    "1/8-8/8: Pass N of 8\n"
    "P01-P16: Pass N of 16",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TAPE,
    "Destination: Sample, Synth \n\nTape stop and tape start in one FX. Values 1-64 (W) slow the track down like a tape that is stopped:"
    " the pitch falls to a crawl and the sound fades out. Values 65-128 (Z) start the note like a tape that is switched on: it spins up from a standstill."
    "\n"
    "\n"
    "The run length is in quarters of a step (64 less than the value for a start): 4 is one step, 1 a quarter step, 64 sixteen steps. A stop on a step with a"
    " note runs down at once, on an empty step it stops what still sounds. A start needs a note.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_SNAP,
    "Destination: Sample, MIDI \n\nSets the scale snap of the track from this step on, until the next Snap FX or the end of the pattern."
    " Then the track goes back to its Scale snap setting (Project Settings > Scale snap)."
    "\n"
    "\n"
    "0: off, 1: nearest scale note, 2: down, 3: up, 4: track (back to the Scale snap setting of the track). The note of this step is snapped too. The scale and the root note are the ones of"
    " Project Settings. Playback only, the pattern keeps the notes as written.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_TABLE,
    "Destination: Sample \n\nStarts a table on the track: a sequence of up to 16 rows of transpose, volume and one FX, played"
    " at the speed of the table while the note sounds. On a step with a note the table starts with the note (instead of the table"
    " of the instrument), on an empty step it starts on the note that sounds."
    "\n"
    "\n"
    "1-16: the table, 0: stop the table of the track.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_NNA,
    "Destination: Synth \n\nNew note action of the note on this step: what happens to this note when the next note starts on the track, instead of the"
    " New note setting of the part (Synth page). Only this note, the other steps keep the setting of the part."
    "\n"
    "\n"
    "0: Release, 1: Continue (the note keeps sounding until the newest note of the track ends), 2: Cut, 3: Fade. Does nothing on sample and MIDI tracks.",
    // Sequencer::strFxConsts::enFxType::FX_TYPE_BREAK_PATTERN,
    "Destination: Pattern \n\n"
    "Breaks current pattern playback and jumps to the next pattern.",
};
#endif

#endif // !(FW_TRIM && FEATURE_SYNTH_OPEN)

#endif /* INTERFACE_INTERFACEFXDESC_H_ */
