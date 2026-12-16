// wave_pin_codec_test: field 101 (the sample pin of Tracker+ and Mini) through synth-open/wave_pin_codec.h, the code Synth_auto_imx.inc runs
// after the closed library read or wrote a .patch. Findings 13 (an MK66 ALCO patch keeps both references) and 16 (malformed bodies).
// c++ -std=c++20 -O1 -Wall -I synth-open synth-open/tools/wave_pin_codec_test.cpp && ./a.out
#include "wave_pin_codec.h"

#include <stdio.h>
#include <string>
#include <vector>

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

using Bytes = std::vector<uint8_t>;

static void var(Bytes& o, uint64_t v)
{
    for (; v >= 0x80; v >>= 7) o.push_back(uint8_t(v | 0x80));
    o.push_back(uint8_t(v));
}
static void field(Bytes& o, uint32_t f, const Bytes& body)
{
    var(o, uint64_t(f) << 3 | 2);
    var(o, body.size());
    o.insert(o.end(), body.begin(), body.end());
}
// a WaveRef body as open_patchio.cpp writes it: {1 param, 2 path, 3 index}, zero varints omitted
static Bytes ref(int param, const char* path, int index)
{
    Bytes b;
    if (param) { b.push_back(0x08); var(b, uint64_t(param)); }
    b.push_back(0x12);
    var(b, strlen(path));
    b.insert(b.end(), path, path + strlen(path));
    if (index) { b.push_back(0x18); var(b, uint64_t(index)); }
    return b;
}

// every field 101 body of a file, in order
static std::vector<Bytes> refs(const uint8_t* p, size_t n)
{
    std::vector<Bytes> out;
    plug::PbReader r{ p, p + n };
    uint32_t f;
    uint8_t wt;
    while (r.p < r.end && r.tag(f, wt))
    {
        if (f == plug::kPinField && wt == 2)
        {
            plug::PbReader b;
            if (!r.len(b)) break;
            out.emplace_back(b.p, b.end);
        }
        else if (!r.skip(wt))
            break;
    }
    return out;
}

