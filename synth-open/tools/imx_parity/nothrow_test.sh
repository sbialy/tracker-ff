#!/bin/sh
# Review 2.1 R2-1: on Tracker+ and Mini `new (std::nothrow)` must return null on a full heap instead of the malloc guard's endless spin.
# The two nothrow operators of platforms/imx/source/PlatformTrackerIMX.cpp are cut out of the source, renamed (the host has its own
# operator new) and run against a _malloc_r that finds no room and a guarded malloc that counts its hits (the unit spins there for good).
# hostAlloc of synth-open/plug_host.cpp (an insert plugin's heap request, PLATFORM_IMX branch) is cut out the same way and run against them.
#   synth-open/tools/imx_parity/nothrow_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/nothrow.XXXXXX"); trap 'rm -rf "$T"' EXIT
F="$ROOT/platforms/imx/source/PlatformTrackerIMX.cpp"
awk '/^void\* operator new(\[\])?\(size_t size, const std::nothrow_t&\) noexcept/{on=1} on{print} on&&/^}/{on=0}' "$F" \
  | sed -e 's/operator new\[\](/nothrow_new_arr(/' -e 's/operator new(/nothrow_new(/' -e 's/const std::nothrow_t&/int/' > "$T/nothrow.inc"
[ "$(grep -c '^void\* nothrow_new' "$T/nothrow.inc")" = 2 ] || { echo "nothrow_test: the two nothrow operators not found"; echo FAIL; exit 1; }
awk '/^void\* hostAlloc\(uint32_t bytes, uint32_t flags\)/{on=1} on{print} on&&/^}/{on=0}' "$ROOT/synth-open/plug_host.cpp" > "$T/hostalloc.inc"
grep -q 'return p;' "$T/hostalloc.inc" || { echo "nothrow_test: hostAlloc not found in synth-open/plug_host.cpp"; echo FAIL; exit 1; }
cat > "$T/run.cpp" <<'CPP'
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
namespace imx
{
struct _reent;
static bool g_room = false;
static int g_guardHits = 0;
static unsigned char g_block[64];
static void* _malloc_r(_reent*, size_t) { return g_room ? g_block : nullptr; }
// the image's malloc: _malloc_r plus the guard (a null spins for good on the unit, counted here)
static void* malloc(size_t n) { void* p = _malloc_r(nullptr, n); if (!p) g_guardHits++; return p; }
#include "nothrow.inc"
// what hostAlloc of plug_host.cpp reads: one insert slot, its SDRAM arena and its 4 heap blocks
constexpr uint32_t kArenaPerSlot = 64;
static uint8_t s_arena[1][kArenaPerSlot];
struct Slot { void* heap[4]; uint8_t nHeap; uint32_t arenaUsed; };
static Slot s_slots[1];
static int s_allocSlot = 0;
#define PLATFORM_IMX 1
#include "hostalloc.inc"
#undef PLATFORM_IMX
} // namespace imx
int main()
{
    int fail = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); fail += !ok; };
    imx::g_room = false;
    void* a = imx::nothrow_new(53248, 0);
    void* b = imx::nothrow_new_arr(4096, 0);
    check(a == nullptr && b == nullptr, "N1 nothrow new and new[] return null on a full heap");
    check(imx::g_guardHits == 0, "N2 the malloc guard (the unit's endless spin) is not reached");
    imx::g_room = true;
    check(imx::nothrow_new(16, 0) == imx::g_block && imx::nothrow_new_arr(16, 0) == imx::g_block, "N3 with room both return the block");
    imx::g_room = false;
    imx::g_guardHits = 0;
    check(imx::hostAlloc(53248, 0) == nullptr && imx::s_slots[0].nHeap == 0, "N4 an insert plugin's heap request on a full heap gets null (plug_host.cpp hostAlloc)");
    check(imx::g_guardHits == 0, "N5 hostAlloc does not reach the malloc guard");
    imx::g_room = true;
    check(imx::hostAlloc(16, 0) == imx::g_block && imx::s_slots[0].nHeap == 1, "N6 with room hostAlloc keeps the block");
    (void)static_cast<void* (*)(std::size_t)>(imx::malloc);
    printf("%s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}
CPP
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$T/run.cpp" -o "$T/run"
"$T/run"
