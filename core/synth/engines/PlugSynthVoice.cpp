// Plugin synth engines on the stock Tracker+ / Mini synth stack, see PlugSynthVoice.h (IMX port P7 H5)
#include "PlugSynthVoice.h"

#if defined(FEATURE_SYNTH) && !defined(FEATURE_SYNTH_OPEN) && defined(PLATFORM_IMX)

#include "PolySynth/sdk/InstrumentTypeRegistry.h"
#include "PolySynth/sdk/InstrumentVoice.h"
#include "audio/synth_engine.h"   // synth-open/ot: SynthVoice, SynthParams, SynthNote, SynthSlotScratch (the engines' interface)
#include "plug_abi.h"
#include "note_vel.h"   // PLUG_EXT_NOTE: the real note velocity for a plugin engine (ABI 1.6)
#include "plug_chord.h"   // PLUG_CHORD_COUNT: the 77 chords of the MIDI Chord FX
#include "sample_slot.h"   // the slot cache rule of PLUG_EXT_SAMPLE, the MK66 host's too
#include "plug_files_imx.h"   // PLUG_EXT_FILES behind one call: plug::imxFiles (plug_host.cpp on the unit, a trap in the plus sim guest)
#include "../../source/tapeFx.h"   // the Tape Stop / Start curves, shared with the sample voice and the MK66 synth parts
#include "../../source/mtTuning.h"   // the project tuning (Project Settings, Scala): the same note pitch as the MK66 shim
#include "../SynthVaryRule.h"   // synthvary::g_moduleCpuRule (ABI 1.5 cpu_rules)
#include "plug_cpu_rules.h"     // plug::cpuRulesCopy, cpuRulesFind: the copy and the lookup of the MK66 host (plug_synth.cpp), the same lines
#include "plug_synth_check.h"   // plug::checkSynthDesc, checkSynthExt: the MK66 checkDesc and checkSynth against the slot (finding 12)

#if !defined(PLUS_SYNTH_HARNESS)
#include "plug_imx.h"
#include "cr_section_macros.h"   // __NOINIT: the rule tables sit in SDRAM
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <type_traits>

namespace polysynth
{
namespace plugimx
{
namespace
{
static_assert(kAudioBufferSize == int(ot::audio::kBlock), "one lib block is one engine block");
constexpr uint32_t kLayout = PLUG_SYNTH_LAYOUT(sizeof(ot::audio::SynthVoice), sizeof(ot::audio::SynthParams),
                                               sizeof(ot::audio::SynthNote), sizeof(ot::audio::SynthSlotScratch));

// What one instrument (part) of the engine shares between its voices: the parameters and the slot scratch of the OpenTracker
// interface. Keyed by the instrument's patch (the voices of one instrument share it), made at the first voice call of that patch
struct PartState
{
    const Patch* patch = nullptr;
    bool prepared = false;   // prepare ran for this block (cleared after the instrument's post process)
    bool valid = false;      // params.start holds a block's values
    ot::audio::SynthSlotScratch scratch;
    ot::audio::SynthParams params;
    float bend = 0.f;   // the instrument's pitch bend in semitones (kPitchBendChange), every voice of the part plays it
    uint8_t part = 0;   // the part (MIDI channel) of the instrument's last note on, what the block's Tape run is keyed by
};

struct SlotEngine
{
    const plug_ext_synth* ext = nullptr;
    uint32_t gen = 0;   // bumped by every detach: a voice or a type of an earlier engine in this slot plays nothing
    int typeId = -1;
    void* work = nullptr;
    float tempo = 0.f;
    // PLUG_EXT_CHORD (paraphony): the engine's Chord, Chord Mode and Strum parameters (-1 none) and the last value of its Chord enum
    int8_t chord = -1, mode = -1, strum = -1;
    uint8_t last = 0;
};

// A MIDI Chord step of a part at Para (noteChord, the sequencer): the part's next note on of `note` carries the chord and the strum.
// Keyed by the part's MIDI channel, which the lib hands the voice in event.channel (Synth.cpp setMidiChannel(part), probe C0)
struct PendingChord
{
    int16_t note = -1;   // -1: none
    int16_t chord = 0;   // bits 0-7 the chord, bits 8-14 the strum + 64 (open_synth.cpp noteChord)
};
constexpr int kParts = 3;   // kSynthParts: channels 0..2

// The sequencer's note id and end mode of the send in progress (noteTag, open_synth.cpp gNoteTag / gNoteEnd): 0 outside a send.
// The lib hands the event to the voices inside the send (probe N0), so the voice reads them in onMidiEvent
struct NoteTag
{
    uint16_t id = 0;
    uint8_t end = 0;   // 0 Release, 2 Cut, 3 Fade (the New Note Action of the replaced note)
};
// Fade: 120 ms = 41 blocks of 128 frames at 44.1 kHz, linear in amplitude, Cut is its last block (open_synth.cpp kNnaFadeBlocks)
constexpr uint8_t kNnaFadeBlocks = 41;

// MPE in of the Synth play page (mpeNote, partMpe, partNoteBend, partNotePress: open_synth.cpp gMpeChan, setMpe, noteBend, notePress).
// A voice cannot reach the other voices of its part, so the part keeps the last bend and pressure of each member channel and a counter
// of the notes started on it: the voice of the newest note on a channel follows it (render), an older one is a tail and keeps its values.
// The master channel's pressure (channel 1) goes to every voice of the part through a counter of its own
struct MpePart
{
    float rangeSt = 48.0f / 8192.0f;   // semitones of a raw step of the member bend (48 st: the MPE default)
    float pressAmt = 0.0f;             // 0..1, 0: pressure does nothing
    int16_t bend[17] = {};
    uint8_t press[17] = { 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127 };
    uint8_t owner[17] = {};            // bumped by every note on of the channel
    uint8_t pressSeq[17] = {};         // bumped by every pressure of the channel: a voice takes it once, the master's may come in between
    uint8_t master = 127, masterSeq = 0;
};

// What the sequencer and the pages ask of one part (its MIDI channel 0..2) besides its notes, the IMX twin of the MK66 part state
// (open_synth.cpp tableSt, tableGain, bend range, tapeReq, tapeMode). Plain floats and bytes, written by the main thread or the audio
// callback and read by the voices' render (one aligned store each, no lock)
struct PartCtl
{
    float bendRange = 2.0f;   // semitones of a full pitch bend (+-8192): the lib's own 2, the Synth play page's Bend row (partBendRange)
    float tableSt = 0.0f;     // the Table row's transpose in semitones, on top of the bend (partTable)
    float tableGain = 1.0f;   // the Table row's volume 0..1 (partTable), a factor on the voice gain target
    // Tape Stop / Start (partTape, tapeFx.h): the request waits for a note on of the part or a voice that sounds, the run then moves one
    // block at a time (renderPostProcessAudio)
    uint8_t reqMode = 0;      // tapefx::Mode of the request, kOff: none
    uint8_t reqBlocks = 0;    // blocks the request waits for a note on
    uint8_t mode = 0;         // tapefx::Mode of the run
    uint32_t reqFrames = 0;
    uint32_t total = 0, pos = 0;
};

InstrumentTypeRegistry* g_registry;
// A full pitch bend is this many semitones, the lib's own range for its engines (synthPlayRouter.cpp kLibBendSemis), so the wheel of the
// Synth play page and the Table transpose (tables_run.inc kTableLibBendSemis) move a plugin engine as far as a built-in one
constexpr float kLibBendSemis = 2.0f;
#if defined(PLUS_SYNTH_HARNESS)
// harness only (never in an image): a bit per MidiEvent::Type that reached PlugVoice::onMidiEvent, the probe of what the closed lib forwards
extern "C" uint32_t h_plug_evseen;
uint32_t h_plug_evseen;
extern "C" int h_plug_chan;   // the event.channel of the last note on that reached PlugVoice (-1 none), the part's channel probe
int h_plug_chan = -1;
// the note-off routing probe: note offs that reached a PlugVoice, the ones that found their voice gated on that pitch, note ons, the
// note ons that reused a sounding voice
extern "C" int h_plug_offs, h_plug_offhit, h_plug_ons, h_plug_reused, h_plug_tag;
int h_plug_tag = -1;   // the note id (noteTag) the last note on saw: the lib delivers inside the send when it is the id set around it
int h_plug_offs, h_plug_offhit, h_plug_ons, h_plug_reused;
#endif
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST)
// SRAM_OC on IMX (CPU only): out of the DTC, whose free room the Mini has little of (the old 0x800 .bss cliff is gone since 294b5897,
// synth-open/tools/imx_sram_cliff.py prints the DTC free figure)
__attribute__((section(".data.$RAM3"))) SlotEngine g_slots[kSlots];
__attribute__((section(".data.$RAM3"))) PendingChord g_pending[kParts];   // 12 B, CPU only, with g_slots out of the DTC
__attribute__((section(".data.$RAM3"))) NoteTag g_tag;
__attribute__((section(".data.$RAM3"))) MpePart g_mpe[kParts];   // 279 B, CPU only
__attribute__((section(".data.$RAM3"))) PartCtl g_ctl[kParts] = { PartCtl{}, PartCtl{}, PartCtl{} };   // CPU only, with g_mpe out of the DTC
__attribute__((section(".data.$RAM3"))) uint8_t g_mpeChan;        // the member channel (2..16) of the note on or off being sent, 0 outside
#else
SlotEngine g_slots[kSlots];
PendingChord g_pending[kParts];
NoteTag g_tag;
MpePart g_mpe[kParts];
PartCtl g_ctl[kParts];
uint8_t g_mpeChan;
#endif
// R of the engine for the voice being rendered (the lib renders the voices one after the other in the audio interrupt)
float g_right[kAudioBufferSize];

class PlugVoice;
// The live PlugVoices (made and destroyed by the lib), so a part can ask whether one of them is on: partActive. 24 entries (the lib's pool
// is kSynthMaxVoices 8, a few more may wait to be destroyed), a voice past the end is not listed. CPU only, with g_slots out of the DTC
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST)
__attribute__((section(".data.$RAM3"))) PlugVoice* g_voiceList[24];
#else
PlugVoice* g_voiceList[24];
#endif

// The part states sit in a static pool, never on the heap: stateFor runs in the audio interrupt (onMidiEvent from the sequencer tick,
// renderVoiceAudio), where a malloc can cut into one the main loop is inside (newlib nano has no lock) and a failed one spins in the
// malloc guard. One state per synth part plus one for a patch that still sounds while its part has a new one. A state belongs to a
// slot, the slot's engine generation and a patch. A new key takes a free state or one that no live voice plays (keyHeld)
constexpr int kStates = kParts + 1;
struct StateKey
{
    const Patch* patch;
    uint32_t gen;
    uint8_t slot;   // slot + 1, 0: free
};
struct StatePool
{
    StateKey key[kStates];
    alignas(PartState) unsigned char mem[kStates][sizeof(PartState)];
    uint32_t refused;   // new keys that found every state held (the voice stays silent), read by a debugger or a Renode row
};
static_assert(std::is_trivially_destructible_v<PartState>, "a state is reused in place");
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST)
// SRAM_OC, CPU only (zeroed .bss: every key free at boot), 4 x 1,096 B
__attribute__((section(".bss.$RAM3"))) StatePool g_pool;
#else
StatePool g_pool;
#endif

