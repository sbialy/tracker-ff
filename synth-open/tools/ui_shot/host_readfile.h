#pragma once
// Whole-file read for the ui_shot host tools that load an ELF image (loadAxf in host_ucbridge.cpp, the plus_synth harness in host_plusproxy.cpp).
// The old code sized its vector from an unchecked ftell: fopen("rb") succeeds on a directory on macOS and ftell then gives LONG_MAX, or -1 on a
// failed seek, and vector::resize aborted at static init (plus_ttype_vel_sim crashed once under load, review 2.1 delta round 0). Here a path that is
// not a regular file, a failed seek or tell, a size over maxBytes and a short read all return false with a reason, and out stays empty.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <sys/stat.h>

inline bool uishotReadFile(const char* path, std::vector<uint8_t>& out, size_t maxBytes, std::string& why)
{
    out.clear();
    FILE* f = fopen(path, "rb");
    if (!f) { why = "cannot open"; return false; }
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) { fclose(f); why = "not a regular file"; return false; }
    long sz = -1;
    if (fseek(f, 0, SEEK_END) == 0) sz = ftell(f);
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); why = "cannot get the size"; return false; }
    if (size_t(sz) > maxBytes) { fclose(f); why = "larger than the limit"; return false; }
    out.resize(size_t(sz));
    const bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    if (!ok) { out.clear(); why = "short read"; return false; }
    return true;
}
