#ifndef MT_STRUCTS_H
#define MT_STRUCTS_H

#include "config.h"
#include "mtEnvelopeGenerator.h"
#include <stddef.h>
#include <stdint.h>

//=====================================================================
//=====================================================================
//=====================================================================

#ifndef FW_EDITION_NAME
#define FW_EDITION_NAME "CE"
#endif
#ifndef FW_VER_MAJOR
#define FW_VER_MAJOR 1
#endif
#ifndef FW_VER_MINOR
#define FW_VER_MINOR 0
#endif
#ifndef FW_VER_PATCH
#define FW_VER_PATCH 0
#endif
#ifndef FW_VER_BETA
#define FW_VER_BETA 255
#endif

const uint8_t CORE_VER_1 = FW_VER_MAJOR;
const uint8_t CORE_VER_2 = FW_VER_MINOR;
const uint8_t CORE_VER_3 = FW_VER_PATCH;
const uint8_t CORE_BETA = FW_VER_BETA; // beta version; 255 == official release

// version shown in UI
const uint8_t PRODUCT_VER_1 = FW_VER_MAJOR;
const uint8_t PRODUCT_VER_2 = FW_VER_MINOR;
const uint8_t PRODUCT_VER_3 = FW_VER_PATCH;
const uint8_t PRODUCT_BETA = FW_VER_BETA;

//=====================================================================
const char firmwareVersionLabelFormat[] = "%d.%d.%d " FW_EDITION_NAME;
const char firmwareVersionLabelFormatBeta[] = "%d.%d.%d " FW_EDITION_NAME " beta %d";

const uint8_t PROJECT_FILE_VERSION = 17;   // wersja struktury pliku projektu
const uint8_t INSTRUMENT_FILE_VERSION = 9; // wersja struktury pliku instrumentu
const uint8_t PATTERN_FILE_VERSION = 6;

const uint8_t CONFIG_STRUCT_VER = 10;

static constexpr float DEFAULT_TEMPO = 130.0f;
static constexpr float kMinExternalBPM = 10.0f;
static constexpr float kMaxExternalBPM = 999.0f;

const uint16_t MAX_16BIT = 65535;
const int16_t MAX_SIGNED_16BIT = 32767;
const int16_t MIN_SIGNED_16BIT = -32768;
const uint8_t MAX_8BIT = 255;

const float MAX_WAVE_FLOAT = 1.0;
const float MIN_WAVE_FLOAT = -1.0;

#ifndef PLATFORM_IMX
// T1
const uint32_t EXTERAL_MEMORY_ADDRESS = 0x70000000;
const uint32_t TOTAL_EXTERNAL_MEMORY = (16 * 1024 * 1024); // 16 MB
const uint32_t SAMPLE_MEMORY_SIZE = (45 * 256 * 1024);     // 11,25 MB = 133.7469 sec = 2.229 min
#else
// Tmini / Tplus
const uint32_t EXTERAL_MEMORY_ADDRESS = 0x80000000;
const uint32_t TOTAL_EXTERNAL_MEMORY = (64 * 1024 * 1024); // 64 MB
// User decision 2026-11-20 (kept with the 96 KiB mtff cut): the last 144 KiB pay for the master insert host (synth-open/plug_host.cpp
// arenas 65,536, index 28,288, status 27,136, names 10,880, sidecar and paths 6,824, plug_ui pick list 1,092, the IMX insert code
// slot 9,728 = 148,512 B of SDRAM). The free SDRAM stays at about 30 KB as before the insert host (make plus link, imx-p6 round 3).
// User decision 2026-11-20 (P7 H5 round 2): a further 96 KiB pay for the three IMX synth plugin code slots (plug_imx.cpp s_synthSlot,
// 3 x 36,864 = 110,592 B of SDRAM, 81,184 B over EXTERNAL_RAM without this cut), about 17 KB stay free.
// User decision 2026-11-20 (P12 round 2): a further 176 KiB of standing headroom for the remaining IMX feature rounds (Patch FX bank,
// Morph and the later P12 rows), so this constant is not touched every round.
// Total IMX cut 512 KiB: 96 mtff + 144 inserts + 96 synth slots + 176 headroom.
// User decision 2026-12-02 (M8 gap merge into 2.1.0): the pool goes from 62.29 MB (60,832 KiB) to 60.00 MB (58,592 KiB = 59,998,208 B), a further
// 2,240 KiB. The M8 gap features overflowed EXTERNAL_RAM by about 9.7 KB on Plus and Mini, the rest stays as SDRAM headroom.
// Round poly-psyn-host-210 (2.1.0, hub default the user can flip): a further 512 KiB pay for the CE .psyn engine arena
// (core/synth/engines/PsynSynthVoice.cpp s_arenaMem, psynimx::kArenaBytes): 59,998,208 -> 59,473,920 B of sample memory (-0.87 %).
const uint32_t SAMPLE_MEMORY_SIZE = ((60 * 1024 - 96 - 96 - 144 - 96 - 176 - 2240 - 512) * 1024); // ~60 MB minus 64 KB for pattern buffers, 32 KB for the 1.4.0 SDRAM growth, 96 KB for project.mtff (projectSidecar.cpp: two 40 KiB kMtffMax buffers and the shared paths, 82,692 B of SDRAM), 144 KB for the master insert host, 96 KB for the synth plugin code slots and 176 KB of headroom for the IMX feature rounds
#endif

#if defined(PLATFORM_IMX) && (defined(FEATURE_EXT_IMX) || defined(UISHOT_EXT_IMX))
// The sample pool's runtime size: SAMPLE_MEMORY_SIZE, minus the extension module slot in develop mode (/.develop at boot). User decision
// 2026-11-20: the EXT slot borrows the pool's last 48 KiB for that session only (core/source/Tracker.cpp borrowExtSlot, synth-open/ext_imx.cpp),
// 0 B static. Everything that bounds a write into the pool uses SAMPLE_POOL_BYTES, the edit buffers move down with it.
extern uint32_t samplePoolBytes;
#define SAMPLE_POOL_BYTES samplePoolBytes
#else
#define SAMPLE_POOL_BYTES SAMPLE_MEMORY_SIZE
#endif

const uint32_t DELAY_MEMORY_SIZE = (3 * 512 * 1024);               // 1,5 MB
const uint32_t SHARED_SCRATCH_MEMORY_SIZE = 768 * 1024; // 768 KB shared external scratch (.scratch_memory)

const uint32_t EDIT_BUFF_SIZE = (15 * 256 * 1024); // 3,75 MB

#ifdef PLATFORM_IMX
constexpr int SAMPLE_CHANNELS = 2;
#else
constexpr int SAMPLE_CHANNELS = 1;
#endif

// Planes the sample recorder UI holds (spectrum, undo). Separate from SAMPLE_CHANNELS, which also sets EDIT_BUFF_OFFSET.
#if defined(FEATURE_STEREO_REC) && !defined(PLATFORM_IMX)
constexpr int kRecorderChannels = 2;
#else
constexpr int kRecorderChannels = SAMPLE_CHANNELS;
#endif

const uint32_t EDIT_BUFF_OFFSET = SAMPLE_MEMORY_SIZE - (2 * SAMPLE_CHANNELS * EDIT_BUFF_SIZE);

static constexpr int kSampleTracks = 8;
static constexpr int kMidiTrackFirstIdx = kSampleTracks;
static constexpr int kMidiTracks = 8;
static constexpr int kAllTracks = kSampleTracks + kMidiTracks;

static constexpr int k16TracksPatternSize_v5 = 12336;
static constexpr int k12TracksPatternSize_v5 = 9260;
static constexpr int k16TracksPatternSize = 16432;
static constexpr int k12TracksPatternSize = 12332;

static constexpr int kMaxMidiTracksInTrackers =
  8; // taking into account all tracker types mini/+/OG
static constexpr int kMaxAllTracksInTrackers =
  kSampleTracks + kMaxMidiTracksInTrackers; // taking into account all tracker types mini/+/OG

