// Host test of project.mtff (core/FileManager/mtff_codec.h): the text codec and the file rules the firmware runs on project load, Workspace
// save, project open and Save / Save As (plug_host.cpp calls the same templates on the SD card), on an in-memory card with FatFs
// rename rules that fails or loses power at any step. NOT firmware.
//
//   c++ -std=c++20 -O1 -Wall -I synth-open -I synth-open/tools/plug_stub synth-open/tools/plug_mtff_test.cpp \
//       -o /tmp/plug_mtff_test && /tmp/plug_mtff_test
#include "plug_memfs.h"

// mtffMigrate records its calls here (the hook is empty in the firmware)
#include <vector>
struct MigrateCall
{
    unsigned fileFormat, ourFormat;
    unsigned long fileFf, ourFf;
    int depth;   // m.depth as the hook saw it
};
static std::vector<MigrateCall> g_migrate;
#define MTFF_MIGRATE_PROBE(m, file, ours) g_migrate.push_back({file.format, ours.format, file.ff, ours.ff, int((m).depth)})
// Tracker+ and Mini layout (synth.N.auto.K lines) unless the build is the MK66 one (-DMTFF_NO_SYNTH_AUTO: the same lines are unknown lines)
#ifndef MTFF_NO_SYNTH_AUTO
#define MTFF_SYNTH_AUTO 1
#endif
#include "../../core/FileManager/mtff_codec.h"

#include <cstdio>
#include <string>

using namespace plug;
using plug_test::MemFs;

namespace
{
int g_fail = 0;
void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

constexpr const char* kWs = "Workspace/project.mtff";
constexpr const char* kProj = "Projects/Song/project.mtff";

// one project.mtff the way plug_host.cpp holds it: raw text, parsed state, what the load found
struct Host
{
    char raw[kMtffMax];
    int rawN = 0;
    Mtff m{};
    SidecarState st = SidecarState::kNone;
    bool openStale = false;
    MtStamp stamp{};
    char tmp[kMtffMax];
    parts::List pl{};
    tables::Pool tp{};
    Host()
    {
        m.parts = &pl;
        m.tables = &tp;   // every Host test runs with the table pool: a project without tables must give the very same files
        tables::poolClear(tp);
    }
};

SidecarState load(MemFs& fs, Host& h, const char* path = kWs)
{
    h.st = mtffLoadStep(fs, path, h.raw, kMtffMax, h.m, h.rawN, h.openStale, h.stamp, h.tmp, sizeof(h.tmp));
    return h.st;
}
bool save(MemFs& fs, Host& h, int depth, const char* path = kWs)
{
    h.m.depth = uint8_t(depth);
    h.m.hasStamp = h.stamp.valid;
    h.m.crc = h.stamp.crc;
    h.m.size = h.stamp.size;
    return mtffSave(fs, path, h.m, h.st, h.raw, h.rawN, kMtffMax, h.tmp, sizeof(h.tmp));
}
bool hasContent(const Host& h)
{
    char t[kMtffMax + 64];
    return mtffWrite(h.m, h.raw, h.rawN, t, sizeof(t)) != 0;
}
std::string text(const char* b, int n) { return std::string(b, size_t(n)); }
}   // namespace