// ABI 1.5 cpu_rules (plug_abi.h): the rules of the engine in each slot, copied at attach (plug::cpuRulesCopy keeps the entries that pass
// the checks, the engine's own table may sit anywhere in its code), asked by the Patch Vary through synthvary::g_moduleCpuRule. One table
// per slot, 3 x 196 B in SDRAM (not SRAM_OC or the DTC: both are nearly full on the Mini). No initial value and no constructor: a table
// counts only while its slot has an engine, and attach writes it before the engine is registered
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST) && !defined(PLUS_SYNTH_HARNESS)
__NOINIT(EXTERNAL_RAM) plug::CpuRuleTable g_cpu[kSlots];
#else
plug::CpuRuleTable g_cpu[kSlots];
#endif
static_assert(std::is_trivially_default_constructible_v<plug::CpuRuleTable>, "SDRAM: no static constructor");

// synthvary::g_moduleCpuRule: the rules the attached engine of type typeId declares for the parameter `name` (a CAP and a MASK rule of
// the same parameter both count). False = the module has none for it (an engine of ABI 1.4 and older, or a parameter it does not list),
// the host table in SynthVaryRule.h answers
bool moduleCpuRule(int typeId, const char* name, float* cap, uint32_t* mask)
{
    for (int i = 0; i < kSlots; i++)
    {
        const SlotEngine& s = g_slots[i];
        if (!s.ext || s.typeId != typeId) continue;
        return plug::cpuRulesFind(g_cpu[i], s.ext->params, int(s.ext->param_count), name, cap, mask);
    }
    return false;
}

PartState* statePtr(int i) { return std::launder(reinterpret_cast<PartState*>(g_pool.mem[i])); }
bool keyHeld(int i);   // a live voice plays the key (after PlugVoice)

PartState* stateFor(SlotEngine& s, const Patch* patch)
{
    const uint8_t tag = uint8_t(&s - g_slots + 1);
    for (int i = 0; i < kStates; i++)
    {
        const StateKey& k = g_pool.key[i];
        if (k.slot == tag && k.gen == s.gen && k.patch == patch) return statePtr(i);
    }
    int pick = -1;
    for (int i = 0; i < kStates && pick < 0; i++)
        if (!g_pool.key[i].slot) pick = i;
    for (int i = 0; i < kStates && pick < 0; i++)
        if (!keyHeld(i)) pick = i;
    if (pick < 0)
    {
        g_pool.refused++;
        return nullptr;
    }
    g_pool.key[pick] = StateKey{ patch, s.gen, tag };
    PartState* st = new (g_pool.mem[pick]) PartState{};   // placement in the pool, no allocation
    st->patch = patch;
    st->params.engine = s.typeId;
    st->params.count = int(std::min<uint32_t>(s.ext->param_count, uint32_t(ot::audio::kSynthParamMax)));
    for (int i = 0; i < st->params.count; i++) st->params.end[i] = st->params.start[i] = s.ext->params[i].def;
    if (s.ext->slot_reset) s.ext->slot_reset(&st->scratch);
    return st;
}

class PlugVoice final : public InstrumentVoice
{
  public:
    PlugVoice(int slot, uint32_t gen) : slot(slot), gen(gen)
    {
        for (auto*& r : g_voiceList)
            if (!r) { r = this; break; }
#if defined(PLUS_SYNTH_HARNESS)
        for (auto*& r : h_voices)
            if (!r) { r = this; break; }
#endif
    }
    ~PlugVoice() override
    {
        for (auto*& r : g_voiceList)
            if (r == this) r = nullptr;
#if defined(PLUS_SYNTH_HARNESS)
        for (auto*& r : h_voices)
            if (r == this) r = nullptr;
#endif
    }
#if defined(PLUS_SYNTH_HARNESS)
    // the MPE probe (h2_mpe_voice): the sounding voices, as open_synth.cpp's mpevoices poke
    static PlugVoice* h_voices[32];
    int16_t hBend() const { return nbend; }
    uint8_t hNote() const { return note; }
    uint8_t hChan() const { return chan; }
    bool hGate() const { return v.gate; }
    uint8_t hPress() const { return press; }
    bool hOn() const { return on; }
    uint8_t hPart() const { return part; }
    uint16_t hId() const { return id; }
#endif