// this const for now indicates places where tracks are used in performance context
static constexpr int kPerformanceTracks = kAllTracks;

static constexpr uint8_t kSampleInstrumentsCount = 48;
static constexpr uint8_t kMidiInstrumentsCount = 16;
static constexpr uint8_t kSynthInstrumentsCount = 3;
static constexpr uint8_t kTotalInstrumentsCount =
#ifdef FEATURE_SYNTH
  kSynthInstrumentsCount +
#endif
  kMidiInstrumentsCount + kSampleInstrumentsCount;

static constexpr int kSynthMacrosCount = 6;

static constexpr int kCCMinValue = 0;
static constexpr int kCCMidValue = 63;
static constexpr int kCCMaxValue = 127;

const uint8_t MIDI_INSTRUMENTS_START_IDX = kSampleInstrumentsCount;
const uint8_t SYNTH_INSTRUMENTS_START_IDX = MIDI_INSTRUMENTS_START_IDX + kMidiInstrumentsCount;

const uint8_t PATTERN_INDEX_MIN = 1;
const uint8_t PATTERN_INDEX_MAX = 255;

const uint8_t FX_MAX = 72; // (gapfill-g12: 64 -> 72 for the send effect FX 64..71) (m8g: FX_COUNT + 2) list positions, kept above the last FX of the list (features-140: Morph, Chance FX, Tape, rel140-snapfx: Snap, rel141-tables: TBL, nna-fx: NNA)
#ifdef FEATURE_SYNTH_OPEN
const uint8_t FX_COUNT = 71; // + 8 send effect FX (gapfill-g12), + "EQ bank" (gapfill-g6), + "ModFX send", "ModFX type" (m8g-modfx), + "DJ Filter" (m8g-djf), + "Hop", "Remix", "Trig next" (m8g-flow), + "Groove" (m8g-groove), + "Transpose" (m8g-tsp), + "NNA", + "Patch" (FX_TYPE_PATCH_CHANGE) and "Morph" (FX_TYPE_PATCH_MORPH), SYNTH_OPEN only, + "Strum" (FX_TYPE_STRUM), + "Chance FX" (FX_TYPE_COND), + "Tape" (Stop and Start), + "Snap", + "Table"
#elif defined(FEATURE_SYNTH_PATCHFX)
const uint8_t FX_COUNT = 71; // + 8 send effect FX (gapfill-g12), + "EQ bank" (gapfill-g6), + "ModFX send", "ModFX type" (m8g-modfx), + "DJ Filter" (m8g-djf), + "Hop", "Remix", "Trig next" (m8g-flow), + "Groove" (m8g-groove), + "Transpose" (m8g-tsp), + "NNA", Tracker+ and Mini (IMX port P12): + "Patch" (FX_TYPE_PATCH_CHANGE) and "Morph" (FX_TYPE_PATCH_MORPH), + "Strum", + "Chance FX", + "Tape", + "Snap", + "Table" (Table lite, ff_config.h FEATURE_TABLES)
#else
const uint8_t FX_COUNT = 69; // + 8 send effect FX (gapfill-g12), + "EQ bank" (gapfill-g6), + "ModFX send", "ModFX type" (m8g-modfx), + "DJ Filter" (m8g-djf), + "Hop", "Remix", "Trig next" (m8g-flow), + "Groove" (m8g-groove), + "Transpose" (m8g-tsp), + "NNA", + "Strum" (FX_TYPE_STRUM), + "Chance FX" (FX_TYPE_COND), + "Tape" (Stop and Start), + "Snap", + "Table"
#endif
const uint8_t FX_COUNT_HIDDEN_FXes = 1; // ile fxów na końcu listy jest ukrytych

const uint8_t FX_VALUE_MAX = 127;

const uint8_t PATTERN_EDIT_STEP_MAX = 32;

const uint8_t FX_SLOTS_MAX = 1;
const uint8_t FX_SLOTS_COUNT = 2;

const uint8_t PROJECT_NAME_SIZE = 33;
const uint8_t INSTRUMENT_NAME_SIZE = 19;
const uint8_t PATTERN_NAME_LENGTH = 30;
const uint8_t TRACK_NAME_LENGTH = 7;
const uint8_t SAMPLE_NAME_SIZE = 31;
const uint8_t FX_NAME_SIZE = 32;
const uint8_t GRID_NAME_SIZE = 32;

const uint8_t PATCH_SIZE = 255;
const uint8_t SONG_MAX = 255;

const uint8_t SAMPLE_POINT_POS_MIN = 0;
const uint16_t SAMPLE_POINT_POS_MAX = MAX_16BIT;

const int8_t MAX_NOTE = 120;
const int8_t MIN_NOTE = 0;

const uint8_t DEFAULT_MIDI_VELOCITY = 127;
const uint8_t MIDI_CC_MODWHEEL = 1;
const uint8_t MIDI_CC_GLIDE = 5;
const uint8_t MIDI_CC_CHAN_VOLUME = 7;
const uint8_t MIDI_CC_EXPRESSION = 11;
const uint8_t MIDI_CC_SUSTAIN = 64;
const uint8_t MIDI_CC_SPECIAL_PC = 128;
const uint8_t MIDI_CC_SPECIAL_CHAN_AT = 129;
const uint8_t MIDI_CC_SPECIAL_POLY_AT = 130;

const uint8_t INSTRUMEN_ENVELOPES_MAX = 3;

const float MIN_PITCH = 0.25;
const float MAX_PITCH = 4.0;

const int8_t PANNING_MIN = 0;
const uint8_t PANNING_MAX = 100;
const uint8_t GLIDE_MIN = 0;
const uint16_t GLIDE_MAX = 15000;
// Config > MIDI > MIDI Glide: what a Glide FX (G, any value above 0) does on a MIDI (M01-M16) or synth note. Sample notes keep their own glide.
// Legato: the new note-on goes out before the old note-off (MIDI and synth), Bend: a pitch bend ramp from the old pitch to the new one (MIDI)
enum midiGlideMode : uint8_t
{
    kMidiGlideOff = 0,
    kMidiGlideLegato = 1,
    kMidiGlideBend = 2,
    kMidiGlideModes = 3,
};

// Config > MIDI > Program in (mtConfig.midi.programIn): what an incoming MIDI Program Change does
enum : uint8_t
{
    kProgramInOff = 0,
    kProgramInSynthSlot = 1, // a bank slot of a synth part (the Patch FX slot), the behaviour before Pattern was added
    kProgramInPattern = 2,   // Pattern 1..128 (CE 1.1 a10c1e509)
    kProgramInModes = 3,
};
const uint8_t kMidiGlideBendRangeDefault = 2; // semitones, the usual power-up range of a synth's pitch wheel
const uint8_t kMidiGlideBendRangeMax = 24;

const uint8_t SEND_MIN = 0;
const uint8_t SEND_MAX = 100;

const uint16_t ATTACK_MAX = 10000; // zastosowane jest dzielenie przez 100 bez floatow wiec wazne
                                   // zeby wartosci czasowe max env byly podzielne przez 100
const uint16_t DECAY_MAX = 10000;
const float SUSTAIN_MAX = 1.0;
const uint16_t RELEASE_MAX = 10000;
const float AMOUNT_MAX = 1.0;
const uint16_t ENVELOPE_MICRO_VAL = 100; // na ile wartosci rozklada sie zakres micro
const uint16_t ENVELOPE_MICRO_RANGE = 1000;

const float RESONANCE_OFFSET = 0.7;
const float RESONANCE_MIN = 0;
const float RESONANCE_MAX = 4.3;

const uint16_t HIGH_PASS_FILTER_FREQ = (14000 / 128);
const uint16_t LOW_PASS_FILTER_FREQ = (14000 / 128);
const float MAX_OCTAVE_CONTROL = 7.0;

const uint8_t MAX_TARGET = 20;
const uint8_t MAX_MOD = 5;

const float MAX_CUTOFF = 1.0;
const float MIN_CUTOFF = 0.0;

