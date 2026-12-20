// Synth.cpp, included where this block was: the engine param and macro destinations of the Synth Automation on Tracker+ and Mini (parity
// round R2). The stock engines run in Polyend's closed synth library, so a slot reaches them only through its public patch API: once per audio
// block partauto::tick hands the slot outputs here (autoDrive), which writes base + offset with Patch::setParamValue (engine params) and
// Patch::setMacroValue (M1..M6), the values that differ only, as the Patch FX does (Synth_patchfx_imx.inc). The base is what the part had
// before a slot drove it: a write by anyone else (editor, Patch FX, Morph, a load) is taken as the new base. Plugin engines get the same
// values through the same patch (PlugSynthVoice). The original Tracker computes the same sum in OpenPatch::effective (open_synth.cpp).
// The slots are stored as on the original Tracker: .patch field 64 (open_patchio.cpp writeMod, version 1, 2 with a part destination),
// appended to the file the library wrote, read back after the library loaded it.
#if defined(FEATURE_PART_AUTO) && !defined(FEATURE_SYNTH_OPEN)
#include "partAuto.h"
#include "autoDriveKey.h"
#include "../../synth-open/plug_files_imx.h" // plug::imxWavePin: the sample slot pin of field 101
#include "../../synth-open/wave_pin_codec.h" // field 101 into and out of a pin, the other references kept

namespace
{
using polysynth::open::kModMacros;
using polysynth::open::kModPickMacro;
using polysynth::open::kModPickPart;
using polysynth::open::kModSlots;
using polysynth::open::ModKind;
using polysynth::open::ModSlot;
using polysynth::open::ModType;

// Per part, audio interrupt side: the params and macros the slots drive, their bases and the bits written last (a value that differs from
// it was written by someone else and becomes the base)
// A Drive names at most kModSlots params, and up to 3 more entries hold let-go slewed params while they settle back to their base (ACD:
// Note Track, LFO Amt, Env Amt)
constexpr int kAutoEntries = kModSlots + 3;

struct AutoDriveState
{
    AutoDriveKey key;              // the patch the state belongs to: a load or an engine change replaces it (pointer and setPatch generation), the state starts over
    const polysynth::Patch* patch;
    uint8_t n;
    uint8_t hold;                  // a save is on: the bases are in the patch, nothing is driven
    uint8_t macroMask;             // driven last block, or let go and still settling to the knob
    int16_t id[kAutoEntries];
    uint8_t unset[kAutoEntries];   // the base was the param default (no value): written back as none
    float base[kAutoEntries];
    uint32_t last[kAutoEntries];
    uint32_t macroLast[kModMacros]; // the knob value written last
};
NOINIT_PLAIN(AutoDriveState);
__NOINIT(EXTERNAL_RAM) AutoDriveState s_drive[kSynthParts];
__NOINIT(EXTERNAL_RAM) uint32_t s_patchGen[kSynthParts]; // counted by every setPatch (Synth::autoPatchSwapped), read by the audio interrupt, zeroed by autoBoot (SDRAM: the Mini has 40 B of SRAM_DTC left)
NOINIT_PLAIN(plug::WaveRefs);
__NOINIT(EXTERNAL_RAM) plug::WaveRefs s_refs[kSynthParts];   // field 101 of the patch each part read last (wave_pin_codec.h refsKeep)
Synth* s_autoSynth = nullptr;

// The MK66 name rules of open_mod.h (isWaveParam, modNameIs), copied: open_mod.h is the open synth stack's header and not built here, and
// moving them to a shared header changes the original Tracker's code layout (its release image must stay byte identical)
bool autoIsWaveParam(const char* name)
{
    static const char* const kWords[] = { "shape", "wave", "pos", "pw", "timbre", "morph", "table", "duty", "xmod", "ymod" };
    auto alnum = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; };
    for (const char* w = name; w && *w;)
    {
        while (*w && !alnum(*w))
            w++;
        const char* e = w;
        while (alnum(*e))
            e++;
        if (e > w)
        {
            for (const char* k : kWords)
            {
                int i = 0;
                while (k[i] && w + i < e && lower(w[i]) == k[i])
                    i++;
                if (!k[i])
                    return true;
            }
        }
        w = e;
    }
    return false;
}

inline bool autoNameIs(const char* a, const char* stored)
{
    return a && strncmp(a, stored, polysynth::open::kModNameMax) == 0;
}

inline uint32_t autoBits(float v)
{
    uint32_t b;
    memcpy(&b, &v, sizeof(b));
    return b;
}

// The lib's macro knob range: unipolar 0..kMaxMacroValue, bipolar -kMaxMacroValue..kMaxMacroValue (the knob's -1..1 of the MK66)
constexpr float kAutoMacroSpan = polysynth::Patch::kMaxMacroValue;

// The closed lib's VAP and WTFM filters take a Note Track change at once (Cutoff they smooth). A drop in one block that lands the
// tracked cutoff of a high note on the filter's low floor blows it up for tens of ms (peaks 20 times full scale on note 84, 240 on note
// 96, S&H shape). The size of the drop alone does not decide it: a 3.0 drop at Cutoff 1280 is clean, a 1.0 drop at Cutoff 320 is not
// quite. A Note Track of a built-in engine that a slot drives, a driven macro moves or a let-go puts back moves at most this much per
// block, so a step takes up to 16 blocks (46 ms) over the -2..2 range, up and down alike
constexpr float kAutoNoteTrackStep = 0.25f;