    void onMidiEvent(const InstrumentVoiceContext& ctx, const MidiEvent& event) override
    {
        SlotEngine* s = engine();
        PartState* st = s ? stateFor(*s, getPatch()) : nullptr;
        if (!st) return;
        tempo(*s, ctx.tempo);
#if defined(PLUS_SYNTH_HARNESS)
        h_plug_evseen |= 1u << unsigned(event.type);
        if (event.type == MidiEvent::Type::kNoteOn) h_plug_chan = event.channel;
        if (event.type == MidiEvent::Type::kNoteOn) h_plug_tag = g_tag.id;
        if (event.type == MidiEvent::Type::kNoteOff || (event.type == MidiEvent::Type::kNoteOn && event.data.note.velocity == 0))
        {
            h_plug_offs++;
            h_plug_offhit += on && v.gate && event.data.note.note == note;
        }
        else if (event.type == MidiEvent::Type::kNoteOn)
        {
            h_plug_ons++;
            h_plug_reused += on;
        }
#endif
        if (event.type == MidiEvent::Type::kPitchBendChange)
        {
            // the lib hands the instrument's bend to its voices: kept per part, so a voice started later plays it too (render takes it)
            const float range = event.channel < kParts ? g_ctl[event.channel].bendRange : kLibBendSemis;   // the part's range, 2 st by default
            st->bend = float(event.data.pitchBendChange.value) * (range * (1.0f / 8192.0f));
            return;
        }
        if (event.type == MidiEvent::Type::kNoteOn && event.data.note.velocity > 0)
        {
            const bool reused = on;
            if (!reused)
            {
                v = ot::audio::SynthVoice{};
                std::memset(v.state, 0, sizeof v.state);
                gain = 0.f;
            }
            ot::audio::SynthNote n;
            n.note = event.data.note.note;
            // The project tuning moves the note's pitch by the key's offset, as the MK66 shim (open_synth.cpp noteOn): PERC and T-Type
            // (0x85) are kits, the note picks the drum, untuned. CHIP reads only the integer note: its offset goes on the bend
            const bool kit = s->typeId == int(InstrumentTypeId::kDrumSynth) || s->typeId == 0x85;
            const float tuneOff = kit ? 0.0f : tuning::synthOffset(n.note);
            n.pitch = float(n.note) + tuneOff;
            tuneSt = s->typeId == int(InstrumentTypeId::kChiptuneSynth) ? tuneOff : 0.0f;
            vel = float(event.data.note.velocity) * (1.0f / 127.0f);
            n.velocity = s->ext->volume_param < 0 ? vel : 1.0f;
            notevel::set(event.data.note.velocity);   // PLUG_EXT_NOTE: the note's own velocity, whatever the engine has for Volume (open_synth.cpp noteOnNow)
            n.reused = reused;
            n.overlap = reused && v.gate;
            // a pending MIDI Chord of the part is for this note on only, any note on of the part clears it (open_synth.cpp noteOn)
            int chord = -1;
            if (event.channel < kParts)
            {
                PendingChord& pc = g_pending[event.channel];
                if (pc.note == n.note) chord = pc.chord;
                pc.note = -1;
            }
            v.slotScratch = &st->scratch;
            id = g_tag.id;
            fadeLeft = 0;
            // MPE: the note takes its member channel's last bend (not on a kit, the note picks the drum) and pressure, the older note of
            // the channel becomes a tail (open_synth.cpp noteOn)
            part = event.channel < kParts ? uint8_t(event.channel) : uint8_t(0);
            st->part = part;
            v.slot = part;   // SynthVoice.slot is the part (plug_abi.h), as on the MK66 (open_synth.cpp noteOnNow)
            PartCtl& ctl = g_ctl[part];
            if (ctl.reqMode)
                tapeBegin(ctl);   // the note of the step takes the run (open_synth.cpp noteOn)
            else
                ctl.mode = tapefx::kOff;   // any other note plays at normal speed
            MpePart& m = g_mpe[part];
            chan = event.channel < kParts && g_mpeChan >= 2 && g_mpeChan <= 16 ? g_mpeChan : uint8_t(0);
            if (chan) owner = ++m.owner[chan];
            nbend = chan && !kit ? m.bend[chan] : int16_t(0);
            press = chan ? m.press[chan] : uint8_t(127);
            masterSeen = m.masterSeq;
            pressSeen = m.pressSeq[chan];
            const float mpeSt = nbend != 0 ? float(nbend) * (m.rangeSt * tuning::tableScale()) : 0.0f;
            v.note = n.note;
            v.gate = true;
            v.fading = false;
            // a new voice starts on the bend, the Table row's transpose and the tape speed, no ramp (open_synth.cpp noteOn)
            if (!reused) v.bend = v.bendStart = st->bend + tuneSt + mpeSt + tapeBendNow(ctl) + ctl.tableSt;
            on = true;
            note = n.note;
            if (chord >= 0 && s->chord >= 0 && s->chord < st->params.count)
                chordNoteOn(*s, *st, n, chord);
            else
                s->ext->note_on(&v, &st->params, &n);
        }
        else if ((event.type == MidiEvent::Type::kNoteOff || event.type == MidiEvent::Type::kNoteOn) && on && v.gate &&
                 event.data.note.note == note && (g_tag.id == 0 || id == 0 || id == g_tag.id) && (g_mpeChan == 0 || chan == g_mpeChan))
        {
            if (chan)
            {
                if (followsChan()) g_mpe[part].press[chan] = 127;   // the finger is up: the channel's next note starts at full level
                chan = 0;   // a tail: it keeps the bend and the level it had
            }
            // a note id ends only the voice its note on started (the lib hands a note off to every voice of the pitch, probe N1). A
            // voice without an id (a live note, a strummed chord note) ends on any note off of its pitch, as before
            v.gate = false;
            s->ext->note_off(&v, &st->params);
            if ((g_tag.end == 2 || g_tag.end == 3) && s->ext->max_voices > 1) fadeLeft = g_tag.end == 2 ? uint8_t(1) : kNnaFadeBlocks;
        }
    }

    void onParamChange(int paramId, Patch::optional_paramvalue_t value) override
    {
        SlotEngine* s = engine();
        PartState* st = s ? stateFor(*s, getPatch()) : nullptr;
        if (!st || !value || paramId < 0 || paramId >= st->params.count) return;
        if (paramId == s->ext->volume_param)
        {
            // The Velocity macro (M7) targets Volume per voice: the lib sends this voice's value, the part's params take the value
            // without the per-voice macros (the voice gain applies the velocity, renderVoiceAudio, as the MK66 shim)
            value = getPatch()->getParamFinalValue(paramId);
            if (!value) return;
        }
        if (st->params.end[paramId] != *value)
        {
            st->params.end[paramId] = *value;
            st->params.serial++;
        }
    }

    void renderVoiceAudio(const InstrumentVoiceContext& ctx, std::optional<AudioBufferStereoRef>, AudioBufferStereoRef out,
                          std::span<AudioBufferRef>) override
    {
        // The part is mono (the stock mixer takes a stereo patch only with aux sends, synth_PolySynth.cpp): the engine adds into L and
        // a scratch R, the voice output is 0.5 (L + R), the fold of the MK66 shim (open_synth.cpp renderAudioBuffer)
        float* l = out[0].data();
        std::fill(l, l + kAudioBufferSize, 0.0f);
        SlotEngine* s = engine();
        PartState* st = s && on ? stateFor(*s, getPatch()) : nullptr;
        if (!st)
        {
            on = false;
            return;
        }
        tempo(*s, ctx.tempo);
        prepare(*s, *st);
        const int volParam = s->ext->volume_param;
        // The MK66 shim's gain rule (open_synth.cpp renderAudioBuffer): clamp(vol * (1 + k * (vel - 1)), min, max) with k the Velocity
        // macro's depth on Volume (open_patch.h velocityAmount: the sum of its modifiers on Volume, 1 by default, makeMetadata).
        // Written as the MK66 does it: vol * vel is the same value in exact maths but not in float (1 LSB at low velocities)
        float target = 1.0f;
        if (volParam >= 0 && volParam < st->params.count)
        {
            const plug_synth_param& p = s->ext->params[volParam];
            target = std::clamp(st->params.end[volParam] * (1.0f + velocityAmount(volParam) * (vel - 1.0f)), p.min, p.max);
        }
        else
        {
            // No Volume (T-Type, PERC): the voice gain is the note velocity and the engine divides it back out per hit (ttype.cpp render
            // g / vLast), as the MK66 shim does (open_synth.cpp renderAudioBuffer: hasVol false, vol 1, velK 1, range 0..1)
            target = std::clamp(1.0f * (1.0f + 1.0f * (vel - 1.0f)), 0.0f, 1.0f);
        }
        PartCtl& ctl = g_ctl[part];
        if (ctl.reqMode) tapeBegin(ctl);   // voices sound and no note on of the step came: the run takes them
        float tapeSt = 0.0f, tapeGain = 1.0f;
        if (ctl.mode != tapefx::kOff)
        {
            const float r = tapefx::ratio(tapefx::Mode(ctl.mode), ctl.pos + tapefx::kBlockFrames, ctl.total);
            tapeSt = tapefx::semitonesFor(r);
            tapeGain = tapefx::gainFor(r);
        }
        target *= tapeGain * ctl.tableGain;   // the level follows the tape speed, the Table row's V is a share of the voice gain
        MpePart& m = g_mpe[part];
        if (m.masterSeq != masterSeen)
        {
            masterSeen = m.masterSeq;
            press = m.master;   // the master channel's pressure: every voice of the part
        }
        if (followsChan())
        {
            if (!kitEngine(*s)) nbend = m.bend[chan];
            if (v.gate && m.pressSeq[chan] != pressSeen)
            {
                pressSeen = m.pressSeq[chan];
                press = m.press[chan];   // only a key that is down follows its pressure, a tail keeps its level
            }
        }
        if (m.pressAmt != 0.0f)
        {
            target *= 1.0f + m.pressAmt * (float(press) * (1.0f / 127.0f) - 1.0f);   // MPE pressure: full at 127, 1 - amount at 0
        }
        const uint8_t nnaLeft = fadeLeft;
        if (nnaLeft)
        {
            // New Note Action Cut / Fade: the gain ramps down block by block, 0 in the last one (Cut is only that block)
            target *= float(nnaLeft - 1) * (1.0f / float(kNnaFadeBlocks));
            fadeLeft = uint8_t(nnaLeft - 1);
        }
        const float g0 = gain;
        const float gInc = (target - g0) * (1.0f / float(kAudioBufferSize));
        gain = target;
        v.bendStart = v.bend;
        v.bend = st->bend + tuneSt + tapeSt + ctl.tableSt;
        if (nbend != 0)
        {
            v.bend += float(nbend) * (m.rangeSt * tuning::tableScale());   // MPE member bend, kept by a tail
        }
        std::fill(g_right, g_right + kAudioBufferSize, 0.0f);
        if (!s->ext->render(&v, &st->params, g0, gInc, l, g_right) || nnaLeft == 1) on = false;
        for (int i = 0; i < kAudioBufferSize; i++) l[i] = 0.5f * (l[i] + g_right[i]);
    }

