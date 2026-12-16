// Host test of MIDI learn (core/source/midiLearn.h) and its project.mtff lines (learn.map, core/FileManager/mtff_codec.h): the value scaling,
// the list rules, the routing of a CC, the learn gesture, and the codec round trip with the limits and the lines a build without MIDI learn keeps.
// NOT firmware.
//
//   c++ -std=c++20 -O1 -Wall -Wextra -I synth-open -I synth-open/tools/plug_stub synth-open/tools/midi_learn_test.cpp -o /tmp/midi_learn_test
#include "plug_memfs.h"
#include "../../core/FileManager/mtff_codec.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace plug;

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}
std::string text(const char* b, int n) { return n > 0 ? std::string(b, size_t(n)) : std::string(); }
void reset() { midilearn::list = midilearn::List{}; midilearn::armed = false; midilearn::captured = -1; }
}   // namespace

int main()
{
    using namespace midilearn;
    // scale: lo at 0, hi at 127, monotone, reversed when lo > hi
    {
        const Map full{1, 2, 0, 127}, part{1, 2, 20, 100}, rev{1, 2, 100, 20}, flat{1, 2, 64, 64};
        bool id = true, mono = true, rmono = true;
        for (int v = 0; v < 128; v++)
        {
            id = id && scale(full, uint8_t(v)) == v;
            if (v) mono = mono && scale(part, uint8_t(v)) >= scale(part, uint8_t(v - 1));
            if (v) rmono = rmono && scale(rev, uint8_t(v)) <= scale(rev, uint8_t(v - 1));
        }
        check(id, "scale: 0..127 is the identity");
        check(scale(part, 0) == 20 && scale(part, 127) == 100 && mono, "scale: 20..100 starts at 20, ends at 100, never falls");
        check(scale(rev, 0) == 100 && scale(rev, 127) == 20 && rmono, "scale: a min above the max turns the knob around");
        check(scale(flat, 0) == 64 && scale(flat, 127) == 64 && scale(flat, 50) == 64, "scale: min = max is a constant");
        check(scale(Map{0, 0, 0, 1}, 63) <= 1 && scale(Map{0, 0, 127, 127}, 127) == 127, "scale: stays in 0..127");
    }
    // the list
    {
        reset();
        check(set(0, Map{23, 1, 0, 127}) && list.n == 1, "list: slot 0 of an empty list adds");
        check(!set(2, Map{24, 1, 0, 127}) && list.n == 1, "list: a slot past the end is refused");
        check(!set(0, Map{128, 1, 0, 127}) && !set(0, Map{1, 128, 0, 127}) && !set(0, Map{1, 1, 128, 127}) && !set(0, Map{1, 1, 0, 128}), "list: a field above 127 is refused");
        check(set(1, Map{24, 71, 10, 90}) && set(2, Map{23, 72, 0, 127}) && list.n == 3, "list: three mappings, two of them on CC 23");
        check(has(23) && has(24) && !has(25), "list: has");
        std::vector<std::pair<int, int>> got;
        const int hits = route(23, 127, [&](uint8_t out, uint8_t v) { got.push_back({out, v}); });
        check(hits == 2 && got.size() == 2 && got[0] == std::make_pair(1, 127) && got[1] == std::make_pair(72, 127), "route: one CC moves every target it has, in list order");
        got.clear();
        check(route(24, 0, [&](uint8_t out, uint8_t v) { got.push_back({out, v}); }) == 1 && got[0] == std::make_pair(71, 10), "route: the range applies");
        check(route(25, 5, [&](uint8_t, uint8_t) {}) == 0, "route: a CC with no mapping returns 0 (the fixed meaning stays)");
        remove(0);
        check(list.n == 2 && list.m[0].in == 24 && list.m[1].in == 23, "remove: the ones after move up");
        remove(5);
        check(list.n == 2, "remove: past the end does nothing");
        reset();
        bool full = true;
        for (int i = 0; i < kMax; i++) full = full && set(i, Map{uint8_t(i), uint8_t(i), 0, 127});
        check(full && list.n == kMax && !set(kMax, Map{0, 0, 0, 127}), "list: 128 mappings fit and a 129th is refused");
    }
    // the learn gesture
    {
        reset();
        check(!capture(10) && captured == -1, "gesture: not armed, a CC is not taken");
        armed = true;
        check(capture(10) && !armed && captured == 10, "gesture: armed, the next CC is taken and the gesture ends");
        check(!capture(11) && takeCaptured() == 10 && takeCaptured() == -1, "gesture: only one CC is taken, taking it clears it");
    }
    // targets
    {
        check(sizeof(kTargetName) / sizeof(kTargetName[0]) == size_t(kTargets) + 1, "targets: a name for every id and one more for Custom");
        bool uniq = true, ok = true;
        for (int i = 0; i < kTargets; i++)
        {
            ok = ok && kTargetId[i] < 128 && targetIndex(kTargetId[i]) == i;
            for (int k = 0; k < i; k++) uniq = uniq && kTargetId[i] != kTargetId[k];
        }
        check(uniq && ok, "targets: ids are unique, below 128 and found again by targetIndex");
        check(targetIndex(100) == kTargets && targetIndex(71) == 0, "targets: an id the list does not name is Custom");
    }
    // the codec
    {
        char out[40960];
        reset();
        Mtff m{};
        m.learn = &list;
        check(!mtffAny(m) && mtffWrite(m, "", 0, out, sizeof(out)) == 0, "codec: no mapping, no file");
        set(0, Map{23, 1, 20, 100});
        set(1, Map{24, 71, 127, 0});
        check(mtffAny(m), "codec: a mapping is a setting");
        const int n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\nlearn.map 23 1 20 100\nlearn.map 24 71 127 0\n", "codec: written one line per mapping, in list order");
        const std::string file = text(out, n);
        reset();
        Mtff r{};
        r.learn = &list;
        check(mtffRead(file.data(), int(file.size()), r) && list.n == 2 && list.m[0].in == 23 && list.m[0].out == 1 && list.m[0].lo == 20 && list.m[0].hi == 100 &&
                list.m[1].in == 24 && list.m[1].out == 71 && list.m[1].lo == 127 && list.m[1].hi == 0,
              "codec: read back as written");
        // bad lines
        const char* bad = "tffproj 1\nlearn.map 1 2 3\nlearn.map 1 2 3 4 5\nlearn.map 128 2 3 4\nlearn.map 1 2 3 128\nlearn.map x 2 3 4\nlearn.mapx 1 2 3 4\nlearn.map 5 6 7 8\n";
        check(mtffRead(bad, int(strlen(bad)), r) && list.n == 1 && list.m[0].in == 5 && list.m[0].hi == 8, "codec: a line with too few or too many numbers, a number above 127 and another key are dropped");
        // a project that is not read again starts empty
        const char* none = "tffproj 1\nseed.take 3\n";
        set(0, Map{1, 1, 0, 127});
        check(mtffRead(none, int(strlen(none)), r) && list.n == 0, "codec: a file without the key clears the list");
        // 128 lines and a 129th
        std::string big = "tffproj 1\n";
        for (int i = 0; i < 129; i++) big += "learn.map " + std::to_string(i % 128) + " 71 0 127\n";
        check(mtffRead(big.data(), int(big.size()), r) && list.n == kMax, "codec: 128 lines are read, the 129th is dropped");
        Mtff w{};
        w.learn = &list;
        const int bn = mtffWrite(w, "", 0, out, sizeof(out));
        check(bn > 0 && bn < 3500 + 16, "codec: 128 mappings are under 3.5 KB of the file");
        // a stale file still applies it
        r.learn = &list;
        const char* stale = "tffproj 1\nmt 3a51c2e0 2324\nlearn.map 9 1 0 127\n";
        check(mtffRead(stale, int(strlen(stale)), r, false) && list.n == 1, "codec: project wide, applies without the slot bound keys too");
        // order and unknown lines: the key is regenerated in file order, the others kept
        reset();
        set(0, Map{7, 73, 0, 127});
        Mtff k{};
        k.learn = &list;
        k.depth = 100;
        const char* raw = "tffproj 1\nlearn.map 1 1 1 1\nx.future 1\nlearn.map 2 2 2 2\n";
        const int kn = mtffWrite(k, raw, int(strlen(raw)), out, sizeof(out));
        check(text(out, kn) == "tffproj 1\nstrum.ramp 100\nlearn.map 7 73 0 127\nx.future 1\n", "codec: old learn.map lines are replaced by the live list, unknown lines kept");
        // a build without MIDI learn keeps the lines as unknown lines
        Mtff nolearn{};
        nolearn.depth = 100;
        const int nn = mtffWrite(nolearn, raw, int(strlen(raw)), out, sizeof(out));
        check(text(out, nn) == "tffproj 1\nstrum.ramp 100\nlearn.map 1 1 1 1\nx.future 1\nlearn.map 2 2 2 2\n", "codec: without the list the lines are kept byte exact");
        // the list emptied: the key is gone and the file is the old one
        reset();
        const int en = mtffWrite(k, "tffproj 1\nlearn.map 1 1 1 1\n", 28, out, sizeof(out));
        check(text(out, en) == "tffproj 1\nstrum.ramp 100\n", "codec: an emptied list removes its lines");
        // the codec fills the list the Mtff points at, not the global one (review finding R2-34): a second list takes the lines
        {
            reset();
            set(0, Map{99, 98, 0, 127});
            List other{};
            Mtff o{};
            o.learn = &other;
            const char* two = "tffproj 1\nlearn.map 1 2 3 4\nlearn.map 5 6 7 8\n";
            check(mtffRead(two, int(strlen(two)), o) && other.n == 2 && other.m[1].in == 5, "codec: learn.map fills the list the Mtff names");
            check(list.n == 1 && list.m[0].in == 99, "codec: ... and leaves the global list as it was");
        }
        // CRLF
        const char* crlf = "tffproj 1\r\nlearn.map 4 5 6 7\r\n";
        check(mtffRead(crlf, int(strlen(crlf)), r) && list.n == 1 && list.m[0].hi == 7, "codec: CRLF files read");
    }
    printf("%s (%d failing)\n", g_fail ? "RED" : "GREEN", g_fail);
    return g_fail ? 1 : 0;
}