// The closed lib's FAT, VAP and WTFM filters also take a change of a bipolar modulation depth (FAT filter LFO Amt and Env Amt, VAP and
// WTFM Env Amt, -1..1) at once. The depth is 10 x sqrt(|a|) octaves, so a step out of 0 or across 0 drops the modulated cutoff by
// several octaves in one block and blows the filter up the same way (FAT S&H on macro M3 Motion: peaks 1,000 times full scale). They
// move at most this much per block: 0.02 is clean, 0.05 is not (a full -1..1 step takes 100 blocks, 290 ms)
constexpr float kAutoDepthStep = 0.02f;

// How far param q of the part's engine may move per block when automation writes it, 0 if as far as it likes. Built-in engines only
// (plugin engines are open code with their own clamps): a Note Track, a bipolar Env Amt or LFO Amt
inline float autoSlewStep(const Synth* s, int part, const polysynth::Patch::Metadata::Param& q)
{
    if (s->plugPart(part))
    {
        return 0.0f;
    }
    const char* name = q.displayName.c_str();
    if (autoNameIs(name, "Note Track"))
    {
        return kAutoNoteTrackStep;
    }
    return float(q.minValue) < 0.0f && (autoNameIs(name, "Env Amt") || autoNameIs(name, "LFO Amt")) ? kAutoDepthStep : 0.0f;
}

inline float autoToward(float now, float v, float step)
{
    return std::clamp(v, now - step, now + step);
}

// How many slew steps macro m moves its slewed params over its knob range, 0 if no modifier of the macro targets one (a user can add a
// Note Track in the macro editor, FAT M3 Motion reaches the filter LFO Amt). A knob change of dv moves them dv / kAutoMacroSpan times this
float autoMacroNoteTrack(const Synth* s, int part, const polysynth::Patch::Metadata& md, int m)
{
    if (size_t(m) >= md.macros.size() || s->plugPart(part))
    {
        return 0.0f;
    }
    float span = 0.0f;
    for (const auto& f : md.macros[size_t(m)].modifiers)
    {
        if (f.paramId && *f.paramId >= 0 && size_t(*f.paramId) < md.params.size())
        {
            const auto& q = md.params[size_t(*f.paramId)];
            const float step = autoSlewStep(s, part, q);
            if (step > 0.0f)
            {
                span += std::fabs(f.amount) * (float(q.maxValue) - float(q.minValue)) / step;
            }
        }
    }
    return span;
}

// The macro value to write this block on the way to want: a step that moves each slewed param by at most its own step
float autoMacroToward(const polysynth::Patch& p, int m, float span, float want)
{
    const auto held = p.getMacroValue(m);
    if (span <= 0.0f || !held)
    {
        return want;
    }
    const float dv = kAutoMacroSpan / span;
    return std::clamp(want, *held - dv, *held + dv);
}

// Param i of the metadata may be driven: as the MK66 modEligible, a number with a range, never an enum or a switch, and named
bool autoEligible(const polysynth::Patch::Metadata::Param& q)
{
    return !q.isEnum && float(q.minValue) != float(q.maxValue) && !q.displayName.empty();
}

int autoOccurrence(const polysynth::Patch::Metadata& md, int i)
{
    int n = 0;
    for (int k = 0; k < i; k++)
    {
        n += autoNameIs(md.params[size_t(k)].displayName.c_str(), md.params[size_t(i)].displayName.c_str());
    }
    return n;
}

// Field 64 codec, byte for byte the MK66 one (synth-open/open_patchio.cpp writeMod / decodeMod)
struct AutoWriter
{
    uint8_t* p;
    uint8_t* end;
    bool ok = true;
    void byte(uint8_t b)
    {
        if (p < end)
            *p++ = b;
        else
            ok = false;
    }
    void varint(uint64_t v)
    {
        while (v >= 0x80)
        {
            byte(uint8_t(v | 0x80));
            v >>= 7;
        }
        byte(uint8_t(v));
    }
    void tag(uint32_t f, uint8_t wt) { varint((uint64_t(f) << 3) | wt); }
    void bytes(const void* d, size_t n)
    {
        for (size_t i = 0; i < n; i++)
            byte(static_cast<const uint8_t*>(d)[i]);
    }
    void sub(uint32_t f, const AutoWriter& s, const uint8_t* start)
    {
        tag(f, 2);
        varint(size_t(s.p - start));
        bytes(start, size_t(s.p - start));
    }
};