const uint8_t OVERDRIVE_MAX = 100;
const uint8_t OVERDRIVE_MIN = 0;

const int8_t MIN_INSTRUMENT_TUNE = -24;
const uint8_t MAX_INSTRUMENT_TUNE = 24;
const int8_t MIN_INSTRUMENT_FINETUNE = -100;
const uint8_t MAX_INSTRUMENT_FINETUNE = 100;
const uint8_t MAX_INSTRUMENT_VOLUME = 100;
const uint8_t MIN_INSTRUMENT_VOLUME = 0;
const uint8_t DEFAULT_INSTRUMENT_VOLUME = 50;

constexpr uint8_t ENVELOPE_SPEED_AMP_COUNT = 24;
constexpr uint8_t ENVELOPE_SPEED_OTHER_COUNT = 29;

constexpr uint8_t CONSTRAIN_SPEED_AMP_ENVELOPE = ENVELOPE_SPEED_AMP_COUNT - 1;
constexpr uint8_t CONSTRAIN_SPEED_OTHER_ENVELOPE = ENVELOPE_SPEED_OTHER_COUNT - 1;

constexpr uint8_t ENVELOPE_SPEED_CONSTRAIN_OFFSET =
  CONSTRAIN_SPEED_OTHER_ENVELOPE - CONSTRAIN_SPEED_AMP_ENVELOPE;

const uint8_t MAX_WAVETABLE_WINDOW = 255;
const uint16_t STANDARD_WAVETABLE_WINDOW_LEN = 1024;
const uint16_t SERUM_WAVETABLE_WINDOW_LEN = 2048;

const uint16_t STANDARD_WAVETABLE_WINDOWS_NUMBER = 256;

constexpr uint32_t LP1_MASK = 0b00000000000000000000000000000001;
constexpr uint32_t LP2_MASK = 0b00000000000000000000000000000010;
constexpr uint32_t FINETUNE_MASK = 0b00000000000000000000000000000100;
constexpr uint32_t TUNE_MASK = 0b00000000000000000000000000001000;
constexpr uint32_t VOLUME_MASK = 0b00000000000000000000000000010000;
constexpr uint32_t PANNING_MASK = 0b00000000000000000000000000100000;
constexpr uint32_t CUTOFF_MASK = 0b00000000000000000000000001000000;
constexpr uint32_t RESONANCE_MASK = 0b00000000000000000000000010000000;
constexpr uint32_t DELAY_SEND_MASK = 0b00000000000000000000000100000000;
constexpr uint32_t WT_POS_SEND_MASK = 0b00000000000000000000001000000000;
constexpr uint32_t GRANULAR_POS_SEND_MASK = 0b00000000000000000000010000000000;
constexpr uint32_t GRANULAR_LEN_SEND_MASK = 0b00000000000000000000100000000000;
constexpr uint32_t GRANULAR_WAVE_SEND_MASK = 0b00000000000000000001000000000000;
constexpr uint32_t GRANULAR_LOOP_SEND_MASK = 0b00000000000000000010000000000000;
constexpr uint32_t LFO_AMP_SEND_MASK = 0b00000000000000000100000000000000;
constexpr uint32_t LFO_FILTER_SEND_MASK = 0b00000000000000001000000000000000;
constexpr uint32_t LFO_WT_POS_SEND_MASK = 0b00000000000000010000000000000000;
constexpr uint32_t LFO_GRAN_POS_SEND_MASK = 0b00000000000000100000000000000000;
constexpr uint32_t LFO_PANNING_SEND_MASK = 0b00000000000001000000000000000000;
constexpr uint32_t LFO_FINETUNE_SEND_MASK = 0b00000000000010000000000000000000;
constexpr uint32_t REVERB_SEND_MASK = 0b00000000000100000000000000000000;
constexpr uint32_t OVERDRIVE_MASK = 0b00000000001000000000000000000000;
constexpr uint32_t BIT_DEPTH_MASK = 0b00000000010000000000000000000000;

const uint8_t MIN_NOTE_OFFSET = 0;
const uint8_t MAX_NOTE_OFFSET = 13;

const uint8_t MASTER_VOLUME_MIN = 0;
const uint8_t MASTER_VOLUME_MAX = 100;
const uint8_t MASTER_VOLUME_DEFAULT = 81;
constexpr float MIN_ANALOG_VOLUME_IN_DB = -51.5f;
constexpr float MAX_ANALOG_VOLUME_IN_DB = 12.0f;

const uint8_t PREVIEW_VOLUME_MIN = 0;
const uint8_t PREVIEW_VOLUME_MAX = 100;
const uint8_t PREVIEW_VOLUME_DEFAULT = 86;

const uint8_t BIT_DEPTH_MIN = 4;
const uint8_t BIT_DEPTH_MAX = 16;

const uint8_t BASS_BOOST_MIN = 0;
const uint8_t BASS_BOOST_MAX = 100;
const uint8_t BASS_BOOST_DEFAULT = 0;

const uint8_t STEREO_BOOST_MIN = 0;
const uint8_t STEREO_BOOST_MAX = 8;
const uint8_t STEREO_BOOST_DEFAULT = 0;

const uint8_t INPUT_MIC_GAIN_DEFAULT = 35;

const uint8_t LINE_IN_SENS_LEVEL_DEFAULT = 15;
const uint8_t LINE_OUT_LEVEL_DEFAULT = 29;

const uint8_t REVERB_ROOM_SIZE_MIN = 0;
const uint8_t REVERB_ROOM_SIZE_MAX = 100;
const uint8_t REVERB_DAMPING_MIN = 0;
const uint8_t REVERB_DAMPING_MAX = 100;
const int8_t REVERB_PANNING_MIN = -100;
const uint8_t REVERB_PANNING_MAX = 100;

const uint8_t DELAY_FEEDBACK_MIN = 0;
const uint8_t DELAY_FEEDBACK_MAX = 99;
const uint16_t DELAY_TIME_MIN = 1;
const uint16_t DELAY_TIME_MAX = 3500;
const uint16_t DELAY_FILTER_FREQ_MIN = 100;
const uint16_t DELAY_FILTER_FREQ_MAX = 20000;

const float REVERB_SIZE_MAX = 1.0f;
const float REVERB_SIZE_MIN = 0.0f;
const float REVERB_DAMP_MAX = 1.0f;
const float REVERB_DAMP_MIN = 0.0f;
const float REVERB_PREDELAY_MAX = 1.0f;
const float REVERB_PREDELAY_MIN = 0.0f;
const float REVERB_DIFFUSION_MAX = 0.85f;
const float REVERB_DIFFUSION_MIN = 0.0f;

const uint8_t TRACK_VOLUME_MAX = 100;
const uint8_t TRACK_VOLUME_MIN = 0;
const uint8_t DEFAULT_TRACK_VOLUME = 86;
const uint8_t REVERB_VOLUME_MAX = 100;
const uint8_t REVERB_VOLUME_MIN = 0;
const uint8_t DEFAULT_REVERB_VOLUME = 86;
const uint8_t DELAY_VOLUME_MAX = 100;
const uint8_t DELAY_VOLUME_MIN = 0;
const uint8_t DEFAULT_DELAY_VOLUME = 86;
const uint8_t DRY_MIX_VOLUME_MAX = 100;
const uint8_t DRY_MIX_VOLUME_MIN = 0;
const uint8_t DEFAULT_DRY_MIX_VOLUME = 86;
const uint8_t LINE_IN_VOLUME_MAX = 100;
const uint8_t LINE_IN_VOLUME_MIN = 0;
const uint8_t DEFAULT_LINE_IN_VOLUME = 86;
const uint8_t LINE_IN_SEND_MAX = 100;

const float DEFAULT_REVERB_SIZE = 0.5f;
const float DEFAULT_REVERB_DAMP = 0.5f;
const float DEFAULT_REVERB_PREDELAY = 0.5f;
const float DEFAULT_REVERB_DIFFUSION = 0.68f;

