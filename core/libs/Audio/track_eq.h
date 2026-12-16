#ifndef LIBS_AUDIO_TRACK_EQ_H_
#define LIBS_AUDIO_TRACK_EQ_H_
// Per track 3 band EQ (M8 gap fill G5). Every band has one of the 7 M8 band types and runs as one transposed direct form II biquad
// (5 VMUL and 4 VADD per sample). Bell is the Sample Editor EQ band (mtEffectEQ, the Regalia-Mitra peaking filter of soundpipe eqfil: gain,
// centre frequency, Q), the other six are the RBJ cookbook filters. Three bands exist per track but only TRACKEQ_MAX_ACTIVE may be on. A band
// is on when it shapes the sound: Bell and the two shelves at a gain other than 0 dB, Low cut, Band pass, High cut and All pass always.
// A track with no band on costs one pointer test per block.
// Original Tracker: 8 mono voices (a linked stereo pair runs the leader's EQ on both voices). Tracker+ and Tracker Mini: 8 voices of 2 channels,
// each channel has its own state (16 channels)
#include <stdint.h>

// THE CPU cap: how many bands of a track may be on at once. The one knob of the cap (eq REPORT decision 1, not decided yet): the kernel, the
// design, the file reader, the menu popup and the help texts all follow it. 2 = 4.85-5.77 % of a block for 8 OG voices (m8g-eq, sim)
#ifndef TRACKEQ_MAX_ACTIVE   // overridable for the cycle bench only (eq_cycles/run_bench.sh CAP=3), the firmware takes this default
#define TRACKEQ_MAX_ACTIVE 2
#endif
#define TRACKEQ_STR2(x) #x
#define TRACKEQ_STR(x) TRACKEQ_STR2(x)
#define TRACKEQ_MAX_ACTIVE_TEXT TRACKEQ_STR(TRACKEQ_MAX_ACTIVE)