struct AutoReader
{
    const uint8_t* p;
    const uint8_t* end;
    bool varint(uint64_t& v)
    {
        v = 0;
        for (int sh = 0; sh < 64 && p < end; sh += 7)
        {
            const uint8_t b = *p++;
            v |= uint64_t(b & 0x7F) << sh;
            if (!(b & 0x80))
                return true;
        }
        return false;
    }
    bool tag(uint32_t& f, uint8_t& wt)
    {
        uint64_t v;
        if (!varint(v))
            return false;
        f = uint32_t(v >> 3);
        wt = uint8_t(v & 7);
        return true;
    }
    bool len(AutoReader& s)
    {
        uint64_t n;
        if (!varint(n) || n > uint64_t(end - p))
            return false;
        s = { p, p + n };
        p += n;
        return true;
    }
    bool skip(uint8_t wt)
    {
        uint64_t v;
        AutoReader s;
        switch (wt)
        {
            case 0: return varint(v);
            case 1: return (end - p >= 8) ? (p += 8, true) : false;
            case 2: return len(s);
            case 5: return (end - p >= 4) ? (p += 4, true) : false;
            default: return false;
        }
    }
};

size_t autoEncode(const ModSlot* mod, uint8_t* out, size_t cap)
{
    int last = -1;
    uint8_t version = 1;
    for (int i = 0; i < kModSlots; i++)
    {
        if (mod[i].type != ModType::kOff)
        {
            last = i;
            version = std::max<uint8_t>(version, mod[i].kind == ModKind::kPart ? 2 : 1);
            version = polysynth::open::modNeedsV3(mod[i]) ? 3 : version;
        }
    }
    if (last < 0)
    {
        return 0;
    }
    uint8_t buf[polysynth::open::kModBlockMax];
    AutoWriter b{ buf, buf + sizeof(buf) };
    b.tag(1, 0);
    b.byte(version);
    for (int i = 0; i <= last; i++)
    {
        const ModSlot& m = mod[i];
        uint8_t sb[64];
        AutoWriter s{ sb, sb + sizeof(sb) };
        if (m.type != ModType::kOff)
        {
            auto put = [&](uint32_t field, uint32_t v)
            {
                if (v)
                {
                    s.tag(field, 0);
                    s.varint(v);
                }
            };
            put(1, uint32_t(m.type));
            put(2, uint32_t(m.kind));
            put(3, uint32_t(m.index > 0 ? m.index : 0));
            const size_t n = strnlen(m.name, polysynth::open::kModNameMax);
            if (n)
            {
                s.tag(4, 2);
                s.varint(n);
                s.bytes(m.name, n);
            }
            put(5, m.nth);
            put(6, uint32_t((int32_t(m.amount) << 1) ^ (int32_t(m.amount) >> 31))); // zigzag
            put(7, m.shape);
            put(8, m.speed);
            put(9, m.attack);
            put(10, m.decay);
            put(11, m.sustain);
            put(12, m.release);
            put(13, m.type == ModType::kLfo ? m.trig : 0);
        }
        b.ok = b.ok && s.ok;
        b.sub(2, s, sb);
    }
    AutoWriter w{ out, out + cap };
    w.sub(polysynth::open::kModField, b, buf);
    return (b.ok && w.ok) ? size_t(w.p - out) : 0;
}

// 1 decoded, 0 malformed (automation Off), 2 a later version (Off here, kept as read by the MK66 only)
int autoDecode(AutoReader r, ModSlot* out)
{
    ModSlot tmp[kModSlots];
    int n = 0;
    uint64_t version = 0;
    uint32_t f;
    uint8_t wt;
    while (r.p < r.end)
    {
        AutoReader s;
        uint64_t v;
        if (!r.tag(f, wt))
            return 0;
        if (f == 1 && wt == 0)
        {
            if (!r.varint(version))
                return 0;
        }
        else if (f == 2 && wt == 2)
        {
            if (!r.len(s))
                return 0;
            if (n >= kModSlots)
                continue;
            ModSlot m; // every absent field is zero (open_patchio.cpp modZero)
            m.shape = m.speed = 0;
            m.index = 0;
            m.amount = 0;
            m.sustain = 0;
            m.attack = m.decay = m.release = 0;
            while (s.p < s.end)
            {
                if (!s.tag(f, wt))
                    return 0;
                if (f == 4 && wt == 2)
                {
                    AutoReader t;
                    if (!s.len(t))
                        return 0;
                    const int len = std::min<int>(int(t.end - t.p), polysynth::open::kModNameMax);
                    memcpy(m.name, t.p, size_t(len));
                    m.name[len] = 0;
                    continue;
                }
                if (wt != 0)
                {
                    if (!s.skip(wt))
                        return 0;
                    continue;
                }
                if (!s.varint(v))
                    return 0;
                const uint32_t c = uint32_t(std::min<uint64_t>(v, 0xFFFFu));
                switch (f)
                {
                    case 1: m.type = ModType(std::min<uint32_t>(c, 0xFF)); break;
                    case 2: m.kind = ModKind(std::min<uint32_t>(c, 0xFF)); break;
                    case 3: m.index = int16_t(std::min<uint32_t>(c, 0x7FFF)); break;
                    case 5: m.nth = uint8_t(std::min<uint32_t>(c, 0xFF)); break;
                    case 6:
                    {
                        const int64_t a = int64_t(v >> 1) ^ -int64_t(v & 1);
                        m.amount = int8_t(std::clamp<int64_t>(a, -polysynth::open::kModAmountMax, polysynth::open::kModAmountMax));
                        break;
                    }
                    case 7: m.shape = uint8_t(std::min<uint32_t>(c, 0xFF)); break;
                    case 8: m.speed = uint8_t(std::min<uint32_t>(c, 0xFF)); break;
                    case 9: m.attack = uint16_t(c); break;
                    case 10: m.decay = uint16_t(c); break;
                    case 11: m.sustain = uint8_t(std::min<uint32_t>(c, 0xFF)); break;
                    case 12: m.release = uint16_t(c); break;
                    case 13: m.trig = uint8_t(std::min<uint32_t>(c, 0xFF)); break;
                    default: break;
                }
            }
            tmp[n++] = m;
        }
        else if (!r.skip(wt))
        {
            return 0;
        }
    }
    if (version > 3)
        return 2;
    for (int i = 0; i < kModSlots; i++)
        out[i] = i < n ? tmp[i] : ModSlot{};
    return 1;
}

