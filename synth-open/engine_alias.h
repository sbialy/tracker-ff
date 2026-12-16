#pragma once
// Engine id alias (design ~/prj/poly/build/poly-engine-id-design-1211/DESIGN.md, PR-3): which engine of THIS unit is a .patch file that carries a
// foreign engine id? tracker-ce gives a .psyn engine without a fixed id a card local id from decimal 100 (OXIDE is 0x64 on the factory card, ours is
// 0x91), OpenTracker 3 puts D-Type on 0x82 (ours is 0xA2, 0x82 is PHZ). Our own ids never change: a file that carries an id of ours is never touched.
// Header only and free of polysynth types (the firmware wrapper core/synth/AliasFs.cpp, the host test synth-open/tools/engine_alias_test.cpp and the
// poly-editor vendor copy build the same bytes). No allocation, no static state.
//
// resolve() answers one question: the file says engine `fileId`, was found with the hint `hint` (the folder Patches/<NAME>/, the engine of the part for a
// Workspace file, or the editor's engine field, nullptr = none) and has `nParams` top level parameter entries (-1 = not counted yet). The answer is the
// patch id of the engine this unit plays it on, kKeep (leave the file as it is) or kNeedCount (ask again with the count).
#include <cstdint>

namespace enginealias
{
constexpr int kKeep = -1;        // no change: an id of ours, or nothing matches (today's behaviour)
constexpr int kNeedCount = -2;   // the answer depends on the parameter count: count the file (countParams) and ask again

struct Engine
{
    const char* name;   // the folder name Patches/<name>/ (compared without case and without punctuation: "D-Type" is DTYPE)
    int patchId;        // the id of ours in field 1 of a .patch file
    int paramCount;     // top level field 6 entries of a patch of this engine, -1 = not known (yet)
    int requestedId;    // the id a .psyn asks for (type_id_play_tracker), 0 = none. Read alias only, never the id we save
};
// The unit's engine list without allocation: at() fills `out` (a copy, so a list that builds its rows on demand needs no storage of its own). The name
// pointer has to stay valid after the call
struct Catalog
{
    int n;
    bool (*at)(int i, void* ctx, Engine& out);
    void* ctx;
};

enum : uint8_t
{
    kCountGate = 1,         // without a hint the file needs countMin..countMax parameters (0,0: the count of the target engine)
    kNotIfOwnerFits = 2,    // does not fire when the engine that owns the id as its own has this count
};
struct Row
{
    uint16_t from;
    const char* to;   // an engine name of the catalog, so a row survives any renumber of ours
    uint8_t countMin, countMax;
    uint8_t flags;
};
// 0x64: the tracker-ce factory card. OXIDE.psyn is the first type 0 engine there, so it is the first dynamic id (PsynLoader.cpp nextDynamicId, decimal 100).
// Our oxide.plg has 29 parameters and the upstream presets carry 30 field 6 entries, so the gate takes both (design question Q8, narrow it once checked).
// 0x82: OpenTracker 3 D-Type (module.toml). Ours is 0xA2, 0x82 is PHZ, the owner wins when it has the same count.
// 0x10: older poly-editor CHIP builds (migrateLegacyIds), no gate.
constexpr Row kRows[] = {
    { 0x64, "OXIDE", 29, 30, kCountGate },
    { 0x82, "DTYPE", 0, 0, kCountGate | kNotIfOwnerFits },
    { 0x10, "CHIP", 0, 0, 0 },
};

// ---- names --------------------------------------------------------------------------------------------------------------------------------------
inline char fold(char c)
{
    return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
}
inline bool alnum(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
// Same name when the letters and digits agree without case: "D-Type" and "DTYPE", "8-Type" and "8TYPE"
inline bool sameName(const char* a, const char* b)
{
    if (!a || !b) return false;
    for (;;)
    {
        while (*a && !alnum(*a)) a++;
        while (*b && !alnum(*b)) b++;
        if (!*a || !*b) return !*a && !*b;
        if (fold(*a) != fold(*b)) return false;
        a++;
        b++;
    }
}

inline bool findByName(const Catalog& c, const char* name, Engine& out)
{
    for (int i = 0; i < c.n; i++)
    {
        if (c.at(i, c.ctx, out) && sameName(out.name, name)) return true;
    }
    return false;
}
inline bool findByPatchId(const Catalog& c, int id, Engine& out)
{
    for (int i = 0; i < c.n; i++)
    {
        if (c.at(i, c.ctx, out) && out.patchId == id) return true;
    }
    return false;
}

// ---- the resolver ----------------------------------------------------------------------------------------------------------------------------
// upstream's dynamic range for .psyn engines without a fixed id (decimal), PsynLoader.cpp nextDynamicId .. kMax
constexpr int kDynFirst = 100;
constexpr int kDynLast = 998;

inline int resolve(int fileId, const char* hint, int nParams, const Catalog& c)
{
    const bool hasHint = hint && *hint;
    Engine ownerE, hintedE, t;
    const Engine* owner = findByPatchId(c, fileId, ownerE) ? &ownerE : nullptr;
    const Engine* hinted = hasHint && findByName(c, hint, hintedE) ? &hintedE : nullptr;

    // 1. fast path: every file FF wrote. An id of ours in its own folder is never looked at again. With no hint only the ids a row moves (0x82)
    // go on, so a file of ours costs the 3 bytes of its head and one scan of three rows
    if (owner && hasHint && sameName(owner->name, hint)) return kKeep;

    // 2. alias rows
    for (const Row& r : kRows)
    {
        if (r.from != fileId) continue;
        if (!findByName(c, r.to, t)) continue;
        if (hasHint)
        {
            if (!hinted || t.patchId != hinted->patchId) continue;   // a hint that names another engine: this row does not apply
            return t.patchId;
        }
        if (r.flags & kCountGate)
        {
            const int lo = r.countMin || r.countMax ? r.countMin : t.paramCount;
            const int hi = r.countMin || r.countMax ? r.countMax : t.paramCount;
            if (lo < 0) continue;   // the target's count is not known: no safe answer
            if (nParams < 0) return kNeedCount;
            if (nParams < lo || nParams > hi) continue;
        }
        if ((r.flags & kNotIfOwnerFits) && owner)
        {
            if (owner->paramCount < 0 && nParams < 0) return kNeedCount;
            if (owner->paramCount == nParams) continue;
        }
        return t.patchId;
    }
    // an id of ours that no row moves stays (FM4 0x80 in Patches/OXIDE/ is still FM4)
    if (owner) return kKeep;

    // 3. a .psyn's requested id (read alias only), never an id of ours, which the check above already excluded
    Engine e;
    for (int i = 0; i < c.n; i++)
    {
        if (c.at(i, c.ctx, e) && e.requestedId && e.requestedId == fileId && (!hinted || hinted->patchId == e.patchId)) return e.patchId;
    }

    // 4. folder rule: a foreign id (no engine of this unit owns it, no row names it) in the folder of engine F is F when the count agrees,
    // or when F's count is not known and the id sits in upstream's dynamic range
    if (hinted)
    {
        for (const Row& r : kRows)
            if (r.from == fileId) return kKeep;
        if (hinted->paramCount >= 0)
        {
            if (nParams < 0) return kNeedCount;
            return nParams == hinted->paramCount ? hinted->patchId : kKeep;
        }
        if (fileId >= kDynFirst && fileId <= kDynLast) return hinted->patchId;
    }
    return kKeep;
}

// ---- the head of a .patch file ---------------------------------------------------------------------------------------------------------------
// Field 1 of a .patch is `08 <varint>`. Ids up to 0x3FFF are two varint bytes at most, so the head grows or shrinks by one byte at most.
constexpr int kHeadMax = 4;   // 08 + a three byte varint

// The id in the first `inLen` (up to 4) bytes: its value, headLen = bytes used by `08 <varint>`. -1 when the file does not start with field 1
inline int parseHead(const uint8_t* in, int inLen, int& headLen)
{
    if (inLen < 2 || in[0] != 0x08) return -1;
    uint32_t v = 0;
    for (int i = 0; i < 3; i++)
    {
        if (1 + i >= inLen) return -1;
        const uint8_t b = in[1 + i];
        v |= uint32_t(b & 0x7F) << (7 * i);
        if (!(b & 0x80))
        {
            headLen = 2 + i;
            return int(v);
        }
    }
    return -1;
}

// The head for `newId` into out (kHeadMax bytes), its length, 0 for an id past 0x1FFFFF (or negative)
inline int makeHead(int newId, uint8_t* out)
{
    if (newId < 0 || newId > 0x1FFFFF) return 0;
    int n = 0;
    out[n++] = 0x08;
    uint32_t v = uint32_t(newId);
    do
    {
        uint8_t b = v & 0x7F;
        v >>= 7;
        if (v) b |= 0x80;
        out[n++] = b;
    } while (v);
    return n;
}

// Top level field 6 entries (the parameters) of a protobuf stream, read through `r.read(uint8_t* p, int n)` (a short read of 0 is the end).
// Nothing is allocated: skipped bytes go through a 64 byte window. `limit` caps the bytes read (kPatchFileMax 8,192). -1 for a stream that is
// not protobuf shaped
template <class Reader>
int countParams(Reader& r, int limit = 8192)
{
    uint8_t w[64];
    int used = 0, count = 0;
    auto get = [&](uint8_t& b) -> bool {
        if (used >= limit) return false;
        if (r.read(&b, 1) != 1) return false;
        used++;
        return true;
    };
    auto skip = [&](uint32_t n) -> bool {
        while (n)
        {
            const int k = n < sizeof w ? int(n) : int(sizeof w);
            if (used + k > limit) return false;
            const int g = r.read(w, k);
            if (g != k) return false;
            used += k;
            n -= uint32_t(k);
        }
        return true;
    };
    auto varint = [&](uint32_t& v) -> bool {
        v = 0;
        for (int i = 0; i < 5; i++)
        {
            uint8_t b;
            if (!get(b)) return false;
            v |= uint32_t(b & 0x7F) << (7 * i);
            if (!(b & 0x80)) return true;
        }
        return false;
    };
    for (;;)
    {
        uint8_t b;
        if (!get(b)) return used < limit ? count : -1;   // a clean end of the stream
        uint32_t tag = b & 0x7F;
        if (b & 0x80)
        {
            uint32_t rest;
            if (!varint(rest)) return -1;
            tag |= rest << 7;
        }
        const uint32_t field = tag >> 3, wire = tag & 7;
        if (wire == 0)
        {
            uint32_t v;
            if (!varint(v)) return -1;
        }
        else if (wire == 1)
        {
            if (!skip(8)) return -1;
        }
        else if (wire == 5)
        {
            if (!skip(4)) return -1;
        }
        else if (wire == 2)
        {
            uint32_t len;
            if (!varint(len)) return -1;
            if (!skip(len)) return -1;
        }
        else
        {
            return -1;
        }
        if (field == 6 && wire == 2) count++;
    }
}

// ---- the rewritten stream ---------------------------------------------------------------------------------------------------------------------
// The file on the card never changes. A reader sees the logical stream  newHead + file[oldLen..]  instead: sequential reads and relative seeks only (what
// the closed library does: it asks for no size, never seeks, reads to a short read of 0, plug_synth T-I3). `Src` is the underlying file:
//   int read(uint8_t* p, int n)  (short read at the end, 0 at the end, < 0 an error)      bool seekCur(int offset)  (relative to the current position)
template <class Src>
struct Splice
{
    uint8_t head[kHeadMax] = {};
    int newLen = 0, oldLen = 0;
    uint32_t pos = 0;    // logical position
    uint32_t phys = 0;   // where the source is

    // The source has been read for `got` bytes from its start (got <= kHeadMax) and holds an old head of oldHeadLen bytes: the splice starts at logical 0.
    bool begin(Src& s, int got, int oldHeadLen, const uint8_t* newHead, int newHeadLen)
    {
        for (int i = 0; i < newHeadLen; i++) head[i] = newHead[i];
        newLen = newHeadLen;
        oldLen = oldHeadLen;
        pos = 0;
        phys = uint32_t(got);
        return toPhys(s, uint32_t(oldHeadLen));
    }
    int read(Src& s, uint8_t* buf, int n)
    {
        int done = 0;
        while (done < n && pos < uint32_t(newLen))
        {
            buf[done++] = head[pos++];
        }
        if (done < n)
        {
            if (phys != uint32_t(oldLen) + (pos - uint32_t(newLen))) return -1;
            const int g = s.read(buf + done, n - done);
            if (g < 0) return done ? done : g;
            done += g;
            pos += uint32_t(g);
            phys += uint32_t(g);
        }
        return done;
    }
    // a seek relative to the logical position, false and no move when it leaves the file at the front or the source refuses
    bool seekCur(Src& s, int off)
    {
        const int64_t to = int64_t(pos) + off;
        if (to < 0) return false;
        const uint32_t phTo = to < newLen ? uint32_t(oldLen) : uint32_t(oldLen) + uint32_t(to - newLen);
        if (!toPhys(s, phTo)) return false;
        pos = uint32_t(to);
        return true;
    }

  private:
    bool toPhys(Src& s, uint32_t target)
    {
        if (target == phys) return true;
        if (!s.seekCur(int(int64_t(target) - int64_t(phys)))) return false;
        phys = target;
        return true;
    }
};
}   // namespace enginealias
