// Stored numbers of the CE .psyn engines (PsynSynthVoice.cpp scan) and their record on the card, no platform dependency
// (psyn_ids_test.cpp runs it on the host).
//
// A project stores a .psyn engine as one number in kFirst..kFirst+kCount-1, so a number must never name another engine later, after a
// reboot, a new file or a deleted one (2.1 delta review finding 2: a probe in file name order moved numbers between engines, and the
// part then opened the other engine and saved its parameters over the first one's patch). The number is a function of the engine's
// code name: the map below keeps every code name the card has ever listed (kMapFile, one line "<number> <code name>" per engine),
// a new code name takes the first number free in the map from the FNV-1a hash of its name, and a number is never given back.
// A second file with a code name the scan has already met is refused (the same engine twice), the first one in file name order plays.
#pragma once

#include <cstdint>
#include <cstring>

namespace polysynth
{
namespace psynimx
{
constexpr int kFileNameBytes = 48;   // a .psyn file name with its NUL, the Io's names are this far apart

// "<name>.psyn", any case, shorter than kFileNameBytes
inline bool isPsynFile(const char* n)
{
    const size_t l = std::strlen(n);
    return l > 5 && l < size_t(kFileNameBytes) && n[l - 5] == '.' && (n[l - 4] | 0x20) == 'p' && (n[l - 3] | 0x20) == 's' &&
           (n[l - 2] | 0x20) == 'y' && (n[l - 1] | 0x20) == 'n';
}

namespace ids
{
constexpr int kFirst = 224;   // PsynSynthVoice.h kStoredFirst
constexpr int kCount = 32;    // .. kStoredLast
constexpr int kCode = 8;      // PsynHeader::code_name, NUL included
constexpr const char* kMapFile = "/System/Synths/psyn_ids.txt";   // the default, number() takes the file of the card (CardLayout.h kSynths + /psyn_ids.txt)
constexpr int kTextMax = kCount * 16;   // "255 " + 7 chars + "\n" = 12 B a line
constexpr int16_t kDuplicate = -1;      // assign: the code name of an earlier entry
constexpr int16_t kFull = -2;           // assign: every number is taken
constexpr int16_t kUnsaved = -3;        // number: a new number the card did not take (kMapFile not written)

struct Map
{
    char code[kCount][kCode];   // the code name of stored number kFirst + i, "" free
};

inline void clear(Map& m) { std::memset(&m, 0, sizeof m); }

// length of a code name, at most kCode
inline int codeLen(const char* c)
{
    int l = 0;
    while (l < kCode && c[l]) l++;
    return l;
}

// A code name the map can hold: 1..7 printable chars (the text form is one line per number)
inline bool validCode(const char* c)
{
    const int l = codeLen(c);
    if (l == 0 || l >= kCode) return false;
    for (int i = 0; i < l; i++)
        if (uint8_t(c[i]) < 0x20 || c[i] == 0x7f) return false;
    return true;
}

// stored number of code name c, -1 none
inline int find(const Map& m, const char* c)
{
    for (int i = 0; i < kCount; i++)
        if (m.code[i][0] && !std::strncmp(m.code[i], c, kCode)) return kFirst + i;
    return -1;
}

// The text form: lines "<number> <code name>", a CR before the LF is fine. A bad line, a number out of range and a number or code name
// met before are skipped
inline void parse(Map& m, const char* t, int len)
{
    clear(m);
    int i = 0;
    while (i < len)
    {
        int e = i;
        while (e < len && t[e] != '\n') e++;
        int p = i, num = 0, digits = 0;
        while (p < e && t[p] >= '0' && t[p] <= '9' && digits < 4)
        {
            num = num * 10 + (t[p] - '0');
            p++;
            digits++;
        }
        if (digits && p < e && t[p] == ' ')
        {
            p++;
            int q = e;
            if (q > p && t[q - 1] == '\r') q--;
            char c[kCode] = {};
            const int l = q - p;
            if (l > 0 && l < kCode) std::memcpy(c, t + p, size_t(l));
            if (l > 0 && l < kCode && validCode(c) && num >= kFirst && num < kFirst + kCount && !m.code[num - kFirst][0] && find(m, c) < 0)
                std::memcpy(m.code[num - kFirst], c, kCode);
        }
        i = e + 1;
    }
}

// The text form of m into out (cap >= kTextMax), returns its length
inline int format(const Map& m, char* out, int cap)
{
    int n = 0;
    for (int i = 0; i < kCount; i++)
    {
        if (!m.code[i][0]) continue;
        const int num = kFirst + i;
        const int l = codeLen(m.code[i]);
        if (n + 4 + l + 1 > cap) break;
        out[n++] = char('0' + num / 100);
        out[n++] = char('0' + num / 10 % 10);
        out[n++] = char('0' + num % 10);
        out[n++] = ' ';
        std::memcpy(out + n, m.code[i], size_t(l));
        n += l;
        out[n++] = '\n';
    }
    return n;
}

// Gives the n code names of one scan (file name order, each validCode) their stored numbers in out: the map's number, else the first
// number free in the map from hash[i] (taken into m), kDuplicate when an earlier entry has the same code name, kFull when the map has no
// free number. Returns how many code names joined the map.
inline int assign(Map& m, const char* const* codes, const uint32_t* hash, int n, int16_t* out)
{
    int fresh = 0;
    for (int i = 0; i < n; i++)
    {
        bool dup = false;
        for (int j = 0; j < i && !dup; j++)
            dup = !std::strncmp(codes[j], codes[i], kCode);
        if (dup)
        {
            out[i] = kDuplicate;
            continue;
        }
        int st = find(m, codes[i]);
        for (int k = 0; k < kCount && st < 0; k++)
        {
            const int slot = int((hash[i] + uint32_t(k)) % uint32_t(kCount));
            if (m.code[slot][0]) continue;
            std::strncpy(m.code[slot], codes[i], kCode - 1);
            m.code[slot][kCode - 1] = '\0';
            st = kFirst + slot;
            fresh++;
        }
        out[i] = int16_t(st < 0 ? kFull : st);
    }
    return fresh;
}

// One scan's numbering against the card: reads kMapFile into m (text is its buffer, cap >= kTextMax), assigns the n code names, writes
// the map back when a code name joined, and gives out[i] as assign does, or kUnsaved for a new number the write did not keep (a number
// only this session knows could go to another engine after a reboot). A failed read is tried once more before the map counts as empty.
inline void number(int32_t (*read)(const char*, uint32_t, void*, uint32_t), int32_t (*write)(const char*, const void*, uint32_t), Map& m,
                   char* text, int cap, const char* const* codes, const uint32_t* hash, int n, int16_t* out, const char* mapFile = kMapFile)
{
    int32_t got = read(mapFile, 0, text, uint32_t(cap));
    if (got < 0) got = read(mapFile, 0, text, uint32_t(cap));
    parse(m, text, got > 0 ? int(got) : 0);
    bool known[kCount] = {};
    for (int i = 0; i < n && i < kCount; i++)
        known[i] = find(m, codes[i]) >= 0;
    if (assign(m, codes, hash, n, out) == 0) return;
    const int len = format(m, text, cap);
    if (write && write(mapFile, text, uint32_t(len)) == len) return;
    for (int i = 0; i < n && i < kCount; i++)
        if (out[i] >= 0 && !known[i]) out[i] = kUnsaved;
}
}   // namespace ids
}   // namespace psynimx
}   // namespace polysynth