    void renderPostProcessAudio(const InstrumentVoiceContext&, AudioBufferStereoRef out) override
    {
        SlotEngine* s = engine();
        PartState* st = s ? stateFor(*s, getPatch()) : nullptr;
        if (!st) return;
        prepare(*s, *st);
        if ((s->ext->flags & PLUG_SYNTH_SLOT_FX) && s->ext->slot_post)
        {
            // the slot FX (JU6 chorus) runs on the folded mix in both channels and is folded again
            float* l = out[0].data();
            std::memcpy(g_right, l, sizeof(float) * kAudioBufferSize);
            s->ext->slot_post(slot, &st->scratch, &st->params, l, g_right);
            for (int i = 0; i < kAudioBufferSize; i++) l[i] = 0.5f * (l[i] + g_right[i]);
        }
        tapeAdvance(st->part);
        // the block is done: the next one starts at these values
        std::memcpy(st->params.start, st->params.end, sizeof(float) * size_t(st->params.count));
        st->params.moving = false;
        st->prepared = false;
    }

    bool isActive() override { return on && engine(); }
    // keyHeld: this voice plays the state of the key (its slot, the slot's generation, its patch)
    bool holds(const StateKey& k) const { return k.slot == slot + 1 && k.gen == gen && getPatch() == k.patch; }
    // partActive: a voice of the part that is on, a releasing one included (the same test as isActive)
    bool sounds(int p) const { return on && engine() && int(part) == p; }
    bool handlesNote(note_t n) override { return on && v.gate && note == n; }
    bool handlesAnyNote() override { return on && v.gate; }
    tiny_optional<note_t> getLastNote() override { return on ? tiny_optional<note_t>(note) : tiny_optional<note_t>(); }
    tiny_optional<float> getCurrentNoteVelocity() override { return on ? tiny_optional<float>(vel) : tiny_optional<float>(); }

  public:
    // Tape (partTape): a finished run-down silences the part (its level reached 0 in the last block), a request nobody took in 3 blocks lapses
    // (open_synth.cpp tapeAdvance, idle). Once per part and block, after the voices rendered. Static: the lib calls it on any voice of the part
    static void tapeAdvance(int p);
    // The part's voices stop (the end of a Tape run-down)
    void silence(int p)
    {
        if (int(part) == p) on = false;
    }
    static void tapeBegin(PartCtl& c)
    {
        c.mode = c.reqMode;
        c.total = c.reqFrames;
        c.pos = 0;
        c.reqMode = 0;
        c.reqBlocks = 0;
    }
    // The tape speed at the start of a voice: a voice that starts inside a run-up begins slow (open_synth.cpp tapeBendNow)
    static float tapeBendNow(const PartCtl& c)
    {
        return c.mode == tapefx::kOff ? 0.0f : tapefx::semitonesFor(tapefx::ratio(tapefx::Mode(c.mode), c.pos, c.total));
    }

  private:
    SlotEngine* engine() const { return g_slots[slot].ext && g_slots[slot].gen == gen ? &g_slots[slot] : nullptr; }
    // A MIDI Chord step's note on (open_synth.cpp chordNoteOn): the step's chord is the engine's Chord parameter for this note on only
    // (the engine latches it in note_on, PLUG_EXT_CHORD), a Strum FX the engine's Strum parameter when it has one. Put back right after
    void chordNoteOn(const SlotEngine& s, PartState& st, const ot::audio::SynthNote& n, int chord)
    {
        const int strum = (chord >> 8) - 64;
        const int si = (strum != 0 && s.strum >= 0 && s.strum < st.params.count) ? s.strum : s.chord;
        float& e = st.params.end[s.chord];
        float& b = st.params.start[s.chord];
        float& se = st.params.end[si];
        float& sb = st.params.start[si];
        const float e0 = e, b0 = b, se0 = se, sb0 = sb;
        e = b = float(chord & 0xFF);
        if (si != s.chord) se = sb = float(strum);
        s.ext->note_on(&v, &st.params, &n);
        e = e0;
        b = b0;
        se = se0;
        sb = sb0;
    }
    float velocityAmount(int volParam) const
    {
        const auto& macros = getPatch()->getMetadata().macros;
        constexpr size_t kVel = size_t(Patch::SystemMacroId::kVelocity);
        float k = 0.0f;
        if (kVel < macros.size())
            for (const auto& mod : macros[kVel].modifiers)
                if (mod.paramId && *mod.paramId == volParam) k += mod.amount;
        return k;
    }
    static void tempo(SlotEngine& s, float bpm)
    {
        if (bpm != s.tempo && bpm > 0.f && s.ext->set_tempo)
        {
            s.ext->set_tempo(bpm);
            s.tempo = bpm;
        }
    }
    static void prepare(SlotEngine& s, PartState& st)
    {
        if (st.prepared) return;
        if (!st.valid)
        {
            std::memcpy(st.params.start, st.params.end, sizeof(float) * size_t(st.params.count));
            st.valid = true;
        }
        st.params.moving = std::memcmp(st.params.start, st.params.end, sizeof(float) * size_t(st.params.count)) != 0;
        if (s.ext->prepare) s.ext->prepare(&st.scratch, &st.params);
        st.prepared = true;
    }

    int slot;
    uint32_t gen;
    ot::audio::SynthVoice v{};
    bool on = false;
    note_t note = 0;
    float vel = 1.f, gain = 0.f;
    float tuneSt = 0.f;   // CHIP: the tuning offset of the note, on the bend (the engine reads only the integer note)
    uint16_t id = 0;       // the sequencer's note id of the note on (noteTag), 0: none
    uint8_t fadeLeft = 0;  // New Note Action Cut / Fade: blocks of the ramp to 0 that are left (1: the last one), 0: none
    // MPE in: the part (the note on's MIDI channel), the member channel (0: none or a tail), the channel's note counter at the note on, the
    // master and member pressure counters last taken, the pressure (127: full) and the raw member bend of the voice
    uint8_t part = 0, chan = 0, owner = 0, masterSeen = 0, pressSeen = 0, press = 127;
    int16_t nbend = 0;
    bool followsChan() const { return chan != 0 && g_mpe[part].owner[chan] == owner; }
    static bool kitEngine(const SlotEngine& s) { return s.typeId == int(InstrumentTypeId::kDrumSynth) || s.typeId == 0x85; }
};

#if defined(PLUS_SYNTH_HARNESS)
PlugVoice* PlugVoice::h_voices[32];
#endif

// The voices are made and destroyed by the lib with audio off (Synth::setVoiceCount), so the audio interrupt may walk the list
bool keyHeld(int i)
{
    for (const PlugVoice* v : g_voiceList)
        if (v && v->holds(g_pool.key[i])) return true;
    return false;
}

void PlugVoice::tapeAdvance(int p)
{
    if (p < 0 || p >= kParts) return;
    PartCtl& c = g_ctl[p];
    if (c.reqMode && c.reqBlocks && --c.reqBlocks == 0) c.reqMode = 0;
    if (c.mode == tapefx::kOff) return;
    c.pos += tapefx::kBlockFrames;
    if (c.pos < c.total) return;
    if (c.mode == tapefx::kStop)
        for (PlugVoice* v : g_voiceList)
            if (v) v->silence(p);
    c.mode = tapefx::kOff;
}