int main()
{
    char out[16384];   // the PARTS=0 case below writes a second copy at out + 8192

    // ---- codec
    {
        Mtff m{};
        check(mtffWrite(m, "", 0, out, sizeof(out)) == 0, "codec: depth 0 and nothing kept is no file (write gives 0)");
        m.hasStamp = true;
        m.crc = 0x3a51c2e0u;
        m.size = 2324;
        check(mtffWrite(m, "", 0, out, sizeof(out)) == 0, "codec: a stamp alone is no file either");
        m.depth = 100;
        int n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\nmt 3a51c2e0 2324\nstrum.ramp 100\n", "codec: header, stamp, strum.ramp 100");
        {   // eng.ours (engine switch, core/synth/synth_engineset.h): a bit per part, 1..7, written after the strum ramp, kept by a file of other keys
            Mtff e{};
            e.engOurs = 5;
            int en = mtffWrite(e, "", 0, out + 4096, 4096);
            check(en > 0 && text(out + 4096, en) == "tffproj 1\neng.ours 5\n", "codec: eng.ours alone is a file (mask 5)");
            Mtff er{};
            check(mtffRead(out + 4096, en, er) && er.engOurs == 5, "codec: eng.ours reads back");
            const char* bad[] = { "tffproj 1\neng.ours 0\n", "tffproj 1\neng.ours 8\n", "tffproj 1\neng.ours 3 4\n", "tffproj 1\neng.ours x\n" };
            bool none = true;
            for (const char* b : bad)
            {
                Mtff br{};
                none = none && mtffRead(b, int(strlen(b)), br) && br.engOurs == 0;
            }
            check(none, "codec: eng.ours 0, 8, two numbers or text reads as no mask");
        }
        {   // eng.done (the original's one question, mtffMigrate): alone it is a file, reads back, only the value 1 counts, kept beside eng.ours
            Mtff e{};
            e.engDone = 1;
            int en = mtffWrite(e, "", 0, out + 4096, 4096);
            check(en > 0 && text(out + 4096, en) == "tffproj 1\neng.done 1\n", "codec: eng.done alone is a file");
            Mtff er{};
            check(mtffRead(out + 4096, en, er) && er.engDone == 1 && er.engOurs == 0, "codec: eng.done reads back");
            e.engOurs = 1;
            en = mtffWrite(e, "", 0, out + 4096, 4096);
            check(text(out + 4096, en) == "tffproj 1\neng.ours 1\neng.done 1\n", "codec: eng.ours then eng.done, the answer Yes");
            const char* bad[] = { "tffproj 1\neng.done 0\n", "tffproj 1\neng.done 2\n", "tffproj 1\neng.done x\n" };
            bool none = true;
            for (const char* b : bad)
            {
                Mtff br{};
                none = none && mtffRead(b, int(strlen(b)), br) && br.engDone == 0;
            }
            check(none, "codec: eng.done 0, 2 or text reads as not answered");
        }
        {   // mtffEngOurs (Tracker+ and Mini read eng.ours with it, no 304 B Mtff): the same answer as mtffRead on every shape of file
            const char* cases[] = { "tffproj 1\neng.ours 5\n", "tffproj 1 ff=2.1.0\r\nstrum.ramp 50\r\neng.ours 3\r\neng.done 1\r\n", "tffproj 1\neng.ours 0\n",
                                    "tffproj 1\neng.ours 8\n", "tffproj 1\neng.ours 3 4\n", "tffproj 1\neng.ours x\n", "tffproj 1\neng.ours 2\neng.ours 9\n",
                                    "tffproj 1\neng.ours 2\neng.ours 4\n", "tffproj 2\neng.ours 5\n", "tffproj 1\n", "tffproj\neng.ours 5\n", "tffproj x\neng.ours 5\n",
                                    "not a project\neng.ours 5\n", "tffproj 1\neng.oursX 5\n", "tffproj 1\neng.ours\n", "tffproj 1\neng.ours 7" };
            bool same = true;
            for (const char* c : cases)
            {
                Mtff cr{};
                const bool ok = mtffRead(c, int(strlen(c)), cr);
                const uint8_t want = ok && !cr.newer ? cr.engOurs : uint8_t(0);
                if (mtffEngOurs(c, int(strlen(c))) != want)
                {
                    same = false;
                    printf("mtffEngOurs differs on: %s\n", c);
                }
            }
            check(same, "codec: mtffEngOurs equals mtffRead's engOurs on 16 shapes of file (newer, bad value, last line wins, CRLF, no header)");
        }
        Mtff r;
        check(mtffRead(out, n, r) && r.depth == 100 && r.hasStamp && r.crc == 0x3a51c2e0u && r.size == 2324 && !r.newer, "codec: round trip");
        m.depth = 37;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(mtffRead(out, n, r) && r.depth == 37, "codec: depth 37 round trips");
        const char* noKey = "tffproj 1\nmt 00000001 10\n";
        check(mtffRead(noKey, int(strlen(noKey)), r) && r.depth == 0, "codec: no strum.ramp line reads as 0 (off, the 1.3.0 sound)");
        const char* big = "tffproj 1\nstrum.ramp 250\n";
        check(mtffRead(big, int(strlen(big)), r) && r.depth == 100, "codec: a value over 100 reads as 100");
        const char* junk = "tffproj 1\nstrum.ramp abc\nstrum.ramp\nstrum.rampX 5\nmt zz 1\n";
        check(mtffRead(junk, int(strlen(junk)), r) && r.depth == 0 && !r.hasStamp, "codec: a value that does not parse, a key prefix and a bad stamp are ignored");
        const char* crlf = "tffproj 1\r\nmt 0000abcd 2324\r\nstrum.ramp 60\r\n";
        check(mtffRead(crlf, int(strlen(crlf)), r) && r.depth == 60 && r.hasStamp && r.crc == 0xabcdu && r.size == 2324, "codec: CRLF lines");
        const char* none = "not a project file\nstrum.ramp 100\n";
        check(!mtffRead(none, int(strlen(none)), r) && r.depth == 0, "codec: a file without the first line is not a project.mtff");
        const char* newer = "tffproj 2\nstrum.ramp 100\nfuture 1\n";
        check(mtffRead(newer, int(strlen(newer)), r) && r.newer && r.depth == 0, "codec: a higher major reads as newer, nothing applied");
        check(!mtffRead("", 0, r), "codec: an empty file is not a project.mtff");
    }
    {   // unknown lines are kept, byte exact, in file order, after the known ones
        const char* raw = "tffproj 1\nmt 11111111 99\nx.future-key some value  with spaces\nstrum.ramp 80\nshadow.sat 128\nx.crlf 1\r\nparked.part.1.engine 83 Pluck\n";
        Mtff m{};
        check(mtffRead(raw, int(strlen(raw)), m) && m.depth == 80, "keep: parse");
        m.hasStamp = true;
        m.crc = 0xdeadbeefu;
        m.size = 2324;
        m.depth = 55;
        const int n = mtffWrite(m, raw, int(strlen(raw)), out, sizeof(out));
        check(text(out, n) == "tffproj 1\nmt deadbeef 2324\nstrum.ramp 55\nx.future-key some value  with spaces\nshadow.sat 128\nx.crlf 1\r\nparked.part.1.engine 83 Pluck\n",
              "keep: known lines regenerated (fresh stamp, new depth), unknown lines byte exact in order, parked lines kept");
        m.depth = 0;
        const int n0 = mtffWrite(m, raw, int(strlen(raw)), out, sizeof(out));
        check(n0 > 0 && text(out, n0).find("strum.ramp") == std::string::npos && text(out, n0).find("shadow.sat 128\n") != std::string::npos,
              "keep: depth 0 with kept lines is a file without the strum.ramp line");
        const char* dup = "tffproj 1\nstrum.ramp 10\nstrum.ramp 20\nmt 1 2\nmt 3 4\n";
        m.depth = 0;
        check(mtffWrite(m, dup, int(strlen(dup)), out, sizeof(out)) == 0, "keep: duplicate known keys are dropped (nothing else kept = no file)");
        check(mtffWrite(m, raw, int(strlen(raw)), out, 70) == -1, "cap: a text that does not fit the cap is refused, not cut");
        check(mtffWrite(m, raw, int(strlen(raw)), out, 20) == -1, "cap: a cap below the head is refused");
        std::string large = "tffproj 1\n";
        for (int i = 0; large.size() < size_t(kMtffMax) + 100; i++) large += "x.line" + std::to_string(i) + " 1234567890\n";
        m.depth = 100;
        check(mtffWrite(m, large.c_str(), int(large.size()), out, kMtffMax) == -1, "cap: kept lines past the cap make the write fail, nothing is dropped silently");
    }
    {   // stale: parked
        Host h;
        MemFs fs;
        h.stamp = {0x1111u, 2324u, true};
        fs.files[kWs] = "tffproj 1\nmt 00002222 2324\nstrum.ramp 70\npart.1.engine 83\npart.1.patch Lead\ntrack.3.mute 1\nx.other 5\ninstr.4.name Kick\npat.9.x 1\n";
        const SidecarState st = load(fs, h);
        check(st == SidecarState::kLoaded && h.m.stale && h.m.depth == 70, "stale: the file loads, project-wide strum.ramp applies");
        check(h.m.parked == 3, "stale: the three slot-bound lines (part. instr.) are parked, track. and pat. are not (2026-11-18)");
        check(text(h.raw, h.rawN) == "tffproj 1\nmt 00002222 2324\nstrum.ramp 70\nparked.part.1.engine 83\nparked.part.1.patch Lead\ntrack.3.mute 1\nx.other 5\nparked.instr.4.name Kick\npat.9.x 1\n",
              "stale: the other lines stay as they are (pat.9.x too), the parked ones are renamed in place");
        check(save(fs, h, 70) && fs.files[kWs].find("mt 00001111 2324") != std::string::npos && fs.files[kWs].find("parked.part.1.engine 83\n") != std::string::npos &&
                fs.files[kWs].find("\npart.1.engine") == std::string::npos,
              "stale: the next save writes the fresh stamp and keeps the parked lines (not applied, not lost)");
        // load again: stamp equal now, parked lines are plain unknown lines, not parked twice
        const SidecarState st2 = load(fs, h);
        check(st2 == SidecarState::kLoaded && !h.m.stale && h.m.parked == 0 && fs.files[kWs].find("parked.parked.") == std::string::npos,
              "stale: in sync after that save, nothing parked again");
        // a size mismatch alone is stale too
        fs.files[kWs] = "tffproj 1\nmt 00001111 2000\nstrum.ramp 40\n";
        load(fs, h);
        check(h.m.stale && h.m.depth == 40, "stale: the same CRC with another size is stale, depth still applies");
        // no stamp in the file, or none known: not stale
        fs.files[kWs] = "tffproj 1\nstrum.ramp 40\npart.1.engine 83\n";
        load(fs, h);
        check(!h.m.stale && h.m.parked == 0 && h.m.depth == 40, "stale: a file without an mt line cannot be checked: not stale, nothing parked");
        fs.files[kWs] = "tffproj 1\nmt 00002222 2324\nstrum.ramp 40\npart.1.engine 83\n";
        h.stamp.valid = false;
        load(fs, h);
        check(!h.m.stale && h.m.parked == 0, "stale: the project.mt stamp unknown (no project.mt read): not stale");
    }

    // ---- file rules
    {   // missing file
        Host h;
        MemFs fs;
        h.stamp = {0xaaaau, 2324u, true};
        check(load(fs, h) == SidecarState::kNone && h.m.depth == 0 && h.rawN == 0, "missing file: kNone, every key at its absent value (depth 0)");
        const int mut = fs.mutations;
        check(save(fs, h, 0) && fs.files.empty() && fs.mutations == mut, "missing file: a save at depth 0 writes nothing and touches nothing on the card");
        check(save(fs, h, 100) && h.st == SidecarState::kLoaded && fs.files.size() == 1 &&
                fs.files[kWs] == "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 100\n" && fs.clean({kWs}),
              "missing file: depth 100 writes it, stamp included, no .tmp or .bak left");
        const int mut2 = fs.mutations;
        check(save(fs, h, 100) && fs.mutations == mut2, "unchanged: the same text is not written again");
        h.stamp.crc = 0xbbbbu;
        check(save(fs, h, 100) && fs.mutations > mut2 && fs.files[kWs].find("mt 0000bbbb") != std::string::npos,
              "stamp: a new project.mt (new stamp) rewrites the file even though no setting changed");
        check(save(fs, h, 0) && !fs.exists(kWs) && h.st == SidecarState::kNone && fs.clean({}), "depth back to 0: the file is removed (a stock like project has none)");
        const int mut3 = fs.mutations;
        check(save(fs, h, 0) && fs.mutations == mut3, "depth 0 again: no card access");
    }
    {   // unknown lines survive a rewrite on the card
        Host h;
        MemFs fs;
        h.stamp = {0xaaaau, 2324u, true};
        fs.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 100\nx.keep me exactly\n";
        load(fs, h);
        check(!h.m.stale && h.m.depth == 100, "unknown: loads in sync");
        check(save(fs, h, 20) && fs.files[kWs] == "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 20\nx.keep me exactly\n", "unknown: depth changed, the unknown line is still there byte exact");
        check(save(fs, h, 0) && fs.files[kWs] == "tffproj 1\nmt 0000aaaa 2324\nx.keep me exactly\n", "unknown: depth 0, the file stays (a line is kept), no strum.ramp line");
        Host h2;
        load(fs, h2);
        check(h2.m.depth == 0 && h2.rawN > 0, "unknown: it reads back as depth 0");
    }
    {   // foreign, newer, card error
        Host h;
        MemFs fs;
        h.stamp = {1u, 1u, true};
        fs.files[kWs] = "this is not ours\n";
        check(load(fs, h) == SidecarState::kForeign && h.m.depth == 0, "foreign: a file without the first line reads as empty");
        check(save(fs, h, 0) && fs.files[kWs] == "this is not ours\n", "foreign: nothing to store, the file is kept");
        check(save(fs, h, 50) && fs.files[kWs].rfind("tffproj 1\n", 0) == 0, "foreign: a setting to store replaces it");
        fs.files[kWs] = "tffproj 2\nstrum.ramp 100\nfuture 1\n";
        check(load(fs, h) == SidecarState::kUnreadable && h.m.newer && h.m.depth == 0, "newer: a higher major is blocked and applies nothing");
        check(save(fs, h, 0) && save(fs, h, 30) && fs.files[kWs] == "tffproj 2\nstrum.ramp 100\nfuture 1\n", "newer: never overwritten, never removed (a setting to store is dropped, the save succeeds)");
        MemFs fe;
        fe.files[kWs] = "tffproj 1\nstrum.ramp 100\n";
        fe.unknown.insert(kWs);
        check(load(fe, h) == SidecarState::kUnreadable, "card error: stat answers unknown: kUnreadable");
        fe.reboot();
        check(save(fe, h, 0) && !save(fe, h, 50) && fe.files[kWs] == "tffproj 1\nstrum.ramp 100\n", "card error: blocked, the file the card could not read is not overwritten or removed");
        check(load(fe, h) == SidecarState::kLoaded && h.m.depth == 100, "card error: the next load retries and reads it");
        MemFs fb;
        fb.files[kWs] = std::string("tffproj 1\n") + std::string(size_t(kMtffMax) + 100, 'x') + "\n";
        check(load(fb, h) == SidecarState::kUnreadable, "size: a file over the cap is unreadable (blocked), not truncated");
        MemFs fr;
        fr.files["Workspace/project.mtff.bak"] = "tffproj 1\nstrum.ramp 35\n";
        check(load(fr, h) == SidecarState::kLoaded && h.m.depth == 35 && fr.exists(kWs), "interrupted replace: the .bak is moved back and read");
    }
    {   // Save and Save As carry the file, Open brings it
        Host h;
        MemFs fs;
        char buf[kMtffMax];
        fs.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 100\nx.k 1\n";
        h.stamp = {0xaaaau, 2324u, true};
        load(fs, h);
        check(mtffProjectStep(fs, kWs, kProj, hasContent(h), h.st, buf, sizeof(buf)) && fs.files[kProj] == fs.files[kWs] && fs.clean({kWs, kProj}),
              "Save As: the Workspace file is copied to the new project folder, byte for byte");
        fs.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 10\n";
        check(mtffProjectStep(fs, kWs, kProj, true, SidecarState::kLoaded, buf, sizeof(buf)) && fs.files[kProj] == fs.files[kWs], "Save: a changed Workspace file replaces the project's");
        const std::string kept = fs.files[kProj];
        fs.files.erase(kWs);
        check(mtffProjectStep(fs, kWs, kProj, false, SidecarState::kNone, buf, sizeof(buf)) && !fs.exists(kProj), "Save: no Workspace file (depth 0) removes the project's old one");
        fs.files[kProj] = kept;
        check(mtffProjectStep(fs, kWs, kProj, false, SidecarState::kUnreadable, buf, sizeof(buf)) && fs.files[kProj] == kept,
              "Save: a Workspace file the card could not read never removes the project's");
        check(mtffProjectStep(fs, kWs, kProj, false, SidecarState::kStale, buf, sizeof(buf)) && fs.files[kProj] == kept, "Save: a failed open copy (stale) copies nothing");
        check(!mtffProjectStep(fs, kWs, kProj, true, SidecarState::kStale, buf, sizeof(buf)) && fs.files[kProj] == kept,
              "Save: stale with a setting to store fails, the project's file is untouched");
        // Open
        MemFs fo;
        fo.files[kProj] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 45\n";
        fo.files[kWs] = "tffproj 1\nstrum.ramp 99\n";   // the previous project's
        bool stale = false;
        Host ho;
        ho.stamp = {0xaaaau, 2324u, true};
        check(sidecarOpenStep(fo, kProj, kWs, buf, sizeof(buf), stale) && !stale && fo.files[kWs] == fo.files[kProj], "Open: the project's file replaces the Workspace's");
        load(fo, ho);
        check(ho.m.depth == 45 && !ho.m.stale, "Open: loads with the project's depth, in sync");
        fo.files.erase(kProj);
        check(sidecarOpenStep(fo, kProj, kWs, buf, sizeof(buf), stale) && !fo.exists(kWs), "Open: a project without the file leaves none in the Workspace (the previous project's depth does not leak)");
        load(fo, ho);
        check(ho.m.depth == 0, "Open: so the project plays with the ramp off");
        // a failed open copy
        fo.files[kProj] = "tffproj 1\nstrum.ramp 45\n";
        fo.unknown.insert(kProj);
        check(!sidecarOpenStep(fo, kProj, kWs, buf, sizeof(buf), stale) && stale, "Open: a card error on the project's file is a failed copy (stale)");
        fo.reboot();
        ho.openStale = stale;   // plug_host.cpp s_mtffOpenStale, the flag of the open that just failed
        check(load(fo, ho) == SidecarState::kStale && ho.m.depth == 0 && !ho.openStale, "Open: the load after a failed copy applies nothing (kStale)");
        check(save(fo, ho, 0) && fo.files[kProj] == "tffproj 1\nstrum.ramp 45\n", "Open: and a save does not touch the project's file");
    }
    {   // nested folders and refused paths
        char p1[kPathMax], p2[kPathMax];
        const std::string deep = "Projects/Albums_2026/Summer_Tour_Warmup_Sessions/Rehearsal_Take_One";
        MemFs fs;
        char buf[kMtffMax];
        fs.files[std::string("Workspace/") + kMtffName] = "tffproj 1\nstrum.ramp 100\n";
        check(sidecarPath(p1, kPathMax, "Workspace", kMtffName) && sidecarPath(p2, kPathMax, deep.c_str(), kMtffName), "nested: both paths fit");
        check(mtffProjectStep(fs, p1, p2, true, SidecarState::kLoaded, buf, sizeof(buf)) && fs.files[deep + "/" + kMtffName] == fs.files[p1] && fs.files.size() == 2,
              "nested: a 67 character folder gets <folder>/project.mtff and no other file");
        const std::string f243(243 - 9 + 1, 'd');   // "Projects/" + this = 243 characters... checked below
        std::string folder = "Projects/" + f243.substr(0, 243 - 9);
        check(folder.size() == 243, "nested: the long test folder has 243 characters");
        fs.files.clear();
        fs.files[p1] = "tffproj 1\nstrum.ramp 100\n";
        const bool fits = sidecarPath(p2, kPathMax, folder.c_str(), kMtffName);
        check(!fits || strlen(p2) == 243 + 1 + strlen(kMtffName), "nested: a path is whole or refused");
        // project.mtff is 12 characters: 243 + 1 + 12 = 256 does not fit, 242 does
        check(!sidecarPath(p2, kPathMax, folder.c_str(), kMtffName) && p2[0] == 0, "overflow: a 256 character file path is refused, out is empty");
        const std::string f242 = folder.substr(0, 242);
        check(sidecarPath(p2, kPathMax, f242.c_str(), kMtffName) && strlen(p2) == 255, "overflow: a 255 character file path is the longest that fits");
        const int mut = fs.mutations;
        const std::string tooLong = folder + "/" + kMtffName;
        check(!mtffProjectStep(fs, p1, tooLong.c_str(), true, SidecarState::kLoaded, buf, sizeof(buf)) && fs.mutations == mut && fs.files.size() == 1,
              "overflow: a copy to a 256 character path fails and touches nothing");
        check(mtffProjectStep(fs, p1, p2, true, SidecarState::kLoaded, buf, sizeof(buf)) && fs.files.count(p2) == 1 && fs.clean({p1, p2}),
              "overflow: the 255 character path works, .tmp and .bak fit");
    }
    {   // power loss at every step of a save over an existing file: the old or the new file, never a torn one
        MemFs probe;
        Host hp;
        hp.stamp = {0xaaaau, 2324u, true};
        probe.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 100\n";
        load(probe, hp);
        probe.mutations = 0;
        save(probe, hp, 20);
        const int steps = probe.mutations;
        bool ok = steps > 0;
        int oldNew = 0, newNew = 0;
        for (int cut = 1; cut <= steps; cut++)
        {
            MemFs fs;
            Host h;
            h.stamp = {0xaaaau, 2324u, true};
            fs.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 100\n";
            load(fs, h);
            fs.cut = cut;
            save(fs, h, 20);
            fs.reboot();
            Host h2;
            h2.stamp = {0xaaaau, 2324u, true};
            const SidecarState st = load(fs, h2);
            const bool isOld = h2.m.depth == 100, isNew = h2.m.depth == 20;
            oldNew += isOld;
            newNew += isNew;
            ok = ok && st == SidecarState::kLoaded && (isOld || isNew);
        }
        printf("      %d cut points, old %d, new %d\n", steps, oldNew, newNew);
        check(ok, "power loss: at every step of a save the next load finds the old file or the new one, never a torn or missing one");
    }

    // ---- features-140: the keys of the 15 feature branches (seed, duck, groove, snap, follow chord, Parts) in this one file
    {
        Host h;
        Mtff& m = h.m;
        m.hasStamp = true;
        m.crc = 0x3a51c2e0u;
        m.size = 2324;
        m.depth = 100;
        m.seed = 42;
        m.duck = {3, 60, 50, 50};
        m.groove[1] = 17;
        m.groove[8] = -25;
        m.snap[2] = 1;
        m.snap[15] = 3;
        m.followMode[1] = 1;
        m.followSource[1] = 0;
        m.followMode[15] = 3;
        m.followSource[15] = 14;
        h.pl.count = 2;
        h.pl.mode = 1;
        parts::partInit(h.pl.part[0], 3);
        h.pl.part[0].src[3] = 0;
        h.pl.part[0].length = 16;
        parts::partInit(h.pl.part[1], 9);
        h.pl.part[1].repeats = 0;
        h.pl.part[1].baked = 77;
        const int n = mtffWrite(m, "", 0, out, sizeof(out));
        const std::string want =
          "tffproj 1\nmt 3a51c2e0 2324\nstrum.ramp 100\nseed.take 42\nduck.send 3 60 50 50\n"
          "track.2.groove 17\ntrack.2.follow 1 1\ntrack.3.snap 1\ntrack.9.groove -25\ntrack.16.snap 3\ntrack.16.follow 15 3\n"
          "pat.parts.mode 1\npat.part.1 03030300030303030303030303030303 16 1 1 0\npat.part.2 09090909090909090909090909090909 0 0 1 77\n";
        check(text(out, n) == want, "keys: every setting written, in key order, track keys by track, nothing else");
        Host r;
        check(mtffRead(out, n, r.m) && r.m.depth == 100 && r.m.seed == 42 && r.m.duck.source == 3 && r.m.duck.depth == 60 && r.m.duck.release == 50 &&
                r.m.duck.thresh == 50 && r.m.groove[1] == 17 && r.m.groove[8] == -25 && r.m.snap[2] == 1 && r.m.snap[15] == 3 &&
                r.m.followMode[1] == 1 && r.m.followSource[1] == 0 && r.m.followMode[15] == 3 && r.m.followSource[15] == 14 && r.pl.count == 2 &&
                r.pl.mode == 1 && memcmp(r.pl.part, h.pl.part, 2 * sizeof(parts::Part)) == 0 && r.m.groove[0] == 0 && r.m.followMode[0] == 0,
              "keys: every setting reads back, the Parts list in place");
        // Loop Song is bit 1 of the flags of Part 0: written in the same field (no new key), back after a read, and a project written
        // without it is the same text as before the flag existed
        h.pl.part[0].flags |= parts::kFlagLoop;
        char outl[2048];
        const int nl = mtffWrite(m, "", 0, outl, sizeof(outl));
        check(text(outl, nl).find("pat.part.1 03030300030303030303030303030303 16 1 3 0\n") != std::string::npos &&
                text(outl, nl).find("pat.part.2 09090909090909090909090909090909 0 0 1 77\n") != std::string::npos,
              "keys: Loop Song is flags 3 on Part 1 only, no other line changes");
        Host rl;
        check(mtffRead(outl, nl, rl.m) && parts::songLoops(rl.pl) && !(rl.pl.part[1].flags & parts::kFlagLoop),
              "keys: Loop Song reads back on Part 0");
        h.pl.part[0].flags &= uint8_t(~parts::kFlagLoop);
        check(parts::songLoops(r.pl) == false, "keys: a list written without the flag does not loop (a missing flag stops the song at its end)");
        // a PARTS=0 build has no list: the pat. lines are somebody else's and stay
        Mtff np = m;
        np.parts = nullptr;
        const int n2 = mtffWrite(np, out, n, out + 8192, 8192);
        check(n2 > 0 && text(out + 8192, n2).find("pat.part.1 03030300") != std::string::npos && text(out + 8192, n2).find("pat.parts.mode 1\n") != std::string::npos,
              "keys: a build without the Parts list keeps the pat.part. lines byte exact");
        Mtff np2{};
        check(mtffRead(out, n, np2) && np2.depth == 100 && np2.snap[15] == 3, "keys: a file with pat. lines reads in a build without a list (lines ignored)");
        // nothing set: no file, each key alone makes one
        Mtff z{};
        z.parts = &h.pl;
        h.pl.count = 0;
        check(mtffWrite(z, "", 0, out, sizeof(out)) == 0, "keys: nothing set is no file (an empty Parts list too)");
        const char* only[] = {"seed.take 9\n", "duck.send 1 60 50 50\n", "track.4.groove 5\n", "track.1.snap 2\n", "track.7.follow 1 2\n"};
        bool ok = true;
        for (int i = 0; i < 5; i++)
        {
            Mtff a{};
            a.parts = &h.pl;
            if (i == 0) a.seed = 9;
            if (i == 1) a.duck = {1, 60, 50, 50};
            if (i == 2) a.groove[3] = 5;
            if (i == 3) a.snap[0] = 2;
            if (i == 4) { a.followMode[6] = 2; a.followSource[6] = 0; }
            const int k = mtffWrite(a, "", 0, out, sizeof(out));
            ok = ok && k > 0 && text(out, k) == std::string("tffproj 1\n") + only[i];
        }
        check(ok, "keys: seed, duck, groove, snap and follow each alone make the file, as the single key");
        {   // pat.length (analogueegg 900289aa, reimplemented as a key): written only when it differs from the 32 steps of before, read 1..128 only
            Mtff a{};
            a.parts = &h.pl;
            a.patLen = 16;
            int k = mtffWrite(a, "", 0, out, sizeof(out));
            check(k > 0 && text(out, k) == "tffproj 1\npat.length 16\n", "keys: pat.length 16 alone makes the file, as the single key");
            Mtff z0{};
            z0.parts = &h.pl;
            check(mtffWrite(z0, "", 0, out, sizeof(out)) == 0, "keys: pat.length absent (32 steps) writes no file");
            const char* pl[] = {"tffproj 1\npat.length 128\n", "tffproj 1\npat.length 1\n", "tffproj 1\npat.length 32\n", "tffproj 1\npat.length 0\n", "tffproj 1\npat.length 129\n",
                                "tffproj 1\npat.length 12x\n", "tffproj 1\npat.length\n", "tffproj 1\npat.length 16\npat.length 8\n", "tffproj 1\npat.lengthx 16\n"};
            const int want[] = {128, 1, 0, 0, 0, 0, 0, 8, 0};
            bool pok = true;
            for (int i = 0; i < 9; i++)
            {
                Mtff r{};
                r.parts = &h.pl;
                pok = pok && mtffRead(pl[i], int(strlen(pl[i])), r) && r.patLen == want[i];
            }
            check(pok, "keys: pat.length reads 1..128 (32 is the absent key), 0, 129, 12x, no number and pat.lengthx leave the 32 steps, the last line counts");
        }
        // values that are not valid: skipped or clamped, the rest of the file still reads
        const char* odd =
          "tffproj 1\nseed.take 0\nseed.take 256\nseed.take 12x\nseed.take\nduck.send 3 60 50\nduck.send 0 60 50 50\nduck.send 14 60 50 50\n"
          "duck.send 3 101 50 50\ntrack.0.groove 5\ntrack.17.groove 5\ntrack.3.groove 99\ntrack.4.groove -99\ntrack.5.groove x\ntrack.6.snap 4\n"
          "track.7.snap -1\ntrack.8.follow 8 1\ntrack.8.follow 17 1\ntrack.8.follow 1 0\ntrack.8.follow 1 4\ntrack.9.follow 1\ntrack.10.groove 3 4\n";
        Host o;
        check(mtffRead(odd, int(strlen(odd)), o.m) && o.m.seed == 0 && o.m.duck.source == 0 && o.m.groove[2] == 50 && o.m.groove[3] == -50 && o.m.groove[4] == 0 &&
                o.m.snap[5] == 0 && o.m.snap[6] == 0 && o.m.followMode[7] == 0 && o.m.followMode[8] == 0 && o.m.groove[9] == 0 && o.m.groove[0] == 0,
              "keys: seed 0 256 12x, a duck of three numbers, source 0 or 14, a depth over 100, tracks 0 and 17, snap past Up, a follow of itself, track 17, mode 0 or 4, "
              "a follow without a mode and a groove with two numbers: skipped, a groove past 50 clamped");
        const char* later = "tffproj 1\nseed.take 7\nseed.take 9\ntrack.2.snap 1\ntrack.2.snap 3\n";
        check(mtffRead(later, int(strlen(later)), o.m) && o.m.seed == 9 && o.m.snap[1] == 3, "keys: with two lines of one key the last counts");
        const char* crlf = "tffproj 1\r\nseed.take 17\r\ntrack.1.groove -4\r\npat.part.1 01010101010101010101010101010101 8 2 0 0\r\n";
        check(mtffRead(crlf, int(strlen(crlf)), o.m) && o.m.seed == 17 && o.m.groove[0] == -4 && o.pl.count == 1 && o.pl.part[0].length == 8 && o.pl.part[0].repeats == 2,
              "keys: a CRLF file reads");
        const char* badp = "tffproj 1\npat.part.1 0101\npat.part.2 0g010101010101010101010101010101 8 2 0 0\npat.part.3 01010101010101010101010101010101 200 99 0 0\n"
                           "pat.part.0 01010101010101010101010101010101 8 2 0 0\npat.part.256 01010101010101010101010101010101 8 2 0 0\npat.parts.mode 2\n";
        check(mtffRead(badp, int(strlen(badp)), o.m) && o.pl.count == 3 && o.pl.part[2].length == parts::kMaxLength && o.pl.part[2].repeats == parts::kMaxRepeats &&
                o.pl.part[0].src[0] == 0 && o.pl.part[1].src[0] == 0 && o.pl.mode == 0,
              "keys: Part lines with a short or non hex source, number 0 or 256 are skipped, a length over 128 and passes over 64 clamped, mode 2 is 0");
        // fx.slots (FX3 and FX4, core/source/fx34.h): only 4 is on, written only when on, a file of it alone is a file, the unknown lines stay
        {
            Host f;
            bool onOk = true;
            const char* ons[] = {"tffproj 1\nfx.slots 4\n", "tffproj 1\r\nfx.slots 4\r\n", "tffproj 1\nfx.slots   4\n", "tffproj 1\nfx.slots 04\n"};
            for (const char* t : ons) onOk = onOk && mtffRead(t, int(strlen(t)), f.m) && f.m.fxSlots == 4;
            check(onOk, "keys: fx.slots 4 is on (also CRLF, spaces and a leading zero)");
            bool offOk = true;
            const char* offs[] = {"tffproj 1\nfx.slots 0\n", "tffproj 1\nfx.slots 3\n", "tffproj 1\nfx.slots 5\n", "tffproj 1\nfx.slots on\n", "tffproj 1\nfx.slots 4 7\n",
                                  "tffproj 1\nfx.slots\n", "tffproj 1\nfx.slots 4x\n", "tffproj 1\nfx.slots 4\nfx.slots 2\n", "tffproj 1\nfx.slotsx 4\n", "tffproj 1\nseed.take 3\n"};
            for (const char* t : offs) offOk = offOk && mtffRead(t, int(strlen(t)), f.m) && f.m.fxSlots == 0;
            check(offOk, "keys: fx.slots 0 3 5 on, two values, none, 4x, a later 2 and the key of another name leave it off");
            const char* last = "tffproj 1\nfx.slots 2\nfx.slots 4\n";
            check(mtffRead(last, int(strlen(last)), f.m) && f.m.fxSlots == 4, "keys: with two fx.slots lines the last counts");
            Mtff a{};
            a.parts = &h.pl;
            check(!mtffAny(a), "keys: no fx.slots, no file");
            a.fxSlots = 4;
            const int k = mtffWrite(a, "", 0, out, sizeof(out));
            check(mtffAny(a) && text(out, k) == "tffproj 1\nfx.slots 4\n", "keys: fx.slots 4 alone is a file of its own and is written as one line");
            a.depth = 100;
            a.seed = 3;
            const char* raw = "tffproj 1\nfx.slots 4\nx.future 1\n";
            const int k2 = mtffWrite(a, raw, int(strlen(raw)), out, sizeof(out));
            check(text(out, k2) == "tffproj 1\nstrum.ramp 100\nseed.take 3\nfx.slots 4\nx.future 1\n", "keys: fx.slots is regenerated in file order, the unknown line is kept");
            a.fxSlots = 0;
            const int k3 = mtffWrite(a, raw, int(strlen(raw)), out, sizeof(out));
            check(text(out, k3) == "tffproj 1\nstrum.ramp 100\nseed.take 3\nx.future 1\n", "keys: switched off the line is dropped, a file without the key is the file of 1.4.0 before it");
            // a stale file still applies it (a project-wide key)
            Host st;
            st.raw[0] = 0;
            const char* stale = "tffproj 1\nmt 12345678 2324\nfx.slots 4\npat.parts.mode 1\n";
            memcpy(st.raw, stale, strlen(stale));
            st.rawN = int(strlen(stale));
            check(mtffRead(st.raw, st.rawN, st.m, false) && st.m.fxSlots == 4, "keys: the key applies on a stale file (slot bound lines are parked, this one is not)");
        }
        // mpe.out (Project Settings > MPE out, core/source/mtMpeOut.h): 1..15 member channels, absent = Off, never written at 0, anything else reads as Off
        {
            Mtff r{};
            const char* m4 = "tffproj 1\nmpe.out 4\n";
            check(mtffRead(m4, int(strlen(m4)), r) && r.mpeOut == 4 && mtffAny(r), "mpe.out 4 reads into the Mtff field");
            const char* mbad[] = {"mpe.out 0", "mpe.out 16", "mpe.out x", "mpe.out 4 5", "mpe.out"};
            bool badOk = true;
            for (const char* b : mbad)
            {
                char t[64];
                snprintf(t, sizeof(t), "tffproj 1\n%s\n", b);
                Mtff q{};
                if (!mtffRead(t, int(strlen(t)), q) || q.mpeOut != 0) badOk = false;
            }
            check(badOk, "mpe.out 0, 16, a letter, two numbers or no number read as Off");
            char o[256];
            Mtff w{};
            int n = mtffWrite(w, "", 0, o, sizeof(o));
            check(n == 0, "mpe.out Off writes no file");
            w.mpeOut = 7;
            n = mtffWrite(w, "", 0, o, sizeof(o));
            check(n > 0 && strstr(o, "mpe.out 7\n") != nullptr, "mpe.out 7 is written");
        }
        // tune.n / tune.period / tune.root / tune.hz (the Tuning rows of the Project Settings page, core/source/mtTuning.h): absent = 12 notes of 1200 cents at
        // key 60 / 261.6256 Hz, a field equal to the default is never written and a line that holds the default is dropped on read
        {
            Mtff r{}, w{};
            char o[512];
            const char* t31 = "tffproj 1\ntune.n 31\ntune.period 1901955\ntune.root 48\ntune.hz 2640000\n";
            check(mtffRead(t31, int(strlen(t31)), r) && r.tuneN == 31 && r.tunePeriodMc == 1901955 && r.tuneRoot1 == 49 && r.tuneHzE4 == 2640000, "tune: the four keys read into the Mtff fields (root stored +1)");
            const char* defs = "tffproj 1\ntune.n 12\ntune.period 1200000\ntune.root 60\ntune.hz 2616256\n";
            check(mtffRead(defs, int(strlen(defs)), r) && r.tuneN == 0 && r.tunePeriodMc == 0 && r.tuneRoot1 == 0 && r.tuneHzE4 == 0 && !mtffAny(r), "tune: lines that hold the default read as absent (no file is needed)");
            const char* bad[] = {"tuneN 0", "tune.n 0", "tune.n 129", "tune.n x", "tune.n 5 6", "tune.period 9999", "tune.period 4800001", "tune.root 128", "tune.hz 79999", "tune.hz 40000001", "tune.n -3"};
            bool badOk = true;
            for (const char* b : bad)
            {
                std::string tx = std::string("tffproj 1\n") + b + "\n";
                badOk = badOk && mtffRead(tx.data(), int(tx.size()), r) && r.tuneN == 0 && r.tunePeriodMc == 0 && r.tuneRoot1 == 0 && r.tuneHzE4 == 0;
            }
            check(badOk, "tune: out of range, malformed and trailing values leave the key absent");
            memset(&w, 0, sizeof(w));
            check(!mtffAny(w) && mtffWrite(w, "", 0, o, sizeof(o)) == 0, "tune: no tuning, no file (a 12 EDO project has the file it had before)");
            w.tuneN = 19;
            int n = mtffWrite(w, "", 0, o, sizeof(o));
            check(mtffAny(w) && text(o, n) == "tffproj 1\ntune.n 19\n", "tune: only the field that differs is written");
            w.tuneN = 13; w.tunePeriodMc = 1901955; w.tuneRoot1 = 49; w.tuneHzE4 = 2640000;
            n = mtffWrite(w, "tffproj 1\ntune.n 5\nx.future 1\n", 30, o, sizeof(o));
            Mtff back{};
            check(text(o, n) == "tffproj 1\ntune.n 13\ntune.root 48\ntune.period 1901955\ntune.hz 2640000\nx.future 1\n" && mtffRead(o, n, back) && back.tuneN == 13 && back.tunePeriodMc == 1901955 && back.tuneRoot1 == 49 && back.tuneHzE4 == 2640000,
                  "tune: the four lines are regenerated in place of the old ones, the unknown line is kept, a write then a read gives the same fields");
            // a stale file still applies it (a project-wide key)
            const char* stale = "tffproj 1\nmt 12345678 2324\ntune.n 31\npat.parts.mode 1\n";
            check(mtffRead(stale, int(strlen(stale)), r, false) && r.tuneN == 31, "tune: the key applies on a stale file");
        }
        // tune.file / tune.cents (phase 2, a Scala tuning): the degrees are embedded, a mismatch plays as equal steps, written only for a Scala tuning
        {
            uint32_t deg[128];
            char name[tuning::kNameMax];
            auto fresh = [&](Mtff& m) { memset(&m, 0, sizeof(m)); m.tuneDeg = deg; m.tuneName = name; };
            Mtff r;
            fresh(r);
            const char* t7 = "tffproj 1\ntune.n 7\ntune.file just.scl\ntune.cents 203910 386314 498045 701955 884359 1088269\n";
            check(mtffRead(t7, int(strlen(t7)), r) && r.tuneScl == 1 && r.tuneN == 7 && deg[0] == 0 && deg[1] == 203910 && deg[6] == 1088269 && !strcmp(name, "just.scl") && mtffAny(r),
                  "scale: tune.cents + tune.file read into the live tables (7 notes, 6 values, period 1200)");
            const char* t12 = "tffproj 1\ntune.cents 100000 200000 300000 400000 500000 600000 700000 800000 900000 1000000 1100000\n";
            fresh(r);
            check(mtffRead(t12, int(strlen(t12)), r) && r.tuneScl == 1 && r.tuneN == 0 && deg[11] == 1100000 && name[0] == 0, "scale: 12 notes (tune.n absent) takes 11 values");
            const char* t1 = "tffproj 1\ntune.n 1\ntune.period 78000\ntune.cents\n";
            fresh(r);
            check(mtffRead(t1, int(strlen(t1)), r) && r.tuneScl == 1 && r.tuneN == 1 && deg[0] == 0, "scale: N = 1 (Carlos) has a tune.cents with no value");
            const char* bads[] = {
                "tffproj 1\ntune.n 7\ntune.cents 203910 386314 498045 701955 884359\n",              // one value short
                "tffproj 1\ntune.n 7\ntune.cents 203910 386314 498045 701955 884359 1088269 1100000\n", // one too many
                "tffproj 1\ntune.n 7\ntune.cents 203910 386314 498045 701955 884359 1200000\n",       // last degree = period
                "tffproj 1\ntune.n 7\ntune.cents 203910 386314 498045 498045 884359 1088269\n",       // not ascending
                "tffproj 1\ntune.n 7\ntune.cents 0 386314 498045 701955 884359 1088269\n",            // a degree at the unison
                "tffproj 1\ntune.n 7\ntune.cents 203910 386314 x 701955 884359 1088269\n",            // not a number
                "tffproj 1\ntune.n 3\ntune.period 300000\ntune.cents 100000 400000\n",               // degree above the period
            };
            bool badOk = true;
            for (const char* b : bads)
            {
                fresh(r);
                badOk = badOk && mtffRead(b, int(strlen(b)), r) && r.tuneScl == 0 && deg[1] == 0 && deg[0] == 0;
            }
            check(badOk, "scale: a count that does not match tune.n, a degree not ascending, a degree at the unison, one above the period or text: no scale, the tables are cleared");
            // write: only a Scala tuning writes the two lines, and the read of it gives the tables back
            Mtff w;
            fresh(w);
            char o[2048];
            check(!mtffAny(w) && mtffWrite(w, "", 0, o, sizeof(o)) == 0, "scale: no Scala tuning, no file");
            mtffRead(t7, int(strlen(t7)), w);
            int n = mtffWrite(w, "tffproj 1\ntune.cents 1 2\nx.future 1\n", 36, o, sizeof(o));
            check(n > 0 && text(o, n) == "tffproj 1\ntune.n 7\ntune.file just.scl\ntune.cents 203910 386314 498045 701955 884359 1088269\nx.future 1\n",
                  "scale: written after tune.hz as tune.file and tune.cents, the old copies replaced, the unknown line kept");
            uint32_t deg2[128];
            char name2[tuning::kNameMax];
            Mtff back;
            memset(&back, 0, sizeof(back));
            back.tuneDeg = deg2;
            back.tuneName = name2;
            check(mtffRead(o, n, back) && back.tuneScl == 1 && !memcmp(deg, deg2, sizeof(uint32_t) * 7) && !strcmp(name2, "just.scl"), "scale: a write then a read gives the same table");
            // a long 128 note table fits in the file and in the line
            Mtff big;
            fresh(big);
            big.tuneN = 128;
            big.tunePeriodMc = 4800000;
            big.tuneScl = 1;
            for (int i = 1; i < 128; i++) deg[i] = uint32_t(i) * 37000u;
            snprintf(name, sizeof(name), "%s", "twenty-three-chars-xxx.");
            static char ob[4096];
            n = mtffWrite(big, "", 0, ob, sizeof(ob));
            Mtff bb;
            memset(&bb, 0, sizeof(bb));
            bb.tuneDeg = deg2;
            bb.tuneName = name2;
            check(n > 0 && n < 1500 && mtffRead(ob, n, bb) && bb.tuneScl == 1 && bb.tuneN == 128 && deg2[127] == 127u * 37000u && !strcmp(name2, name),
                  "scale: 128 notes (127 values, 23 character name) is about 1.1 KB and reads back");
            // a build with no tables (tuneDeg null) reads the two lines as nothing and does not write them back: the line count of the old tests stays
            Mtff nt;
            memset(&nt, 0, sizeof(nt));
            check(mtffRead(t7, int(strlen(t7)), nt) && nt.tuneScl == 0 && nt.tuneN == 7, "scale: a reader with no table ignores the lines, tune.n still reads");
        }
        // tune.names (phase 3, ups and downs note names): "ud" is the one value that is kept, anything else is the default, written only for ud
        {
            Mtff r{}, w{}, back{};
            char o[512];
            check(mtffRead("tffproj 1\ntune.names ud\n", 25, r) && r.tuneNames == 1, "names: tune.names ud reads");
            bool badOk = true;
            const char* bad[] = {"tune.names", "tune.names deg", "tune.names udx", "tune.names loud", "tune.names 1", "tune.names ud ud"};
            for (const char* b : bad)
            {
                std::string tx = std::string("tffproj 1\n") + b + "\n";
                Mtff q{};
                badOk = badOk && mtffRead(tx.data(), int(tx.size()), q) && (q.tuneNames == 0 || std::string(b) == "tune.names ud ud");
            }
            check(badOk, "names: deg, a longer word, a number and no value leave the default");
            check(!mtffAny(w) && mtffWrite(w, "", 0, o, sizeof(o)) == 0, "names: default writes nothing");
            w.tuneNames = 1;
            int n = mtffWrite(w, "tffproj 1\ntune.names deg\nx.future 1\n", 36, o, sizeof(o));
            check(mtffAny(w) && text(o, n) == "tffproj 1\ntune.names ud\nx.future 1\n" && mtffRead(o, n, back) && back.tuneNames == 1, "names: written once (the old line replaced), the unknown line kept");
            w.tuneN = 31;
            n = mtffWrite(w, "", 0, o, sizeof(o));
            check(text(o, n) == "tffproj 1\ntune.n 31\ntune.names ud\n", "names: after tune.n");
            const char* stale = "tffproj 1\nmt 12345678 2324\ntune.names ud\n";
            Mtff s2{};
            check(mtffRead(stale, int(strlen(stale)), s2, false) && s2.tuneNames == 1, "names: the key applies on a stale file");
        }
        // macro.mode (the Macro depth row of the Project Settings page): 0 Add, 1 Scale, read into 1 and 2 (0 is no key), written only when set
        {
            Host f;
            Mtff r{};
            bool ok = true;
            const char* add0 = "tffproj 1\nmacro.mode 0\n";
            const char* sc1 = "tffproj 1\r\nmacro.mode   1\r\n";
            ok = ok && mtffRead(add0, int(strlen(add0)), r) && r.macroMode == 1;
            ok = ok && mtffRead(sc1, int(strlen(sc1)), r) && r.macroMode == 2;
            check(ok, "keys: macro.mode 0 reads as Add (1) and macro.mode 1 as Scale (2), also CRLF and spaces");
            bool offOk = true;
            const char* offs[] = {"tffproj 1\nmacro.mode 2\n", "tffproj 1\nmacro.mode 7\n", "tffproj 1\nmacro.mode x\n", "tffproj 1\nmacro.mode\n", "tffproj 1\nmacro.mode 1 0\n",
                                  "tffproj 1\nmacro.mode -1\n", "tffproj 1\nmacro.modex 1\n", "tffproj 1\nseed.take 3\n"};
            for (const char* t : offs) offOk = offOk && mtffRead(t, int(strlen(t)), r) && r.macroMode == 0;
            check(offOk, "keys: macro.mode 2 7 x, none, two values, -1 and a key of another name leave it absent");
            const char* last = "tffproj 1\nmacro.mode 0\nmacro.mode 1\n";
            check(mtffRead(last, int(strlen(last)), r) && r.macroMode == 2, "keys: with two macro.mode lines the last counts");
            Mtff a{};
            a.parts = &h.pl;
            check(!mtffAny(a), "keys: no macro.mode, no file");
            a.macroMode = 1;
            int k = mtffWrite(a, "", 0, out, sizeof(out));
            check(mtffAny(a) && text(out, k) == "tffproj 1\nmacro.mode 0\n", "keys: Add alone is a file of its own, written as macro.mode 0");
            a.macroMode = 2;
            k = mtffWrite(a, "", 0, out, sizeof(out));
            check(text(out, k) == "tffproj 1\nmacro.mode 1\n", "keys: Scale is written as macro.mode 1");
            a.depth = 100;
            const char* raw = "tffproj 1\nmacro.mode 0\nx.future 1\n";
            k = mtffWrite(a, raw, int(strlen(raw)), out, sizeof(out));
            check(text(out, k) == "tffproj 1\nstrum.ramp 100\nmacro.mode 1\nx.future 1\n", "keys: macro.mode is regenerated in file order, the unknown line is kept");
            a.macroMode = 0;
            k = mtffWrite(a, raw, int(strlen(raw)), out, sizeof(out));
            check(text(out, k) == "tffproj 1\nstrum.ramp 100\nx.future 1\n", "keys: Per patch drops the line, a project that never set it has the file it had before");
            Host st;
            const char* stale = "tffproj 1\nmt 12345678 2324\nmacro.mode 1\npat.parts.mode 1\n";
            memcpy(st.raw, stale, strlen(stale));
            st.rawN = int(strlen(stale));
            check(mtffRead(st.raw, st.rawN, st.m, false) && st.m.macroMode == 2, "keys: the key applies on a stale file (a project-wide key)");
        }
        // unknown suffixes and parked lines are not ours: kept
        const char* mine = "tffproj 1\ntrack.3.groove2 5\ntrack.3.mute 1\ntrack.99.groove 4\nparked.track.3.groove 9\nseed.take 5\n";
        Mtff k{};
        k.parts = &h.pl;
        k.seed = 6;
        const int nk = mtffWrite(k, mine, int(strlen(mine)), out, sizeof(out));
        check(text(out, nk) == "tffproj 1\nseed.take 6\ntrack.3.groove2 5\ntrack.3.mute 1\ntrack.99.groove 4\nparked.track.3.groove 9\n",
              "keys: track.3.groove2, track.3.mute, track.99.groove and parked. lines are kept as they are, seed.take is regenerated");
    }
    {   // pat.start.N: the start step of each track of a Part, written only for a Part that has one
        Host h;
        h.pl.count = 3;
        h.pl.mode = 1;
        for (int i = 0; i < 3; i++) parts::partInit(h.pl.part[i], uint8_t(3 + i));
        h.pl.start[1][2] = 16;
        h.pl.start[1][5] = 127;
        h.pl.start[1][15] = 1;
        char o[2048], o2[2048];
        const int n = mtffWrite(h.m, "", 0, o, sizeof(o));
        const std::string t = text(o, n);
        check(t.find("pat.start.2 00001000000000000000000000000000 16 1 1 0\n") == std::string::npos &&
                t.find("pat.start.2 00001000007f00000000000000000001\n") != std::string::npos,
              "start: Part 2 has a pat.start line, 16 bytes of hex, track 3 at 0x10, track 6 at 0x7f, track 16 at 1");
        check(t.find("pat.start.1") == std::string::npos && t.find("pat.start.3") == std::string::npos && t.find("pat.start.2") > t.find("pat.part.3 "),
              "start: no line for a Part without a start, the lines follow the pat.part. lines");
        Host r;
        check(mtffRead(o, n, r.m) && r.pl.count == 3 && memcmp(r.pl.start, h.pl.start, sizeof(h.pl.start)) == 0 && memcmp(r.pl.part, h.pl.part, 3 * sizeof(parts::Part)) == 0,
              "start: every start reads back, the Parts too");
        // 1.4.0 file (no start key at all): every start is 0, and writing it back adds no line
        h.pl.start[1][2] = h.pl.start[1][5] = h.pl.start[1][15] = 0;
        const int n0 = mtffWrite(h.m, "", 0, o2, sizeof(o2));
        check(text(o2, n0).find("pat.start") == std::string::npos, "start: a list with every start 0 writes the file it wrote before the key existed");
        Host r0;
        r0.pl.start[0][0] = 9;
        check(mtffRead(o2, n0, r0.m) && r0.pl.count == 3 && r0.pl.start[0][0] == 0 && r0.pl.start[1][2] == 0, "start: a file without the key reads with every start 0 (and clears the rows of the list before)");
        // bad lines: too short, not hex, too long, a value past 127, index 0 or 256, a Part past the count
        const char* bad = "tffproj 1\npat.part.1 01010101010101010101010101010101 8 2 0 0\npat.start.1 0101\npat.start.1 0g010101010101010101010101010101\n"
                          "pat.start.1 000000000000000000000000000000000\npat.start.0 01010101010101010101010101010101\npat.start.256 01010101010101010101010101010101\n"
                          "pat.start.1 ff800000000000000000000000000001\n";
        Host rb;
        check(mtffRead(bad, int(strlen(bad)), rb.m) && rb.pl.count == 1 && rb.pl.start[0][0] == 127 && rb.pl.start[0][1] == 127 && rb.pl.start[0][15] == 1 &&
                rb.pl.start[0][2] == 0,
              "start: a short, a non hex and a too long line are skipped, 0 and 256 are no Part, a value past 127 is 127");
        // a build without the list keeps the lines, a stale file applies them (2026-11-18)
        Mtff np = h.m;
        np.parts = nullptr;
        h.pl.start[1][2] = 16;
        const int n1 = mtffWrite(h.m, "", 0, o, sizeof(o));
        const int n2 = mtffWrite(np, o, n1, o2, sizeof(o2));
        check(n2 > 0 && text(o2, n2).find("pat.start.2 00001000007f00") == std::string::npos && text(o2, n2).find("pat.start.2 00001000000000000000000000000000\n") != std::string::npos,
              "start: a build without the Parts list keeps the pat.start line byte exact");
        MemFs fs;
        fs.files[kWs] = text(o, n1);
        Host st;
        st.stamp = {0x1111u, 2324u, true};
        fs.files[kWs] = "tffproj 1\nmt 12345678 2324\n" + text(o, n1).substr(text(o, n1).find("pat."));
        check(load(fs, st) == SidecarState::kLoaded && st.m.stale && st.pl.count == 3 && st.m.parked == 0 && st.pl.start[1][2] == 16 &&
                  text(st.raw, st.rawN).find("parked.") == std::string::npos,
              "start: a stale file applies the pat.start line with the Parts, nothing parked");
    }
    {   // the largest file this build writes fits the cap, and a stale one applies every Part
        Host h;
        h.m.hasStamp = true;
        h.m.crc = 0xdeadbeefu;
        h.m.size = 2324;
        h.m.depth = 100;
        h.m.seed = 255;
        h.m.duck = {13, 100, 255, 100};
        h.m.djfKnob = 127;   // the four master FX keys at their longest (djf.knob 255, djf.res 255, modfx.type 3, modfx.send 100)
        h.m.djfRes = 255;
        h.m.djfType = 2;
        h.m.modfxType = 3;
        h.m.modfxSend = 100;
        h.pl.count = parts::kMax;
        h.pl.mode = 1;
        for (int i = 0; i < parts::kMax; i++)
        {
            parts::partInit(h.pl.part[i], uint8_t(255 - i % 200));
            h.pl.part[i].src[15] = 255;
            h.pl.part[i].length = 128;
            h.pl.part[i].repeats = 64;
            h.pl.part[i].baked = 255;
            h.pl.part[i].flags = 255;
        }
        memset(h.pl.start, parts::kMaxStart, sizeof(h.pl.start));   // a start on every track of every Part: a pat.start line of 46 bytes each
        for (int t = 0; t < kMtffTracks; t++)
        {
            h.m.groove[t] = int8_t(t % 2 ? -50 : 50);
            h.m.snap[t] = 3;
            h.m.followMode[t] = 3;
            h.m.followSource[t] = uint8_t((t + 1) % 16);
        }
        char* big = new char[kMtffMax];
        const int n = mtffWrite(h.m, "", 0, big, kMtffMax);
        printf("      largest file %d bytes of %d\n", n, kMtffMax);
        check(n > 0 && n + 7 * (2 * parts::kMax + 1) <= kMtffMax, "cap: 255 Parts at their longest with a start on every track, 16 followers, grooves, snaps and the rest fit with room for the parking (7 bytes a line)");
        Host r;
        check(mtffRead(big, n, r.m) && r.pl.count == parts::kMax && memcmp(r.pl.part, h.pl.part, sizeof(h.pl.part)) == 0 && memcmp(r.pl.start, h.pl.start, sizeof(h.pl.start)) == 0 && r.m.groove[15] == -50 && r.m.followSource[15] == 0,
              "cap: that file reads back whole");
        // as a stale file (a 1.3.x save): the Parts apply whole, the track. keys too, nothing parked (user decision 2026-11-18)
        MemFs fs;
        fs.files[kWs] = std::string(big, size_t(n));
        Host s;
        s.stamp = {0x1111u, 2324u, true};
        const SidecarState st = load(fs, s);
        check(st == SidecarState::kLoaded && s.m.stale && s.m.depth == 100 && s.m.seed == 255 && s.m.duck.source == 13, "stale: seed, duck and the strum depth are project-wide and apply");
        check(s.m.parked == 0 && s.pl.count == parts::kMax && s.pl.mode == 1 && memcmp(s.pl.part, h.pl.part, sizeof(h.pl.part)) == 0 &&
                  memcmp(s.pl.start, h.pl.start, sizeof(h.pl.start)) == 0,
              "stale: the Parts mode, every Part and every start apply, nothing parked");
        check(s.m.groove[0] == 50 && s.m.groove[1] == -50 && s.m.snap[3] == 3 && s.m.followMode[2] == 3 && s.m.followSource[15] == 0,
              "stale: the groove, snap and follow keys of the tracks still apply (track numbers never move)");
        check(save(fs, s, 100) && fs.files[kWs].find("\npat.part.255 ") != std::string::npos && fs.files[kWs].find("\npat.start.255 ") != std::string::npos &&
                  fs.files[kWs].find("\npat.parts.mode 1\n") != std::string::npos && fs.files[kWs].find("\ntrack.16.follow 1 3") != std::string::npos &&
                  fs.files[kWs].find("parked.") == std::string::npos && fs.files[kWs].find("mt 00001111 2324") != std::string::npos,
              "stale: the next save writes the fresh stamp and every Part, start and track key live, no parked line");
        {   // a Part names a pattern that another firmware deleted: only those cells are blanked, each pattern asked once
            parts::List& l = s.pl;
            l.part[0].src[0] = 7;
            l.part[0].src[1] = 9;
            l.part[1].src[3] = 7;
            l.part[2].src[5] = 0;
            int asked7 = 0;
            std::string log;
            const parts::Part p2 = l.part[2];
            const int b = mtffBlankMissing(
                l, [&](uint8_t pat) { asked7 += pat == 7; return pat != 7; },
                [&](int part, int track, uint8_t pat) { log += std::to_string(part) + ":" + std::to_string(track) + ":" + std::to_string(pat) + " "; });
            check(b == 2 && asked7 == 1 && l.part[0].src[0] == 0 && l.part[1].src[3] == 0 && l.part[0].src[1] == 9 && log.find("0:0:7 ") == 0 &&
                      log.find("1:3:7 ") != std::string::npos,
                  "blank: the cells naming the deleted pattern 7 are 0, pattern 9 stays, pattern 7 asked once, each blank logged");
            check(memcmp(&l.part[2], &p2, sizeof(p2)) == 0 && l.part[0].length == 128 && l.part[0].repeats == 64 && l.part[0].baked == 255, "blank: nothing else of a Part changes");
            parts::List e = {};
            e.count = 1;
            e.part[0].src[0] = 7;
            check(mtffBlankMissing(e, [](uint8_t) { return true; }, [](int, int, uint8_t) {}) == 0 && e.part[0].src[0] == 7, "blank: a pattern that is there (or a card error) blanks nothing");
            e.count = 0;
            check(mtffBlankMissing(e, [](uint8_t) { return false; }, [](int, int, uint8_t) {}) == 0 && e.part[0].src[0] == 7, "blank: cells past the count are not looked at");
        }
        delete[] big;
    }
    {   // the file rules with the new keys: a groove only project, Save As, a card error, removal
        Host h;
        MemFs fs;
        h.stamp = {0xaaaau, 2324u, true};
        check(load(fs, h) == SidecarState::kNone, "rules: no file, none loaded");
        h.m.groove[4] = -12;
        check(save(fs, h, 0) && fs.files.count(kWs) && fs.files[kWs] == "tffproj 1\nmt 0000aaaa 2324\ntrack.5.groove -12\n", "rules: a groove alone makes the file, with the stamp");
        check(mtffProjectStep(fs, kWs, kProj, true, h.st, h.tmp, kMtffMax) && fs.files[kProj] == fs.files[kWs], "rules: Save carries it to the project folder");
        Host h2;
        h2.stamp = {0xaaaau, 2324u, true};
        MemFs fs2;
        fs2.files[kWs] = fs.files[kProj];
        check(load(fs2, h2) == SidecarState::kLoaded && !h2.m.stale && h2.m.groove[4] == -12, "rules: Open brings it back, in sync, the groove applies");
        h2.m.groove[4] = 0;
        check(save(fs2, h2, 0) && !fs2.exists(kWs), "rules: the groove back to 0 removes the file (nothing else set, nothing kept)");
        h2.pl.count = 1;
        parts::partInit(h2.pl.part[0], 1);
        check(save(fs2, h2, 0) && fs2.exists(kWs), "rules: a Part makes the file");
        MemFs fe;
        fe.files[kWs] = "tffproj 1\ntrack.2.groove 9\n";
        fe.unknown.insert(kWs);
        Host h3;
        check(load(fe, h3) == SidecarState::kUnreadable && h3.m.groove[1] == 0, "rules: a card error applies nothing");
        fe.reboot();
        h3.m.seed = 3;
        check(!save(fe, h3, 0) && fe.files[kWs] == "tffproj 1\ntrack.2.groove 9\n", "rules: and the file the card could not read is not written over");
    }

    // ---- linked stereo pairs: track.N.pair on the odd tracks 1 3 5 7 (core/source/stereoPairs.h)
    {
        Mtff a{};
        a.pairs = 0x0A;   // pairs 2 and 4: tracks 3+4 and 7+8
        char out[512];
        const int k = mtffWrite(a, "", 0, out, sizeof(out));
        check(k > 0 && text(out, k) == "tffproj 1\ntrack.3.pair 1\ntrack.7.pair 1\n", "pairs: the mask 0x0A is the lines track.3.pair 1 and track.7.pair 1, nothing else");
        Mtff r{};
        check(mtffRead(out, k, r) && r.pairs == 0x0A, "pairs: the file reads back to the same mask");
        Mtff none{};
        check(mtffWrite(none, "", 0, out, sizeof(out)) == 0, "pairs: no pair, nothing else set = no file");
        const char* odd = "tffproj 1\ntrack.2.pair 1\ntrack.1.pair 2\ntrack.1.pair\ntrack.9.pair 1\ntrack.3.pair 1 1\ntrack.5.pair 1\ntrack.8.pair 1\n";
        check(mtffRead(odd, int(strlen(odd)), r) && r.pairs == 0x04, "pairs: a key on an even track or past 8, a value other than 1 or a second number: skipped, track.5.pair links pair 3");
        const char* keep = "tffproj 1\ntrack.1.pair 1\nfoo 1\ntrack.2.pair 1\n";
        Mtff q{};
        check(mtffRead(keep, int(strlen(keep)), q) && q.pairs == 1, "pairs: the line of an even track is read as nothing");
        const int w = mtffWrite(q, keep, int(strlen(keep)), out, sizeof(out));
        check(w > 0 && text(out, w) == "tffproj 1\ntrack.1.pair 1\nfoo 1\n", "pairs: the owned lines are rewritten from the mask (a line of an even track is dropped like a groove line of a track it does not own), foreign lines are kept");
        const char* newer = "tffproj 9\ntrack.1.pair 1\n";
        check(mtffRead(newer, int(strlen(newer)), q) && q.newer && q.pairs == 0, "pairs: a file of a newer format applies nothing");
    }
    // ---- per track EQ: track.N.m8geq g1 f1 q1 g2 f2 q2 g3 f3 q3, tracks 1..8 (core/libs/Audio/track_eq.h)
    {
        Mtff a{};
        a.eqMask = 0x05;   // tracks 1 and 3
        const int8_t g1[3] = { 6, 0, -4 };
        for (int i = 0; i < 3; i++) { a.eqGain[0][i] = g1[i]; a.eqFreq[0][i] = uint16_t(100 + i); a.eqQ[0][i] = uint8_t(10 + i); a.eqGain[2][i] = 0; a.eqFreq[2][i] = 800; a.eqQ[2][i] = 14; a.eqType[0][i] = a.eqType[2][i] = 2; }
        char out[512];
        const int k = mtffWrite(a, "", 0, out, sizeof(out));
        check(k > 0 && text(out, k) == "tffproj 1\ntrack.1.m8geq 6 100 10 0 101 11 -4 102 12\ntrack.3.m8geq 0 800 14 0 800 14 0 800 14\n", "eq: two tracks are two lines of nine numbers");
        Mtff r{};
        mtffClear(r);
        check(mtffRead(out, k, r) && r.eqMask == 0x05 && r.eqGain[0][2] == -4 && r.eqFreq[0][1] == 101 && r.eqQ[2][0] == 14 && mtffAny(r), "eq: the lines read back");
        Mtff none{};
        check(mtffWrite(none, "", 0, out, sizeof(out)) == 0, "eq: no EQ, nothing else set = no file");
        const char* bad = "tffproj 1\ntrack.2.m8geq 3 100 10\ntrack.9.m8geq 3 100 10 0 800 10 0 800 10\ntrack.4.m8geq 3 100 10 0 800 10 0 800 10 5\ntrack.5.m8geq 99 70000 999 -99 1 0 0 800 10\n";
        Mtff b{};
        mtffClear(b);
        check(mtffRead(bad, int(strlen(bad)), b) && b.eqMask == 0x10, "eq: a short line, track 9 and a line with a tenth number are skipped, only track 5 reads");
        check(b.eqGain[4][0] == 12 && b.eqGain[4][1] == -12 && b.eqFreq[4][0] == 65535 && b.eqQ[4][0] == 255, "eq: a value past its range is clamped to the field (track_eq clamps again)");
        const char* newer = "tffproj 9\ntrack.1.m8geq 3 100 10 0 800 10 0 800 10\n";
        check(mtffRead(newer, int(strlen(newer)), b) && b.newer && b.eqMask == 0, "eq: a file of a newer format applies nothing");
        const char* keep = "tffproj 1\ntrack.1.m8geq 3 100 10 0 800 10 0 800 10\nfoo 1\n";
        Mtff q{};
        mtffClear(q);
        check(mtffRead(keep, int(strlen(keep)), q) && q.eqMask == 1, "eq: a track line reads");
        q.eqMask = 0;
        const int w = mtffWrite(q, keep, int(strlen(keep)), out, sizeof(out));
        check(w > 0 && text(out, w) == "tffproj 1\nfoo 1\n", "eq: a track that went back to the default drops its line, foreign lines are kept");
        // the band types (G5): written after the nine numbers when a band is not a Bell (2), read back, absent = Bell, a type past 6 is a Bell
        Mtff ty{};
        ty.eqMask = 0x02;
        for (int i = 0; i < 3; i++) { ty.eqGain[1][i] = 0; ty.eqFreq[1][i] = 800; ty.eqQ[1][i] = 7; ty.eqType[1][i] = uint8_t(i == 0 ? 0 : (i == 1 ? 2 : 5)); }
        const int kt = mtffWrite(ty, "", 0, out, sizeof(out));
        check(kt > 0 && text(out, kt) == "tffproj 1\ntrack.2.m8geq 0 800 7 0 800 7 0 800 7 0 2 5\n", "eq: a Low cut and a High cut band write the three types");
        Mtff tr{};
        mtffClear(tr);
        check(mtffRead(out, kt, tr) && tr.eqMask == 0x02 && tr.eqType[1][0] == 0 && tr.eqType[1][1] == 2 && tr.eqType[1][2] == 5, "eq: the types read back");
        const char* oldline = "tffproj 1\ntrack.1.m8geq 3 100 10 0 800 10 0 800 10\ntrack.3.m8geq 0 80 10 0 800 10 0 800 10 9 6 1\ntrack.4.m8geq 0 80 10 0 800 10 0 800 10 1 1\n";
        Mtff to{};
        mtffClear(to);
        check(mtffRead(oldline, int(strlen(oldline)), to) && to.eqMask == 0x05 && to.eqType[0][0] == 2 && to.eqType[0][2] == 2 && to.eqType[2][0] == 2 && to.eqType[2][1] == 6 && to.eqType[2][2] == 1,
              "eq: a line of nine numbers is all Bell, a type past 6 reads as Bell, a line with two types is skipped");
    }
    // ---- EQ banks (gapfill-g6): eq.bank.N (the m8geq values) and track.N.eqbank B, through the live store pointer (track_eq.h g_bankParams)
    {
        static trackeq::Params banks[trackeq::kBanks], banks2[trackeq::kBanks];
        Mtff a{};
        a.eqBanks = banks;
        mtffClear(a);
        check(trackeq::isDefault(banks[0]) && trackeq::isDefault(banks[15]), "eq banks: a clear puts every bank to the default");
        char out[1024];
        check(mtffWrite(a, "", 0, out, sizeof(out)) == 0 && !mtffAny(a), "eq banks: default banks and no pick = no file");
        banks[2].gain[0] = 6; banks[2].freq[0] = 120; banks[2].gain[2] = -4;
        banks[15].type[1] = 0;
        a.eqPick[0] = 3; a.eqPick[7] = 16;
        int k = mtffWrite(a, "", 0, out, sizeof(out));
        check(k > 0 && text(out, k) == "tffproj 1\ntrack.1.eqbank 3\ntrack.8.eqbank 16\neq.bank.3 6 120 10 0 800 10 -4 12000 10\neq.bank.16 0 80 10 0 800 10 0 12000 10 2 0 2\n",
              "eq banks: the picks and the two changed banks write, nothing else");
        Mtff r{};
        r.eqBanks = banks2;
        mtffClear(r);
        check(mtffRead(out, k, r) && r.eqPick[0] == 3 && r.eqPick[7] == 16 && r.eqPick[1] == 0 && memcmp(banks, banks2, sizeof(banks)) == 0 && mtffAny(r),
              "eq banks: picks and banks read back bit exact");
        const int k2 = mtffWrite(r, out, k, out + 512, 512);
        check(k2 == k && memcmp(out, out + 512, size_t(k)) == 0, "eq banks: a second save writes the same text");
        const char* bad = "tffproj 1\ntrack.2.eqbank 17\ntrack.9.eqbank 1\ntrack.3.eqbank 0\neq.bank.17 3 100 10 0 800 10 0 800 10\neq.bank.4 3 100 10\neq.bank.5 1 100 10 0 800 10 0 800 10\n";
        Mtff b{};
        b.eqBanks = banks2;
        mtffClear(b);
        check(mtffRead(bad, int(strlen(bad)), b) && b.eqPick[1] == 0 && b.eqPick[2] == 0 && trackeq::isDefault(banks2[3]) && banks2[4].gain[0] == 1,
              "eq banks: pick 17 and 0, track 9, bank 17 and a short bank line are skipped, bank 5 reads");
        // a build without banks (eqBanks nullptr, the 2.1 reader) keeps both lines as foreign lines
        Mtff old{};
        mtffClear(old);
        const char* keep = "tffproj 1\ntrack.1.eqbank 3\neq.bank.3 6 120 10 0 800 10 -4 12000 10\n";
        check(mtffRead(keep, int(strlen(keep)), old) && old.eqPick[0] == 3, "eq banks: a build without banks still reads the pick field");
        old.eqPick[0] = 0;
        const int w = mtffWrite(old, keep, int(strlen(keep)), out, sizeof(out));
        check(w > 0 && text(out, w) == keep, "eq banks: without the banks pointer both lines are kept as the file has them");
        // a file with no EQ bank lines: every bank default, every pick 0 (an old project plays its own EQ)
        Mtff z{};
        z.eqBanks = banks2;
        const char* none = "tffproj 1\ntrack.1.m8geq 3 100 10 0 800 10 0 800 10\n";
        check(mtffRead(none, int(strlen(none)), z) && z.eqPick[0] == 0 && trackeq::isDefault(banks2[4]) && z.eqMask == 1, "eq banks: an old file reads no pick and flat banks");
    }
    // ---- header: the format version and the Tracker FF version of the writer (ref/mtff-version.md)
    auto ver = [](int a, int b, int c, const char* build) {
        MtffId id{};
        id.major = uint8_t(a);
        id.minor = uint8_t(b);
        id.patch = uint8_t(c);
        id.valid = true;
        snprintf(id.build, sizeof(id.build), "%s", build);
        return id;
    };
    constexpr unsigned long kV140 = (1ul << 16) | (4ul << 8) | 0ul, kV150 = (1ul << 16) | (5ul << 8) | 0ul;
    {   // write
        Mtff m{};
        m.self = ver(1, 4, 0, "5a1b2c3");
        m.depth = 100;
        int n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nstrum.ramp 100\n", "header: format, ff version, build sha and cap, first line");
        m.hasStamp = true;
        m.crc = 0x3a51c2e0u;
        m.size = 2324;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n).rfind("tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nmt 3a51c2e0 2324\n", 0) == 0, "header: the stamp is the second line");
        Mtff nb{};
        nb.self = ver(1, 4, 12, "");
        nb.depth = 5;
        n = mtffWrite(nb, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1 ff=1.4.12 cap=40960\nstrum.ramp 5\n", "header: no sha, no build token");
        Mtff none{};
        none.depth = 5;
        n = mtffWrite(none, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\nstrum.ramp 5\n", "header: a build that did not say its version writes the bare format line");
        Mtff empty{};
        empty.self = ver(1, 4, 0, "5a1b2c3");
        check(mtffWrite(empty, "", 0, out, sizeof(out)) == 0, "header: never written on its own, nothing set and nothing kept is no file");
        empty.hasStamp = true;
        check(mtffWrite(empty, "", 0, out, sizeof(out)) == 0, "header: a stamp alone is no file either");
        // the header is at most 64 bytes with the longest sha
        Mtff longest{};
        longest.self = ver(255, 255, 255, "abcdefgh12345");
        longest.depth = 1;
        n = mtffWrite(longest, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1 ff=255.255.255 build=abcdefgh cap=40960\nstrum.ramp 1\n", "header: the sha is cut at 8 characters");
    }
    {   // read
        Mtff r{};
        const char* full = "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=20480\nstrum.ramp 40\n";
        check(mtffRead(full, int(strlen(full)), r) && r.format == 1 && r.writer.valid && mtffWriterVersion(r) == kV140 &&
                  strcmp(r.writer.build, "5a1b2c3") == 0 && r.writerCap == 20480 && mtffFormatVersion(r) == 1 && r.depth == 40 && !r.newer,
              "header: read gives format 1, writer 1.4.0, build 5a1b2c3, cap 20480");
        const char* bare = "tffproj 1\nstrum.ramp 40\n";
        check(mtffRead(bare, int(strlen(bare)), r) && r.format == 1 && !r.writer.valid && mtffWriterVersion(r) == 0 && r.writer.build[0] == 0 &&
                  r.writerCap == 0 && r.depth == 40 && !r.newer,
              "missing header fields (a dev build): format 1, writer unknown (0), keys apply");
        const char* crlf = "tffproj 1 ff=1.4.0 build=abc cap=20480\r\nstrum.ramp 41\r\n";
        check(mtffRead(crlf, int(strlen(crlf)), r) && mtffWriterVersion(r) == kV140 && strcmp(r.writer.build, "abc") == 0 && r.writerCap == 20480 && r.depth == 41,
              "header: CRLF first line");
        const char* odd = "tffproj 1 future=7 ff=1.5.0 cap=40000 more\nstrum.ramp 42\n";
        check(mtffRead(odd, int(strlen(odd)), r) && mtffWriterVersion(r) == kV150 && r.writerCap == 40000 && r.format == 1 && r.depth == 42,
              "header: a token this build does not know is skipped, the ones it knows are read");
        const char* bad = "tffproj 1 ff=1.4 build=zz cap=x\nstrum.ramp 43\n";
        check(mtffRead(bad, int(strlen(bad)), r) && !r.writer.valid && mtffWriterVersion(r) == 0 && r.writer.build[0] == 0 && r.writerCap == 0 && r.depth == 43,
              "header: a version that does not parse (ff=1.4) leaves the writer unknown, the file still reads (its sha is dropped with it)");
        const char* big = "tffproj 1 ff=1.300.0\nstrum.ramp 44\n";
        check(mtffRead(big, int(strlen(big)), r) && !r.writer.valid && r.depth == 44, "header: a version part over 255 is not a version");
        const char* trail = "tffproj 1x ff=1.4.0\nstrum.ramp 45\n";
        check(!mtffRead(trail, int(strlen(trail)), r), "header: 1x is not a format number: not a project.mtff");
        const char* sha = "tffproj 1 ff=1.4.0 build=ab-cdef\n";
        check(mtffRead(sha, int(strlen(sha)), r) && strcmp(r.writer.build, "ab") == 0, "header: a build token stops at the first character that is no letter or digit");
        // a higher format: the header is still read, so the status line can name the writer
        const char* newer = "tffproj 2 ff=1.5.0 build=beef cap=40960\nstrum.ramp 100\nfuture 1\n";
        check(mtffRead(newer, int(strlen(newer)), r) && r.newer && r.format == 2 && mtffWriterVersion(r) == kV150 && r.depth == 0,
              "format 2: read as newer with its writer named, nothing applied");
        const char* newerBare = "tffproj 9\nstrum.ramp 100\n";
        check(mtffRead(newerBare, int(strlen(newerBare)), r) && r.newer && r.format == 9 && mtffWriterVersion(r) == 0 && r.depth == 0,
              "format 9 with no ff token: newer, writer unknown");
        // self survives a read and a clear
        Mtff keep{};
        keep.self = ver(1, 4, 0, "5a1b2c3");
        mtffRead(full, int(strlen(full)), keep);
        check(keep.self.valid && mtffSelfVersion(keep) == kV140 && strcmp(keep.self.build, "5a1b2c3") == 0, "header: m.self is kept by a read");
        mtffClear(keep);
        check(keep.self.valid && keep.format == 0 && !keep.writer.valid, "header: m.self is kept by a clear, the file's header is not");
    }
    {   // round trip and the keys around the header
        Mtff w{};
        w.self = ver(1, 4, 0, "5a1b2c3");
        w.depth = 70;
        w.seed = 9;
        w.groove[2] = -7;
        const int n = mtffWrite(w, "", 0, out, sizeof(out));
        Mtff r{};
        check(mtffRead(out, n, r) && r.depth == 70 && r.seed == 9 && r.groove[2] == -7 && mtffWriterVersion(r) == kV140 && r.format == 1, "header: round trip with keys");
        // a rewrite by a newer build over the file of this one: header replaced, not repeated
        Mtff w2{};
        w2.self = ver(1, 5, 0, "cafe123");
        w2.depth = 70;
        w2.seed = 9;
        w2.groove[2] = -7;
        const std::string first(out, size_t(n));
        const int n2 = mtffWrite(w2, first.c_str(), int(first.size()), out, sizeof(out));
        const std::string second(out, size_t(n2));
        check(second.rfind("tffproj 1 ff=1.5.0 build=cafe123 cap=40960\n", 0) == 0 && second.find("tffproj", 1) == std::string::npos,
              "header: a rewrite carries the version of the build that saves, one header line");
    }
    {   // the file rules: load, hook, save
        MemFs fs;
        Host h;
        h.stamp = {0xaaaau, 2324u, true};
        h.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(fs, h) == SidecarState::kNone && g_migrate.empty() && mtffFormatVersion(h.m) == 0 && mtffWriterVersion(h.m) == 0,
              "load: no file, the hook is not called, versions 0");
        const int mut = fs.mutations;
        check(save(fs, h, 0) && fs.files.empty() && fs.mutations == mut, "save: nothing set writes nothing (no header on its own), the card is not touched");
        check(save(fs, h, 100) && fs.files[kWs] == "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nmt 0000aaaa 2324\nstrum.ramp 100\n" && fs.clean({kWs}),
              "save: the header is the first line of the file");

        // same build again: the hook is called with equal versions
        Host a;
        a.stamp = {0xaaaau, 2324u, true};
        a.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(fs, a) == SidecarState::kLoaded && g_migrate.size() == 1 && g_migrate[0].fileFormat == 1 && g_migrate[0].ourFormat == 1 &&
                  g_migrate[0].fileFf == kV140 && g_migrate[0].ourFf == kV140 && g_migrate[0].depth == 100,
              "hook: called once after the read with (file 1.4.0 fmt 1, ours 1.4.0 fmt 1) and the settings already parsed");
        const int mut2 = fs.mutations;
        check(save(fs, a, 100) && fs.mutations == mut2, "save: an unchanged file is not written again (header included)");

        // upgrade: a file of an older build
        MemFs up;
        up.files[kWs] = "tffproj 1 ff=1.3.0 build=old1234 cap=2048\nmt 0000aaaa 2324\nstrum.ramp 30\n";
        Host u;
        u.stamp = {0xaaaau, 2324u, true};
        u.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(up, u) == SidecarState::kLoaded && g_migrate.size() == 1 && g_migrate[0].fileFf < g_migrate[0].ourFf && u.m.depth == 30 && mtffWriterVersion(u.m) < mtffSelfVersion(u.m),
              "upgrade: an older writer is read, the hook sees file < ours");
        check(save(up, u, 31) && up.files[kWs] == "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nmt 0000aaaa 2324\nstrum.ramp 31\n",
              "upgrade: the next save writes this build's header");

        // a bare header (a dev build): format 1, writer unknown
        MemFs dev;
        dev.files[kWs] = "tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 30\nx.keep 1\n";
        Host d;
        d.stamp = {0xaaaau, 2324u, true};
        d.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(dev, d) == SidecarState::kLoaded && g_migrate.size() == 1 && g_migrate[0].fileFormat == 1 && g_migrate[0].fileFf == 0 && d.m.depth == 30,
              "dev file: no header fields = format 1, writer unknown, the hook sees (1, 0) and nothing else is migrated");
        check(save(dev, d, 30) && dev.files[kWs] == "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nmt 0000aaaa 2324\nstrum.ramp 30\nx.keep 1\n",
              "dev file: saved with the header, the unknown line kept");

        {
            // the upgrade step: a file of a build before 2.1.0 with no answer asks (engAsk), a file of 2.1.0 or with either key does not
            auto asks = [&](const char* body) {
                MemFs fs0;
                fs0.files[kWs] = body;
                Host h0;
                h0.stamp = {0xaaaau, 2324u, true};
                h0.m.self = ver(2, 1, 0, "5a1b2c3");
                return load(fs0, h0) == SidecarState::kLoaded && h0.m.engAsk;
            };
            check(asks("tffproj 1 ff=2.0.0 build=abc cap=40960\nmt 0000aaaa 2324\nstrum.ramp 30\n"), "upgrade: a 2.0.0 file with no eng key asks");
            check(asks("tffproj 1 ff=1.4.0 build=abc cap=20480\nmt 0000aaaa 2324\n"), "upgrade: a 1.4.0 file asks");
            check(asks("tffproj 1\nmt 0000aaaa 2324\nstrum.ramp 30\n"), "upgrade: a bare header (writer unknown) asks");
            check(!asks("tffproj 1 ff=2.1.0 build=abc cap=40960\nmt 0000aaaa 2324\nstrum.ramp 30\n"), "upgrade: a 2.1.0 file does not ask (the writer knew the choice)");
            check(!asks("tffproj 1 ff=2.0.0 build=abc cap=40960\nmt 0000aaaa 2324\neng.ours 1\n"), "upgrade: eng.ours present, no question");
            check(!asks("tffproj 1 ff=2.0.0 build=abc cap=40960\nmt 0000aaaa 2324\neng.done 1\n"), "upgrade: eng.done present, no question");
            check(!asks("tffproj 1 ff=2.2.0 build=abc cap=40960\nmt 0000aaaa 2324\nstrum.ramp 30\n"), "upgrade: a newer same format file does not ask");
        }

        // downgrade: a newer writer in the same format: known keys apply, unknown ones are carried, the header becomes ours
        MemFs dn;
        dn.files[kWs] = "tffproj 1 ff=1.5.0 build=cafe123 cap=40000\nmt 0000aaaa 2324\nstrum.ramp 30\nfx.future 3 4 5\ntrack.2.groove 12\nx.newkey hello world\n";
        Host w;
        w.stamp = {0xaaaau, 2324u, true};
        w.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(dn, w) == SidecarState::kLoaded && w.m.depth == 30 && w.m.groove[1] == 12 && !w.m.newer && mtffWriterVersion(w.m) == kV150 &&
                  g_migrate.size() == 1 && g_migrate[0].fileFf > g_migrate[0].ourFf && w.m.writerCap == 40000,
              "downgrade: a 1.5.0 file of format 1 loads on 1.4.0, known keys apply, the hook sees file > ours");
        check(save(dn, w, 35) && dn.files[kWs] == "tffproj 1 ff=1.4.0 build=5a1b2c3 cap=40960\nmt 0000aaaa 2324\nstrum.ramp 35\ntrack.2.groove 12\nfx.future 3 4 5\nx.newkey hello world\n",
              "downgrade: the save writes our header and keeps the lines this build does not know, byte exact");
        Host w2;
        w2.stamp = {0xaaaau, 2324u, true};
        w2.m.self = ver(1, 5, 0, "cafe123");
        check(load(dn, w2) == SidecarState::kLoaded && w2.m.depth == 35 && mtffWriterVersion(w2.m) == kV140 && w2.rawN > 0 &&
                  text(w2.raw, w2.rawN).find("fx.future 3 4 5\n") != std::string::npos,
              "downgrade: back on 1.5.0 the carried line is still there and the writer reads as 1.4.0 (an upgrade step)");

        // a higher format is never touched
        MemFs nf;
        const std::string newerFile = "tffproj 2 ff=1.5.0 build=cafe123 cap=40000\nmt 0000aaaa 2324\nstrum.ramp 100\nfuture 1\n";
        nf.files[kWs] = newerFile;
        Host f;
        f.stamp = {0xaaaau, 2324u, true};
        f.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(nf, f) == SidecarState::kUnreadable && f.m.newer && f.m.format == 2 && mtffWriterVersion(f.m) == kV150 && f.m.depth == 0 && g_migrate.empty(),
              "newer format: blocked, nothing applied, the writer is known for the status line, the hook is not called");
        check(save(nf, f, 0) && save(nf, f, 30) && nf.files[kWs] == newerFile && nf.clean({kWs}) && f.st == SidecarState::kUnreadable && f.m.newer,
              "newer format: never overwritten or removed, a setting to store is dropped (the save succeeds), the file and the card stay as they were");
        MemFs proj;
        char buf[kMtffMax];
        proj.files[kWs] = newerFile;
        const bool saveAs = mtffProjectStep(proj, kWs, kProj, true, f.st, buf, sizeof(buf));
        printf("      Save As of a newer format file: %d, project copy %s\n", int(saveAs), proj.files.count(kProj) ? (proj.files[kProj] == newerFile ? "identical" : "DIFFERENT") : "absent");
        check(saveAs && proj.files[kProj] == newerFile && proj.files[kWs] == newerFile, "newer format: Save As carries the file to the project folder byte exact");

        // the cap
        MemFs cp;
        std::string over = "tffproj 1 ff=1.5.0 cap=65536\n";
        while (over.size() <= size_t(kMtffMax)) over += "x.line 1234567890\n";
        cp.files[kWs] = over;
        Host c;
        c.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(cp, c) == SidecarState::kUnreadable && !c.m.newer && g_migrate.empty() && c.m.depth == 0, "cap: a file over this build's cap is unreadable, nothing applied, hook not called");
        check(save(cp, c, 0) && !save(cp, c, 30) && cp.files[kWs] == over, "cap: and it is never overwritten or removed");
        std::string exact = "tffproj 1 ff=1.5.0 cap=65536\nstrum.ramp 12\n";
        while (exact.size() + 18 <= size_t(kMtffMax)) exact += "x.line 1234567890\n";
        exact += std::string(size_t(kMtffMax) - exact.size() - 1, 'y') + "\n";
        MemFs ce;
        ce.files[kWs] = exact;
        Host e;
        e.m.self = ver(1, 4, 0, "5a1b2c3");
        check(exact.size() == size_t(kMtffMax) && load(ce, e) == SidecarState::kLoaded && e.m.depth == 12, "cap: a file of exactly the cap is read");
        const bool grew = save(ce, e, 12);
        printf("      rewrite of a cap sized file: %d, size %zu\n", int(grew), ce.files[kWs].size());
        check(!grew && ce.files[kWs] == exact, "cap: a rewrite whose header makes it grow past the cap is refused, the old file stays, nothing is cut");

        // a foreign file (no first line) and a header with a higher version but nothing else
        MemFs fo;
        fo.files[kWs] = "ff=1.4.0\nstrum.ramp 50\n";
        Host g;
        g.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(fo, g) == SidecarState::kForeign && g.m.depth == 0 && g_migrate.empty() && mtffFormatVersion(g.m) == 0, "foreign: no tffproj first line, the hook is not called");

        // stale stamp: the hook still runs, after the parking (part. lines still park)
        MemFs sf;
        sf.files[kWs] = "tffproj 1 ff=1.3.0\nmt 00002222 2324\nstrum.ramp 70\npart.1.engine 83\n";
        Host s2;
        s2.stamp = {0x1111u, 2324u, true};
        s2.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(sf, s2) == SidecarState::kLoaded && s2.m.stale && s2.m.parked == 1 && g_migrate.size() == 1 && g_migrate[0].depth == 70 && mtffWriterVersion(s2.m) == (1ul << 16 | 3ul << 8),
              "stale: the hook runs after the parking, the header of the stale read is kept");

        // failed open copy: nothing read, no hook
        MemFs oc;
        oc.files[kWs] = "tffproj 1 ff=1.4.0\nstrum.ramp 70\n";
        Host o;
        o.openStale = true;
        o.m.self = ver(1, 4, 0, "5a1b2c3");
        g_migrate.clear();
        check(load(oc, o) == SidecarState::kStale && g_migrate.empty() && mtffFormatVersion(o.m) == 0, "open copy failed: kStale, no hook, versions 0");
    }
    {   // power loss at every step of a save that rewrites the header (upgrade of the file on a save)
        MemFs probe;
        Host hp;
        hp.stamp = {0xaaaau, 2324u, true};
        hp.m.self = ver(1, 4, 0, "5a1b2c3");
        probe.files[kWs] = "tffproj 1 ff=1.3.0 cap=2048\nmt 0000aaaa 2324\nstrum.ramp 100\nx.keep 1\n";
        load(probe, hp);
        probe.mutations = 0;
        save(probe, hp, 20);
        const int steps = probe.mutations;
        bool ok = steps > 0;
        int oldN = 0, newN = 0;
        for (int cut = 1; cut <= steps; cut++)
        {
            MemFs fs;
            Host h;
            h.stamp = {0xaaaau, 2324u, true};
            h.m.self = ver(1, 4, 0, "5a1b2c3");
            fs.files[kWs] = "tffproj 1 ff=1.3.0 cap=2048\nmt 0000aaaa 2324\nstrum.ramp 100\nx.keep 1\n";
            load(fs, h);
            fs.cut = cut;
            save(fs, h, 20);
            fs.reboot();
            Host h2;
            h2.stamp = {0xaaaau, 2324u, true};
            h2.m.self = ver(1, 4, 0, "5a1b2c3");
            const SidecarState st = load(fs, h2);
            const bool isOld = h2.m.depth == 100 && mtffWriterVersion(h2.m) == (1ul << 16 | 3ul << 8);
            const bool isNew = h2.m.depth == 20 && mtffWriterVersion(h2.m) == kV140;
            oldN += isOld;
            newN += isNew;
            ok = ok && st == SidecarState::kLoaded && (isOld || isNew) && text(h2.raw, h2.rawN).find("x.keep 1\n") != std::string::npos;
        }
        printf("      %d cut points, old header %d, new header %d\n", steps, oldN, newN);
        check(ok, "power loss: at every step the next load finds the old header with the old keys or the new one with the new, the kept line always");
    }
    // ---- a project.mtff of a higher format: Save and Save As always work, the file stays byte for byte, edits made here are dropped
    {
        const std::string newerFile = "tffproj 2 ff=1.5.0 build=cafe123 cap=40000\nmt 0000aaaa 2324\nstrum.ramp 100\nfuture 1\n";
        constexpr const char* kProj2 = "Projects/Other/project.mtff";
        auto fresh = [&](MemFs& fs, Host& h) {   // the open of a refused project: the project's file copied to the Workspace, then the load
            fs.files[kProj] = newerFile;
            char buf[kMtffMax];
            check(mtffProjectStep(fs, kProj, kWs, false, SidecarState::kLoaded, buf, sizeof(buf)), "refused: open copies the project's file to the Workspace");
            h.stamp = {0xaaaau, 2324u, true};
            h.m.self = ver(1, 4, 0, "5a1b2c3");
            return load(fs, h);
        };
        MemFs fs;
        Host h;
        check(fresh(fs, h) == SidecarState::kUnreadable && h.m.newer && h.m.depth == 0 && !hasContent(h), "refused: blocked at open, nothing applied, nothing to store yet");
        // Save with nothing changed: no loss, nothing to drop
        char buf[kMtffMax];
        check(save(fs, h, 0) && mtffProjectStep(fs, kWs, kProj, false, h.st, buf, sizeof(buf)) && fs.files[kWs] == newerFile && fs.files[kProj] == newerFile,
              "refused: Save with no FF setting changed succeeds, both files as they were");
        // a setting changed after the open: Save (Workspace save, then the project folder, in place)
        h.m.depth = 30;
        check(hasContent(h), "refused: a changed setting is something the writer would store (the host logs it as dropped)");
        const bool wsSave = save(fs, h, 30);
        const bool projSave = mtffProjectStep(fs, kWs, kProj, true, h.st, buf, sizeof(buf));
        check(wsSave && projSave, "refused: Save with a changed setting succeeds (Workspace save and project step)");
        check(fs.files[kWs] == newerFile && fs.files[kProj] == newerFile && fs.clean({kWs, kProj}),
              "refused: after Save both the Workspace file and the project's file are the newer file byte for byte, no .tmp or .bak left");
        check(h.st == SidecarState::kUnreadable && h.m.newer && h.rawN == 0, "refused: the state stays refused, no text of the dropped setting kept in memory");
        // autosave: the same Workspace save again and again
        h.m.groove[1] = 12;
        check(save(fs, h, 45) && save(fs, h, 46) && fs.files[kWs] == newerFile, "refused: repeated autosaves succeed and leave the Workspace file alone");
        // Save As to a new folder: the file is carried unchanged, the Workspace file too
        const bool saveAs = mtffProjectStep(fs, kWs, kProj2, true, h.st, buf, sizeof(buf));
        check(saveAs && fs.files[kProj2] == newerFile && fs.files[kWs] == newerFile && fs.files[kProj] == newerFile && fs.clean({kWs, kProj, kProj2}),
              "refused: Save As with a changed setting copies the newer file unchanged, the other two stay as they were");
        // the Workspace reload (power up, a project load) cannot bring the dropped edits back
        Host again;
        again.stamp = {0xaaaau, 2324u, true};
        check(load(fs, again) == SidecarState::kUnreadable && again.m.newer && again.m.depth == 0 && again.m.groove[1] == 0 && again.rawN == 0,
              "refused: a Workspace reload applies none of the dropped edits (depth 0, groove 0), the file still refuses");
        // a project without this much: no file at all in the Workspace is the old case, untouched by the change
        MemFs fn;
        Host hn;
        hn.stamp = {0xaaaau, 2324u, true};
        check(load(fn, hn) == SidecarState::kNone && save(fn, hn, 0) && fn.files.empty(), "refused: no file, nothing to store, nothing written (unchanged behaviour)");
        // other blocked states keep failing a save with something to store: a card error is not a newer format
        MemFs fe;
        Host he;
        fe.files[kWs] = "tffproj 1\nstrum.ramp 100\n";
        fe.unknown.insert(kWs);
        check(load(fe, he) == SidecarState::kUnreadable && !he.m.newer && !save(fe, he, 50), "refused: a card error is still blocked and a setting to store still fails");
        // a refused read that is then followed by a good file on the next load: the newer flag does not stick
        fe.reboot();
        check(load(fe, he) == SidecarState::kLoaded && !he.m.newer && save(fe, he, 50) && fe.files[kWs].find("strum.ramp 50\n") != std::string::npos,
              "refused: the flag is cleared by the next load, a normal file saves normally again");
    }
    {   // power loss at every step of Save (Workspace save + project step) and of Save As of a refused project with a changed setting
        for (int mode = 0; mode < 2; mode++)
        {
            const std::string newerFile = "tffproj 2 ff=1.5.0 build=cafe123 cap=40000\nmt 0000aaaa 2324\nstrum.ramp 100\nfuture 1\n";
            const char* const dst = mode == 0 ? kProj : "Projects/Other/project.mtff";
            auto run = [&](MemFs& fs, Host& h) {
                fs.files[kProj] = newerFile;
                fs.files[kWs] = newerFile;
                h.stamp = {0xaaaau, 2324u, true};
                h.m.self = ver(1, 4, 0, "5a1b2c3");
                load(fs, h);
            };
            MemFs probe;
            Host hp;
            run(probe, hp);
            probe.mutations = 0;
            char buf[kMtffMax];
            bool a = save(probe, hp, 30);
            a = mtffProjectStep(probe, kWs, dst, true, hp.st, buf, sizeof(buf)) && a;
            const int steps = probe.mutations;
            bool ok = a && steps > 0;
            int wsSame = 0, dstSame = 0;
            for (int cut = 1; cut <= steps; cut++)
            {
                MemFs fs;
                Host h;
                run(fs, h);
                fs.cut = cut;
                save(fs, h, 30);
                mtffProjectStep(fs, kWs, dst, true, h.st, buf, sizeof(buf));
                fs.reboot();
                Host w, d;
                w.stamp = d.stamp = {0xaaaau, 2324u, true};
                const bool wsRef = load(fs, w) == SidecarState::kUnreadable && w.m.newer && fs.files[kWs] == newerFile;
                // the destination, after the recovery of an interrupted replace: absent (Save As cut early) or the newer file
                const SidecarState ds = load(fs, d, dst);
                const bool dstRef = ds == SidecarState::kNone ? mode == 1 :   // Save: the project's own file is always back after the recovery
                     (ds == SidecarState::kUnreadable && d.m.newer && fs.files[dst] == newerFile);
                wsSame += wsRef;
                dstSame += dstRef;
                ok = ok && wsRef && dstRef;
            }
            printf("      mode %s: %d cut points, Workspace file identical %d, destination identical or absent %d\n", mode == 0 ? "Save" : "Save As", steps, wsSame, dstSame);
            check(ok, mode == 0 ? "refused: power loss at every step of Save, the newer file is the same byte for byte after every cut"
                                : "refused: power loss at every step of Save As, the Workspace file and the target are the newer file or the target is absent, never torn");
        }
    }

    // ---- groove tables (grv.N, track.N.grv: core/source/groove_format.h, m8g-groove)
    {
        grooves::Store gs{};
        Mtff m{};
        m.grooves = &gs;
        check(!grooves::any(gs) && mtffWrite(m, "", 0, out, sizeof(out)) == 0, "grooves: an empty store writes no file (no key for the old sound)");
        const char* old = "tffproj 1 ff=1.4.0 build=abc1234 cap=40960\nmt 3a51c2e0 2324\nstrum.ramp 100\ntrack.3.snap 2\nx.unknown 7\n";
        Mtff r{};
        grooves::Store rs{};
        r.grooves = &rs;
        check(mtffRead(old, int(strlen(old)), r) && !grooves::any(rs), "grooves: a file without groove keys reads as no grooves");
        r.self = r.writer;
        int n = mtffWrite(r, old, int(strlen(old)), out, sizeof(out));
        check(text(out, n) == old, "grooves: a file without groove keys writes back byte identical (grooves on in the build)");
        const uint8_t shuf[16] = { 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 0, 96 };
        memcpy(gs.tab[3], shuf, sizeof(shuf));
        gs.sel[2] = 4;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\ntrack.3.grv 4\ngrv.4 4020402040204020402040204020" "0060\n", "grooves: track.3.grv and grv.4 with all 16 entries");
        const std::string w = text(out, n);
        Mtff r2{};
        grooves::Store rs2{};
        r2.grooves = &rs2;
        check(mtffRead(w.c_str(), int(w.size()), r2) && memcmp(&rs2, &gs, sizeof(gs)) == 0, "grooves: written and read back equal");
        const char* bad = "tffproj 1\ngrv.2 4020\ngrv.3 zz20402040204020402040204020402040\ngrv.5 ff204020402040204020402040204020\ntrack.1.grv 17\n";
        Mtff r3{};
        grooves::Store rs3{};
        r3.grooves = &rs3;
        check(mtffRead(bad, int(strlen(bad)), r3) && rs3.tab[1][0] == 0 && rs3.tab[2][0] == 0 && rs3.sel[0] == 0, "grooves: a short line, a non hex line and track 17 are skipped");
        check(rs3.tab[4][0] == 96 && rs3.tab[4][1] == 32 /* 0x20 */, "grooves: an entry past 96 is clamped to 96");
        // a build without grooves keeps the lines (unknown lines)
        Mtff nog{};
        n = mtffWrite(nog, w.c_str(), int(w.size()), out, sizeof(out));
        check(n > 0 && text(out, n).find("grv.4 ") != std::string::npos && text(out, n).find("track.3.grv 4") != std::string::npos, "grooves: a build without grooves keeps both keys as unknown lines");
    }

    // ---- tables (tbl.N, instr.N.table: core/source/tables_format.h)
    {
        tables::Pool tp;
        tables::poolClear(tp);
        Mtff m{};
        m.tables = &tp;
        check(!tables::poolAny(tp) && mtffWrite(m, "", 0, out, sizeof(out)) == 0, "tables: an empty pool writes no file (no key for the old sound)");
        const char* old = "tffproj 1 ff=1.4.0 build=abc1234 cap=40960\nmt 3a51c2e0 2324\nstrum.ramp 100\ntrack.3.snap 2\nx.unknown 7\n";
        Mtff r{};
        tables::Pool rp;
        r.tables = &rp;
        check(mtffRead(old, int(strlen(old)), r) && !tables::poolAny(rp), "tables: a file without table keys reads as no tables");
        r.self = r.writer;
        int n = mtffWrite(r, old, int(strlen(old)), out, sizeof(out));
        check(text(out, n) == old, "tables: a file without table keys writes back byte identical (tables on in the build)");
        // one table: 4 rows, row 1 +12, row 2 +7 V50, row 3 Volume FX 30, tic 12 Loop, len 4. Instrument 1 and synth instrument 65 name it
        tables::Table& t = tp.table[2];
        t.tic = 12;
        t.len = 4;
        t.row[0].note = 0;
        t.row[1].note = 12;
        t.row[2].note = 7;
        t.row[2].vol = 50;
        t.row[3].fxType = 18;
        t.row[3].fxVal = 30;
        tp.bind[0] = 3;
        tp.bind[64] = 3;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\ntbl.3 12 1 4 00ff00000cff000007320000" "80ff121e\ninstr.1.table 3\ninstr.65.table 3\n",
              "tables: tbl.3 with the used rows only, then the bindings");
        tables::poolClear(rp);
        check(mtffRead(out, n, r) && memcmp(&rp, &tp, sizeof(tp)) == 0, "tables: write then read gives the same pool");
        char out2[4096];
        r.self = MtffId{};   // the bare header of m
        const int n2 = mtffWrite(r, out, n, out2, sizeof(out2));
        if (!(n2 == n && memcmp(out, out2, size_t(n)) == 0)) printf("      [%s] vs [%s]\n", text(out, n).c_str(), text(out2, n2).c_str());
        check(n2 == n && memcmp(out, out2, size_t(n)) == 0, "tables: read then write gives the same text (owned lines not kept twice)");
        // a table that only changes its header (Once, no rows) is written without a row blob
        tables::poolClear(tp);
        tp.table[15].loop = 0;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\ntbl.16 12 0 16\n", "tables: header only table (Once) has no row field");
        check(mtffRead(out, n, r) && rp.table[15].loop == 0 && tables::rowEmpty(rp.table[15].row[0]), "tables: header only table reads back");
        // bad lines: the table stays empty, ranges clamp
        const char* bad = "tffproj 1\ntbl.17 12 1 4\ntbl.0 12 1 4\ntbl.2 12 1 4 0cff00\ntbl.4 12 3 4\ntbl.5 12 1 0\ntbl.6 1 1 2 7fff0000c8640000\n"
                          "instr.68.table 1\ninstr.2.table 17\ninstr.3.table 2 x\ninstr.4.tablex 2\ninstr.5.table 16\n";
        check(mtffRead(bad, int(strlen(bad)), r), "tables: bad lines parse");
        bool emptyBad = true;
        for (int i : {1, 3, 4}) emptyBad = emptyBad && tables::tableEmpty(rp.table[i]);
        check(emptyBad, "tables: odd hex count, loop above 1, length 0 leave the table empty");
        check(rp.table[5].tic == tables::kTicMin && rp.table[5].len == 2 && rp.table[5].row[0].note == tables::kNoteMax && rp.table[5].row[1].note == tables::kNoteMin &&
                  rp.table[5].row[1].vol == tables::kVolMax,
              "tables: tic below the floor reads as 4, N and V clamp to their ranges");
        check(rp.bind[1] == 0 && rp.bind[2] == 0 && rp.bind[3] == 0 && rp.bind[4] == 16, "tables: bindings out of range or malformed are ignored, 16 is kept");
        {   // gapfill-g2: the TIC modes 0 and 252..255 read as they are, the gap 193..251 clamps to 192, all written back as read
            const char* modes = "tffproj 1\ntbl.1 0 1 4\ntbl.2 252 1 4\ntbl.3 253 1 4\ntbl.4 254 1 4\ntbl.5 255 1 4\ntbl.6 200 1 4\n";
            tables::poolClear(rp);
            check(mtffRead(modes, int(strlen(modes)), r), "tables: TIC mode lines parse");
            check(rp.table[0].tic == tables::kTicTrig && rp.table[1].tic == tables::kTicOct && rp.table[2].tic == tables::kTicVel &&
                      rp.table[3].tic == tables::kTicKey && rp.table[4].tic == tables::kTicFree && rp.table[5].tic == tables::kTicMax,
                  "tables: TIC 00 FC FD FE FF read as they are, 200 clamps to 192");
            tp = rp;
            n = mtffWrite(m, "", 0, out, sizeof(out));
            check(text(out, n) == "tffproj 1\ntbl.1 0 1 4\ntbl.2 252 1 4\ntbl.3 253 1 4\ntbl.4 254 1 4\ntbl.5 255 1 4\ntbl.6 192 1 4\n",
                  "tables: TIC modes written back unchanged");
            check(tables::ticStep(tables::kTicMin, -1) == tables::kTicTrig && tables::ticStep(tables::kTicTrig, 1) == tables::kTicMin &&
                      tables::ticStep(tables::kTicMax, 1) == tables::kTicOct && tables::ticStep(tables::kTicFree, 1) == tables::kTicFree &&
                      tables::ticStep(tables::kTicOct, -1) == tables::kTicMax && tables::ticStep(12, 12) == 24,
                  "tables: Tic encoder order Trig, 4..192, Oct, Vel, Note, Free");
            check(tables::mapRow(tables::kTicOct, 60, 0, 16) == 5 && tables::mapRow(tables::kTicKey, 64, 0, 16) == 4 &&
                      tables::mapRow(tables::kTicVel, 0, 127, 4) == 3 && tables::mapRow(tables::kTicVel, 0, 31, 4) == 0 &&
                      tables::mapRow(tables::kTicKey, 71, 0, 4) == 3,
                  "tables: map rows (octave, note, velocity layers, past the length the last row)");
        }
        n = mtffWrite(r, bad, int(strlen(bad)), out, sizeof(out));
        const std::string w = text(out, n);
        check(w.find("tbl.17 12 1 4\n") != std::string::npos && w.find("instr.68.table 1\n") != std::string::npos && w.find("instr.4.tablex 2\n") != std::string::npos &&
                  w.find("tbl.2 12 1 4 0cff00\n") == std::string::npos,
              "tables: keys out of range are somebody else's and kept, malformed owned keys are dropped");
        // a build without tables keeps the lines as unknown lines
        Mtff noT{};
        const char* withT = "tffproj 1\ntbl.3 12 1 4 0cff0000\ninstr.1.table 3\n";
        check(mtffRead(withT, int(strlen(withT)), noT), "tables: a build without the pool reads the file");
        n = mtffWrite(noT, withT, int(strlen(withT)), out, sizeof(out));
        check(text(out, n) == withT, "tables: a build without the pool keeps tbl. and instr. lines byte exact");
        // full tables (m8g-tables): the 2nd and 3rd FX in a tbl2 line, only for a table that has one
        tables::poolClear(tp);
        tables::Table& f3 = tp.table[0];
        tables::fxSet(f3, 2, 1, tables::kFxHop, 0x21);
        tables::fxSet(f3, 2, 2, 18, 20);
        n = mtffWrite(m, "", 0, out, sizeof(out));
        check(text(out, n) == "tffproj 1\ntbl.1 12 1 16\ntbl2.1 0000000000000000f0211214\n", "tables: tbl2 holds the 2nd and 3rd FX of the used rows");
        Mtff r3{};
        tables::Pool rp3;
        r3.tables = &rp3;
        tables::poolClear(rp3);
        check(mtffRead(out, n, r3) && tables::fxAt(rp3.table[0], 2, 1).type == tables::kFxHop && tables::fxAt(rp3.table[0], 2, 1).val == 0x21 &&
                  tables::fxAt(rp3.table[0], 2, 2).type == 18 && tables::fxAt(rp3.table[0], 2, 2).val == 20 && tables::fxAt(rp3.table[0], 1, 1).type == 0,
              "tables: tbl2 reads back");
        // the tbl line after the tbl2 line keeps the extra FX, a first FX in the tbl line is kept next to them
        const char* both = "tffproj 1\ntbl2.2 f0010000\ntbl.2 12 1 2 0cff0000\n";
        tables::poolClear(rp3);
        check(mtffRead(both, int(strlen(both)), r3) && tables::fxAt(rp3.table[1], 0, 1).type == tables::kFxHop && rp3.table[1].row[0].note == 12,
              "tables: a tbl2 line before its tbl line is kept");
        // not well formed tbl2 lines are dropped, a table with only a tbl2 line is written back
        const std::string badm = "tffproj 1\ntbl2.3 f001\ntbl2.4 zz000000\ntbl2.5 " + std::string(136, '0') + "\n";   // 68 B: more than 16 rows
        tables::poolClear(rp3);
        check(mtffRead(badm.c_str(), int(badm.size()), r3) && !tables::poolAny(rp3), "tables: malformed tbl2 lines read as nothing");
        // a build without the tbl2 key support keeps the line (an old build: unknown line) and a pool without it ignores it
        Mtff noT2{};
        const char* withM = "tffproj 1\ntbl.3 12 1 4 0cff0000\ntbl2.3 f0010000\n";
        n = mtffWrite(noT2, withM, int(strlen(withM)), out, sizeof(out));
        check(text(out, n) == withM, "tables: a build without the pool keeps the tbl2 line byte exact");
        // HOP: count x to row y, counters per row, a hop out of the length is none
        {
            tables::Table t;
            tables::tableClear(t);
            t.len = 4;
            uint8_t cnt[tables::kRows] = {};
            tables::fxSet(t, 2, 1, tables::kFxHop, 0x21);   // 2 hops to row 1
            check(tables::hopTarget(t, 0, cnt) == -1 && tables::hopTarget(t, 2, cnt) == 1 && tables::hopTarget(t, 2, cnt) == 1 &&
                      tables::hopTarget(t, 2, cnt) == -1 && tables::hopTarget(t, 2, cnt) == 1,
                  "tables: HOP 2x takes two hops, falls through, and re-arms");
            tables::fxSet(t, 3, 2, tables::kFxHop, 0x00);   // for ever to row 0
            bool ever = true;
            for (int i = 0; i < 40; i++) ever = ever && tables::hopTarget(t, 3, cnt) == 0;
            check(ever, "tables: HOP count 0 hops for ever");
            tables::fxSet(t, 1, 0, tables::kFxHop, 0x0A);   // row 10 is past the length 4
            check(tables::hopTarget(t, 1, cnt) == -1, "tables: a HOP to a row at or past the length is none");
        }
        // size: 16 full tables and every instrument bound fit the cap together with a large file
        tables::poolClear(tp);
        for (auto& tb : tp.table)
            for (auto& row : tb.row) row = tables::Row{-24, 100, 40, 48};
        for (auto& b : tp.bind) b = 16;
        n = mtffWrite(m, "", 0, out, sizeof(out));
        printf("      16 full tables + 67 bindings: %d B of text\n", n);
        check(n > 0 && n < 4096, "tables: the largest table text is under 4 KB");
    }
    {   // stale project.mt: the tables apply, the bindings (slot-bound) are parked and dropped
        Host h;
        MemFs fs;
        h.stamp = {0x1111u, 2324u, true};
        fs.files[kWs] = "tffproj 1\nmt 00002222 2324\ntbl.1 12 1 2 0cff0000\ninstr.1.table 1\n";
        check(load(fs, h) == SidecarState::kLoaded && h.m.stale && h.m.parked == 1, "tables stale: the binding line is parked");
        check(h.tp.table[0].row[0].note == 12 && h.tp.bind[0] == 0, "tables stale: the table applies, the binding does not");
        save(fs, h, 0);
        check(fs.files[kWs].find("parked.instr.1.table 1\n") != std::string::npos && fs.files[kWs].find("\ninstr.1.table") == std::string::npos &&
                  fs.files[kWs].find("tbl.1 12 1 2 0cff0000\n") != std::string::npos,
              "tables stale: the save keeps the parked line and the table, no live binding");
        Host g;
        MemFs fs2;
        g.stamp = {0x2222u, 2324u, true};
        fs2.files[kWs] = "tffproj 1\nmt 00002222 2324\ntbl.1 12 1 2 0cff0000\ninstr.1.table 1\n";
        check(load(fs2, g) == SidecarState::kLoaded && !g.m.stale && g.tp.bind[0] == 1, "tables: a fresh stamp applies the binding");
        const std::string before = fs2.files[kWs];
        save(fs2, g, 0);
        check(fs2.files[kWs] == before, "tables: load then save of a file with tables is byte identical");
    }
    {   // synth automation slots (Tracker+ and Mini) or, on the MK66 layout, the same lines kept as unknown lines
        const char* kLine1 = "synth.2.auto.1 1 2 6 0 50 50 10 500 500\n";
        const char* kLine2 = "synth.3.auto.4 2 0 0 3 -35 80 20 1500 250\n";
        std::string txt = std::string("tffproj 1\n") + kLine1 + kLine2;
        Mtff m{};
        mtffClear(m);
        check(mtffRead(txt.data(), int(txt.size()), m), "synth auto: the file reads");
        static char out[4096];
#ifdef MTFF_SYNTH_AUTO
        const MtffAutoSlot& a = m.synthAuto[1][0];
        const MtffAutoSlot& b = m.synthAuto[2][3];
        check(a.type == 1 && a.shape == 2 && a.speed == 6 && a.dest == 0 && a.amount == 50 && a.sustain == 50 && a.attack == 10 && a.decay == 500 && a.release == 500,
              "synth auto: LFO slot 1 of part 2 read");
        check(b.type == 2 && b.shape == 0 && b.speed == 0 && b.dest == 3 && b.amount == -35 && b.sustain == 80 && b.attack == 20 && b.decay == 1500 && b.release == 250,
              "synth auto: Env slot 4 of part 3 read, negative amount");
        check(m.synthAuto[0][0].type == 0 && m.synthAuto[1][1].type == 0 && mtffAny(m), "synth auto: the other slots are Off, mtffAny sees the project");
        int n = mtffWrite(m, txt.data(), int(txt.size()), out, sizeof(out));
        check(n > 0 && std::string(out, size_t(n)).find(kLine1) != std::string::npos && std::string(out, size_t(n)).find(kLine2) != std::string::npos,
              "synth auto: both slots written back as read");
        const std::string once(out, size_t(n));
        Mtff m2{};
        mtffClear(m2);
        check(mtffRead(once.data(), int(once.size()), m2) && memcmp(m.synthAuto, m2.synthAuto, sizeof(m.synthAuto)) == 0, "synth auto: write then read is the same slots");
        const int n2 = mtffWrite(m2, once.data(), int(once.size()), out, sizeof(out));
        check(n2 == n && memcmp(out, once.data(), size_t(n)) == 0, "synth auto: write is a fixed point (no growing lines)");
        // bad lines leave the slot Off, nothing else is lost: type 3, shape 11, dest 4, amount 101, speed 29, a missing field, a part 4, a slot 5
        const char* bad = "tffproj 1\nsynth.1.auto.1 3 0 0 0 0 0 0 0 0\nsynth.1.auto.2 1 11 0 0 0 0 0 0 0\nsynth.1.auto.3 1 0 0 4 0 0 0 0 0\n"
                          "synth.1.auto.4 1 0 0 0 101 0 0 0 0\nsynth.2.auto.1 1 0 29 0 0 0 0 0 0\nsynth.2.auto.2 1 0 0 0 0 0 0 0\n"
                          "synth.4.auto.1 1 0 0 0 0 0 0 0 0\nsynth.1.auto.5 1 0 0 0 0 0 0 0 0\nsynth.3.auto.1 1 0 0 0 0 0 10001 0 0\nseed.take 9\n";
        Mtff mb{};
        mtffClear(mb);
        bool allOff = true;
        check(mtffRead(bad, int(strlen(bad)), mb), "synth auto: a file of bad lines reads");
        for (auto& pr : mb.synthAuto)
            for (auto& sl : pr) allOff = allOff && sl.type == 0;
        check(allOff && mb.seed == 9, "synth auto: every bad line leaves its slot Off, the other keys apply");
        // 2.1.1: shapes 5 to 10 and the optional 10th number (Retrig) read, write back as read and a trig of 2 is a bad line
        {
            const char* kL3 = "synth.1.auto.1 1 10 6 0 50 50 10 500 500 1\n";
            const char* kL4 = "synth.1.auto.2 1 7 6 0 50 50 10 500 500\n";
            std::string t3 = std::string("tffproj 1\n") + kL3 + kL4;
            Mtff m3{};
            mtffClear(m3);
            check(mtffRead(t3.data(), int(t3.size()), m3) && m3.synthAuto[0][0].shape == 10 && m3.synthAuto[0][0].trig == 1 && m3.synthAuto[0][1].shape == 7 && m3.synthAuto[0][1].trig == 0,
                  "synth auto 2.1.1: shape 10 with Retrig and shape 7 read");
            const int n3 = mtffWrite(m3, t3.data(), int(t3.size()), out, sizeof(out));
            check(n3 > 0 && std::string(out, size_t(n3)).find(kL3) != std::string::npos && std::string(out, size_t(n3)).find(kL4) != std::string::npos,
                  "synth auto 2.1.1: both lines written back as read (Retrig only when set)");
            const char* badT = "tffproj 1\nsynth.1.auto.1 1 0 0 0 0 0 0 0 0 2\n";
            Mtff m4{};
            mtffClear(m4);
            check(mtffRead(badT, int(strlen(badT)), m4) && m4.synthAuto[0][0].type == 0, "synth auto 2.1.1: a trig of 2 leaves the slot Off");
        }
        // a project with the slots and nothing else is a file, the same project with all slots Off is none
        Mtff only{};
        mtffClear(only);
        only.synthAuto[0][2] = a;
        n = mtffWrite(only, nullptr, 0, out, sizeof(out));
        check(n > 0 && std::string(out, size_t(n)).find("synth.1.auto.3 1 2 6 0 50 50 10 500 500\n") != std::string::npos, "synth auto: slot 3 of part 1 is written under its own key");
        mtffClear(only);
        check(!mtffAny(only), "synth auto: no slot on, mtffAny is false");
        // a stale file (another project.mt) still applies the slots (a project-wide key, parts never move)
        Host h;
        MemFs fs;
        h.stamp = {0x1111u, 2324u, true};
        fs.files[kWs] = std::string("tffproj 1\nmt 00002222 2324\n") + kLine1;
        check(load(fs, h) == SidecarState::kLoaded && h.m.stale && h.m.synthAuto[1][0].type == 1 && h.m.parked == 0, "synth auto: a stale file still applies the slot, nothing parked");
#else
        // MK66 layout: no struct field, the lines are not owned, a load and save keeps them byte exact and in order
        int n = mtffWrite(m, txt.data(), int(txt.size()), out, sizeof(out));
        check(n > 0 && std::string(out, size_t(n)) == std::string("tffproj 1\n") + kLine1 + kLine2, "synth auto (MK66 layout): the lines are kept as unknown lines, byte exact");
        check(!mtffAny(m), "synth auto (MK66 layout): they set nothing");
#endif
    }
    // reset: the compat rule per key (move 2 step 4, projectSidecar.cpp mtffApply). A file with every key set, then for each key the same
    // file without that key's lines: the read gives the cleared value (0, what the apply turns into the behaviour of a firmware without
    // the feature) for exactly that key's fields and keeps every other field. A new key adds a row here
    {
        Mtff full{};
        mtffClear(full);
        full.depth = 40;
        full.seed = 7;
        full.fxSlots = 4;
        full.macroMode = 2;
        full.duck = DuckParams{3, 60, 50, 50};
        for (int t = 0; t < kMtffTracks; t++)
        {
            full.groove[t] = int8_t(t - 5 == 0 ? 9 : t - 5);
            full.snap[t] = uint8_t(1 + t % 3);
            full.followMode[t] = uint8_t(1 + t % 3);
            full.followSource[t] = uint8_t((t + 1) % kMtffTracks);
        }
        full.pairs = 0x5;
        full.djfKnob = -88;   // djf.knob 40
        full.djfRes = 90;
        full.djfType = 1;
        full.modfxType = 3;
        full.modfxSend = 25;
        full.eqMask = 0x81;
        for (int t = 0; t < 8; t++)
            for (int i = 0; i < 3; i++) { full.eqGain[t][i] = int8_t(i == 2 ? 0 : t - 3); full.eqFreq[t][i] = uint16_t(100 * (t + 1) + i); full.eqQ[t][i] = uint8_t(10 + i); full.eqType[t][i] = uint8_t(t == 7 ? 4 + (i & 1) : 2); }
        static char text[8192];
        const int n = mtffWrite(full, nullptr, 0, text, sizeof(text));
        Mtff back{};
        mtffClear(back);
        check(n > 0 && mtffRead(text, n, back), "reset: the file with every key reads");
        auto same = [](const Mtff& a, const Mtff& b, unsigned skip) {   // the feature fields, skip = the bits of the key left out
            bool ok = true;
            if (!(skip & 1)) ok = ok && a.depth == b.depth;
            if (!(skip & 2)) ok = ok && a.seed == b.seed;
            if (!(skip & 4)) ok = ok && a.fxSlots == b.fxSlots;
            if (!(skip & 8)) ok = ok && a.macroMode == b.macroMode;
            if (!(skip & 16)) ok = ok && memcmp(&a.duck, &b.duck, sizeof(a.duck)) == 0;
            if (!(skip & 32)) ok = ok && memcmp(a.groove, b.groove, sizeof(a.groove)) == 0;
            if (!(skip & 64)) ok = ok && memcmp(a.snap, b.snap, sizeof(a.snap)) == 0;
            if (!(skip & 128)) ok = ok && memcmp(a.followMode, b.followMode, sizeof(a.followMode)) == 0 && memcmp(a.followSource, b.followSource, sizeof(a.followSource)) == 0;
            if (!(skip & 256)) ok = ok && a.pairs == b.pairs;
            if (!(skip & 512)) ok = ok && a.eqMask == b.eqMask && (a.eqMask & 1 ? memcmp(a.eqGain[0], b.eqGain[0], 3) == 0 && memcmp(a.eqFreq[0], b.eqFreq[0], 6) == 0 : true) &&
                                 (a.eqMask & 0x80 ? memcmp(a.eqQ[7], b.eqQ[7], 3) == 0 && memcmp(a.eqType[7], b.eqType[7], 3) == 0 : true);
            if (!(skip & 1024)) ok = ok && a.djfKnob == b.djfKnob;
            if (!(skip & 2048)) ok = ok && a.djfRes == b.djfRes;
            if (!(skip & 4096)) ok = ok && a.modfxType == b.modfxType;
            if (!(skip & 8192)) ok = ok && a.modfxSend == b.modfxSend;
            if (!(skip & 16384)) ok = ok && a.djfType == b.djfType;
            return ok;
        };
        check(same(full, back, 0), "reset: every key round trips");
        struct Row { const char* key; bool track; unsigned bit; };
        static const Row kRows[] = { {"strum.ramp", false, 1}, {"seed.take", false, 2}, {"fx.slots", false, 4}, {"macro.mode", false, 8},
                                     {"duck.send", false, 16}, {"groove", true, 32}, {"snap", true, 64}, {"follow", true, 128}, {"pair", true, 256}, {"m8geq", true, 512},
                                     {"djf.knob", false, 1024}, {"djf.res", false, 2048}, {"modfx.type", false, 4096}, {"modfx.send", false, 8192}, {"djf.type", false, 16384} };
        for (const Row& r : kRows)
        {
            std::string without;
            int dropped = 0;
            for (const char* p = text; p < text + n;)
            {
                const char* le = mtff::lineEnd(p, text + n);   // the '\n' (or the end)
                const char* e = le < text + n ? le + 1 : le;
                if (le > p && le[-1] == '\r') le--;
                int t;
                const char* rest;
                const bool hit = r.track ? (mtff::trackKey(p, le, t, rest) && mtff::isKey(rest, le, r.key)) : mtff::isKey(p, le, r.key);
                if (hit) dropped++;
                else without.append(p, size_t(e - p));
                p = e;
            }
            Mtff m{};
            mtffClear(m);
            Mtff zero{};
            mtffClear(zero);
            const bool read = mtffRead(without.data(), int(without.size()), m);
            char what[160];
            snprintf(what, sizeof what, "reset: no %s%s line (%d dropped) reads as the cleared value, every other key kept", r.track ? "track.N." : "", r.key, dropped);
            check(dropped > 0 && read && same(full, m, r.bit) && same(zero, m, ~r.bit & 32767u), what);
        }
        Mtff bare{}, zero{};
        mtffClear(bare);
        mtffClear(zero);
        check(mtffRead("tffproj 1\n", 10, bare) && same(zero, bare, 0) && !mtffAny(bare), "reset: a file with no key reads as a cleared Mtff (a 1.3.0 project)");
    }

    // ---- poly-neon-review-210 round 1 (project file safety)
    {   // finding 1: the put helpers latch an overflow, one final check catches a cut anywhere
        char b[8];
        int n = sc::putStr(b, 0, 8, "tffproj");
        check(n == 7, "over: a text that fits is written whole");
        n = sc::putStr(b, n, 8, "xy");
        check(n == 9, "over: a text that does not fit gives cap + 1, not cap (a cut mid line never reads as a full file)");
        n = sc::putStr(b, n, 8, "");
        n = sc::putU(b, n, 8, 0);
        n = sc::putHex(b, n, 8, 0);
        n = sc::putByte(b, n, 8, 0);
        check(n == 9, "over: once over, every later put stays over");
        check(sc::putU(b, 6, 8, 123) == 9 && sc::putHex(b, 1, 8, 1) == 9 && sc::putByte(b, 7, 8, 1) == 9, "over: putU, putHex and putByte never write a part");
    }
    auto fullParts = [](Host& h) {   // 255 Parts at their longest, a start and a transpose on every track of every Part
        h.pl.count = parts::kMax;
        h.pl.mode = 1;
        for (int i = 0; i < parts::kMax; i++)
        {
            parts::partInit(h.pl.part[i], uint8_t(255 - i % 200));
            h.pl.part[i].src[15] = 255;
            h.pl.part[i].length = 128;
            h.pl.part[i].repeats = 64;
            h.pl.part[i].baked = 255;
            h.pl.part[i].flags = 255;
            for (int t = 0; t < parts::kTracks; t++) h.pl.tsp[i][t] = int8_t(t % 2 ? -48 : 48);
        }
        memset(h.pl.start, parts::kMaxStart, sizeof(h.pl.start));
    };
    auto fullTables = [](Host& h) {   // 16 tables of 16 rows, three FX on every row
        for (int t = 0; t < tables::kTables; t++)
        {
            tables::Table& tb = h.tp.table[t];
            tb.tic = 192;
            tb.loop = 1;
            tb.len = 16;
            for (int r = 0; r < tables::kRows; r++)
            {
                tb.row[r] = tables::Row{-24, 100, 0x7f, 0xff};
                tb.more[r][0] = tables::Fx{0x7f, 0xff};
                tb.more[r][1] = tables::Fx{tables::kFxHop, 0xff};
            }
        }
    };
    {   // finding 1: 255 Parts with start and tsp round trip whole
        Host h;
        h.m.hasStamp = true;
        h.m.crc = 0xdeadbeefu;
        h.m.size = 2324;
        h.m.depth = 100;
        fullParts(h);
        std::string big(kMtffMax, '\0');
        const int n = mtffWrite(h.m, "", 0, big.data(), kMtffMax);
        printf("      255 Parts with start and tsp: %d bytes of %d\n", n, kMtffMax);
        check(n > 0 && n <= kMtffMax && big.find("\npat.tsp.255 ") != std::string::npos, "tsp: 255 Parts with a start and a transpose on every track fit the cap");
        Host r;
        check(mtffRead(big.data(), n, r.m) && r.pl.count == parts::kMax && memcmp(r.pl.part, h.pl.part, sizeof(h.pl.part)) == 0 &&
                  memcmp(r.pl.start, h.pl.start, sizeof(h.pl.start)) == 0 && memcmp(r.pl.tsp, h.pl.tsp, sizeof(h.pl.tsp)) == 0,
              "tsp: every Part, start and transpose reads back");
        MemFs fs;
        h.st = SidecarState::kNone;
        check(save(fs, h, 100) && fs.files[kWs].find("\npat.tsp.255 ") != std::string::npos && fs.files[kWs].find("\npat.start.255 ") != std::string::npos,
              "tsp: the save writes that file");
    }
    {   // finding 1: a file over 40 KB fails loudly, the card keeps the last good file
        Host h;
        h.stamp = {0x1234u, 2324u, true};
        MemFs fs;
        h.m.depth = 70;
        check(save(fs, h, 70), "over: a small file saves");
        const std::string good = fs.files[kWs];
        fullParts(h);
        fullTables(h);
        char* t = new char[kMtffMax + 1];
        const int w = mtffWrite(h.m, h.raw, h.rawN, t, kMtffMax);
        std::string wide(4 * kMtffMax, '\0');
        printf("      255 full Parts + 16 full tables: %d bytes, cap %d\n", mtffWrite(h.m, h.raw, h.rawN, wide.data(), int(wide.size())), kMtffMax);
        check(w == -1, "over: 255 full Parts plus 16 full tables (over 40,960 B) give -1, never a file cut at the cap");
        check(!save(fs, h, 70) && fs.files[kWs] == good && !fs.exists("Workspace/project.mtff.tmp"), "over: the save fails and the card keeps the previous file whole");
        h.m.parts = nullptr;   // the same tables alone fit
        check(mtffWrite(h.m, h.raw, h.rawN, t, kMtffMax) > 0, "over: the tables alone fit");
        delete[] t;
    }
    {   // R2-7: a stale file parks tsp.skip, the stale mask is neither applied nor written back
        MemFs fs;
        fs.files[kWs] = "tffproj 1\nmt 12345678 2324\ntsp.skip 0000000000000000ff\ntsp.project 5\n";
        Host h;
        h.stamp = {0x1111u, 2324u, true};
        bool zero = true;
        check(load(fs, h) == SidecarState::kLoaded && h.m.stale && h.m.parked == 1 && h.m.tspProject == 5, "tsp.skip stale: the file loads, the line is parked, tsp.project applies");
        for (uint8_t b : h.m.tspSkip) zero = zero && b == 0;
        check(zero, "tsp.skip stale: no instrument skips the transpose (the stale mask is not applied)");
        check(save(fs, h, 0) && fs.files[kWs].find("\nparked.tsp.skip 0000000000000000ff") != std::string::npos &&
                  fs.files[kWs].find("\ntsp.skip ") == std::string::npos,
              "tsp.skip stale: the save keeps the parked line and writes no live tsp.skip");
        MemFs f2;
        f2.files[kWs] = "tffproj 1\nmt 00001111 2324\ntsp.skip 0000000000000000ff\n";
        Host g;
        g.stamp = {0x1111u, 2324u, true};
        check(load(f2, g) == SidecarState::kLoaded && !g.m.stale && g.m.tspSkip[8] == 0xff, "tsp.skip: an in-sync file applies the mask");
    }
    {   // R2-15: the live stores are cleared and filled only after the card read (the firmware masks the audio interrupt there)
        MemFs fs;
        fs.files[kWs] = "tffproj 1\ntbl.2 12 1 1 0c640000\n";
        Host h;
        h.tp.table[0].row[0].note = 7;   // what the previous project left in the live pool
        int calls = 0;
        bool oldSeen = false;
        h.st = mtffLoadStep(fs, kWs, h.raw, kMtffMax, h.m, h.rawN, h.openStale, h.stamp, h.tmp, sizeof(h.tmp), [&] {
            calls++;
            oldSeen = h.tp.table[0].row[0].note == 7 && h.tp.table[1].row[0].note == tables::kNoteEmpty;
        });
        check(calls == 1 && oldSeen, "load lock: fetched() runs once, after the read and before the live stores are touched");
        check(h.st == SidecarState::kLoaded && h.tp.table[0].row[0].note == tables::kNoteEmpty && h.tp.table[1].row[0].note == 12, "load lock: after it the stores hold the file");
        MemFs none;
        Host n;
        int c2 = 0;
        n.st = mtffLoadStep(none, kWs, n.raw, kMtffMax, n.m, n.rawN, n.openStale, n.stamp, n.tmp, sizeof(n.tmp), [&] { c2++; });
        check(n.st == SidecarState::kNone && c2 == 1, "load lock: no file still runs fetched() once (the caller unmasks on one rule)");
    }
    {   // finding 16: the tbl and tbl2 FX values are clamped to their range, HOP and empty FX stay
        const char* f = "tffproj 1\ntbl.1 12 1 2 0c6401fa0c6402fa\ntbl2.1 01fa02fa01fa02fa\n";
        Host h;
        check(mtffRead(f, int(strlen(f)), h.m) && h.tp.table[0].row[0].fxVal == 0xfa && h.tp.table[0].more[1][1].val == 0xfa, "fx clamp: the file holds 250");
        h.tp.table[0].more[1][0] = tables::Fx{tables::kFxHop, 0xff};
        const int c = tables::fxSanitize(h.tp.table[0], [](uint8_t t) { return t == 2 ? 10 : 0; }, [](uint8_t t) { return t == 1 ? 100 : 50; });
        const tables::Table& tb = h.tp.table[0];
        check(c == 5 && tb.row[0].fxVal == 100 && tb.row[1].fxVal == 50 && tb.more[0][0].val == 100 && tb.more[0][1].val == 50 && tb.more[1][1].val == 50,
              "fx clamp: FX 1, 2 and 3 of every row are clamped to the type's range (tbl and tbl2)");
        check(tb.more[1][0].type == tables::kFxHop && tb.more[1][0].val == 0xff && tb.row[2].fxType == 0 && tb.row[2].fxVal == 0, "fx clamp: HOP keeps its value, an empty FX stays empty");
    }
    {   // finding 19: a blocked file (stale copy, card error) with a setting to store fails the save, so the save reports it
        for (SidecarState bs : {SidecarState::kStale, SidecarState::kUnreadable})
        {
            MemFs fs;
            Host h;
            h.st = bs;
            h.m.engOurs = 1;   // part 1 plays one of our engines: the bit lives only in project.mtff
            check(!save(fs, h, 0) && fs.files.empty(), bs == SidecarState::kStale ? "eng.ours: a stale file with a part on ours fails the save, nothing written"
                                                                                   : "eng.ours: an unreadable file with a part on ours fails the save, nothing written");
        }
    }
    printf("%s: %d failed\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail ? 1 : 0;
}