// The range checks of open_mod.h modSanitize
void autoSanitize(ModSlot& s)
{
    const ModSlot d;
    if (uint8_t(s.type) >= polysynth::open::kModTypes)
    {
        s = d;
        return;
    }
    if (uint8_t(s.kind) > uint8_t(ModKind::kPart))
        s.type = ModType::kOff;
    if (s.shape >= polysynth::open::kLfoShapes)
        s.shape = d.shape;
    if (s.speed >= polysynth::open::kLfoSpeeds)
        s.speed = d.speed;
    if (s.trig > polysynth::open::kModTrigMax)
        s.trig = d.trig;
    if (s.sustain > 100)
        s.sustain = 100;
    s.attack = uint16_t(polysynth::open::modStepToTime(polysynth::open::modTimeToStep(s.attack)));
    s.decay = uint16_t(polysynth::open::modStepToTime(polysynth::open::modTimeToStep(s.decay)));
    s.release = uint16_t(polysynth::open::modStepToTime(polysynth::open::modTimeToStep(s.release)));
    s.name[polysynth::open::kModNameMax] = 0;
}

std::string autoPatchPath(const char* folder, const std::string& name)
{
    return fmt::format("{}/{}.patch", folder, name);
}
} // namespace

// Audio interrupt: one block of the part's engine param and macro slots (partauto::tick). True while a let-go Note Track or macro still
// settles to its base: partauto::tick calls again next block
AUDIO_CORE_RAM_COLD bool Synth::autoDrive(int part, const partauto::Drive& d)
{
    Synth* const s = s_autoSynth;
    if (s == nullptr || part < 0 || part >= kSynthParts)
    {
        return false;
    }
    AutoDriveState& st = s_drive[part];
    polysynth::Patch* const p = s->parts[part].missing ? nullptr : s->parts[part].patch.get();
    if (!st.key.owns(p, s_patchGen[part]))
    {
        st = {}; // another patch, or the same object loaded again: its values are its own bases
        st.patch = p;
        st.key.take(p, s_patchGen[part]);
    }
    if (p == nullptr || st.hold)
    {
        return false;
    }
    bool settling = false;
    const auto& md = p->getMetadata();
    const int count = int(md.params.size());
    // params the slots let go of: the base goes back unless someone else wrote the param meanwhile, a Note Track by the same slew
    for (int i = 0; i < st.n;)
    {
        if (st.id[i] < 0 || st.id[i] >= count)
        {   // an id this patch has no param for (state of another patch that outlived it): dropped, never indexed
            st.n--;
            st.id[i] = st.id[st.n];
            st.unset[i] = st.unset[st.n];
            st.base[i] = st.base[st.n];
            st.last[i] = st.last[st.n];
            continue;
        }
        bool still = false;
        for (int k = 0; k < d.nParam; k++)
            still = still || d.param[k] == st.id[i];
        if (still)
        {
            i++;
            continue;
        }
        const auto cur = p->getParamValue(st.id[i]);
        if (cur && autoBits(*cur) == st.last[i])
        {
            const auto& q = md.params[size_t(st.id[i])];
            const float want = st.unset[i] ? (q.defaultValue ? float(*q.defaultValue) : float(q.minValue)) : st.base[i];
            const float step = autoSlewStep(s, part, q);
            if (step > 0.0f && std::fabs(want - *cur) > step)
            {
                p->setParamValue(st.id[i], autoToward(*cur, want, step), polysynth::Patch::ParamChangeSource::kKnob);
                const auto got = p->getParamValue(st.id[i]);
                st.last[i] = got ? autoBits(*got) : autoBits(autoToward(*cur, want, step));
                settling = true;
                i++; // kept: the next block goes on from here, or a slot that drives it again finds its base
                continue;
            }
            p->setParamValue(st.id[i], st.unset[i] ? polysynth::Patch::optional_paramvalue_t{} : polysynth::Patch::optional_paramvalue_t{ st.base[i] },
                             polysynth::Patch::ParamChangeSource::kKnob);
        }
        st.n--;
        st.id[i] = st.id[st.n];
        st.unset[i] = st.unset[st.n];
        st.base[i] = st.base[st.n];
        st.last[i] = st.last[st.n];
    }
    for (int k = 0; k < d.nParam; k++)
    {
        const int id = d.param[k];
        if (id < 0 || id >= count)
            continue;
        const auto& q = md.params[size_t(id)];
        const float lo = float(q.minValue);
        const float hi = float(q.maxValue);
        const auto cur = p->getParamValue(id);
        const float now = cur ? *cur : (q.defaultValue ? *q.defaultValue : lo);
        int i = 0;
        while (i < st.n && st.id[i] != id)
            i++;
        if (i == st.n)
        {
            if (st.n == kAutoEntries)
                continue; // cannot happen: kModSlots driven params plus the settling slewed params (ACD has 3, the most)
            st.id[i] = int16_t(id);
            st.n++;
            st.base[i] = now;
            st.unset[i] = !cur;
        }
        else if (!cur || autoBits(*cur) != st.last[i])
        {
            st.base[i] = now; // written by someone else: the new base
            st.unset[i] = !cur;
        }
        float v = std::clamp(st.base[i] + d.add[k] * (hi - lo), lo, hi);
        const float step = autoSlewStep(s, part, q);
        if (step > 0.0f)
        {
            v = autoToward(now, v, step);
        }
        if (!cur || autoBits(*cur) != autoBits(v))
        {
            p->setParamValue(id, v, polysynth::Patch::ParamChangeSource::kKnob);
            const auto got = p->getParamValue(id); // what the lib keeps (it may round): the bits a later block compares with
            st.last[i] = got ? autoBits(*got) : autoBits(v);
        }
        else
        {
            st.last[i] = autoBits(v);
        }
    }
    // macros M1..M6: the knob position plus the offset, as far as the knob goes (OpenPatch::effective: unipolar cc / 127, bipolar (cc - 63) / 64).
    // The knob is the part's stored CC (SynthPartSettings::macroValue, what the Macros page edits and sends): the lib keeps its own macro
    // state from that CC, so the base is never read back from the lib
    const SynthPartSettings& set = mtProject.values.synthPart[part];
    for (int m = 0; m < kModMacros; m++)
    {
        const uint8_t bit = uint8_t(1u << m);
        const bool bipolar = size_t(m) < md.macros.size() && md.macros[size_t(m)].bipolar;
        const float cc = float(set.macroValue[m]);
        const float knob = bipolar ? (cc - 63.0f) * (1.0f / 64.0f) : cc * (1.0f / 127.0f);
        const float nt = (d.macroMask | st.macroMask) & bit ? autoMacroNoteTrack(s, part, md, m) : 0.0f;
        if (!(d.macroMask & bit))
        {
            if (st.macroMask & bit)
            {
                // the knob's own value again, a macro that moves a Note Track by the same slew
                const float want = knob * kAutoMacroSpan;
                const float v = autoMacroToward(*p, m, nt, want);
                p->setMacroValue(m, v, std::nullopt);
                st.macroLast[m] = autoBits(v);
                if (autoBits(v) != autoBits(want))
                {
                    settling = true;
                    continue; // bit kept: the next block goes on, or a slot that drives it again starts from here
                }
            }
            st.macroMask = uint8_t(st.macroMask & ~bit);
            continue;
        }
        const float v = autoMacroToward(*p, m, nt, std::clamp(knob + d.macroAdd[m], bipolar ? -1.0f : 0.0f, 1.0f) * kAutoMacroSpan);
        if (!(st.macroMask & bit) || autoBits(v) != st.macroLast[m])
        {
            p->setMacroValue(m, v, std::nullopt);
            st.macroLast[m] = autoBits(v);
        }
        st.macroMask = uint8_t(st.macroMask | bit);
    }
    return settling;
}