class SilentVoice final : public InstrumentVoice
{
  public:
    void onMidiEvent(const InstrumentVoiceContext&, const MidiEvent&) override {}
    void onParamChange(int, Patch::optional_paramvalue_t) override {}
    void renderVoiceAudio(const InstrumentVoiceContext&, std::optional<AudioBufferStereoRef>, AudioBufferStereoRef out,
                          std::span<AudioBufferRef>) override
    {
        std::fill(out[0].begin(), out[0].end(), 0.0f);
        std::fill(out[1].begin(), out[1].end(), 0.0f);
    }
    bool isActive() override { return false; }
    bool handlesNote(note_t) override { return false; }
    bool handlesAnyNote() override { return false; }
    tiny_optional<note_t> getLastNote() override { return {}; }
    tiny_optional<float> getCurrentNoteVelocity() override { return {}; }
};

// The value text of a plugin engine parameter, the MK66 shim's formatValue (open_cold.cpp) for the PLUG_FMT_* formats, character for
// character. No float printf here (the plus sim's guest links nano printf without _printf_float), so the two helpers give printf's
// results by integer means: lround of a float, and "%.Nf" of a float (double(v) * 10^N is exact for N <= 2, ties go to even as printf)
long roundf32(float x)   // std::lround(float): half away from zero
{
    const float a = x < 0.0f ? -x : x;
    long t = long(a);
    if (a - float(t) >= 0.5f) t++;
    return x < 0.0f ? -t : t;
}

int fixedText(char* buf, size_t cap, float v, int decimals, const char* unit)   // snprintf(buf, cap, "%.<decimals>f<unit>", v)
{
    const unsigned long scale = decimals == 2 ? 100u : 10u;   // 32 bit: nano printf has no %llu, the values print below 4e7
    const double x = (v < 0.0f ? -double(v) : double(v)) * double(scale);
    unsigned long i = (unsigned long)x;
    const double frac = x - double(i);
    if (frac > 0.5 || (frac == 0.5 && (i & 1u))) i++;
    return snprintf(buf, cap, "%s%lu.%0*lu%s", std::signbit(v) ? "-" : "", i / scale, decimals, i % scale, unit);
}

// MK66 waveFileShape (open_load.h): ALCO's A File / B File, an index into the card's /Waves list. The IMX host has no wave list (no
// PLUG_EXT_FILES, plug_imx.cpp), the MK66 case of a card without /Waves: the row is not listed and the value reads as with no list
bool waveFileParam(const plug_synth_param& p)
{
    const size_t n = p.name ? std::strlen(p.name) : 0;
    return p.fmt == PLUG_FMT_INT && p.min == 0.0f && p.max == 1024.0f && n > 5 && !std::strcmp(p.name + n - 5, " File");
}

// The value text of a wave file parameter, open_cold.cpp waveLabel: the pinned path (field 101) wins while it is in force for this param and
// value, because it is what the part plays (finding 6), else the list entry u - 1. 0 is the engine's word (enum_names[0], OXIDE "None") or
// "Sine" (ALCO), an index past the end of the list "Missing", a pinned file that is not on the card "? name". Otherwise the file's name without
// its folder and .wav, cut to 20 characters keeping the last 10 behind a ~. param: the parameter's index, -1 for no pin lookup
std::string waveLabel(long u, const char* zero, int param)
{
    constexpr size_t kLabel = 20;
    char path[plug::kWavePathBytes];
    const bool pinned = param >= 0 && u > 0 && u < 4096
                        && plug::imxFiles(plug::kSamplePin, uint32_t(param) << 8 | uint32_t(u) << 20, plug::kSampleLabel, path, sizeof path, nullptr) > 0;
    if (!pinned)
    {
        if (u <= 0) return zero ? zero : "Sine";
        if (plug::imxFiles(plug::kFilesName, uint32_t(u - 1), 0, path, sizeof path, nullptr) < 0) return "Missing";
    }
    const char* base = std::strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = std::strlen(base);
    if (n > 4 && base[n - 4] == '.' && (base[n - 3] | 0x20) == 'w' && (base[n - 2] | 0x20) == 'a' && (base[n - 1] | 0x20) == 'v') n -= 4;
    const bool gone = pinned && plug::imxFiles(plug::kFilesHas, 0, 0, nullptr, 0, path) == 0;
    const size_t limit = gone ? kLabel - 2 : kLabel;
    std::string cut = gone ? "? " : "";
    if (n <= limit) return cut.append(base, n);
    constexpr size_t kTail = 10;
    cut.append(base, limit - kTail - 1);
    cut += '~';
    cut.append(base + n - kTail, kTail);
    return cut;
}

std::string formatValue(const plug_synth_param& d, float v, int param = -1)
{
    char buf[24];
    switch (d.fmt)
    {
        case PLUG_FMT_PCT: snprintf(buf, sizeof(buf), "%ld%%", roundf32(v * 100.0f)); break;
        case PLUG_FMT_PCT_MAX:
        {
            const float m = std::max(d.min < 0.0f ? -d.min : d.min, d.max < 0.0f ? -d.max : d.max);
            snprintf(buf, sizeof(buf), "%ld%%", roundf32(m > 0 ? v / m * 100.0f : 0.0f));
            break;
        }
        case PLUG_FMT_HZ:
            if (v >= 1000.0f)
                fixedText(buf, sizeof(buf), v / 1000.0f, 2, " kHz");
            else
                snprintf(buf, sizeof(buf), "%ld Hz", roundf32(v));
            break;
        case PLUG_FMT_SEC:
            if (v < 1.0f)
                snprintf(buf, sizeof(buf), "%ld ms", roundf32(v * 1000.0f));
            else
                fixedText(buf, sizeof(buf), v, 2, " s");
            break;
        case PLUG_FMT_LFO_HZ: fixedText(buf, sizeof(buf), v, 2, " Hz"); break;
        case PLUG_FMT_ENUM:
        {
            const int idx = std::clamp(int(roundf32(v)), 0, int(d.max));
            return d.enum_names && d.enum_names[idx] ? std::string(d.enum_names[idx]) : std::string();
        }
        case PLUG_FMT_VAL100: snprintf(buf, sizeof(buf), "%ld", roundf32(v * 100.0f)); break;
        case PLUG_FMT_ON_OFF: return v >= 0.5f ? "On" : "Off";
        case PLUG_FMT_SEMI: snprintf(buf, sizeof(buf), "%ld st", roundf32(v)); break;
        case PLUG_FMT_CENTS: snprintf(buf, sizeof(buf), "%ld c", roundf32(v)); break;
        case PLUG_FMT_INT:
            if (waveFileParam(d)) return waveLabel(roundf32(v), d.enum_names ? d.enum_names[0] : nullptr, param);   // the MK66 waveLabel
            snprintf(buf, sizeof(buf), "%ld", roundf32(v));
            break;
        case PLUG_FMT_RATIO: fixedText(buf, sizeof(buf), 0.25f * float(std::clamp(int(roundf32(v)), 0, 47) + 1), 2, ""); break;
        case PLUG_FMT_MS10: fixedText(buf, sizeof(buf), v * 0.1f, 2, " ms"); break;
        case PLUG_FMT_DB: fixedText(buf, sizeof(buf), v, 1, " dB"); break;
        case PLUG_FMT_UNIT: fixedText(buf, sizeof(buf), v, 2, ""); break;
        case PLUG_FMT_PAN:
        {
            const long q = roundf32(v * 100.0f);
            if (q == 0) return "0";
            snprintf(buf, sizeof(buf), "%c%ld", q < 0 ? 'L' : 'R', q < 0 ? -q : q);
            break;
        }
        default: snprintf(buf, sizeof(buf), "%ld", roundf32(v)); break;   // past PLUG_FMT_UNIT: the built-in PERC's only, refused at load
    }
    return buf;
}