const uint8_t LIMITER_ATTACK_MIN = 1;
const uint16_t LIMITER_ATTACK_MAX = 1000;
const float LIMITER_RELEASE_MIN = 1;
const float LIMITER_RELEASE_MAX = 1000;
const uint8_t LIMITER_THRESHOLD_MIN = 0;
const uint16_t LIMITER_THRESHOLD_MAX = 32767;
const uint16_t LIMITER_THRESHOLD_DEFAULT = 30200;

const uint8_t LIMITER_SIDECHAIN_MIN = 0;
#ifdef FEATURE_SYNTH
const uint8_t LIMITER_SIDECHAIN_MAX = 10 + kSynthParts;
#else
const uint8_t LIMITER_SIDECHAIN_MAX = 10;
#endif
const uint8_t LIMITER_SIDECHAIN_DEFAULT = 0;

const uint8_t MAX_SLICE_NUMBER = 48;

const uint8_t CONFIG_EEPROM_ADDRESS = 0;

const float ZOOM_MIN = 1;
const float ZOOM_MAX = 10;
const float ZOOM_FACTOR = 0.05;

const int8_t PERFORMANCE_VALUE_MAX = 100;
const int8_t PERFORMANCE_VALUE_MIN = -100;

// CONFIG DEFINES

const uint8_t PADS_LIGHT_BACK_DEFAULT = 10;
const uint8_t PADS_LIGHT_FRONT_DEFAULT = 31;

const uint16_t MIN_GRANULAR_LENGTH = 44;
const uint16_t MAX_GRANULAR_LENGTH = 44100;

const float NOTE_CORRECTION_COEFFICIENT = 44100.0f / 44117.64706f;

constexpr uint8_t FIRST_BEAT_SLICE_NOTE = 24;

static constexpr int kMaxFileMemoryPerRecentProject = 500;
static constexpr int kRecentProjectListLength = 10;

static constexpr int kMaxFileMemoryPerPatternMetadata = 50;

static constexpr int kExternalClockCompMaxVal = 12;
static constexpr int kExternalClockCompDefaultVal = kExternalClockCompMaxVal / 2;

static constexpr int kOpenMetronomeConfig = 1;
static constexpr int kOpenProjectSettings = 2; // the Config editor as the Project Settings page (File screen entry)

//=====================================================================
//=====================================================================
//=====================================================================

enum memoryPlayStatus
{
    successInit = 0,
    badStartPoint,
    badLoopPoint1,
    badLoopPoint2,
    pointsBeyondFile
};

enum instrumentPlayMode
{
    playModeSingleShot = 0,
    playModeLoopForward,
    playModeLoopBackward,
    playModePingpong,
    playModeSlice,
    playModeBeatSlice,
    playModeWavetable, // tylko na uzytek interface - sample type obsługuje to w silniku
    playModeGranular,
    // Appended, so a .pti keeps its meaning. An older firmware plays a note of these as silence (the dispatch default) and its
    // mode list would show a garbage label, so a project that uses them should not go back to an older firmware.
    playModeSingleShotRev,
    playModePingpongRev,
    // Single cycle oscillator on a plain sample: loops forward over the loop region, the Start point is ignored (the cycle starts at its
    // loop start) and the pitch is normalised to the loop length (C5 sounds 523.25 Hz whatever the length of the cycle)
    playModeOscillator,
    // The Oscillator read backwards over the cycle (from Loop End) and as a pingpong over it. Appended like the two before: an older
    // firmware plays a note of them as silence (the dispatch default) and shows a garbage mode label.
    playModeOscillatorRev,
    playModeOscillatorPingpong,
    playModeCount
};

// The three single cycle oscillator modes: Start ignored, the pitch normalised to the loop length, never streamed
inline bool isOscillatorMode(uint8_t playMode)
{
    return playMode == playModeOscillator || playMode == playModeOscillatorRev || playMode == playModeOscillatorPingpong;
}

// 1-Shot and 1-Shot Rev share the point layout (start, end, no loop points)
inline bool isSingleShotMode(uint8_t playMode)
{
    return playMode == playModeSingleShot || playMode == playModeSingleShotRev;
}

// strInstrument::slicePlayThru, for Slice and Beat Slice
enum slicePlayThruMode
{
    slicePlayThruOff = 0,  // a slice stops at the next slice
    slicePlayThruOn = 1,   // a slice plays on to the sample's end
    slicePlayThruLoop = 2, // a slice plays on, then the whole sample loops until note-off
};

enum mtSampleType
{
    mtSampleTypeWaveFile,
    mtSampleTypeWavetable,

    mtSampleTypeCount
};

enum filterType
{
    lowPass,
    highPass,
    bandPass,

    filterTypeMax
};

enum envelopesType
{
    envAmp,
    envPan,
    envCutoff,
    envWtPos,
    // Granular Length shares slot 3 with Wavetable Position because playModeWavetable and
    // playModeGranular are mutually exclusive, preserving the 372-byte strInstrument .pti layout.
    envGranLen = envWtPos,
    envGranPos,
    envFinetune,

    envMax
};

// UI destinations shown in Instrument Automation (2/2)
enum enAutomationDest : uint8_t
{
    autoDestVolume = 0,
    autoDestPanning,
    autoDestCutoff,
    autoDestWtPos,
    autoDestGranPos,
    autoDestGranLen,
    autoDestFinetune,

    autoDestCount
};

static constexpr envelopesType automationDestToEnvSlot(uint8_t destIdx)
{
    switch (destIdx)
    {
        case autoDestVolume: return envAmp;
        case autoDestPanning: return envPan;
        case autoDestCutoff: return envCutoff;
        case autoDestWtPos: return envWtPos;
        case autoDestGranPos: return envGranPos;
        case autoDestGranLen: return envGranLen;
        case autoDestFinetune: return envFinetune;
        default: return envAmp;
    }
}

enum lfoShapeType
{
    lfoShapeReverseSaw,
    lfoShapeSaw,
    lfoShapeTriangle,
    lfoShapeSquare,
    lfoShapeRandom,

    lfoShapeCount,

    lfoShapeDefault = lfoShapeTriangle
};

//---------------------------------------
enum inputSelect
{
    inputSelectLineIn,
    inputSelectMic,

    inputSelectCount
};

enum outputSelect
{
    outputSelectLineOut,
    outputSelectHeadphones,

    outputSelectCount
};
//---------------------------------------

enum fileType
{
    fileTypeProject,
    fileTypeInstrument,
    fileTypePattern,
    fileTypeSample,
};

enum projectType
{
    projectTypeExample,
    projectTypeUserMade
};

//=====================================================================
//=====================================================================
enum enPlaylist
{
    PLAYLIST_EMPTY_SLOT = 0,
};

enum interfaceCommands
{
    interfaceDoNothing,
    interfaceOpenLastProject,

    interfaceCommandsCount
};

enum loaderStateType
{
    loaderStateTypeEnded,
    loaderStateTypeInProgress
};

enum granularShapeType
{
    granularShapeSquare,
    granularShapeTriangle,
    granularShapeGauss,

    granularTypeCount
};

enum granularLoopType
{
    granularLoopForward,
    granularLoopBackward,
    granularLoopPingPong,

    granularLoopCount
};

enum powerStateType
{
    powerStateSleep,
    powerStateRun
};

enum enRecOptions
{
    recOptions_onlyNotes,
    recOptions_microtiming,
    recOptions_velocity,
    recOptions_microtimingAndVelocity,

    recOptions_max = recOptions_microtimingAndVelocity,
};

constexpr uint8_t recThreshold_default = 6; // -24
constexpr uint8_t recThreshold_count = 16;
constexpr uint8_t recThreshold_max = recThreshold_count - 1;

enum limiterMode
{
    limiterModeSubtle,
    limiterModeHard
};

enum sendsMode
{
    sendsModePreFader,
    sendsModePostFader

};

enum padPreviewMode
{
    padPreviewModeOff,
    padPreviewModeTrack,
    padPreviewModePattern
};

