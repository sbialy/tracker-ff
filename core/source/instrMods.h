// Instrument modulators round 1 (M8-gap item 3): note and velocity tracking for the sample instruments onto cutoff, pan, position
// (granular position and wavetable window) and finetune, and three more LFO shapes (Exp up, Exp down, Drunk) for the envelope slots
// other than Amp. Header only: the firmware and synth-open/tools/mods_test.cpp run this same code.
//
// Storage. strInstrument (.pti, 372 B) and project.mt cannot grow, so the state is one project.mtff line per sample instrument that
// differs from the old behaviour (mtff_codec.h):
//   instr.N.drive M     (G4) Drive mode of the overdrive stage: 1 Sin, 2 Fold, 3 Wrap (0 Clip = no line, the stock curve)
//   instr.N.mods <n.cut> <n.pan> <n.pos> <n.fine> <v.cut> <v.pan> <v.pos> <v.fine> <lfo>
// N 1..48, the eight amounts -100..100 (percent, n. = note tracking, v. = velocity tracking), lfo = 2 bits per envelope slot
// (envelopesType, bit 2*slot): 0 the .pti shape, 1 Exp up, 2 Exp down, 3 Drunk. The line is slot-bound (instr.): a stale file parks it.
// An LFO with a new shape keeps a stock fallback in the .pti (Exp up = Saw, Exp down = Rev Saw, Drunk = Random), so a build without
// this line (stock, 2.0.0) plays the nearest stock shape and loads the project byte identical.
//   instr.N.mod.K <type> <dest> <amount> <p1> <p2> <p3> <p4> <p5>   (G10) free routing modulator slot K 1..4, see "free slots" below
#pragma once

#include <stdint.h>