// Main thread: while a save of the part's patch runs, the patch holds the bases (the file gets them, never a modulated value)
void Synth::autoHold(int part, bool hold)
{
    if (part < 0 || part >= kSynthParts)
    {
        return;
    }
    DISABLE_AUDIO_INTERRUPTS();
    AutoDriveState& st = s_drive[part];
    polysynth::Patch* const p = parts[part].patch.get();
    if (!st.key.owns(p, s_patchGen[part]))
    {   // another patch since the last tick: the state starts over here too, or autoDrive would wipe the hold set below
        st = {};
        st.patch = p;
        st.key.take(p, s_patchGen[part]);
    }
    if (hold && p != nullptr && p == st.patch && !st.hold)
    {
        for (int i = 0; i < st.n; i++)
        {
            const auto cur = p->getParamValue(st.id[i]);
            if (cur && autoBits(*cur) == st.last[i])
            {
                p->setParamValue(st.id[i], st.unset[i] ? polysynth::Patch::optional_paramvalue_t{} : polysynth::Patch::optional_paramvalue_t{ st.base[i] },
                                 polysynth::Patch::ParamChangeSource::kKnob);
            }
        }
        const SynthPartSettings& set = mtProject.values.synthPart[part];
        const auto& md = p->getMetadata();
        for (int m = 0; m < kModMacros; m++)
        {
            if (st.macroMask & (1u << m))
            {
                const bool bipolar = size_t(m) < md.macros.size() && md.macros[size_t(m)].bipolar;
                const float cc = float(set.macroValue[m]);
                p->setMacroValue(m, (bipolar ? (cc - 63.0f) * (1.0f / 64.0f) : cc * (1.0f / 127.0f)) * kAutoMacroSpan, std::nullopt);
            }
        }
        st.n = 0;
        st.macroMask = 0;
    }
    st.hold = hold ? 1 : 0;
    ENABLE_AUDIO_INTERRUPTS();
}