enum SaturationType
{
    kSaturationMin,
    kHardClip = kSaturationMin,
    kSoftClip,
    kSaturate,
    kOverdrive,
    kOverdrive2,
#ifdef FEATURE_SAT_SOFTKNEE
    // Soft Knee (synth-open/sat_softknee.h): value 10 in every build, after the five Dirt values 5..9 of FF builds, so no
    // project of any build reads it as something else. Stock firmware loads it as Hard Clip (fProjEdit.cpp). Without
    // FEATURE_FF_DIRT the values 5..9 are holes: the audio engine plays them as Hard Clip, plug_host.cpp turns a project
    // saved with one into Inserts with Insert 1 = Dirt.
    kSoftKnee = 10,
#endif
    kSaturationTypeEnd
};

//----------------------------------------------------------------------------------
//----------------------------------------------------------------------------------
//----------------------------------------------------------------------------------
struct strInstrument
{
    uint8_t isActive;

    struct strSampleBankSlot
    {
        uint8_t type; //;
        char file_name[32];

        int16_t* address;
        uint32_t length; // = 0;

        uint16_t wavetable_window_size; // = 2048;
        uint32_t wavetableWindowNumber; // = 0;

    } sample;

    char name[4];

    static constexpr char kStreamPrefMagic = 'S';
    bool isStreamPreferred() const { return name[3] == kStreamPrefMagic; }
    void setStreamPreferred(bool streamed) { name[3] = streamed ? kStreamPrefMagic : 0; }

    uint8_t playMode;
    uint16_t startPoint;
    uint16_t loopPoint1;
    uint16_t loopPoint2;
    uint16_t endPoint;

    // Wavetable window (a Wavetable instrument) and, on the sample modes that take it, the Repitch Steps in the top byte:
    // 0 = off, 1..255 = the played part of the sample (Start to End) lasts that many steps (1/16 notes) at any tempo, RAM only.
    // A wavetable position never reaches bit 24 (a window is at least 32 frames: 16 M frames of SDRAM / 32 = 2^19), so a .pti
    // written before has the byte at 0. The only writers for a wav instrument are the Wavetable position handlers of the sample
    // page (Wavetable mode) and the Wavetable load remap: picking Wavetable and loading a Wavetable sample drop the byte, the
    // cursor drawing of the sample page masks it (kRepitchWindowMask).
    uint32_t wavetableCurrentWindow;
    static constexpr uint32_t kRepitchWindowMask = 0x00FFFFFFu;
    bool takesRepitch() const
    {
        return playMode <= playModePingpong || playMode == playModeSingleShotRev || playMode == playModePingpongRev;
    }
    // Oscillator Scan: the Wavetable Position slot (envelope, LFO, step FX, key tracking) moves the loop window of the cycle across Loop Start..End.
    // The engine reads it as a window count of kScanSteps with the base position 0, so a stale wavetableCurrentWindow or windowNumber of an
    // instrument that was a Wavetable once changes nothing. No stored field: an Oscillator instrument without modulation plays as before.
    static constexpr uint32_t kScanSteps = 16384;
    bool isScan() const { return isOscillatorMode(playMode); }
    // Osc retrig (the Oscillator modes only): 0 = Restart (default, a note starts the cycle at its start as always), 1 = Keep (a note starts
    // where the cycle of the voice's last Oscillator note was, so fast notes make no phase jump). Bit 23 of wavetableCurrentWindow: a
    // wavetable position never reaches bit 19, the Repitch Steps start at bit 24, and wtBasePos() reads 0 for an Oscillator mode. A mode that
    // is not an Oscillator one reads Restart and the mode pickers clear the bit when they leave the Oscillator modes (setOscKeep(false))
    static constexpr uint32_t kOscKeepBit = 1u << 23;
    bool oscKeep() const { return isOscillatorMode(playMode) && (wavetableCurrentWindow & kOscKeepBit) != 0; }
    void setOscKeep(bool keep)
    {
        wavetableCurrentWindow = keep ? (wavetableCurrentWindow | kOscKeepBit) : (wavetableCurrentWindow & ~kOscKeepBit);
    }
    uint32_t wtWindowCount() const { return isScan() ? kScanSteps : sample.wavetableWindowNumber; }
    uint32_t wtBasePos() const { return isScan() ? 0u : wavetableCurrentWindow; }
    // Repitch BPM (G14, the M8 REP.BPM, BPM.REV and BPM.PP as a Repitch option): bit 22 set = the top byte is the BPM of the sample (0..255),
    // the part Start..End loops at the speed tempo / BPM (at most 8x, BPM 0 plays at 8x), the note is ignored. The direction comes from the
    // play mode: 1-Shot and Loop Forward loop forward, 1-Shot Rev and Loop Backward backwards, Pingpong and Pingpong Rev out and back. Bit 22
    // is clear in every instrument saved before (a wavetable position never reaches bit 19), an older firmware reads the byte as Steps
    static constexpr uint32_t kRepitchBpmBit = 1u << 22;
    bool repitchBpmOn() const { return takesRepitch() && (wavetableCurrentWindow & kRepitchBpmBit) != 0; }
    uint8_t repitchSteps() const { return repitchBpmOn() ? 0 : (takesRepitch() ? (uint8_t)(wavetableCurrentWindow >> 24) : 0); }
    void setRepitchSteps(uint8_t steps)
    {
        wavetableCurrentWindow = (wavetableCurrentWindow & kRepitchWindowMask & ~kRepitchBpmBit) | ((uint32_t)steps << 24);
    }
    // The Repitch row as one value: 0 = Off, 1..255 = Steps, -1..-256 = BPM 0..255 (left of Off: further left = a higher BPM)
    int16_t repitchValue() const
    {
        if (!takesRepitch())
            return 0;
        const int16_t byte = (int16_t)(wavetableCurrentWindow >> 24);
        return (wavetableCurrentWindow & kRepitchBpmBit) ? (int16_t)(-1 - byte) : byte;
    }
    void setRepitchValue(int16_t v)
    {
        setRepitchSteps((uint8_t)(v < 0 ? -1 - v : v));
        if (v < 0)
            wavetableCurrentWindow |= kRepitchBpmBit;
    }
    bool isRepitched() const { return repitchValue() != 0; }
    //    uint16_t wavetableSync;
    //    uint16_t wavetablePWM;
    //    uint16_t wavetableFlip;
    //    uint16_t wavetableQuantize;

    envelopeGenerator::strEnv envelope[envMax];
    struct strEnvBasedLfo
    {
        uint8_t shape; // = lfoShapeDefault;
        uint8_t speed; // = 0;
        uint8_t wtBend; // = 0; Packed WarpX (high nibble) and WarpY (low nibble)
        uint8_t wtSust; // = 0; Sustain point % along wavetable (0 = one-shot, 1..99 = freeze point)
        float amount;  // = 1.0;
    } lfo[envMax];
    static_assert(sizeof(strEnvBasedLfo) == 8);
    //	LFO::strLfo lfo[lfoMax];

    float cutOff;
    float resonance;
    uint8_t filterType;
    uint8_t filterEnable;

    int8_t tune;
    int8_t fineTune;

    uint8_t volume;

    uint16_t glide;
    int16_t panning; // = 50;

    uint8_t delaySend;
    uint8_t slicePlayThru; // 0 = stop at next slice (default), 1 = play through to sample end,
                           // 2 = play through, then loop the whole sample until note-off

    uint16_t slices[MAX_SLICE_NUMBER];
    uint8_t sliceNumber;
    uint8_t selectedSlice;

    struct strGranular
    {
        uint16_t grainLength; // = 44;
        uint16_t currentPosition;
        uint8_t shape;
        uint8_t type;
    } granular;

    uint8_t reverbSend;
    uint8_t overdrive;
    uint8_t bitDepth; // = BIT_DEPTH_MAX;
    int8_t tuneResample;

    // Bitmasks for envelope[envWtPos / envGranLen].enable so legacy .pti files (which only ever
    // set bit 0 = 0x01 for Wavetable Position) never unintendedly enable Granular Length automation.
    static constexpr uint8_t kEnvEnableWtPosBit = 0x01;
    static constexpr uint8_t kEnvEnableGranLenBit = 0x02;

