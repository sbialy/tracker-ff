// Replacing a file on the SD card without ever leaving it empty or cut: the new content is written whole to <path>.tmp (closed), then takes
// the place of <path>. Stock code removed the file and wrote it again, so a power cut mid write left an empty or partial pattern
// (poly-neon-review-210 finding 20). Plain C++ over a file type with exists / remove / rename (the platform FileSystem), so the host test
// runs the same code on an in-memory card with FatFs rename rules that loses power at any step.
#pragma once

#include <stddef.h>
#include <stdio.h>

namespace filereplace
{
// The longest path the FileManager builds (PATCH_SIZE 255 with the terminator) plus ".tmp" / ".bak". The names are built in static buffers:
// the card operations run in the main loop only, one at a time, and the main stack is shared with the audio interrupt
constexpr size_t kPathMax = 255 + 4 + 1;

// <path><ext> into out (kPathMax bytes). False when it does not fit
inline bool name(char* out, const char* path, const char* ext)
{
    const int n = snprintf(out, kPathMax, "%s%s", path, ext);
    return n > 0 && size_t(n) < kPathMax;
}

// The two names, defined once (fileManagerPattern.cpp, in the SDRAM: every use writes the name first). commit() and recover() build
// <path>.bak in g_bak, tmpOf() <path>.tmp in g_tmp: the name a caller holds while it writes and then hands to commit()
extern char g_bak[kPathMax];
extern char g_tmp[kPathMax];
inline char* bakBuf() { return g_bak; }

// <path>.tmp (in g_tmp), nullptr when it does not fit
inline const char* tmpOf(const char* path)
{
    return name(g_tmp, path, ".tmp") ? g_tmp : nullptr;
}

// tmp (written and closed) becomes path. FatFs does not rename over a file, so the old one steps aside as <path>.bak and is removed once
// tmp is in place. A cut between the two renames leaves <path>.bak (the old file) and tmp: recover() moves the .bak back, tmp is never
// promoted (it may be the half written one). False: nothing was replaced, path is as it was (or still at <path>.bak for recover()).
template <class Fs> bool commit(Fs& fs, const char* tmp, const char* path)
{
    char* const bak = bakBuf();
    if (!name(bak, path, ".bak")) return false;
    const bool hadOld = fs.exists(path);
    if (hadOld)
    {
        if (fs.exists(bak) && !fs.remove(bak)) return false;   // an older version left by an earlier replace whose delete failed
        if (!fs.rename(path, bak)) return false;
    }
    if (!fs.rename(tmp, path))
    {
        if (hadOld) fs.rename(bak, path);
        return false;
    }
    if (fs.exists(bak)) fs.remove(bak);   // best effort: the old file is not needed any more
    return true;
}

// Before a read of path: when it is absent and an interrupted commit left the old file at <path>.bak, the .bak goes back. True when path is
// there afterwards
template <class Fs> bool recover(Fs& fs, const char* path)
{
    if (fs.exists(path)) return true;
    char* const bak = bakBuf();
    if (!name(bak, path, ".bak") || !fs.exists(bak)) return false;
    return fs.rename(bak, path);
}

// The FileSystem of the platform as the templates want it (a pointer, the core's fileSystem)
template <class P> struct Ptr
{
    P* p;
    bool exists(const char* f) { return p->exists(f); }
    bool remove(const char* f) { return p->remove(f); }
    bool rename(const char* a, const char* b) { return p->rename(a, b); }
};
template <class P> bool commitOn(P* fs, const char* tmp, const char* path)
{
    Ptr<P> o{fs};
    return commit(o, tmp, path);
}
template <class P> bool recoverOn(P* fs, const char* path)
{
    Ptr<P> o{fs};
    return recover(o, path);
}
}   // namespace filereplace
