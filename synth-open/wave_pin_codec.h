// The sample pin of Tracker+ and Mini (plug_files_imx.h WavePin) in a .patch file: top level field 101, the MK66 format (open_patchdata.h
// WaveRef {1 param, 2 path, 3 index}, repeated, one per reference). core/synth/Synth_auto_imx.inc reads and writes the field with these after
// the closed library loaded or wrote the file. Header only, no allocation, tools/wave_pin_codec_test.cpp runs it on the host.
//   pinDecode      one field 101 body into a pin: false for a body that is not a whole, valid reference (cut short, unknown field, no path)
//   pinRefParam    the param of a field 101 body (0 when it has none), -1 when the body is not one
//   pinEncode      the pin as a whole field 101 (tag, length, body), 0 bytes for no pin
//   waveFieldsStrip  the top level fields of a file the library wrote, in place: every field 64 (the automation block, written again from the
//                  part) and the field 101 whose param is dropParam (the pin's, written again from the pin) go, every other field 101 stays
//                  byte for byte (an MK66 ALCO patch has one per file parameter, A File and B File, finding 13)
//   refsKeep / refsEach  the refs a patch file had when it was read, kept per part: the closed library writes the patch from its own state
//                  and drops every field it does not know, so the next save appends them again (each one the written file lacks)
#pragma once