    bool isWtPosEnvEnabled() const
    {
        return (envelope[envWtPos].enable & kEnvEnableWtPosBit) != 0;
    }

    bool isGranLenEnvEnabled() const
    {
        return (envelope[envGranLen].enable & kEnvEnableGranLenBit) != 0;
    }

    bool isEnvEnabled(uint8_t envIdx) const
    {
        if (envIdx == envWtPos)
        {
            return (playMode == playModeGranular) ? isGranLenEnvEnabled() : isWtPosEnvEnabled();
        }
        return envelope[envIdx].enable != 0;
    }

    bool isAutomationDestEnabled(uint8_t destIdx) const
    {
        if (destIdx == autoDestWtPos)
            return isWtPosEnvEnabled();
        if (destIdx == autoDestGranLen)
            return isGranLenEnvEnabled();
        return envelope[automationDestToEnvSlot(destIdx)].enable != 0;
    }

    void setAutomationDestEnabled(uint8_t destIdx, bool enabled)
    {
        if (destIdx == autoDestWtPos)
        {
            if (enabled)
                envelope[envWtPos].enable |= kEnvEnableWtPosBit;
            else
                envelope[envWtPos].enable &= ~kEnvEnableWtPosBit;
        }
        else if (destIdx == autoDestGranLen)
        {
            if (enabled)
                envelope[envGranLen].enable |= kEnvEnableGranLenBit;
            else
                envelope[envGranLen].enable &= ~kEnvEnableGranLenBit;
        }
        else
        {
            envelope[automationDestToEnvSlot(destIdx)].enable = enabled ? 1 : 0;
        }
    }
};
static_assert(sizeof(strInstrument) == 372, "strInstrument size must remain 372 bytes");

//----------------------------------------------------------------------------------
const strInstrument defaultInstrumentParams = {
    .isActive = 0,
    .sample = { 0, {}, nullptr, 0, 2048, 0 },
    .name = {},
    .playMode = playModeSingleShot,
    .startPoint = 0,
    .loopPoint1 = 1,
    .loopPoint2 = MAX_16BIT - 1,
    .endPoint = MAX_16BIT,
    .wavetableCurrentWindow = 0,
    .envelope = { { 1.0, 0, 10, 0, 0, 1.0, 1000, 0, 1 },
                  { 1.0, 0, 3000, 0, 0, 1.0, 1000, 0, 0 },
                  { 1.0, 0, 3000, 0, 0, 1.0, 1000, 0, 0 },
                  { 1.0, 0, 3000, 0, 0, 1.0, 1000, 0, 0 },
                  { 1.0, 0, 3000, 0, 0, 1.0, 1000, 0, 0 },
                  { 1.0, 0, 3000, 0, 0, 1.0, 1000, 0, 0 } },
    .lfo = { { lfoShapeDefault, 0, 0, 0, 0.5 },
             { lfoShapeDefault, 0, 0, 0, 0.5 },
             { lfoShapeDefault, 0, 0, 0, 0.5 },
             { lfoShapeDefault, 0, 0, 0, 0.5 },
             { lfoShapeDefault, 0, 0, 0, 0.5 },
             { lfoShapeDefault, 0, 0, 0, 0.5 } },
    .cutOff = 1.0,
    .resonance = 0,
    .filterType = lowPass,
    .filterEnable = 0,
    .tune = 0,
    .fineTune = 0,
    .volume = 50,
    .glide = 0,
    .panning = 50,
    .delaySend = 0,
    .slicePlayThru = 0,
    .slices = {},
    .sliceNumber = 0,
    .selectedSlice = 0,
    .granular = { 441, 0, 0, 0 },
    .reverbSend = 0,
    .overdrive = 0,
    .bitDepth = 16,
    .tuneResample = 0,
};

//----------------------------------------------------------------------------------
static constexpr uint32_t kStreamThresholdBytes = 256 * 1024; // 256 KB hybrid streaming threshold
static constexpr uint32_t kStreamPreCacheFrames = 32768;      // 32768 frames (~743 ms at 44.1 kHz)
static constexpr uint32_t kWaveformPeakPoints = 600;
static constexpr uint32_t kClmtElementCount = 64;

inline bool isPlayModeStreamable(uint8_t playMode)
{
    if (playMode == playModeWavetable || playMode == playModeGranular)
    {
        return false;
    }
    // The reverse modes start at the tail of the sample, and only the head is pre cached in SDRAM: a streamed reverse note-on
    // has an empty ring until the first async backward fetch lands (getSample returns 0, counted as a miss), so the first
    // chunk of the reversed sound would be lost. RAM only, the instrument is promoted like a Wavetable one.
    if (playMode == playModeSingleShotRev || playMode == playModePingpongRev)
    {
        return false;
    }
    // A cycle is a few hundred frames: a long sample set to Oscillator is promoted to RAM like a Wavetable one
    if (isOscillatorMode(playMode))
    {
        return false;
    }
#ifndef PLATFORM_IMX
    if (playMode == playModeSlice || playMode == playModeBeatSlice)
    {
        return false;
    }
#endif
    return true;
}

// A Repitch instrument follows the tempo while it sounds, which a stream that prefetches by the pitch of the note-on cannot do: RAM only
inline bool isInstrumentStreamable(const strInstrument& instrument)
{
    return isPlayModeStreamable(instrument.playMode) && !instrument.isRepitched();
}

struct WaveformPeakPoint
{
    int16_t minVal;
    int16_t maxVal;
};

struct strSampleMemory
{
    enum Channel
    {
        kLeft,
        kRight,
        kCount
    };

    int16_t* address[kCount];
    bool isStreamed = false;
    bool isStereo = false;
    bool hasValidClmt = false;
    bool hasWaveformPeaks = false;
    uint32_t ramFrames = 0;          // Frames allocated per channel in externalRamSampleMemory
    uint32_t preCacheFrames = 0;     // Attack pre-cache frames in address[ch]
    uint32_t fileDataOffset = 0;     // Byte offset to start of audio data in backing file
    uint32_t databaseSector = 0;     // FATFS database sector for fast LBA lookup
    uint32_t sectorsPerCluster = 0;  // FATFS csize (sectors per cluster)
    uint32_t sampleHash = 0;         // Content hash of pre-cache + length for ring buffer reuse
};

typedef struct
{
    float gainDb;
    int32_t voiceCount;
    int32_t synthType;
    float panning;
    char patchName[32];

    float reverbSend;
    float delaySend;

    uint8_t macroValue[kSynthMacrosCount];

    // New Note Action (ref/synth-nna-design.md section 5): these two bytes were alignment padding. Release is stored as 0 0 (a project
    // saved without the field, or by a build that does not know it). Another mode is stored as nna = mode and nnaCheck = nna ^ 0xA5,
    // a pair that does not match reads as Release.
    uint8_t nna;
    uint8_t nnaCheck;
} SynthPartSettings;
static_assert(sizeof(SynthPartSettings) == 64, "SynthPartSettings is part of the .mt file: its size must not change");
static_assert(offsetof(SynthPartSettings, nna) == 62, "the NNA pair sits in the padding after macroValue");

enum SynthNna : uint8_t { kNnaRelease = 0, kNnaContinue = 1, kNnaCut = 2, kNnaFade = 3 };
constexpr uint8_t kNnaCheckXor = 0xA5;
// The mode of a part: Release unless the pair is valid
inline uint8_t synthNnaMode(const SynthPartSettings& s)
{
    return (s.nnaCheck == uint8_t(s.nna ^ kNnaCheckXor) && s.nna <= kNnaFade) ? s.nna : uint8_t(kNnaRelease);
}
// The NNA step FX (FX_TYPE_NNA) value is the mode itself, in the order of the New note block of the Synth page: 0 Release, 1 Continue, 2 Cut, 3 Fade
constexpr uint8_t kNnaFxMax = kNnaFade;
inline uint8_t nnaFxMode(uint8_t value)
{
    return value > kNnaFxMax ? uint8_t(kNnaFxMax) : value;
}
// Release writes 0 0 (the padding of an old project), the others the pair with its check byte
inline void synthNnaSet(SynthPartSettings& s, uint8_t mode)
{
    s.nna = mode;
    s.nnaCheck = mode ? uint8_t(mode ^ kNnaCheckXor) : uint8_t(0);
}