// Main thread, from setPatch inside its audio interrupt mask: the part has another patch (or the same object loaded again)
void Synth::autoPatchSwapped(int part)
{
    if (part >= 0 && part < kSynthParts)
    {
        s_patchGen[part]++;
    }
}

void Synth::autoBoot()
{
    for (auto& st : s_drive)
    {
        st = {};
    }
    for (auto& g : s_patchGen)
    {
        g = 0;
    }
    for (auto& k : s_refs)
    {
        k.len = 0;
    }
    s_autoSynth = this;
    partauto::g_drive = &Synth::autoDrive;
}

// The picker of the page: wave like params, M1..M6, the part destinations, every other eligible param (open_mod.h modPicker order)
int Synth::autoDestinations(int part, int16_t* out, int max)
{
    int n = 0;
    const bool missing = parts[part].missing || !parts[part].patch;
    const int count = missing ? 0 : int(parts[part].patch->getMetadata().params.size());
    const auto* params = missing ? nullptr : &parts[part].patch->getMetadata().params;
    for (int i = 0; i < count && n < max; i++)
    {
        if (autoEligible((*params)[size_t(i)]) && autoIsWaveParam((*params)[size_t(i)].displayName.c_str()))
            out[n++] = int16_t(i);
    }
    for (int m = 0; m < kModMacros && n < max; m++)
        out[n++] = int16_t(kModPickMacro + m);
    for (int k = 0; k < polysynth::open::kModParts && n < max; k++)
        out[n++] = int16_t(kModPickPart + k);
    for (int i = 0; i < count && n < max; i++)
    {
        if (autoEligible((*params)[size_t(i)]) && !autoIsWaveParam((*params)[size_t(i)].displayName.c_str()))
            out[n++] = int16_t(i);
    }
    return n;
}

const char* Synth::autoDestName(int part, int code)
{
    static const char* const kPartNames[polysynth::open::kModParts] = { "Part Pan", "Part Gain", "Part Reverb", "Part Delay" };
    if (code >= kModPickPart && code < kModPickPart + polysynth::open::kModParts)
        return kPartNames[code - kModPickPart];
    if (parts[part].missing || !parts[part].patch || code < 0)
        return "";
    const auto& md = parts[part].patch->getMetadata();
    if (code >= kModPickMacro)
    {
        const int m = code - kModPickMacro;
        return m < kModMacros && size_t(m) < md.macros.size() ? md.macros[size_t(m)].displayName.c_str() : "";
    }
    return size_t(code) < md.params.size() ? md.params[size_t(code)].displayName.c_str() : "";
}

// The Synth page section of a param (the flat layout's short name), "Macro" and "Part" for those destinations
const char* Synth::autoSectionName(int part, int code)
{
    if (code >= kModPickPart)
        return "Part";
    if (code >= kModPickMacro)
        return "Macro";
    if (parts[part].missing || !parts[part].patch || code < 0)
        return "";
    for (const auto& sec : parts[part].patch->getMetadata().layoutFlat.sections)
    {
        for (const auto& e : sec.elements)
        {
            if (e.type == polysynth::Patch::Metadata::EditorLayout::EditorElement::Type::kParam && e.id == code)
                return sec.shortName.empty() ? sec.name.c_str() : sec.shortName.c_str();
        }
        for (const auto& sub : sec.subsections)
        {
            for (const auto& e : sub.elements)
            {
                if (e.type == polysynth::Patch::Metadata::EditorLayout::EditorElement::Type::kParam && e.id == code)
                    return sec.shortName.empty() ? sec.name.c_str() : sec.shortName.c_str();
            }
        }
    }
    return "";
}

// The editor picked a destination (open_mod.h modSetDest)
void Synth::autoSetDest(int part, ModSlot& s, int code)
{
    memset(s.name, 0, sizeof(s.name));
    s.nth = 0;
    if (code >= kModPickPart)
    {
        s.kind = ModKind::kPart;
        s.index = int16_t(code - kModPickPart);
        s.dest = s.index;
        return;
    }
    if (code >= kModPickMacro)
    {
        s.kind = ModKind::kMacro;
        s.index = int16_t(code - kModPickMacro);
        s.dest = s.index;
        return;
    }
    s.kind = ModKind::kParam;
    s.index = int16_t(code);
    s.dest = int16_t(code);
    if (!parts[part].missing && parts[part].patch && size_t(code) < parts[part].patch->getMetadata().params.size())
    {
        const auto& md = parts[part].patch->getMetadata();
        strncpy(s.name, md.params[size_t(code)].displayName.c_str(), polysynth::open::kModNameMax);
        s.nth = uint8_t(autoOccurrence(md, code));
    }
}