// The lib's metadata from the engine's tables (strings copied: the slot's text goes when the slot is loaded again)
void makeMetadata(int slot, uint32_t gen, Patch::Metadata& m)
{
    using Param = Patch::Metadata::Param;
    using Layout = Patch::Metadata::EditorLayout;
    const SlotEngine& s = g_slots[slot];
    if (!s.ext || s.gen != gen) return;
    const plug_ext_synth& x = *s.ext;
    const uint32_t n = std::min<uint32_t>(x.param_count, uint32_t(ot::audio::kSynthParamMax));
    m.params.resize(n);
    for (uint32_t i = 0; i < n; i++)
    {
        const plug_synth_param& p = x.params[i];
        Param& q = m.params[i];
        q.displayName = p.name ? p.name : "";
        q.defaultValue = p.def;
        q.minValue = Patch::paramvalue_short_t(p.min);
        q.maxValue = Patch::paramvalue_short_t(p.max);
        q.editCurve = p.curve < PLUG_CURVE_COUNT ? static_cast<Param::Curve>(p.curve) : Param::Curve::kLinear;
        q.isEnum = p.fmt == PLUG_FMT_ENUM;
        // every parameter prints as on the MK66 (units, scaling, decimals): the engine's own float range and format, not the lib's
        // __fp16 copy of the range
        const plug_synth_param* d = &p;
        q.valueFormatter = [d, slot, gen](const Patch&, Patch::paramvalue_t value) -> std::string
        {
            if (!g_slots[slot].ext || g_slots[slot].gen != gen) return {};
            return formatValue(*d, value, int(d - g_slots[slot].ext->params));   // the index: the pin lookup of a wave file row
        };
    }
    Layout layout;
    for (uint32_t i = 0; i < x.section_count; i++)
    {
        const plug_synth_section& sec = x.sections[i];
        Layout::EditorSection e;
        e.name = sec.name ? sec.name : "";
        e.shortName = sec.short_name ? sec.short_name : e.name;
        for (uint32_t k = 0; k < sec.count; k++)
            if (sec.ids[k] < n) e.elements.push_back({ Layout::EditorElement::Type::kParam, int(sec.ids[k]) });   // the editor hides a wave file row while /Waves is empty
        layout.sections.push_back(std::move(e));
    }
    m.layoutFlat = layout;
    m.layout23 = std::move(layout);
    m.instrumentTypeId = x.type_id;
    m.outputChannels = Patch::Metadata::OutputChannels::kMono;   // see renderVoiceAudio
    m.maxVoices = int(x.max_voices ? x.max_voices : 1);
    const plug_synth_macro* macros = x.macros;
    const uint32_t nm = std::min<uint32_t>(x.macro_count, 6u);
    const int vol = x.volume_param >= 0 && uint32_t(x.volume_param) < n ? int(x.volume_param) : -1;
    m.initDefaultMacros = [macros, nm, n, vol, slot, gen](std::vector<Patch::Metadata::Macro>& out)
    {
        if (!g_slots[slot].ext || g_slots[slot].gen != gen) return;
        for (uint32_t i = 0; i < nm && i < out.size(); i++)
        {
            const plug_synth_macro& mc = macros[i];
            out[i].displayName = mc.name ? mc.name : "";
            out[i].bipolar = mc.bipolar != 0;
            out[i].modifiers.clear();
            for (uint32_t t = 0; t < mc.count && t < 2; t++)
                if (mc.targets[t].param < n) out[i].modifiers.push_back({ int(mc.targets[t].param), mc.targets[t].amount });
        }
        // M7 Velocity on Volume at depth 1, the MK66 default (open_cold.cpp): the user edits the depth on the M7 page, the patch keeps it
        constexpr size_t kVel = size_t(Patch::SystemMacroId::kVelocity);
        if (vol >= 0 && kVel < out.size()) out[kVel].modifiers = { { vol, 1.0f } };
    };
}
}   // namespace

namespace
{
// PLUG_EXT_CHORD: the answer of an attached engine, the checks of plug_synth.cpp checkChord (the IMX loader keeps no text or rw bounds
// of the slot, the pointer is the engine's own): both indices in range and different, Chord an enum or integer from 0 with 68 to 77
// values, Chord Mode an enum, integer or on/off from 0 with Poly and Para. Anything else: the engine plays chords as separate notes
bool chordOk(const plug_ext_chord* c, const plug_ext_synth* x)
{
    if (!c || c->struct_size < offsetof(plug_ext_chord, strum_param)) return false;
    const uint32_t np = std::min<uint32_t>(x->param_count, uint32_t(ot::audio::kSynthParamMax));
    if (c->param_index >= np || c->mode_param >= np || c->param_index == c->mode_param) return false;
    const plug_synth_param& ch = x->params[c->param_index];
    const plug_synth_param& md = x->params[c->mode_param];
    const bool chOk = (ch.fmt == PLUG_FMT_ENUM || ch.fmt == PLUG_FMT_INT) && ch.min == 0.0f &&
                      ch.max >= float(PLUG_CHORD_COUNT_V1 - 1) && ch.max <= float(PLUG_CHORD_COUNT - 1) && ch.max == float(int(ch.max));
    const bool mdOk = (md.fmt == PLUG_FMT_ENUM || md.fmt == PLUG_FMT_INT || md.fmt == PLUG_FMT_ON_OFF) && md.min == 0.0f && md.max >= 1.0f;
    return chOk && mdOk;
}

// The Strum tail of an answer chordOk passed: an integer parameter from -63 to 63, else none (plug_synth.cpp chordStrum)
int8_t chordStrum(const plug_ext_chord* c, const plug_ext_synth* x)
{
    if (c->struct_size < sizeof(plug_ext_chord) || c->strum_param >= x->param_count || c->strum_param >= uint32_t(ot::audio::kSynthParamMax) ||
        c->strum_param == c->param_index || c->strum_param == c->mode_param)
        return -1;
    const plug_synth_param& st = x->params[c->strum_param];
    return st.fmt == PLUG_FMT_INT && st.min == -63.0f && st.max == 63.0f ? int8_t(c->strum_param) : int8_t(-1);
}

void registerSlot(int slot)
{
    const SlotEngine& s = g_slots[slot];
    const uint32_t gen = s.gen;
    auto type = std::make_unique<InstrumentType>();
    type->name = s.ext->name ? s.ext->name : "";
    type->createMetadata = [slot, gen](Patch&, Patch::Metadata& m) { makeMetadata(slot, gen, m); };
    type->createVoice = [slot, gen](int) -> std::unique_ptr<InstrumentVoice>
    {
        if (g_slots[slot].ext && g_slots[slot].gen == gen) return std::make_unique<PlugVoice>(slot, gen);
        return std::make_unique<SilentVoice>();
    };
    g_registry->addInstrumentType(s.typeId, std::move(type));
}
}   // namespace

// A new Synth (one per boot on the unit, the sim's harness can make more) gets the engines that are attached already
void setRegistry(InstrumentTypeRegistry* registry)
{
    g_registry = registry;
    synthvary::g_moduleCpuRule = moduleCpuRule;   // a plain pointer, no static constructor
    for (int slot = 0; slot < kSlots; slot++)
        if (g_slots[slot].ext) registerSlot(slot);
}

void detach(int slot)
{
    if (slot < 0 || slot >= kSlots) return;
    SlotEngine& s = g_slots[slot];
    s.gen++;
    s.ext = nullptr;
    s.typeId = -1;
    s.tempo = 0.f;
    s.chord = s.mode = s.strum = -1;
    s.last = 0;
    ::operator delete(s.work);
    s.work = nullptr;
    for (StateKey& k : g_pool.key)
        if (k.slot == uint8_t(&s - g_slots + 1)) k = StateKey{};
}

int slotType(int slot) { return slot >= 0 && slot < kSlots ? g_slots[slot].typeId : -1; }

int chordInfo(int typeId)
{
    for (const SlotEngine& s : g_slots)
        if (s.ext && s.typeId == typeId && s.chord >= 0)
            return int(uint32_t(uint8_t(s.chord)) | uint32_t(uint8_t(s.mode)) << 8 | uint32_t(uint8_t(s.strum)) << 16 | uint32_t(s.last) << 24);
    return -1;
}

void partBendRange(int part, float semitones)
{
    if (part < 0 || part >= kParts) return;
    g_ctl[part].bendRange = std::clamp(semitones, 0.0f, 24.0f);
}

void partTable(int part, float semis, float gain)
{
    if (part < 0 || part >= kParts) return;
    g_ctl[part].tableSt = semis;
    g_ctl[part].tableGain = std::clamp(gain, 0.0f, 1.0f);
}

void partTape(int part, bool start, uint32_t frames)
{
    if (part < 0 || part >= kParts) return;
    PartCtl& c = g_ctl[part];
    c.reqMode = start ? uint8_t(tapefx::kStart) : uint8_t(tapefx::kStop);
    c.reqFrames = frames < 1 ? 1u : frames;
    c.reqBlocks = 3;
}

bool partActive(int part)
{
    if (part < 0 || part >= kParts) return false;
    for (const PlugVoice* v : g_voiceList)
        if (v && v->sounds(part)) return true;
    return false;
}