//----------------------------------------------------------------------------------
struct strMtValues
{
    uint8_t lastUsedNote = 0;
    uint8_t lastUsedInstrument = 0;
    uint8_t lastUsedVolume = 0;
    uint8_t lastUsedFx = 0;

    uint8_t actualPattern = 1;

    uint8_t padBoardScale = 0;
    uint8_t padBoardNoteOffset = 11;
    uint8_t padBoardRootNote = 24;
    uint8_t padBoardMaxVoices = 8;

    uint8_t oldVolume = 0; // juz nie uzywana wartosc nowa jest w mtConfig

    uint8_t delayFeedback;
    uint16_t delayTime;
    uint8_t delayParams; // 7 - PINGPONG ENABLE , 6 - SYNC ENABLE, 5-0 SYNC RATE

    uint16_t limiterAttack = 100;
    float limiterRelease = 0.512;
    uint16_t limiterThreshold = 16384;

    uint8_t bitDepth = BIT_DEPTH_MAX;

    int8_t patternEditStep = 1;

    uint8_t trackMute[kSampleTracks] = { 0, 0, 0, 0, 0, 0, 0, 0 };

    //********************************* radio
    uint8_t source;
    uint8_t gainLineIn;
    uint8_t gainMicLow;
    uint8_t gainMicHigh;
    uint8_t gainRadio;
    uint8_t monitor;
    float radioFreq = 87.5;

    uint8_t projectNotSavedFlag = 0; // 2 = never saved, 1 = base location Project not updated

    // performance 1/2
    uint16_t perfTracksPatterns[kSampleTracks] = { 1, 1, 1, 1, 1, 1, 1, 1 };
    uint8_t perfFxPlaces[12] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
    }; // jakie efekty w 12 slotach
    int16_t perfFxValues[12][4] = { { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
                                    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 } };

    // song
    float globalTempo = DEFAULT_TEMPO;
    uint16_t patternLength = 32;

    uint8_t instrumentsToSave[kSampleInstrumentsCount];
    uint8_t patternsToSave[PATTERN_INDEX_MAX];

    // performance 2/2
    uint8_t perfSelectedValues[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t perfTracksState[8] = { 0, 0, 0, 0, 0, 0, 0, 0 }; // narazie nie uzywana

    uint8_t lineInVolume;
    uint8_t lineInMute = 1;
    uint8_t lineInDelaySend = 0;
    uint8_t lineInDelaySendMute = 1;
    uint8_t lineInReverbSend = 0;
    uint8_t lineInReverbSendMute = 1;

    uint8_t oldMidiInstrument[10] = { 0 };

    uint8_t allPatternsBitmask[PATTERN_INDEX_MAX];

    struct strReverbParams
    {
        float size;
        float damp;
        float predelay;
        float diffusion;
    } reverb;

    char TrackNames[8][21];

    uint8_t trackVolume[8] = { 100, 100, 100, 100, 100, 100, 100, 100 };
    uint8_t reverbVolume = 100;
    uint8_t delayVolume = 100;
    uint8_t reverbMute;
    uint8_t delayMute;
    uint8_t dryMixMute;
    uint8_t dryMixVolume = 100;

    float eqBandAdjustment[5];
    uint8_t bassBoost;
    uint8_t stereoBoost;

    uint8_t oldLineInMute;
    uint8_t oldLineInVolume;

    uint8_t patternDiv = 3; // czyli "co 4"
    uint8_t antialiasingEnable = 1;
    uint8_t limiterMode = limiterModeSubtle;
    uint8_t limiterSidechain = LIMITER_SIDECHAIN_DEFAULT;
    uint8_t sendsMode = sendsModePostFader;

    struct strMidiInstr
    {
        uint8_t channel; // na razie nieuzywane
        uint8_t velocity = DEFAULT_MIDI_VELOCITY;
        uint8_t ccOut[6] = {
            MIDI_CC_MODWHEEL,   MIDI_CC_GLIDE,   MIDI_CC_CHAN_VOLUME,
            MIDI_CC_EXPRESSION, MIDI_CC_SUSTAIN, MIDI_CC_SPECIAL_PC,
        };
        uint8_t offset = 0;
        uint8_t reserved[7] = { 0, 0, 0, 0, 0, 0, 0 };
    } midiInstrument[kMidiInstrumentsCount];

    uint16_t delayFilterFrequency;
    uint8_t isHeadroomEnabled;
    uint8_t saturationType;
    uint8_t isSnapToZeroEnabled;

    char midiTrackNames[kMaxMidiTracksInTrackers][TRACK_NAME_LENGTH + 1];
    uint8_t allPatternsBitmaskMidi[PATTERN_INDEX_MAX];
    uint8_t midiTrackMute[kMaxMidiTracksInTrackers] = { 0, 0, 0, 0, 0, 0, 0, 0 };

    SynthPartSettings synthPart[kSynthInstrumentsCount];

    uint8_t recorderGainUsb;
    void setDefaultTrackName(int trackIdx);
};

//----------------------------------------------------------------------------------
struct strSong
{
    uint8_t playlist[SONG_MAX]{ 1 };
    uint8_t playlistPos = 0;
};

//----------------------------------------------------------------------------------
struct strMtProjectRemote
{
    strSong song;
    strMtValues values;
    char projectName[PROJECT_NAME_SIZE]; // used for identify source project name in workspace
    char projectPath[PATCH_SIZE - PROJECT_NAME_SIZE]; // and location of that project
};

//----------------------------------------------------------------------------------
struct strMtProject
{
    strInstrument instrument[kSampleInstrumentsCount];
    uint8_t instruments_count; // uzywane tylko do oblizania postepu w czasie ladowania
    uint8_t patterns_count;    // nie uzywane

    strSong song;
    strMtValues values;

    // dynamiczne
    strSampleMemory sampleMemory[kSampleInstrumentsCount];
    uint32_t max_memory = SAMPLE_MEMORY_SIZE;
    uint32_t used_memory;
    uint16_t perfTracksPatterns[kMaxAllTracksInTrackers] = {
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1
    };
};

//----------------------------------------------------------------------------------
enum NumberingMode
{
    kDecimalWithStepsFrom0,
    kDecimalWithStepsFrom1,
    kHexadecimal,

    kNumberingModeCount,
    kNumberingModeDefault = kDecimalWithStepsFrom1,
};

struct strMtConfig
{
    struct strConfigHeader
    {
        char id[7];
        uint8_t version;
        uint16_t totalSize;

    } header;

    struct strAudioCodecConfig
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t inSelect;
        uint8_t outSelect;

        float headphoneVolume;
        uint8_t inputGain; // 0-63
        uint8_t mutedHeadphone;
        uint8_t mutedLineOut;

        uint8_t lineInLeft;  // 0-15
        uint8_t lineInRight; // 0-15

        uint8_t lineOutLeft;  // 13-31
        uint8_t lineOutRight; // 13-31