// The stored identity against the part's engine (open_mod.h modResolve): index when name and occurrence match, else the nth param of
// that name, else, for a built-in engine, the index (the stock .patch numbers the params the same on every Tracker, while the MK66's open
// ports name a few of them differently), else -1 (unresolved, "? name")
void Synth::autoResolve(int part, ModSlot& s)
{
    s.dest = -1;
    if (s.type == ModType::kOff)
        return;
    if (s.kind == ModKind::kMacro)
    {
        s.dest = s.index >= 0 && s.index < kModMacros ? s.index : -1;
        return;
    }
    if (s.kind == ModKind::kPart)
    {
        s.dest = s.index >= 0 && s.index < polysynth::open::kModParts ? s.index : -1;
        return;
    }
    if (s.kind != ModKind::kParam || !s.name[0] || parts[part].missing || !parts[part].patch)
        return;
    const auto& md = parts[part].patch->getMetadata();
    const int count = int(md.params.size());
    if (s.index >= 0 && s.index < count && autoNameIs(md.params[size_t(s.index)].displayName.c_str(), s.name)
        && autoOccurrence(md, s.index) == s.nth)
    {
        s.dest = autoEligible(md.params[size_t(s.index)]) ? s.index : -1;
        return;
    }
    int seen = 0;
    for (int i = 0; i < count; i++)
    {
        if (autoNameIs(md.params[size_t(i)].displayName.c_str(), s.name) && seen++ == s.nth)
        {
            s.dest = autoEligible(md.params[size_t(i)]) ? int16_t(i) : int16_t(-1);
            return;
        }
    }
    if (!plugPart(part) && s.index >= 0 && s.index < count && autoEligible(md.params[size_t(s.index)]))
    {
        s.dest = s.index;
    }
}

// The slots of a patch file into the part (after the library loaded it): field 64, all Off when the file has none (offWhenNone, else
// the slots stay as they are). False: no field 64
bool Synth::autoReadFile(int part, const std::string& path, bool offWhenNone)
{
    ModSlot slots[kModSlots];
    const bool found = autoReadSlots(part, path, slots, true);
    if (!found && !offWhenNone)
    {
        return false;
    }
    for (int k = 0; k < kModSlots; k++)
    {
        partauto::setFull(part, k, slots[k]);
    }
    return found;
}

static_assert(plug::kPinField == polysynth::open::kWaveField && plug::kAutoField == polysynth::open::kModField, "wave_pin_codec.h field numbers");

// The part's pin goes into field 101 only while the part plays an engine that loads samples (it asked for PLUG_EXT_SAMPLE this session):
// an ALCO or JU6 patch never gets OXIDE's pin (finding 10)
bool Synth::autoPinWritten(int part)
{
    const plug::WavePin* pin = plug::imxWavePin(part);
    return pin && pin->path[0] && !parts[part].missing && parts[part].patch
           && plug::imxSampleType(static_cast<int>(parts[part].patch->getMetadata().instrumentTypeId));
}

// plug_files_imx.h: while a Patch FX slot (or the Morph) drives the part's values, the pin stays as the open slot has it. The slot's value
// neither drops it nor pins the slot's list file, so the next save of the open slot still names its own file (finding 10)
bool plug::imxPinHeld(int part)
{
#if defined(FEATURE_SYNTH_PATCHFX)
    return part >= 0 && part < kSynthParts && s_bank[part].applied >= 0;
#else
    (void)part;
    return false;
#endif
}

// The pin goes with the patch it came from: Init and an engine change start without one (finding 10)
void Synth::autoPinClear(int part)
{
    if (plug::WavePin* pin = plug::imxWavePin(part))
        pin->path[0] = 0;
    if (part >= 0 && part < kSynthParts)
        s_refs[part].len = 0;
}

// Field 64 of a patch file, sanitized and resolved for the part's engine, all Off when the file has none (false). pin: field 101 into the
// part's sample pin as well, none when the file has none (it plays as before, by the list index)
bool Synth::autoReadSlots(int part, const std::string& path, ModSlot* out, bool pin)
{
    ModSlot slots[kModSlots];
    bool found = false;
    plug::WavePin* livePin = pin ? plug::imxWavePin(part) : nullptr;
    if (livePin)
        livePin->path[0] = 0;
    plug::WaveRefs* refs = pin && part >= 0 && part < kSynthParts ? &s_refs[part] : nullptr;
    if (refs)
        refs->len = 0;
    const size_t size = filesystem ? filesystem->getFileSize(path.c_str()) : 0;
    if (size > 0 && size <= polysynth::open::kPatchFileMax)
    {
        // the field 64 region of the SDRAM scratch, not a heap block of the file's size (every patch load, pick and Patch FX bank slot)
        imxscratch::Lease buf(imxscratch::kAuto);
        auto [ok, fh] = buf.get() ? filesystem->openFile(path.c_str(), ::FileSystem::kRead) : std::tuple<bool, ::FileSystem::FileHandle>{ false, nullptr };
        if (ok)
        {
            const int32_t got = filesystem->readFile(buf.get(), size, fh);
            filesystem->closeFile(fh);
            AutoReader r{ buf.get(), buf.get() + (got > 0 ? got : 0) };
            uint32_t f;
            uint8_t wt;
            while (r.p < r.end)
            {
                const uint8_t* start = r.p;
                if (!r.tag(f, wt))
                    break;
                if (f == polysynth::open::kModField && wt == 2)
                {
                    AutoReader body;
                    if (!r.len(body))
                        break;
                    found = autoDecode(body, slots) == 1;
                    continue;
                }
                if (refs && f == polysynth::open::kWaveField && wt == 2)
                {   // the first ref is the pin, every ref is kept for the next save (the library writes none of them, finding 13)
                    AutoReader body;
                    if (!r.len(body))
                        break;
                    if (livePin && !livePin->path[0])
                        plug::pinDecode(body.p, body.end, *livePin);
                    plug::refsKeep(*refs, start, size_t(r.p - start));
                    continue;
                }
                (void)start;
                if (!r.skip(wt))
                    break;
            }
        }
    }
    for (int k = 0; k < kModSlots; k++)
    {
        ModSlot m = found ? slots[k] : ModSlot{};
        autoSanitize(m);
        autoResolve(part, m);
        out[k] = m;
    }
    return found;
}