bool view(int typeId, const float* values, uint32_t count, int8_t* out, uint32_t n)
{
    if (!values || !out || n == 0 || n > PLUG_VIEW_MAX) return false;
    for (const SlotEngine& s : g_slots)
        if (s.ext && s.typeId == typeId && PLUG_HAS(s.ext, plug_ext_synth, view) && s.ext->view)
        {
            s.ext->view(values, count, out, n);
            return true;
        }
    return false;
}

void noteTag(uint16_t id, uint8_t endMode)
{
    g_tag.id = id;
    g_tag.end = endMode;
}

void mpeNote(uint8_t chan) { g_mpeChan = chan; }

void partMpe(int part, float memberRange, float pressAmount)
{
    if (part < 0 || part >= kParts) return;
    g_mpe[part].rangeSt = std::clamp(memberRange, 0.0f, 96.0f) * (1.0f / 8192.0f);
    g_mpe[part].pressAmt = std::clamp(pressAmount, 0.0f, 1.0f);
}

void partNoteBend(int part, uint8_t chan, int raw)
{
    if (part < 0 || part >= kParts || chan < 2 || chan > 16) return;
    g_mpe[part].bend[chan] = int16_t(std::clamp(raw, -8192, 8191));
}

void partNotePress(int part, uint8_t chan, uint8_t press)
{
    if (part < 0 || part >= kParts || chan < 1 || chan > 16) return;
    if (chan == 1)
    {
        g_mpe[part].master = press;
        g_mpe[part].masterSeq++;
        return;
    }
    g_mpe[part].press[chan] = press;
    g_mpe[part].pressSeq[chan]++;
}

#if defined(PLUS_SYNTH_HARNESS)
// harness only: the part's controls (h2_part_probe, the plugpart poke): 0 voices on, 1 bend range * 100, 2 table transpose * 100, 3 table gain * 100,
// 4 tape run mode, 5 tape position, 6 tape request mode, 7 tape run total, 8 and up the sample slot (smpProbe)
int smpProbe(int part, int f);
int partProbe(int part, int f)
{
    if (part < 0 || part >= kParts) return -1;
    const PartCtl& c = g_ctl[part];
    switch (f)
    {
        case 0: return partActive(part) ? 1 : 0;
        case 1: return int(c.bendRange * 100.0f + 0.5f);
        case 2: return int(c.tableSt * (c.tableSt < 0 ? -100.0f : 100.0f) + 0.5f) * (c.tableSt < 0 ? -1 : 1);
        case 3: return int(c.tableGain * 100.0f + 0.5f);
        case 4: return c.mode;
        case 5: return int(c.pos);
        case 6: return c.reqMode;
        case 7: return int(c.total);
        default: return smpProbe(part, f);
    }
}
// harness only: voice i of the probe (h2_mpe_voice), field f: 0 on, 1 part, 2 note, 3 member channel, 4 gate, 5 raw member bend, 6 pressure, 7 note id
int mpeProbe(int i, int f)
{
    PlugVoice* p = i >= 0 && i < 32 ? PlugVoice::h_voices[i] : nullptr;
    if (!p) return f == 0 ? 0 : -1;
    switch (f)
    {
        case 0: return p->hOn();
        case 1: return p->hPart();
        case 2: return p->hNote();
        case 3: return p->hChan();
        case 4: return p->hGate();
        case 5: return p->hBend();
        case 7: return p->hId();
        default: return p->hPress();
    }
}
#endif

void noteChord(int part, uint8_t note, uint8_t chord, int8_t strum)
{
    if (part < 0 || part >= kParts) return;
    g_pending[part].chord = int16_t(chord | ((std::clamp<int>(strum, -63, 63) + 64) << 8));
    g_pending[part].note = note;
}

namespace
{
// PLUG_EXT_FILES (plug_abi.h, host level 2): the wave files of the card for an engine's service. Only while its service runs (g_inService), as on the
// MK66 (plug_synth.cpp). The card side is plug::imxFiles. A patch of the stock lib has no room for a wave path (the .patch file is the lib's), so a
// wave is named by its index in the list: wave_ref answers "none" and the engine goes by the index, as it does for a patch of the MK66 without a path
bool g_inService;
int32_t filesCount() { return g_inService ? plug::imxFiles(plug::kFilesCount, 0, 0, nullptr, 0, nullptr) : int32_t(PLUG_FILES_E_CONTEXT); }
int32_t filesName(uint32_t index, char* name, uint32_t cap)
{
    return g_inService ? plug::imxFiles(plug::kFilesName, index, 0, name, cap, nullptr) : int32_t(PLUG_FILES_E_CONTEXT);
}
int32_t filesRead(uint32_t index, uint32_t first, int16_t* dst, uint32_t max)
{
    return g_inService ? plug::imxFiles(plug::kFilesRead, index, first, dst, max, nullptr) : int32_t(PLUG_FILES_E_CONTEXT);
}
int32_t filesWaveRef(uint32_t, uint32_t, char*, uint32_t) { return g_inService ? int32_t(PLUG_FILES_E_NONE) : int32_t(PLUG_FILES_E_CONTEXT); }
int32_t filesReadPath(const char* path, uint32_t first, int16_t* dst, uint32_t max)
{
    return g_inService ? plug::imxFiles(plug::kFilesReadPath, 0, first, dst, max, path) : int32_t(PLUG_FILES_E_CONTEXT);
}
int32_t filesNextPath(const char* path, char* out, uint32_t cap)
{
    return g_inService ? plug::imxFiles(plug::kFilesNext, 0, 0, out, cap, path) : int32_t(PLUG_FILES_E_CONTEXT);
}
const plug_ext_files kFiles = { sizeof(plug_ext_files), filesCount, filesName, filesRead, filesWaveRef, filesReadPath, filesNextPath };

// PLUG_EXT_SAMPLE (plug_abi.h): one SDRAM slice per part, the same 3 x 64 KB and cap as the MK66 (plug_synth.cpp). load reads the file the part's
// pin names while `param` still has the pinned value (patch field 101, Synth_auto_imx.inc), else the list entry of the value (the values
// service() was handed) and pins that entry's path, as the MK66 does. get is audio context.
// frames goes to 0 before a new read and is set last, one aligned store each. The card side is plug::imxFiles kSampleLoad / kSampleInfo.
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST) && !defined(PLUS_SYNTH_HARNESS)
#define PSV_SDRAM __NOINIT(EXTERNAL_RAM)
#else
#define PSV_SDRAM
#endif
PSV_SDRAM int16_t g_smpData[kParts][PLUG_SAMPLE_FRAMES];
PSV_SDRAM plug_sample g_smp[kParts];
PSV_SDRAM char g_smpKey[kParts][plug::kWavePathBytes];   // the path (or "#<value>" past the list) the slice holds
PSV_SDRAM int32_t g_smpStatus[kParts];
PSV_SDRAM uint16_t g_smpCalls[kParts];   // sample_slot.h: cache hits since a NONE or CARD answer
PSV_SDRAM int g_svcType;   // the type id of the engine whose service runs (kSampleEngine), set before every service, read only inside one
#undef PSV_SDRAM
bool g_smpUp;
uint32_t g_smpSerial;
const float* g_svcValues;
uint32_t g_svcCount;
const plug_sample kNoSample = {};
int32_t smpLoad(uint32_t part, uint32_t param)
{
    if (!g_inService) return PLUG_FILES_E_CONTEXT;
    if (part >= uint32_t(kParts) || !g_svcValues || param >= g_svcCount) return PLUG_FILES_E_NONE;
    if (!g_smpUp)
    {
        std::memset(g_smp, 0, sizeof g_smp);
        std::memset(g_smpKey, 0, sizeof g_smpKey);
        std::memset(g_smpStatus, 0, sizeof g_smpStatus);
        std::memset(g_smpCalls, 0, sizeof g_smpCalls);
        g_smpUp = true;
    }
    if (g_svcType >= 0) plug::imxFiles(plug::kSampleEngine, uint32_t(g_svcType), 0, nullptr, 0, nullptr);   // field 101 is this engine's
    const int idx = int(g_svcValues[param] + 0.5f);
    char key[plug::kWavePathBytes] = {};
    const uint32_t pin = part | param << 8 | uint32_t(idx) << 20;   // plug_files_imx.h kSamplePin
    const bool byPath = plug::imxFiles(plug::kSamplePin, pin, 0, key, sizeof key, nullptr) > 0;
    if (!byPath && idx > 0 && plug::imxFiles(plug::kFilesName, uint32_t(idx - 1), 0, key, sizeof key, nullptr) < 0) snprintf(key, sizeof key, "#%d", idx);
    const plug::SlotAct act = plug::sampleSlotAct(key, g_smpKey[part], g_smpStatus[part], g_smpCalls[part]);
    if (act == plug::SlotAct::kKeep)
    {   // a patch loaded since with the same file and no pin of its own gets the pin too (the key alone would skip it, finding 8)
        if (!byPath && key[0] && key[0] != '#' && g_smpStatus[part] > 0) plug::imxFiles(plug::kSamplePin, pin, 1, nullptr, 0, key);
        return g_smpStatus[part];
    }
    plug_sample& out = g_smp[part];
    *static_cast<volatile uint32_t*>(&out.frames) = 0;
    if (act == plug::SlotAct::kRetry) plug::imxFiles(plug::kSampleQuiet, 0, 0, nullptr, 0, nullptr);   // a retry fails without the popup
    const int32_t r = idx > 0 ? plug::imxFiles(plug::kSampleLoad, uint32_t(idx - 1), 0, g_smpData[part], PLUG_SAMPLE_FRAMES, byPath ? key : nullptr) : 0;
    if (act == plug::SlotAct::kLoad || r > 0) out.serial = ++g_smpSerial;   // a retry that fails again changes nothing the engine sees
    if (r > 0)
    {
        const uint32_t info = uint32_t(plug::imxFiles(plug::kSampleInfo, 0, 0, nullptr, 0, nullptr));
        out.data = g_smpData[part];
        out.rate = info & 0xFFFFFFu;
        out.base_note = info >> 24;
        std::atomic_signal_fence(std::memory_order_release);   // data, rate and base note are in place before frames says so (finding 9)
        *static_cast<volatile uint32_t*>(&out.frames) = uint32_t(r);
        // the patch keeps the file itself (field 101 on the next save): it plays the same WAV on a card whose list differs
        if (!byPath && key[0] != '#') plug::imxFiles(plug::kSamplePin, pin, 1, nullptr, 0, key);
    }
    std::memcpy(g_smpKey[part], key, sizeof key);
    g_smpStatus[part] = r;
    return r;
}
const plug_sample* smpGet(uint32_t part) { return g_smpUp && part < uint32_t(kParts) ? &g_smp[part] : &kNoSample; }
const plug_ext_sample kSample = { sizeof(plug_ext_sample), smpLoad, smpGet };

