// The Synth Automation slots of a .patch file through the original Tracker's patch codec (the real open_patchio.cpp), for
// plus_auto_xcompat.sh (parity R2 row 2): a patch the Tracker+ or Mini sim saved is read as the original Tracker reads it, and a patch the
// original Tracker's codec writes is handed back to the sim.
//   dec IN                          the slots this codec reads: "slot K type T kind K index I nth N amount A name NAME" per slot that is on,
//                                   "slots none" when every slot is Off, and whether a re-encode gives the same bytes
//   set IN OUT K TYPE KIND INDEX NAME AMOUNT [SHAPE TRIG]   decode IN, set slot K (NAME with _ for spaces, '-' for none), every other field kept, encode OUT
//   off IN OUT K                    decode IN, slot K Off, encode OUT
#include "open_patchdata.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace polysynth::open;

static std::vector<uint8_t> slurp(const char* path)
{
    std::vector<uint8_t> in(kPatchFileMax + 1);
    FILE* f = fopen(path, "rb");
    if (!f) { in.clear(); return in; }
    in.resize(fread(in.data(), 1, in.size(), f));
    fclose(f);
    return in;
}

static int save(const PatchData& pd, const char* path)
{
    std::vector<uint8_t> out(kPatchFileMax);
    const size_t m = encodePatch(pd, out.data(), out.size());
    if (!m) { printf("encode failed\n"); return 3; }
    FILE* f = fopen(path, "wb");
    if (!f) return 4;
    fwrite(out.data(), 1, m, f);
    fclose(f);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 3) return 1;
    static PatchData* pd = new PatchData();
    const auto in = slurp(argv[2]);
    if (in.empty() || !decodePatch(in.data(), in.size(), *pd)) { printf("decode failed\n"); return 2; }
    if (!strcmp(argv[1], "dec"))
    {
        bool any = false;
        for (int k = 0; k < kModSlots; k++)
        {
            const ModSlot& m = pd->mod[k];
            if (m.type == ModType::kOff) continue;
            any = true;
            std::string nm = m.name;
            for (char& c : nm) c = c == ' ' ? '_' : c;
            printf("slot %d type %d kind %d index %d nth %d amount %d name %s", k, int(m.type), int(m.kind), int(m.index), int(m.nth), int(m.amount),
                   nm.empty() ? "-" : nm.c_str());
            if (m.shape >= kLfoShapesV2 || m.trig) printf(" shape %d trig %d", int(m.shape), int(m.trig)); // a 2.1.1 slot (field 64 version 3)
            printf("\n");
        }
        if (!any) printf("slots none\n");
        std::vector<uint8_t> out(kPatchFileMax);
        const size_t m = encodePatch(*pd, out.data(), out.size());
        printf("resave %s bytes %zu\n", m == in.size() && !memcmp(out.data(), in.data(), m) ? "same" : "DIFFERENT", in.size());
        return 0;
    }
    if (!strcmp(argv[1], "set") && (argc == 10 || argc == 12))
    {
        const int k = atoi(argv[4]);
        if (k < 0 || k >= kModSlots) return 5;
        ModSlot& m = pd->mod[k];
        m.type = ModType(atoi(argv[5]));
        m.kind = ModKind(atoi(argv[6]));
        m.index = int16_t(atoi(argv[7]));
        m.dest = m.index;
        m.nth = 0;
        memset(m.name, 0, sizeof m.name);
        if (strcmp(argv[8], "-"))
        {
            strncpy(m.name, argv[8], kModNameMax);
            for (char* c = m.name; *c; ++c) *c = *c == '_' ? ' ' : *c;
        }
        m.amount = int8_t(atoi(argv[9]));
        if (argc == 12) { m.shape = uint8_t(atoi(argv[10])); m.trig = uint8_t(atoi(argv[11])); }   // SHAPE TRIG
        return save(*pd, argv[3]);
    }
    if (!strcmp(argv[1], "off") && argc == 5)
    {
        const int k = atoi(argv[4]);
        if (k < 0 || k >= kModSlots) return 5;
        pd->mod[k] = ModSlot{};
        return save(*pd, argv[3]);
    }
    return 1;
}