// The part's slots into a patch file the library just wrote: any field 64 of the file goes, the slots' one (none when all are Off) and the
// part's sample pin (field 101, none without a pin or for an engine that loads no samples) are appended
void Synth::autoWriteFile(int part, const std::string& path)
{
    ModSlot slots[kModSlots];
    for (int k = 0; k < kModSlots; k++)
        slots[k] = partauto::full(part, k);
    uint8_t block[polysynth::open::kModBlockMax + 8];
    const size_t blockLen = autoEncode(slots, block, sizeof(block));
    uint8_t pinBlock[72];
    const bool writePin = autoPinWritten(part);
    const size_t pinLen = writePin ? plug::pinEncode(plug::imxWavePin(part), pinBlock) : 0;
    const size_t size = filesystem ? filesystem->getFileSize(path.c_str()) : 0;
    if (size == 0 || size > polysynth::open::kPatchFileMax)
        return;
    imxscratch::Lease buf(imxscratch::kAuto); // the field 64 region of the SDRAM scratch, not the heap (every patch write)
    if (!buf.get())
        return;
    {
        auto [ok, fh] = filesystem->openFile(path.c_str(), ::FileSystem::kRead);
        if (!ok)
            return;
        const int32_t got = filesystem->readFile(buf.get(), size, fh);
        filesystem->closeFile(fh);
        if (got != int32_t(size))
            return;
    }
    // the top level fields that stay, in their order: every field 64 goes, a field 101 only when it is the pin's (written again below), the
    // other references of the file stay byte for byte (an MK66 ALCO patch's A File and B File, finding 13)
    bool had = false;
    bool clean = true;
    const int pinParam = writePin ? plug::imxWavePin(part)->param : -1;
    const size_t keepEnd = plug::waveFieldsStrip(buf.get(), size, pinParam, had, clean);
    // the refs the part's patch had that the library dropped: all but the pin's (written from the pin) and any the file still has
    const plug::WaveRefs* refs = part >= 0 && part < kSynthParts ? &s_refs[part] : nullptr;
    const int refCount = refs ? plug::refsEach(*refs, buf.get(), keepEnd, pinParam, [](const uint8_t*, size_t) {}) : 0;
    if (!clean || (!had && blockLen == 0 && pinLen == 0 && refCount == 0))
    {
        return; // nothing to change, or a file this codec does not follow: left as the library wrote it
    }
    auto [ok, fh] = filesystem->openFile(path.c_str(), ::FileSystem::kWriteCreateNew);
    if (!ok)
        return;
    filesystem->writeFile(buf.get(), keepEnd, fh);
    if (blockLen)
        filesystem->writeFile(block, blockLen, fh);
    if (pinLen)
        filesystem->writeFile(pinBlock, pinLen, fh);   // first: a read takes the first ref as the pin
    if (refCount)
        plug::refsEach(*refs, buf.get(), keepEnd, pinParam, [&](const uint8_t* p, size_t n) { filesystem->writeFile(p, n, fh); });
    filesystem->closeFile(fh);
}

std::string Synth::autoWorkspacePath(int part)
{
#if defined(FEATURE_SYNTH_PATCHFX)
    return autoPatchPath(kWorkspaceFolder, slotFileName(part, s_bank[part].current));
#else
    return autoPatchPath(kWorkspaceFolder, fmt::format("{}", part));
#endif
}

// The library keeps a patch in the folder of its engine, Patches/<engine name>/<name>.patch (the original Tracker's layout too, typeFolders of
// open_cold.cpp): that file when it is there, else a flat Patches/<name>.patch
std::string Synth::autoLibraryPath(int part, const std::string& name)
{
    const int idx = getInstrumentTypeIdx(part);
    if (idx >= 0 && filesystem)
    {
        const std::string typed = autoPatchPath(fmt::format("{}/{}", patchesFolder(), getInstrumentTypeName(idx)).c_str(), name);
        if (filesystem->getFileSize(typed.c_str()) > 0)
        {
            return typed;
        }
    }
    return autoPatchPath(patchesFolder(), name);
}

#endif