        uint8_t volume;

    } audioCodecConfig;

    struct strVersion
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t ver_1;
        uint8_t ver_2;
        uint8_t ver_3;
        uint8_t beta; // 255 == official release
        uint8_t eepromStructVer;

    } firmware;

    struct strMIDIValues
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t clkIn;
        uint8_t clkOut;
        uint8_t transportIn;
        uint8_t transportOut;
        uint8_t notesInMode;
        uint8_t notesInChannel; // od 0 = all channels
        uint8_t notesOutMode;
        uint8_t ccInMode;
        uint8_t ccInChannel;
        uint8_t middleC;
        uint8_t slaveClockComp;
        uint8_t trackNotesInChannel[kSampleTracks]; // per-track MIDI in: 0 = off, 1..16 = channel
        uint8_t programIn;                          // SYNTH_OPEN: 1 = a MIDI Program Change picks a synth bank slot, 2 = it picks Pattern 1..128 (kProgramIn*, 0 off). Size-prefixed storage: an old config loads it as 0
        uint8_t glideMode;                          // MIDI Glide (kMidiGlide*): what a Glide FX step does on a MIDI or synth note. Size-prefixed storage: an old config loads it as 0 (Off)
    } midi;

    struct strGlobalValues
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t padsLightBack = PADS_LIGHT_BACK_DEFAULT;
        uint8_t padsLightFront = PADS_LIGHT_FRONT_DEFAULT;
        uint8_t padsLightBackDim = PADS_LIGHT_BACK_DEFAULT / 2;

        uint16_t perfTracksPatterns[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
        uint8_t perfFxPlaces[12] = {
            1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
        }; // jakie efekty w 12 slotach
        int16_t perfFxValues[12][4] = { { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
                                        { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 } };
        uint8_t perfSelectedValues[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        uint8_t perfTracksState[8] = { 0, 0, 0, 0, 0, 0, 0, 0 }; // narazie nie uzywana
    } values;

    struct strGeneralValues
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t radioRegion;
        uint8_t dispBrightness;
        uint8_t padsBrightness;
        uint8_t mtpState;

        uint8_t recOptions;
        uint8_t performanceSource;

        uint8_t numberingMode;
        uint8_t padPreviewInPatternEdit;

        uint8_t patternArrangement;
        uint8_t patternInfo;

        uint8_t lineInOutType;

        uint8_t theme;
        uint8_t font;
        uint8_t previewVolume;
        uint8_t recThreshold;
    } general;

    struct strInterfaceState
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t fxPopupDescription;

        uint8_t functionKeysBinding[8]; // mini fn buttons

    } interface;

    struct strMetronome
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t state;                    // 0-1
        uint8_t preRoll;                  // 0-1
        uint8_t timeSignatureNumerator;   // 0-11 - do zmiany pewnie
        uint8_t timeSignatureDenominator; // 0-11 - do zmiany pewnie
        uint8_t volume;                   // 0-100

    } metronome;

    struct strDebugState
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t debugLogState;

    } debug;

    // tu wszystko co nie ma jakiejsc szczegulnej kategori
    struct strCommonValues
    {
        uint16_t size; // zawsze na poczatku wielkosc struktury

        uint8_t equalSliceNumber = 8;

        uint8_t usbAudioMode = 0;

        uint8_t recReplace = 0; // Config > Recording mode: 0 Overdub (stock), 1 Replace (the playhead clears the armed tracks)

        uint8_t patternVmColumns = 0; // Config > Pattern V/m columns: 1 = volume and micro-move columns in the pattern editor (3 tracks), 0 = marks (4 tracks)

        uint8_t recJoinOff = 0; // Config > Record join: 0 On (the default, also for a config saved before the row existed), 1 Off = no join, the stock spread over the armed tracks

    } common;

    // /\ dodawac nowe wartosci do podstruktur powyżej na końcach każdej ze struktur
    // \/ jesli chcemy dodawac nowe podstruktury wymagana jest edycja mtConfig.cpp
};

//----------------------------------------------------------------------------------
struct strRecentFile
{
    struct ProjectRecord
    {
        char fullPath[PATCH_SIZE];
        static_assert(sizeof(fullPath) < kMaxFileMemoryPerRecentProject);
        char emptySpace[kMaxFileMemoryPerRecentProject - sizeof(fullPath)];
    } project[kRecentProjectListLength];
};

//-------------------------------------------------

extern strMtProject mtProject;
extern strMtConfig mtConfig;

struct strMtDispSpectrum
{
    uint8_t spectrumType = 0;
    int8_t upperData[480];
    int8_t lowerData[480];

    uint8_t pointsType = 0;
    int16_t startPoint;
    int16_t endPoint;
    int16_t loopPoint1;
    int16_t loopPoint2;
};

struct strMtDispValues
{
    uint8_t type[5];
    int16_t value1[5];
    //	int16_t value2[MT_DISP_VALUES_MAX];
    //	int16_t value3[MT_DISP_VALUES_MAX];
    //	int16_t value4[MT_DISP_VALUES_MAX];
    //	int16_t value5[MT_DISP_VALUES_MAX];
};

struct strMtDispMultiRowValues
{
    uint8_t type[5];
    char** labels[5];
    int16_t values[5][5];
};

struct strMtDispEnvelope
{
    uint8_t type;
    char* names[INSTRUMEN_ENVELOPES_MAX];

    uint8_t delay;
    uint8_t attack;
    uint8_t hold;
    uint8_t decay;
    uint8_t sustain;
    uint8_t release;

    uint8_t amount;
};

struct strMtDispTrackTable
{
    struct strStepParams
    {
        uint8_t mode;
        uint8_t iVal1;
        uint8_t iVal2;
        uint8_t iVal3;
        int8_t iVal4; // velocity
    } params[5];

    struct strStepFx
    {
        uint8_t mode;
        char* name;
        char* cVal1;
        char* cVal2;
        uint8_t iVal1;
        uint8_t iVal2;

    } fx1[5], fx2[5], fx3[5], fx4[5];

    uint8_t active[5]; // aktualne edytowana wartosc w kazdej kolumnie (params/fxs)
    uint8_t state[5];  // czy step lezy w sekwencji
};

struct strGridPad
{
    uint8_t note;
    int8_t microtune;
    bool ledEnable;
};

struct strGrid
{
    char name[GRID_NAME_SIZE] = { "New Grid" };
    strGridPad pad[48];
};

static constexpr int kC5Note = 60;

inline const char mtNotes[128][5] = {
    "C0",  "C#0", "D0",  "D#0", "E0",   "F0",  "F#0",  "G0",  "G#0", "A0",   "A#0", "B0",  "C1",
    "C#1", "D1",  "D#1", "E1",  "F1",   "F#1", "G1",   "G#1", "A1",  "A#1",  "B1",  "C2",  "C#2",
    "D2",  "D#2", "E2",  "F2",  "F#2",  "G2",  "G#2",  "A2",  "A#2", "B2",   "C3",  "C#3", "D3",
    "D#3", "E3",  "F3",  "F#3", "G3",   "G#3", "A3",   "A#3", "B3",  "C4",   "C#4", "D4",  "D#4",
    "E4",  "F4",  "F#4", "G4",  "G#4",  "A4",  "A#4",  "B4",  "C5",  "C#5",  "D5",  "D#5", "E5",
    "F5",  "F#5", "G5",  "G#5", "A5",   "A#5", "B5",   "C6",  "C#6", "D6",   "D#6", "E6",  "F6",
    "F#6", "G6",  "G#6", "A6",  "A#6",  "B6",  "C7",   "C#7", "D7",  "D#7",  "E7",  "F7",  "F#7",
    "G7",  "G#7", "A7",  "A#7", "B7",   "C8",  "C#8",  "D8",  "D#8", "E8",   "F8",  "F#8", "G8",
    "G#8", "A8",  "A#8", "B8",  "C9",   "C#9", "D9",   "D#9", "E9",  "F9",   "F#9", "G9",  "G#9",
    "A9",  "A#9", "B9",  "C10", "C#10", "D10", "D#10", "E10", "F10", "F#10", "G10"
};

const char mtVolumes[48][4] = {
    "0",  "3",   "5",   "8",   "11",  "14",  "16",  "19",  "22",  "24",  "27",  "30",
    "32", "35",  "38",  "41",  "43",  "46",  "49",  "51",  "54",  "57",  "59",  "62",
    "65", "68",  "70",  "73",  "76",  "78",  "81",  "84",  "86",  "89",  "92",  "95",
    "97", "100", "103", "105", "108", "111", "113", "116", "119", "122", "124", "127",

};

#endif