namespace instrmods
{
constexpr int kInstr = 48;    // kSampleInstrumentsCount: MIDI and synth instruments take no tracking
constexpr int kDest = 4;      // cutoff, pan, position, finetune
constexpr int kSlots = 6;     // envMax
constexpr int kAmt = 2 * kDest;
enum Dest : uint8_t { kCut = 0, kPan, kPos, kFine };
enum Var : uint8_t { kVarNone = 0, kVarExpUp, kVarExpDown, kVarDrunk };
constexpr uint8_t kShapeBase = 5;   // the UI shape index of Exp up (lfoShapeCount): 5 Exp up, 6 Exp down, 7 Drunk
// 8 Tri Once, 9 Square Once, 10 Random Once (volshapes round): the stock Triangle, Square or Random shape played once per note. The flag is bit 7
// of the .pti byte lfo[slot].wtSust, which an LFO (loop 1) never reads, so a build without it plays the plain looping shape
constexpr uint8_t kOnceBase = 8;
constexpr uint8_t kShapeAll = 11;
constexpr uint8_t kOnceBit = 0x80;

// ---- free slots (G10, M8 style modulators): 4 typeless slots per sample instrument on top of the 6 fixed .pti envelopes (which stay as they are)
constexpr int kFree = 4;
enum FreeType : uint8_t { kTOff = 0, kTAhd, kTAdsr, kTDrum, kTLfo, kTTrack, kTTrig, kTCount };
constexpr int kTrigTracks = 8;   // G11 Trig env sources: the 8 sample tracks (audioEngine::kVoices), p4 0..7 = track 1..8
constexpr uint32_t kTrigIdle = 0x80000000u;   // G11: the block count of a Trig env that has not fired (past any AHD: its output is 0)
// Destinations. The numbers are the file format (instr.N.mod.K), append only. Mod 1..4 = the amount of another slot (mod of mod): the slots run in order
// 1..4 each block, a slot can move the amount of a LATER slot only (an earlier or its own one is ignored), so there is no cycle
enum FreeDest : uint8_t
{
    kDOff = 0, kDVol, kDPan, kDCut, kDRes, kDFine, kDPos, kDLoopSt, kDLength, kDDelay, kDReverb, kDMod1, kDMod2, kDMod3, kDMod4, kDCount
};
constexpr int kSums = kDMod1 - 1;   // kDVol..kDReverb
enum LfoTrig : uint8_t { kLFree = 0, kLRetrig, kLHold, kLOnce };
struct Slot
{
    uint8_t type;   // FreeType
    uint8_t dest;   // FreeDest
    int8_t amount;  // -100..100 %
    uint8_t p[5];   // AHD: attack hold decay. ADSR: attack decay sustain release. Drum: peak body decay. LFO: shape trigger rate.
                    // Tracking: source (0 note, 1 velocity) low high (128 = 0, 0 = -100 %, 255 = +100 %). Times: p*p/16 ms (0..4,064 ms)
                    // Trig env (G11): attack hold decay source (0..7 = track 1..8), an AHD that fires on every note on of the source track
};
static_assert(sizeof(Slot) == 8, "Slot is 8 B");

struct Store
{
    int8_t amt[kInstr][kAmt];   // [0..3] note tracking, [4..7] velocity tracking
    uint16_t lfo[kInstr];       // 2 bits per envelope slot
    uint8_t drive[kInstr];      // Drive mode 0..3 (driveshape::kClip..kWrap), not a modulator: it rides in this store (one table, one clear, one live copy)
    Slot slot[kInstr][kFree];   // G10 free slots, type 0 = Off
};
constexpr uint8_t kDriveMax = 3;
Store& store();   // the live table (SDRAM, cleared by every project load)

// A tracking amount or a new LFO shape: the instr.N.mods line
inline bool modsAny(const Store& s, int i)
{
    if (s.lfo[i]) return true;
    for (int k = 0; k < kAmt; k++)
        if (s.amt[i][k]) return true;
    return false;
}
inline bool slotOn(const Slot& x) { return x.type != kTOff && x.type < kTCount; }
// A free slot that is not Off (any destination: a slot on Off destination still writes its line, the page will show it)
inline bool freeAny(const Store& s, int i)
{
    for (int k = 0; k < kFree; k++)
        if (s.slot[i][k].type != kTOff) return true;
    return false;
}
inline void clearSlots(Store& s, int i)
{
    for (int k = 0; k < kFree; k++) s.slot[i][k] = Slot{0, 0, 0, {0, 0, 0, 0, 0}};
}
// Anything stored for the instrument: the mods, a Drive mode other than Clip or a free slot
inline bool instrAny(const Store& s, int i)
{
    return s.drive[i] != 0 || modsAny(s, i) || freeAny(s, i);
}
inline void clear(Store& s)
{
    for (int i = 0; i < kInstr; i++)
    {
        for (int k = 0; k < kAmt; k++) s.amt[i][k] = 0;
        s.lfo[i] = 0;
        s.drive[i] = 0;
        clearSlots(s, i);
    }
}
// The store follows the instrument slot (G9, the Drive mode too): a delete or a replaced slot (sample or .pti import, MOD/IT import, recording) clears its
// row, a copy carries the row to the destination slot. A .pti file cannot hold the row (372 B fixed), so an imported .pti starts clean.
inline void clearSlot(Store& s, int i)
{
    if (i < 0 || i >= kInstr) return;
    for (int k = 0; k < kAmt; k++) s.amt[i][k] = 0;
    s.lfo[i] = 0;
    s.drive[i] = 0;
    clearSlots(s, i);
}
inline void clearRange(Store& s, int from, int to)
{
    for (int i = from; i <= to; i++) clearSlot(s, i);
}
inline void copySlot(Store& s, int src, int dst)
{
    if (src < 0 || src >= kInstr || dst < 0 || dst >= kInstr || src == dst) return;
    for (int k = 0; k < kAmt; k++) s.amt[dst][k] = s.amt[src][k];
    s.lfo[dst] = s.lfo[src];
    s.drive[dst] = s.drive[src];
    for (int k = 0; k < kFree; k++) s.slot[dst][k] = s.slot[src][k];
}
// The Drive mode of an instrument, 0 (Clip) for the MIDI and synth instruments
inline uint8_t drive(const Store& s, int instr)
{
    return (instr < 0 || instr >= kInstr) ? 0 : s.drive[instr];
}
inline uint8_t var(const Store& s, int instr, int slot)
{
    return (instr < 0 || instr >= kInstr || slot < 0 || slot >= kSlots) ? 0 : uint8_t((s.lfo[instr] >> (2 * slot)) & 3u);
}
inline void setVar(Store& s, int instr, int slot, uint8_t v)
{
    if (instr < 0 || instr >= kInstr || slot < 0 || slot >= kSlots) return;
    s.lfo[instr] = uint16_t((s.lfo[instr] & ~(3u << (2 * slot))) | (uint32_t(v & 3u) << (2 * slot)));
}
// The stock .pti shape a new shape keeps as its fallback (lfoShapeType: 0 Rev Saw, 1 Saw, 4 Random)
inline uint8_t fallback(uint8_t v)
{
    return v == kVarExpUp ? 1 : (v == kVarExpDown ? 0 : 4);
}
// The shape the instrument editor shows, 0..7, from the .pti shape and the stored variant
inline uint8_t uiShape(uint8_t ptiShape, uint8_t v, uint8_t sust = 0)
{
    if (v) return uint8_t(kShapeBase + v - 1);
    if ((sust & kOnceBit) && ptiShape >= 2 && ptiShape <= 4) return uint8_t(kOnceBase + ptiShape - 2);   // Triangle, Square, Random
    return ptiShape;
}
// The LFO plays once per note: the flag on a Triangle, Square or Random LFO
inline bool isOnce(uint8_t ptiShape, uint8_t sust)
{
    return (sust & kOnceBit) != 0 && ptiShape >= 2 && ptiShape <= 4;
}

// ---- tracking. Sources: note 60 is the pivot (-1 at note 0, +1 at note 120 and above), velocity 127 is the pivot (0 at full
// velocity, -1 at velocity 0): an instrument played at full velocity on C4 sounds as before. Returns the four offsets as a fraction of
// each destination's full range (cutoff 0..1, pan 0..100, position 0..65535 or the wavetable windows, finetune the finetune range)
struct Offsets
{
    float d[kDest];
    bool any;
};
inline Offsets track(const Store& s, int instr, int note, int velocity)
{
    Offsets o{{0.0f, 0.0f, 0.0f, 0.0f}, false};
    if (instr < 0 || instr >= kInstr) return o;
    const int8_t* a = s.amt[instr];
    float sn = float(note - 60) * (1.0f / 60.0f);
    sn = sn > 1.0f ? 1.0f : (sn < -1.0f ? -1.0f : sn);
    const int v = velocity < 0 ? 127 : (velocity > 127 ? 127 : velocity);   // no velocity on the step = full
    const float sv = float(v - 127) * (1.0f / 127.0f);
    for (int k = 0; k < kDest; k++)
    {
        o.d[k] = (float(a[k]) * sn + float(a[kDest + k]) * sv) * 0.01f;
        o.any = o.any || a[k] || a[kDest + k];
    }
    return o;
}

// ---- the new LFO curves on the ramp position x 0..1 of one period (the Saw / Rev Saw segment the fallback shape already times)
inline float expUp(float x) { return x * x * x; }   // slow start, fast rise
inline float expDown(float x)                       // fast fall, slow tail: 1 at x = 0, 0 at x = 1
{
    const float f = 1.0f - x;
    return f * f * f;
}
// Drunk: one random step per period from the last value, at most a quarter of the amount, folded back inside 0..amount. r 0..1
inline float drunkStep(float last, float r, float amount)
{
    const float lo = amount < 0.0f ? amount : 0.0f, hi = amount < 0.0f ? 0.0f : amount;
    float v = last + (r - 0.5f) * 0.5f * amount;
    if (v > hi) v = hi - (v - hi);
    if (v < lo) v = lo + (lo - v);
    return v > hi ? hi : (v < lo ? lo : v);
}

// ---- free slots, the per voice runtime (one per playerEngine, SDRAM). Block rate: the audio engine calls step() once per 128 sample block
// (2.9025 ms at 44.1 kHz) while the voice plays an instrument with a slot on. Outputs: sum[d - 1] for kDVol..kDReverb, the fraction of each
// destination's full range (the round 1 convention: cutoff 0..1, pan, finetune, position, loop points 0..65535, sends 0..100, resonance its range,
// volume a gain factor 1 + sum clamped to 0..2)
constexpr float kBlockMs = 128.0f * 1000.0f / 44100.0f;
struct SlotRt
{
    float out;     // the shape value of the last block (AHD/ADSR/Drum 0..1, LFO -1..1, Tracking -1..1)
    float rel;     // ADSR: the level the release started from
    float phase;   // LFO 0..1
    uint32_t n;    // blocks since the trigger (envelopes) or since the release (ADSR, gate off)
    uint16_t seen; // Trig env: the trigger count of the source track at the last firing
    uint16_t pad;
};
struct Voice
{
    SlotRt s[kFree];
    float sum[kSums];
    float base[kDest];   // the round 1 note and velocity tracking of the note (trackMod at note on)
    uint32_t rnd;        // LFO random state
    uint8_t active;      // a slot is on for the instrument of the last note
    uint8_t gate;        // key held (ADSR)
    uint8_t note;
    uint8_t vel;
    uint16_t touched;    // bit d: destination d had a non zero sum since the note on (restored when the slots go off)
    // Volume LFO shapes the integer envelope kernel does not have (volshapes round), driven once per block from freeModsBlock
    uint8_t ampVar;      // Var of the Amp LFO of the note (kVarExpUp, kVarExpDown, kVarDrunk), 0 = stock
    float ampLevel;      // Drunk: the level (0 = none yet, starts at 0.5)
    float ampAcc;        // Drunk: ms since the last step
    float ampPeriod;     // Drunk: ms per step (the tempo synced LFO period, set where the LFO is calculated)
};
uint16_t* trigCounts();   // G11: note ons per sample track 0..7 (SDRAM, the Trig env sources, wrap, compared for change only)
inline float msOf(uint8_t p) { return float(p) * float(p) * (1.0f / 16.0f); }
inline float lfoHz(uint8_t p)   // 0.05 Hz .. about 79 Hz, a semitone like step: 2 x every 24
{
    float hz = 0.05f;
    int k = p;
    for (; k >= 24; k -= 24) hz *= 2.0f;
    return hz * (1.0f + float(k) * (1.0f / 24.0f));   // linear inside the octave
}
inline uint32_t lcg(uint32_t& r)
{
    r = r * 1664525u + 1013904223u;
    return r;
}
// LFO shapes on the phase x 0..1: 0 Triangle, 1 Sine (parabolic), 2 Ramp up, 3 Ramp down, 4 Square, 5 Random (sample and hold), 6 Exp up, 7 Exp down,
// 8 Drunk (like Random, but each new value is a step from the last one, see drunkStep)
constexpr uint8_t kLfoShapes = 9;
constexpr uint8_t kShapeDrunk = 8;
inline bool sampled(uint8_t shape) { return shape == 5 || shape == kShapeDrunk; }   // a new value per period
// the next value of a sampled LFO, -1..1: Random is a fresh draw, Drunk a step from the last value
inline float nextSampled(uint8_t shape, float last, uint32_t& rnd)
{
    rnd = rnd * 1664525u + 1013904223u;
    const float r = float(int32_t(rnd >> 8) - 0x800000) * (1.0f / 8388608.0f);   // -1..1
    if (shape == 5) return r;
    const float u = drunkStep((last + 1.0f) * 0.5f, (r + 1.0f) * 0.5f, 1.0f);
    return 2.0f * u - 1.0f;
}
inline float lfoShape(uint8_t shape, float x, float held)
{
    switch (shape)
    {
        case 0: return x < 0.5f ? 4.0f * x - 1.0f : 3.0f - 4.0f * x;
        case 1:
        {
            const float t = x < 0.5f ? 2.0f * x : 2.0f * x - 1.0f;
            const float y = 4.0f * t * (1.0f - t);
            return x < 0.5f ? y : -y;
        }
        case 2: return 2.0f * x - 1.0f;
        case 3: return 1.0f - 2.0f * x;
        case 4: return x < 0.5f ? 1.0f : -1.0f;
        case 5: return held;
        case kShapeDrunk: return held;
        case 6: return 2.0f * expUp(x) - 1.0f;
        default: return 2.0f * expDown(x) - 1.0f;
    }
}
// linear segment helper: t ms into a segment of d ms, 0 at the start, 1 at the end (a 0 ms segment is over at once)
inline float seg(float t, float d) { return d <= 0.0f ? 1.0f : (t >= d ? 1.0f : t / d); }
inline float envOut(const Slot& c, SlotRt& r, bool gate)
{
    const float t = float(r.n) * kBlockMs;
    switch (c.type)
    {
        case kTAhd:
        case kTTrig:
        {
            const float a = msOf(c.p[0]), h = msOf(c.p[1]), d = msOf(c.p[2]);
            if (t < a) return seg(t, a);
            if (t < a + h) return 1.0f;
            return 1.0f - seg(t - a - h, d);
        }
        case kTAdsr:
        {
            const float a = msOf(c.p[0]), d = msOf(c.p[1]), sus = float(c.p[2]) * (1.0f / 255.0f), rl = msOf(c.p[3]);
            if (!gate) return r.rel * (1.0f - seg(t, rl));   // n counts from the release
            if (t < a) return seg(t, a);
            return 1.0f - (1.0f - sus) * seg(t - a, d);
        }
        default:   // kTDrum: from 1 to the body level over the peak time, then down to 0 over the decay on a (1 - x)^2 curve
        {
            const float pk = msOf(c.p[0]), body = float(c.p[1]) * (1.0f / 255.0f), d = msOf(c.p[2]);
            if (t < pk) return 1.0f - (1.0f - body) * seg(t, pk);
            const float f = 1.0f - seg(t - pk, d);
            return body * f * f;
        }
    }
}
inline float trackOut(const Slot& c, const Voice& v)
{
    const float src = float(c.p[0] ? v.vel : v.note) * (1.0f / 127.0f);
    const float lo = (float(c.p[1]) - 128.0f) * (1.0f / 127.0f), hi = (float(c.p[2]) - 128.0f) * (1.0f / 127.0f);
    const float o = lo + (hi - lo) * src;
    return o > 1.0f ? 1.0f : (o < -1.0f ? -1.0f : o);
}
inline bool anyOn(const Slot* c)
{
    for (int k = 0; k < kFree; k++)
        if (slotOn(c[k]) && c[k].dest != kDOff && c[k].dest < kDCount) return true;
    return false;
}
// Note on: c = the 4 slots of the instrument (nullptr = a MIDI or synth instrument). velocity < 0 = no velocity on the step = full
// trigs = the trigger counts of the kTrigTracks tracks (Trig env sources), nullptr = none counted (no firing)
inline uint16_t trigOf(const Slot& x, const uint16_t* trigs) { return (trigs != nullptr && x.p[3] < kTrigTracks) ? trigs[x.p[3]] : 0; }
inline void noteOn(const Slot* c, Voice& v, int note, int velocity, const uint16_t* trigs = nullptr)
{
    v.active = c != nullptr && anyOn(c);
    v.gate = 1;
    v.note = uint8_t(note < 0 ? 0 : (note > 127 ? 127 : note));
    v.vel = uint8_t(velocity < 0 || velocity > 127 ? 127 : velocity);
    if (!v.active) return;
    for (int k = 0; k < kFree; k++)
    {
        SlotRt& r = v.s[k];
        r.n = 0;
        r.rel = 0.0f;
        if (c[k].type == kTTrig)
        {   // idle until the source track's next note on (a trigger before this note is not replayed)
            r.seen = trigOf(c[k], trigs);
            r.n = kTrigIdle;
        }
        if (c[k].type == kTLfo)
        {
            const uint8_t trig = c[k].p[1];
            if (trig == kLRetrig || trig == kLOnce) r.phase = 0.0f;
            if (trig == kLHold)   // the free running value at the trigger, held (Random: a new value per trigger)
                r.out = sampled(c[k].p[0] % kLfoShapes) ? nextSampled(c[k].p[0] % kLfoShapes, r.out, v.rnd)
                                                        : lfoShape(c[k].p[0] % kLfoShapes, r.phase, r.out);
        }
    }
}
inline void noteOff(const Slot* c, Voice& v)
{
    if (!v.gate) return;
    v.gate = 0;
    for (int k = 0; c && k < kFree; k++)
        if (c[k].type == kTAdsr)
        {
            v.s[k].rel = v.s[k].out;
            v.s[k].n = 0;
        }
}
// One block: every slot in order 1..4, its value times its amount (plus what earlier slots sent to that amount) into the sum of its destination
// G11 Trig env, before step() each block: a slot whose source track played a note since the last block restarts from 0 (attack), like a
// retriggered AHD. Idle (or decayed) its count stays at kTrigIdle, past the end of any AHD, so step() gives 0 and it never wraps into a false restart
inline void trigCheck(const Slot* c, Voice& v, const uint16_t* trigs)
{
    for (int k = 0; k < kFree; k++)
    {
        const Slot& x = c[k];
        if (x.type != kTTrig || x.p[3] >= kTrigTracks) continue;
        SlotRt& r = v.s[k];
        const uint16_t t = trigs[x.p[3]];
        if (t != r.seen) r.seen = t, r.n = 0;
        else if (r.n > kTrigIdle) r.n = kTrigIdle;
    }
}
inline void step(const Slot* c, Voice& v)
{
    float modAmt[kFree] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (int d = 0; d < kSums; d++) v.sum[d] = 0.0f;
    for (int k = 0; k < kFree; k++)
    {
        const Slot& x = c[k];
        SlotRt& r = v.s[k];
        if (!slotOn(x)) continue;
        float o;
        if (x.type == kTLfo)
        {
            const uint8_t shape = x.p[0] % kLfoShapes, trig = x.p[1];
            if (trig == kLHold)
                o = r.out;   // held since the note on, the phase runs on for the next trigger
            else if (trig == kLOnce && r.n > 0 && r.phase >= 1.0f)
                o = r.out;   // one period played: the end value holds
            else
            {
                o = lfoShape(shape, r.phase >= 1.0f ? 0.0f : r.phase, r.out);
                r.out = o;
            }
            float ph = r.phase + lfoHz(x.p[2]) * kBlockMs * 0.001f;
            if (ph >= 1.0f)
            {
                if (trig == kLOnce)
                    ph = 1.0f;
                else
                {
                    ph -= float(int(ph));
                    if (sampled(shape) && trig != kLHold) r.out = nextSampled(shape, r.out, v.rnd);   // the next random (or drunk) value
                }
            }
            r.phase = ph;
        }
        else if (x.type == kTTrack)
            o = trackOut(x, v);
        else
        {   // AHD, ADSR, Drum and Trig env (trigCheck restarted it)
            o = envOut(x, r, x.type == kTAdsr ? v.gate != 0 : true);
            r.out = o;
        }
        r.n++;
        float a = float(x.amount) * 0.01f + modAmt[k];
        a = a > 1.0f ? 1.0f : (a < -1.0f ? -1.0f : a);
        const float val = o * a;
        const uint8_t d = x.dest;
        if (d >= kDMod1 && d <= kDMod4)
        {
            const int t = d - kDMod1;
            if (t > k) modAmt[t] += val;   // a later slot only: mod of mod by slot order
        }
        else if (d != kDOff && d < kDMod1)
            v.sum[d - 1] += val;
    }
    for (int d = 0; d < kSums; d++)
        if (v.sum[d] != 0.0f) v.touched = uint16_t(v.touched | (1u << (d + 1)));
}
inline float volMul(float s)
{
    const float m = 1.0f + s;
    return m < 0.0f ? 0.0f : (m > 2.0f ? 2.0f : m);
}
// a 0..65535 point moved by the fraction s of the full range, kept inside lo..hi
inline uint16_t movePoint(uint16_t p, float s, int lo, int hi)
{
    int v = int(p) + int(s * 65535.0f);
    if (v > hi) v = hi;
    if (v < lo) v = lo;
    return uint16_t(v < 0 ? 0 : (v > 65535 ? 65535 : v));
}
}   // namespace instrmods
