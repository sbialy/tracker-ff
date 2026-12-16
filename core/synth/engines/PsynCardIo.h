// The card access of the CE .psyn host (PsynSynthVoice.h Io) over the platform FileSystem. Synth.cpp wraps these for the image,
// psyn_io_test.cpp drives them through a FileSystem double with the IMX listDirContents contract (2.1 delta review finding 1).
#pragma once

#include "Platform.h"
#include "PsynIds.h"   // isPsynFile, kFileNameBytes

#include <cstdio>
#include <cstring>

namespace polysynth
{
namespace psynimx
{
// Up to max .psyn names of dir into names (kFileNameBytes apart), in the listing's order, returns the count. listDirContents reads
// `count` as the capacity of `list` and writes back how many it filled (IMX FileSystemImpl.cpp: with count 0 its loop never runs, the
// assert is compiled out by -DNDEBUG). Only .psyn names take a place, so other files of the folder never crowd one out.
inline int cardList(::FileSystem& fs, const char* dir, char* names, int max)
{
    constexpr int kName = kFileNameBytes;
    char buf[32 * kName];
    char* list[32 * kName / 7 + 1];   // the shortest name "x.psyn" takes 7 B of buf: every pointer it can write fits
    int count = int(sizeof list / sizeof list[0]);
    fs.listDirContents(dir, ::FileSystem::kFiles, [](const char* n) { return isPsynFile(n); }, buf, int(sizeof buf), kName - 1, count, list);
    int n = 0;
    for (int i = 0; i < count && n < max; i++)
    {
        snprintf(names + n * kName, kName, "%s", list[i]);
        n++;
    }
    return n;
}

inline int32_t cardRead(::FileSystem& fs, const char* path, uint32_t off, void* buf, uint32_t cap)
{
    auto [ok, f] = fs.openFile(path, ::FileSystem::FileOpenMode::kRead);
    if (!ok)
    {
        return -1;
    }
    int32_t n = -1;
    if (!off || fs.seekFile(off, f))
    {
        n = fs.readFile(buf, cap, f);
    }
    fs.closeFile(f);
    return n;
}

inline int32_t cardWrite(::FileSystem& fs, const char* path, const void* buf, uint32_t len)
{
    auto [ok, f] = fs.openFile(path, ::FileSystem::FileOpenMode::kWriteCreateNew);
    if (!ok)
    {
        return -1;
    }
    const int32_t n = len ? fs.writeFile(buf, len, f) : 0;
    fs.closeFile(f);
    return n;
}
}   // namespace psynimx
}   // namespace polysynth