#include "plug_files_imx.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace plug
{
constexpr uint32_t kPinField = 101;    // open_patchdata.h kWaveField
constexpr uint32_t kAutoField = 64;    // open_patchdata.h kModField

struct PbReader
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
            if (!(b & 0x80)) return true;
        }
        return false;
    }
    bool tag(uint32_t& f, uint8_t& wt)
    {
        uint64_t v;
        if (!varint(v)) return false;
        f = uint32_t(v >> 3);
        wt = uint8_t(v & 7);
        return true;
    }
    bool len(PbReader& s)
    {
        uint64_t n;
        if (!varint(n) || n > uint64_t(end - p)) return false;
        s = { p, p + n };
        p += n;
        return true;
    }
    bool skip(uint8_t wt)
    {
        uint64_t v;
        PbReader s;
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

inline bool pinDecode(const uint8_t* body, const uint8_t* end, WavePin& pin)
{
    PbReader r{ body, end };
    WavePin got{};
    uint32_t f;
    uint8_t wt;
    uint64_t v;
    while (r.p < r.end)
    {
        PbReader s;
        if (!r.tag(f, wt)) return false;   // a tag cut short: not a whole reference (finding 16)
        if ((f == 1 || f == 3) && wt == 0 && r.varint(v) && v < 0x8000u)
            (f == 1 ? got.param : got.index) = int16_t(v);
        else if (f == 2 && wt == 2 && r.len(s) && size_t(s.end - s.p) < sizeof got.path)
        {
            memset(got.path, 0, sizeof got.path);   // a second, shorter path leaves nothing of the first one (finding 16)
            memcpy(got.path, s.p, size_t(s.end - s.p));
        }
        else
            return false;
    }
    if (!got.path[0]) return false;
    pin = got;
    return true;
}

inline int pinRefParam(const uint8_t* body, const uint8_t* end)
{
    PbReader r{ body, end };
    uint32_t f;
    uint8_t wt;
    uint64_t v;
    int param = 0;
    while (r.p < r.end)
    {
        if (!r.tag(f, wt)) return -1;
        if (f == 1 && wt == 0)
        {
            if (!r.varint(v) || v >= 0x8000u) return -1;
            param = int(v);
        }
        else if (!r.skip(wt))
            return -1;
    }
    return param;
}

// out: at least 3 + 4 + 2 + kWavePathBytes + 4 bytes (the path is shorter than kWavePathBytes, so the body stays under 128 bytes)
inline size_t pinEncode(const WavePin* pin, uint8_t* out)
{
    if (!pin || !pin->path[0]) return 0;
    uint8_t* q = out + 3;   // tag 101 (2 bytes), length (1 byte: the body is under 128)
    auto put = [&q](uint8_t tag, uint32_t v) {
        *q++ = tag;
        for (; v >= 0x80; v >>= 7) *q++ = uint8_t(v | 0x80);
        *q++ = uint8_t(v);
    };
    if (pin->param) put(0x08, uint32_t(pin->param));
    const size_t n = strnlen(pin->path, sizeof pin->path - 1);
    *q++ = 0x12;
    *q++ = uint8_t(n);
    memcpy(q, pin->path, n);
    q += n;
    if (pin->index) put(0x18, uint32_t(pin->index));
    out[0] = uint8_t((kPinField << 3 | 2) | 0x80);
    out[1] = uint8_t((kPinField << 3 | 2) >> 7);
    out[2] = uint8_t(q - out - 3);
    return size_t(q - out);
}

// Returns the bytes kept at the start of buf (the fields that stay, in their order). had: a field went. clean: the whole file parsed (a file
// this codec does not follow is left as the library wrote it: the caller writes nothing). dropParam -1: no field 101 goes
inline size_t waveFieldsStrip(uint8_t* buf, size_t size, int dropParam, bool& had, bool& clean)
{
    size_t keepEnd = 0;
    had = false;
    clean = true;
    PbReader r{ buf, buf + size };
    uint32_t f;
    uint8_t wt;
    while (r.p < r.end)
    {
        uint8_t* start = const_cast<uint8_t*>(r.p);
        if (!r.tag(f, wt))
        {
            clean = false;
            break;
        }
        const uint8_t* bodyAt = r.p;
        if (!r.skip(wt))
        {
            clean = false;
            break;
        }
        bool drop = wt == 2 && f == kAutoField;
        if (!drop && wt == 2 && f == kPinField && dropParam >= 0)
        {
            PbReader len{ bodyAt, r.p };
            PbReader body;
            drop = len.len(body) && pinRefParam(body.p, body.end) == dropParam;
        }
        if (drop)
        {
            had = true;
            memmove(start, r.p, size_t(r.end - r.p));   // drop it, the rest moves down
            r.end -= (r.p - start);
            r.p = start;
            continue;
        }
        keepEnd = size_t(r.p - buf);
    }
    return keepEnd;
}

// kWaveRefs (4) whole field 101 with paths of up to 47 bytes: 3 + 3 + 2 + 47 + 3 bytes each
constexpr size_t kRefKeepBytes = 240;
struct WaveRefs
{
    uint16_t len;
    uint8_t raw[kRefKeepBytes];   // whole fields (tag, length, body), in the file's order
};

// one whole field 101 (field[0, n): tag to the end of its body) into the keep, false when it does not fit (that ref is not kept)
inline bool refsKeep(WaveRefs& k, const uint8_t* field, size_t n)
{
    if (k.len > kRefKeepBytes || n > kRefKeepBytes - k.len) return false;
    memcpy(k.raw + k.len, field, n);
    k.len = uint16_t(k.len + n);
    return true;
}

// the param of the field 101 at p (tag to end): -1 when it is not a whole ref, *next past it
inline int refAt(const uint8_t* p, const uint8_t* end, const uint8_t** next)
{
    PbReader r{ p, end };
    uint32_t f;
    uint8_t wt;
    PbReader body;
    if (!r.tag(f, wt) || f != kPinField || wt != 2 || !r.len(body)) return -1;
    *next = r.p;
    return pinRefParam(body.p, body.end);
}

// whether the top level fields of buf[0, size) hold a field 101 whose param is param
inline bool refsHasParam(const uint8_t* buf, size_t size, int param)
{
    PbReader r{ buf, buf + size };
    uint32_t f;
    uint8_t wt;
    while (r.p < r.end)
    {
        const uint8_t* start = r.p;
        if (!r.tag(f, wt)) return false;
        if (f == kPinField && wt == 2)
        {
            const uint8_t* next = nullptr;
            if (refAt(start, r.end, &next) == param) return true;
            if (!next) return false;
            r.p = next;
        }
        else if (!r.skip(wt))
            return false;
    }
    return false;
}

// put(field, n) for every kept ref to append to buf[0, size): its param is not skipParam (the pin's, written from the pin) and buf has no
// ref of that param. Returns how many
template <class Put>
inline int refsEach(const WaveRefs& k, const uint8_t* buf, size_t size, int skipParam, Put&& put)
{
    int n = 0;
    const uint8_t* p = k.raw;
    const uint8_t* end = k.raw + (k.len <= kRefKeepBytes ? k.len : 0);
    while (p < end)
    {
        const uint8_t* next = nullptr;
        const int param = refAt(p, end, &next);
        if (param < 0 || !next) break;
        if (param != skipParam && !refsHasParam(buf, size, param))
        {
            put(p, size_t(next - p));
            n++;
        }
        p = next;
    }
    return n;
}
}   // namespace plug