namespace trackeq
{
constexpr int kBands = 3;
constexpr int kMaxActive = TRACKEQ_MAX_ACTIVE;
static_assert(kMaxActive >= 1 && kMaxActive <= kBands, "the cap is 1..3 bands");
constexpr int kTracks = 8;
#ifdef PLATFORM_IMX
constexpr int kChannels = 2;   // Tracker+ and Mini: a voice plays L and R through two chains
#else
constexpr int kChannels = 1;
#endif
constexpr int kStates = kTracks * kChannels;
constexpr int kGainMax = 12;      // dB, the Sample Editor range
constexpr uint16_t kFreqMin = 20, kFreqMax = 20000;
constexpr uint8_t kQMin = 1, kQMax = 100;   // Q x10 (0.1..10.0)

// The band types, M8 order. The number is what project.mtff stores
enum Type : uint8_t
{
    kLowCut = 0,
    kLowShelf,
    kBell,
    kBandPass,
    kHighShelf,
    kHighCut,
    kAllPass,
    kTypes
};

// What a project stores per track (project.mtff track.N.m8geq): gain dB, frequency Hz, Q x10 and type per band
struct Params
{
    int8_t gain[kBands];
    uint16_t freq[kBands];
    uint8_t q[kBands];
    uint8_t type[kBands];
};
constexpr Params kDefault = { { 0, 0, 0 }, { 80, 800, 12000 }, { 10, 10, 10 }, { kBell, kBell, kBell } };   // the Sample Editor defaults (q 1.0)

// One band as a TDF2 biquad, a0 normalised and the feedback terms negated:
//   y = b0 x + s1,  s1 = b1 x + na1 y + s2,  s2 = b2 x + na2 y
struct Band
{
    float b0, b1, b2, na1, na2;
};
struct Coefs
{
    uint8_t n;            // bands on, packed from band 0
    Band band[kMaxActive];
};
struct State
{
    float s1[kMaxActive], s2[kMaxActive];
};

bool bandOn(const Params& p, int band);
bool isFlat(const Params& p);
int activeBands(const Params& p);   // bands that are on
void clampParams(Params& p);
// Sample Editor coefficient code (mtEffectEQ::calculateBandwidth and initContext): bandwidth of a band and its gain, c, d
float bandwidth(float freq, float q);
void bandRm(float freq, float bw, float level, float& gain, float& c, float& d);
void designBand(uint8_t type, float freq, float q, float gainDb, Band& b);
void design(const Params& p, Coefs& c);
// in place on one 128 (or n) sample mono block
void process(const Coefs& c, State& s, int16_t* data, int n);

// The live per track coefficients the voices read (double buffered: the UI designs into the idle half and flips live)
struct Track
{
    Coefs half[2];
    volatile uint8_t live;
};
extern Track g_track[kTracks];
extern Params g_params[kTracks];
extern State g_state[kStates];   // the filter state of each voice chain (IMX: in the external RAM, zeroed by the chain before its first block)
// the voice of track v reads the coefficients of g_src[v] (the leader track for the follower of a linked stereo pair), 0xFF = no EQ
extern volatile uint8_t g_src[kTracks];

// EQ banks (gap fill G6, M8 EQ numbers): 16 EQs of the project any track may use instead of its own. A track has a saved pick (project.mtff
// track.N.eqbank, the Track EQ page row "EQ bank": 0 its own EQ, 1..16 a bank) and a live pick the EQ bank step FX (id 63) and a table row with
// that FX move from a step on. Stop puts the live pick back to the saved one. A bank switch is one byte store: every bank keeps its coefficients
// designed (double buffered like a track), so the switch costs no design in the sequencer and lands at the next block of the voice
constexpr int kBanks = 16;
extern Track g_bank[kBanks];
extern Params g_bankParams[kBanks];   // project.mtff eq.bank.N, a bank equal to kDefault has no line
extern uint8_t g_pick[kTracks];       // the saved pick 0..kBanks
extern volatile uint8_t g_live[kTracks];   // the pick that plays 0..kBanks
inline const Coefs* coefsFor(int voice)
{
    const uint8_t t = g_src[voice];
    if (t >= kTracks) return nullptr;
    const uint8_t b = g_live[t];
    const Track& tr = (b != 0 && b <= kBanks) ? g_bank[b - 1] : g_track[t];
    const Coefs* c = &tr.half[tr.live & 1];
    return c->n ? c : nullptr;
}
// The EQ bank FX (seqFx, audio interrupt): the live pick of a track from this step on, 0 = its own EQ, a value past kBanks takes the last bank
inline void selectLive(int track, uint8_t bank)
{
    if (track >= 0 && track < kTracks) g_live[track] = bank > kBanks ? uint8_t(kBanks) : bank;
}
void resetLive();   // every live pick back to the saved pick (Stop, a load)
void setPick(int track, uint8_t pick);   // the saved pick and the live one (the page, a load)
// what the Track EQ page and MIDI learn edit for a track: the bank of its saved pick, or its own EQ
const Params& editParams(int track);
void setEditParams(int track, const Params& p);   // clamped, designed, published (the main loop)
void setBank(int bank, const Params& p);   // bank 0..kBanks-1, clamped, designed, published (the main loop)
inline bool isDefault(const Params& p)   // equal to kDefault (inline: the project.mtff codec uses it on the host too)
{
    for (int i = 0; i < kBands; i++)
        if (p.gain[i] != 0 || p.freq[i] != kDefault.freq[i] || p.q[i] != kDefault.q[i] || p.type[i] != kDefault.type[i]) return false;
    return true;
}
// MIDI learn (midiLearn.h kLearnEq*, audio interrupt): band 0..2 of the EQ the track edits, gain (v 0..127 -> -12..+12 dB) or frequency
// (v 0..127 -> 20 Hz..20 kHz, log). Only the params change and a flag is set, tick() designs them from the main loop. A change that would turn a
// band on past the cap is dropped
void learn(int track, int band, bool freq, uint8_t v);
void tick();   // the main loop (ffHookMainLoopLate): designs what learn() changed
// set the params of a track (clamped), redesign and publish. pairMask: stereoPairs mask (bit k = tracks 2k, 2k+1 linked)
void setParams(int track, const Params& p);
void refreshSources(uint8_t pairMask);
void resetAll();
void init();   // boot: every track flat and own EQ, every bank flat, no pair, states zero (audioEngine::init, before the audio runs)
} // namespace trackeq

#endif /* LIBS_AUDIO_TRACK_EQ_H_ */