// The host the engines see: the loader's host with a query that also offers PLUG_EXT_FILES (the unit's host and the sim guest's answer nothing
// for it). A copy that stays: an engine may keep the pointer
const plug_host* g_hostIn;
#if defined(PLATFORM_IMX) && !defined(UI_SHOT_HOST)
__attribute__((section(".data.$RAM3"))) plug_host g_host;   // CPU only, with g_ctl out of the DTC
#else
plug_host g_host;
#endif
const void* hostQuery(uint32_t id)
{
    if (id == PLUG_EXT_FILES) return &kFiles;
    if (id == PLUG_EXT_SAMPLE) return &kSample;
    return g_hostIn && g_hostIn->query ? g_hostIn->query(id) : nullptr;
}
}   // namespace
#if defined(PLUS_SYNTH_HARNESS)
// harness only, PLUG_EXT_SAMPLE slot of the part: 8 frames, 9 load status, 10 serial, 11 first sample, 12 cache hits since a failed load
int smpProbe(int part, int f)
{
    if (!g_smpUp) return f == 8 || f == 10 ? 0 : -1;
    switch (f)
    {
        case 8: return int(g_smp[part].frames);
        case 9: return g_smpStatus[part];
        case 10: return int(g_smp[part].serial);
        case 11: return g_smp[part].frames ? g_smpData[part][0] : 0;
        case 12: return g_smpCalls[part];
        default: return -1;
    }
}
#endif

int attach(int slot, uint32_t entryAddr, const plug_host* host, const plug::Span* span, int32_t wantType, void (*guard)(bool))
{
    if (host && host->struct_size <= sizeof(plug_host) && host->query)
    {
        // the engines get the loader's host with the files query added (the same struct, level 3: PLUG_HOST_LEVEL)
        g_hostIn = host;
        std::memcpy(&g_host, host, host->struct_size);
        g_host.query = hostQuery;
        host = &g_host;
    }
    if (!g_registry) return -1;
    if (slot < 0 || slot >= kSlots) return -2;
    SlotEngine& s = g_slots[slot];
    if (s.ext || s.work) detach(slot);   // the image's caller detached it already, under the audio lock (Synth::attachCardEngine)
    const plug::Span none{};
    const plug::Span& sp = span ? *span : none;
    const auto entry = reinterpret_cast<plug_entry_fn>(uintptr_t(entryAddr));
    const plug_desc* d = entry ? entry(host, (uint32_t(PLUG_ABI_MAJOR) << 16) | PLUG_ABI_MINOR) : nullptr;
    if (plug::checkSynthDesc(d, sp) != plug::kSynthOk) return -3;
    alignas(8) static uint8_t inst[16];   // a synth engine keeps its state in its own bss, the instance is unused (plug_desc 8 B)
    if (d->instance_size > sizeof inst) return -4;
    std::memset(inst, 0, sizeof inst);
    if (d->init && d->init(inst, host) != 0) return -6;
    const auto* x = static_cast<const plug_ext_synth*>(d->query(PLUG_EXT_SYNTH));
    // every table the editor, the patch files and the voices read, inside the slot, the manifest's type and the work cap (findings 12, 5, R2-17):
    // nothing is registered for a file that says another type, a stock id included
    constexpr plug::SynthLimits kLimits{ kLayout, uint32_t(ot::audio::kSynthParamMax), 10u, plug::kSynthWorkMax, 0u, 8u, 256u };
    const plug::SynthCheck ck = plug::checkSynthExt(x, sp, kLimits, wantType);
    if (ck != plug::kSynthOk) return int(ck);
    if (x->work_bytes)
    {
        s.work = ::operator new(x->work_bytes, std::nothrow);   // at most kSynthWorkMax: the IMX malloc traps on a null (R2-1)
        if (!s.work) return -7;
        std::memset(s.work, 0, x->work_bytes);
        if (x->set_work) x->set_work(s.work, x->work_bytes);
    }
    plug::cpuRulesCopy(g_cpu[slot], x, plug::cpuRulesInSpan(x, sp));
    const auto* c = static_cast<const plug_ext_chord*>(d->query(PLUG_EXT_CHORD));
    if (c && plug::spanInAny(sp, c) && chordOk(c, x))
    {
        s.chord = int8_t(c->param_index);
        s.mode = int8_t(c->mode_param);
        s.strum = chordStrum(c, x);
        s.last = uint8_t(x->params[c->param_index].max);
    }
    // published last, with the caller's guard (the audio interrupt on the unit): the type, then the slot pointer, then the registry entry
    if (guard) guard(true);
    s.typeId = x->type_id;
    s.ext = x;
    registerSlot(slot);
    if (guard) guard(false);
    return x->type_id;
}

uint32_t service(int typeId, uint32_t part, const float* values, uint32_t count)
{
    uint32_t r = 0;
    for (const SlotEngine& s : g_slots)
        if (s.ext && s.typeId == typeId && PLUG_HAS(s.ext, plug_ext_synth, service) && s.ext->service)
        {
            g_inService = true;
            g_svcValues = values;
            g_svcCount = count;
            g_svcType = typeId;
            r = s.ext->service(part, values, count);
            g_inService = false;
            g_svcValues = nullptr;
            break;
        }
    return r;
}

#if !defined(PLUS_SYNTH_HARNESS)
int attachFile(int slot, const uint8_t* file, uint32_t len, int32_t wantType, void (*guard)(bool))
{
    if (slot < 0 || slot >= kSlots) return -2;
    if (g_slots[slot].ext || g_slots[slot].work)
    {   // the voices of the slot's engine stop before its code is overwritten (Synth::attachCardEngine did it already, under the audio lock)
        if (guard) guard(true);
        detach(slot);
        if (guard) guard(false);
    }
    uint32_t entryAddr = 0;
    plug::Span span;
    const plug::Err e = plug::imx::load(file, len, PLUG_KIND_SYNTH, slot, entryAddr, &span);
    if (e != plug::kOk) return -100 - int(e);
    const int r = attach(slot, entryAddr, plug::imx::host(), &span, wantType, guard);
    if (r < 0 && (g_slots[slot].ext || g_slots[slot].work))
    {
        if (guard) guard(true);
        detach(slot);
        if (guard) guard(false);
    }
    return r;
}
#endif

}   // namespace plugimx
}   // namespace polysynth

#endif
