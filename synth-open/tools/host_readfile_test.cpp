// Host test of host_readfile.h (review 2.1 round 8): the checked whole-file read the ELF loaders of ui_shot use. Run by run_tests.sh (job host_readfile_test).
// -DREADFILE_MUTANT builds the old unchecked read (ftell straight into resize) so the rows can be proven RED without the fix.
#include "ui_shot/host_readfile.h"
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#ifdef READFILE_MUTANT
#include <stdexcept>
#undef uishotReadFile
static bool mutantRead(const char* path, std::vector<uint8_t>& out, size_t, std::string&)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    out.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    const bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}
#define uishotReadFile mutantRead
#endif

static int fails = 0, checks = 0;
static void expect(const char* name, bool cond) { checks++; if (!cond) { fails++; printf("FAIL  %s\n", name); } else printf("ok    %s\n", name); }

int main()
{
    char dir[] = "/tmp/readfile_test.XXXXXX";
    if (!mkdtemp(dir)) return 2;
    const std::string d = dir, f1 = d + "/a.bin", f0 = d + "/empty.bin";
    { FILE* f = fopen(f1.c_str(), "wb"); const char b[] = "\x7f" "ELF1234"; fwrite(b, 1, 8, f); fclose(f); }
    { FILE* f = fopen(f0.c_str(), "wb"); fclose(f); }
    std::vector<uint8_t> v; std::string why;
    expect("regular file reads", uishotReadFile(f1.c_str(), v, 1 << 20, why) && v.size() == 8 && memcmp(v.data(), "\x7f" "ELF", 4) == 0);
    expect("empty file reads as empty", uishotReadFile(f0.c_str(), v, 1 << 20, why) && v.empty());
    expect("missing file is refused", !uishotReadFile((d + "/none").c_str(), v, 1 << 20, why));
    // a directory: fopen works, ftell gives LONG_MAX, the old code threw length_error / bad_alloc from resize
    bool dirRefused = false;
    try { dirRefused = !uishotReadFile(d.c_str(), v, 1 << 20, why); } catch (...) { dirRefused = false; }
    expect("directory is refused, no throw", dirRefused && v.empty());
#ifndef READFILE_MUTANT
    expect("over the limit is refused", !uishotReadFile(f1.c_str(), v, 4, why) && why == "larger than the limit" && v.empty());
    expect("directory reason", !uishotReadFile(d.c_str(), v, 1 << 20, why) && why == "not a regular file");
#endif
    unlink(f1.c_str()); unlink(f0.c_str()); rmdir(dir);
    printf("host_readfile_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