int main()
{
    // the file the library wrote from an MK66 ALCO patch: stock fields, field 64, A File (param 16, index 37) and B File (param 21) refs
    Bytes file;
    file.push_back(0x08); var(file, 0x8A);                          // 1 engine
    field(file, 2, Bytes{ 'A', 'L', 'C', 'O' });                     // 2 name
    field(file, plug::kAutoField, Bytes{ 0x08, 0x01 });              // 64 automation
    const Bytes refA = ref(16, "AKWF_0004/AKWF_0301.wav", 37);
    const Bytes refB = ref(21, "AKWF_vgame/AKWF_vgame_0009.wav", 0);
    field(file, plug::kPinField, refA);
    field(file, plug::kPinField, refB);
    field(file, 9, Bytes{ 1, 2, 3 });                                // 9 Extra after them

    // finding 13: with the pin of param 16 written back, only A's ref goes (and field 64), B's stays byte for byte
    {
        Bytes b = file;
        bool had = false, clean = false;
        const size_t keep = plug::waveFieldsStrip(b.data(), b.size(), 16, had, clean);
        const auto r = refs(b.data(), keep);
        CHECK(clean && had);
        CHECK(r.size() == 1 && r[0] == refB);
    }
    // no pin written (an engine that loads no samples, or none): every ref stays, field 64 still goes
    {
        Bytes b = file;
        bool had = false, clean = false;
        const size_t keep = plug::waveFieldsStrip(b.data(), b.size(), -1, had, clean);
        const auto r = refs(b.data(), keep);
        CHECK(clean && had);
        CHECK(r.size() == 2 && r[0] == refA && r[1] == refB);
        CHECK(keep == file.size() - 5);   // only the 5 bytes of field 64 (tag 82 04, length, body)
    }
    // a pin of param 0 (zero varint omitted in the body) drops the ref without field 1, not the others
    {
        Bytes f0;
        field(f0, plug::kPinField, ref(0, "OXIDE/Tape_C3.wav", 3));
        field(f0, plug::kPinField, refB);
        bool had = false, clean = false;
        const size_t keep = plug::waveFieldsStrip(f0.data(), f0.size(), 0, had, clean);
        const auto r = refs(f0.data(), keep);
        CHECK(clean && had && r.size() == 1 && r[0] == refB);
    }
    // encode, then decode: the same pin
    {
        plug::WavePin pin{};
        pin.param = 29;
        pin.index = 140;
        strcpy(pin.path, "OXIDE/Tape_C3.wav");
        uint8_t out[72];
        const size_t n = plug::pinEncode(&pin, out);
        plug::PbReader r{ out, out + n };
        uint32_t f;
        uint8_t wt;
        plug::PbReader body;
        CHECK(r.tag(f, wt) && f == plug::kPinField && wt == 2 && r.len(body) && r.p == r.end);
        plug::WavePin got{};
        CHECK(plug::pinDecode(body.p, body.end, got) && got.param == 29 && got.index == 140 && !strcmp(got.path, "OXIDE/Tape_C3.wav"));
        CHECK(plug::pinRefParam(body.p, body.end) == 29);
        plug::WavePin longest{};
        memset(longest.path, 'x', sizeof longest.path - 1);
        longest.param = 0x7FFF;
        longest.index = 0x7FFF;
        CHECK(plug::pinEncode(&longest, out) <= 3 + 4 + 2 + (sizeof longest.path - 1) + 4);
    }
    // finding 16: a body whose last tag is cut short is not a reference (the pin stays as it was)
    {
        Bytes b = ref(29, "OXIDE/Tape_C3.wav", 5);
        b.push_back(0x80);   // a tag varint that never ends
        plug::WavePin got{};
        strcpy(got.path, "keep.wav");
        CHECK(!plug::pinDecode(b.data(), b.data() + b.size(), got) && !strcmp(got.path, "keep.wav"));
        CHECK(plug::pinRefParam(b.data(), b.data() + b.size()) == -1);
    }
    // finding 16: a second, shorter path replaces the first one whole (no tail of the first)
    {
        Bytes b = ref(29, "OXIDE/Tape_Long_Name_C3.wav", 5);
        b.push_back(0x12);
        b.push_back(5);
        b.insert(b.end(), { 'a', '.', 'w', 'a', 'v' });
        plug::WavePin got{};
        CHECK(plug::pinDecode(b.data(), b.data() + b.size(), got) && !strcmp(got.path, "a.wav"));
    }
    // an unknown sub field or a path that does not fit: not a reference
    {
        Bytes b = ref(29, "a.wav", 5);
        b.push_back(0x20);
        b.push_back(1);
        plug::WavePin got{};
        CHECK(!plug::pinDecode(b.data(), b.data() + b.size(), got));
        std::string p(plug::kWavePathBytes, 'y');
        Bytes c = ref(29, p.c_str(), 5);
        CHECK(!plug::pinDecode(c.data(), c.data() + c.size(), got));
    }
    // a file this codec does not follow (a field cut short) is reported not clean: the caller leaves it as the library wrote it
    {
        Bytes b = file;
        b.resize(b.size() - 2);
        bool had = false, clean = true;
        (void)plug::waveFieldsStrip(b.data(), b.size(), 16, had, clean);
        CHECK(!clean);
    }
    // finding 13: the library writes the patch from its own state, without field 101. The refs the read kept go back: all but the pin's,
    // none the written file still has, in the order read
    {
        plug::WaveRefs k{};
        Bytes fa, fb;
        field(fa, plug::kPinField, refA);
        field(fb, plug::kPinField, refB);
        CHECK(plug::refsKeep(k, fa.data(), fa.size()) && plug::refsKeep(k, fb.data(), fb.size()));
        Bytes lib;                                                     // what the library wrote: no field 101
        lib.push_back(0x08); var(lib, 0x8A);
        field(lib, 2, Bytes{ 'A', 'L', 'C', 'O' });
        Bytes out = lib;
        auto put = [&out](const uint8_t* p, size_t n) { out.insert(out.end(), p, p + n); };
        CHECK(plug::refsEach(k, lib.data(), lib.size(), -1, put) == 2);
        auto r = refs(out.data(), out.size());
        CHECK(r.size() == 2 && r[0] == refA && r[1] == refB);
        out = lib;                                                     // the pin of param 16 is written from the pin: only B is added
        CHECK(plug::refsEach(k, lib.data(), lib.size(), 16, put) == 1);
        r = refs(out.data(), out.size());
        CHECK(r.size() == 1 && r[0] == refB);
        Bytes withB = lib;                                             // a file that still has B: nothing doubles
        field(withB, plug::kPinField, refB);
        out = withB;
        CHECK(plug::refsEach(k, withB.data(), withB.size(), -1, put) == 1);
        r = refs(out.data(), out.size());
        CHECK(r.size() == 2 && r[0] == refB && r[1] == refA);
        // a full keep refuses the next ref whole (no half field)
        plug::WaveRefs full{};
        Bytes big;
        field(big, plug::kPinField, ref(1, std::string(47, 'p').c_str(), 1));
        int kept = 0;
        while (plug::refsKeep(full, big.data(), big.size())) kept++;
        CHECK(kept >= 4 && full.len == kept * big.size());
    }
    printf("%s (%d failures)\n", g_fail ? "FAIL" : "ok", g_fail);
    return g_fail ? 1 : 0;
}
