// Host test of the instrument modulators round 1 (core/source/instrMods.h) and its project.mtff line instr.N.mods (mtff_codec.h): the
// tracking math, the new LFO curves, the Drunk walk, the codec round trip and the compat rules, plus a host timing of the per note work.
// NOT firmware. Usage: mods_sim.sh (builds and runs this).
#include "../../core/FileManager/mtff_codec.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace plug;
// core/source/mtStructs.h envelopesType and lfoShapeType (the header pulls the whole firmware, the values are fixed by the .pti)
enum { envAmp = 0, envPan = 1, envCutoff = 2, envWtPos = 3, envGranPos = 4, envFinetune = 5 };
enum { lfoShapeReverseSaw = 0, lfoShapeSaw = 1, lfoShapeTriangle = 2, lfoShapeSquare = 3, lfoShapeRandom = 4, lfoShapeCount = 5 };

static instrmods::Store g_store;
instrmods::Store& instrmods::store() { return g_store; }
static uint16_t g_trigs[instrmods::kTrigTracks];
uint16_t* instrmods::trigCounts() { return g_trigs; }

static int g_bad = 0, g_ok = 0;
static void check(bool c, const char* what)
{
    if (c)
        g_ok++;
    else
    {
        g_bad++;
        printf("FAIL  %s\n", what);
    }
}
static bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }

static std::string write(const Mtff& m, const std::string& raw = "")
{
    static char out[kMtffMax];
    const int n = mtffWrite(m, raw.data(), int(raw.size()), out, int(sizeof(out)));
    return n > 0 ? std::string(out, size_t(n)) : std::string();
}

int main()
{
    using namespace instrmods;
    // ---- tracking: the pivots play as before
    Store s;
    clear(s);
    Offsets o = track(s, 0, 30, 10);
    check(!o.any && o.d[0] == 0.0f && o.d[1] == 0.0f && o.d[2] == 0.0f && o.d[3] == 0.0f, "no amounts = no offset");
    s.amt[3][kCut] = 100;            // note to cutoff +100 %
    s.amt[3][kDest + kPan] = -50;    // velocity to pan -50 %
    s.amt[3][kFine] = 25;
    o = track(s, 3, 60, 127);
    check(o.any && near(o.d[kCut], 0.0f) && near(o.d[kPan], 0.0f) && near(o.d[kFine], 0.0f), "note 60 at velocity 127 = no offset");
    o = track(s, 3, 120, 127);
    check(near(o.d[kCut], 1.0f) && near(o.d[kFine], 0.25f), "note 120 = full note amount");
    o = track(s, 3, 0, 0);
    check(near(o.d[kCut], -1.0f) && near(o.d[kPan], 0.5f) && near(o.d[kFine], -0.25f), "note 0 velocity 0");
    o = track(s, 3, 127, -1);
    check(near(o.d[kCut], 1.0f) && near(o.d[kPan], 0.0f), "note above 120 clamps, no velocity = full");
    o = track(s, 48, 0, 0);
    check(!o.any, "MIDI and synth instruments (48+) take no tracking");

    // ---- LFO variants and the stock fallback in the .pti
    setVar(s, 3, envCutoff, kVarExpUp);
    setVar(s, 3, envFinetune, kVarDrunk);
    setVar(s, 3, envAmp, kVarExpDown);   // the Volume slot takes the variants too (volshapes round)
    check(var(s, 3, envCutoff) == kVarExpUp && var(s, 3, envFinetune) == kVarDrunk && var(s, 3, envAmp) == kVarExpDown, "variants per slot, Amp too");
    setVar(s, 3, envAmp, 0);
    check(fallback(kVarExpUp) == lfoShapeSaw && fallback(kVarExpDown) == lfoShapeReverseSaw && fallback(kVarDrunk) == lfoShapeRandom,
          "fallbacks are the nearest stock shapes");
    check(uiShape(lfoShapeSaw, kVarExpUp) == 5 && uiShape(lfoShapeReverseSaw, kVarExpDown) == 6 && uiShape(lfoShapeRandom, kVarDrunk) == 7 &&
            uiShape(lfoShapeSquare, 0) == lfoShapeSquare,
          "UI shape index");
    static_assert(kShapeBase == lfoShapeCount, "the new shapes follow the stock list");
    // LFO Once: bit 7 of the .pti wtSust on Triangle, Square or Random shows as UI shape 8..10, any other shape ignores the bit
    check(uiShape(lfoShapeTriangle, 0, kOnceBit) == 8 && uiShape(lfoShapeSquare, 0, kOnceBit) == 9 && uiShape(lfoShapeRandom, 0, kOnceBit) == 10 &&
            uiShape(lfoShapeSaw, 0, kOnceBit) == lfoShapeSaw && uiShape(lfoShapeTriangle, 0, 0) == lfoShapeTriangle && uiShape(lfoShapeSquare, 0, 50) == lfoShapeSquare,
          "Once UI shape index");
    check(isOnce(lfoShapeTriangle, kOnceBit) && isOnce(lfoShapeSquare, kOnceBit | 7) && isOnce(lfoShapeRandom, kOnceBit) && !isOnce(lfoShapeSaw, kOnceBit) &&
            !isOnce(lfoShapeReverseSaw, kOnceBit) && !isOnce(lfoShapeTriangle, 0) && !isOnce(lfoShapeTriangle, 99),
          "isOnce only on Triangle, Square, Random with the bit");
    static_assert(kOnceBase == kShapeBase + 3 && kShapeAll == kOnceBase + 3, "the Once shapes follow the variants");

    // ---- curves
    check(expUp(0.0f) == 0.0f && expUp(1.0f) == 1.0f && expDown(0.0f) == 1.0f && expDown(1.0f) == 0.0f, "curve end points");
    bool mono = true;
    for (int i = 1; i <= 100; i++) mono = mono && expUp(i / 100.0f) >= expUp((i - 1) / 100.0f) && expDown(i / 100.0f) <= expDown((i - 1) / 100.0f);
    check(mono, "curves monotonic");
    check(expUp(0.5f) < 0.5f && expDown(0.5f) < 0.5f, "Exp up starts slow, Exp down falls fast");
    // Drunk: inside 0..amount, steps of at most amount / 4, it wanders (not stuck)
    float v = 0.3f, lo = 1.0f, hi = 0.0f, maxStep = 0.0f;
    unsigned r = 12345u;
    for (int i = 0; i < 100000; i++)
    {
        r = r * 1103515245u + 12345u;
        const float nv = drunkStep(v, float((r >> 8) % 1001u) / 1000.0f, 0.6f);
        maxStep = std::fmax(maxStep, std::fabs(nv - v));
        v = nv;
        lo = std::fmin(lo, v);
        hi = std::fmax(hi, v);
    }
    check(lo >= 0.0f && hi <= 0.6f + 1e-6f && maxStep <= 0.15f + 1e-6f && hi - lo > 0.5f, "Drunk bounded, small steps, covers the range");
    float vn = -0.1f;
    for (int i = 0; i < 1000; i++) vn = drunkStep(vn, (i % 7) / 6.0f, -0.4f);
    check(vn <= 0.0f && vn >= -0.4f, "Drunk with a negative amount");

    // ---- codec: round trip, the old behaviour writes nothing, unknown to an older build, malformed lines
    Mtff m;
    memset(&m, 0, sizeof(m));
    Store live;
    m.mods = &live;
    mtffClear(m);
    check(write(m).empty(), "no amounts = no project.mtff");
    live = s;
    std::string txt = write(m);
    check(txt.find("instr.4.mods 100 0 0 25 0 -50 0 0 3088\n") != std::string::npos, "instr.4.mods line");
    Mtff r2;
    memset(&r2, 0, sizeof(r2));
    Store back;
    r2.mods = &back;
    check(mtffRead(txt.data(), int(txt.size()), r2), "read back");
    check(memcmp(back.amt, s.amt, sizeof(s.amt)) == 0 && back.lfo[3] == s.lfo[3], "round trip equal");
    // a build without the store (stock 2.0.0 codec: mods nullptr) keeps the line byte exact
    Mtff old;
    memset(&old, 0, sizeof(old));
    check(mtffRead(txt.data(), int(txt.size()), old), "older build reads the file");
    old.depth = 7;   // it changes one of its own settings and saves
    const std::string oldSave = write(old, txt);
    check(oldSave.find("instr.4.mods 100 0 0 25 0 -50 0 0 3088\n") != std::string::npos, "older build keeps the line");
    // malformed lines are skipped (the instrument stays Off) and not kept
    const std::string bad = "tffproj 1\ninstr.5.mods 101 0 0 0 0 0 0 0 0\ninstr.6.mods 1 2 3\ninstr.49.mods 1 0 0 0 0 0 0 0 0\ninstr.7.mods -3 0 0 0 0 0 0 9 4095\n";
    memset(&r2, 0, sizeof(r2));
    r2.mods = &back;
    check(mtffRead(bad.data(), int(bad.size()), r2), "read malformed");
    check(!instrAny(back, 4) && !instrAny(back, 5) && back.amt[6][0] == -3 && back.amt[6][7] == 9 && back.lfo[6] == 0xFFF,
          "out of range, short and slot 49 lines skipped, the Amp bits are kept");
    const std::string re = write(r2, bad);
    check(re.find("instr.49.mods") != std::string::npos && re.find("instr.5.mods") == std::string::npos, "slot 49 is not ours (kept), a bad own line drops");

    // ---- G9: the store follows the instrument slot (copy carries the row, delete and a replaced slot clear it)
    {
        Store f;
        clear(f);
        f.amt[2][kCut] = 40; f.amt[2][kDest + kFine] = -7; setVar(f, 2, 3, kVarExpUp);
        f.amt[10][kPan] = 11;
        copySlot(f, 2, 20);
        check(memcmp(f.amt[20], f.amt[2], sizeof(f.amt[2])) == 0 && f.lfo[20] == f.lfo[2] && var(f, 20, 3) == kVarExpUp, "copy carries amounts and variants");
        copySlot(f, 40, 21);   // an empty source clears nothing it should not and leaves the empty row empty
        check(!instrAny(f, 21), "copy of an empty row stays empty");
        f.amt[30][kPos] = 9;
        copySlot(f, 40, 30);   // copy over a slot: the destination takes the (empty) source row
        check(!instrAny(f, 30), "copy over a used slot replaces its row");
        copySlot(f, 2, 2); copySlot(f, -1, 5); copySlot(f, 2, 48);
        check(instrAny(f, 2) && !instrAny(f, 5), "copy refuses same slot and out of range");
        clearRange(f, 10, 20);
        check(!instrAny(f, 10) && !instrAny(f, 20) && instrAny(f, 2), "delete clears the range only");
        clearRange(f, 40, 70);   // a range past the last slot is clamped
        clearSlot(f, 2);
        check(!instrAny(f, 2), "a replaced slot starts clean");
        // no data follows the wrong instrument: delete instrument 3 then the row of 3 is empty and the project line is gone
        Mtff mg;
        memset(&mg, 0, sizeof(mg));
        Store g;
        mg.mods = &g;
        mtffClear(mg);
        g.amt[3][kCut] = 100;
        check(!write(mg).empty(), "a row with an amount writes its line");
        clearSlot(g, 3);
        check(write(mg).empty(), "cleared row writes no line");
    }

    // ---- G4 Drive mode: instr.N.drive 1..3, Clip writes no line, bad values and slot 49 leave Clip, an older build keeps the line
    {
        Store ls;
        clear(ls);
        Mtff dm;
        memset(&dm, 0, sizeof(dm));
        dm.mods = &ls;
        mtffClear(dm);
        check(write(dm).empty() && drive(ls, 2) == 0, "G4: every instrument on Clip writes no project.mtff");
        ls.drive[2] = 1;
        ls.drive[6] = 3;
        ls.drive[47] = 2;
        const std::string dt = write(dm);
        check(dt.find("instr.3.drive 1\n") != std::string::npos && dt.find("instr.7.drive 3\n") != std::string::npos &&
                dt.find("instr.48.drive 2\n") != std::string::npos && dt.find(".mods") == std::string::npos,
              "G4: a drive line per instrument that is not on Clip, no .mods line for it");
        Store back2;
        clear(back2);
        Mtff r3;
        memset(&r3, 0, sizeof(r3));
        r3.mods = &back2;
        check(mtffRead(dt.data(), int(dt.size()), r3), "G4: read back");
        check(memcmp(back2.drive, ls.drive, sizeof(ls.drive)) == 0 && back2.drive[2] == 1 && back2.drive[6] == 3 && back2.drive[47] == 2, "G4: round trip equal");
        Mtff old2;
        memset(&old2, 0, sizeof(old2));
        check(mtffRead(dt.data(), int(dt.size()), old2), "G4: older build reads the file");
        old2.depth = 7;
        const std::string os = write(old2, dt);
        check(os.find("instr.3.drive 1\n") != std::string::npos && os.find("instr.48.drive 2\n") != std::string::npos, "G4: an older build keeps the lines");
        const std::string bd = "tffproj 1\ninstr.1.drive 0\ninstr.2.drive 4\ninstr.3.drive 2 9\ninstr.4.drive x\ninstr.49.drive 1\ninstr.5.drive 3\n";
        memset(&r3, 0, sizeof(r3));
        clear(back2);
        r3.mods = &back2;
        check(mtffRead(bd.data(), int(bd.size()), r3), "G4: read malformed");
        bool onlyFifth = back2.drive[4] == 3;
        for (int i = 0; i < kInstr; i++) onlyFifth = onlyFifth && (i == 4 || back2.drive[i] == 0);
        check(onlyFifth, "G4: 0, 4, trailing text, text and slot 49 leave Clip, instr.5.drive 3 applies");
        const std::string rd = write(r3, bd);
        check(rd.find("instr.49.drive 1") != std::string::npos && rd.find("instr.2.drive") == std::string::npos && rd.find("instr.5.drive 3\n") != std::string::npos,
              "G4: slot 49 is not ours (kept), a bad own line drops");
        check(drive(ls, -1) == 0 && drive(ls, kInstr) == 0 && drive(ls, 64) == 0, "G4: MIDI and synth instruments are on Clip");
        Store st;
        clear(st);
        st.drive[0] = 2;
        clear(st);
        check(st.drive[0] == 0 && !instrAny(st, 0), "G4: a project load clears the modes");
        st.drive[1] = 1;
        check(instrAny(st, 1), "G4: a drive mode alone makes the instrument count as set (mtffAny writes the file)");
        // G9 hygiene covers the Drive mode: a copy carries it, a delete and a replaced slot clear it
        Store fd;
        clear(fd);
        fd.drive[3] = 2;
        copySlot(fd, 3, 9);
        check(fd.drive[9] == 2 && fd.drive[3] == 2, "G4: an instrument copy carries the Drive mode");
        clearSlot(fd, 3);
        check(fd.drive[3] == 0 && fd.drive[9] == 2, "G4: a replaced slot clears its Drive mode only");
        clearRange(fd, 8, 10);
        check(fd.drive[9] == 0, "G4: a delete clears the Drive mode of the range");
    }

    // ---- G10 free slots: the types, the destinations, mod of mod by slot order, the codec line instr.N.mod.K, the compat rules
    {
        auto blocks = [](float ms) { return uint32_t(ms / kBlockMs + 0.5f); };
        auto run = [](const Slot* c, Voice& v, uint32_t n) { for (uint32_t i = 0; i < n; i++) step(c, v); };
        Slot c[kFree];
        Voice v;
        memset(&v, 0, sizeof(v));
        memset(c, 0, sizeof(c));
        noteOn(c, v, 60, 100);
        check(!v.active, "G10: no slot on = the voice stays off (old path)");
        c[0] = Slot{kTLfo, kDOff, 100, {0, 1, 100, 0, 0}};
        noteOn(c, v, 60, 100);
        check(!v.active, "G10: a slot with destination Off does not wake the voice");
        // AHD on volume: attack 10 ms (p 13 = 10.6 ms), hold 0, decay 100 ms (p 40)
        memset(c, 0, sizeof(c));
        c[0] = Slot{kTAhd, kDVol, 100, {13, 0, 40, 0, 0}};
        noteOn(c, v, 60, 127);
        check(v.active, "G10: AHD on volume wakes the voice");
        step(c, v);
        check(near(v.sum[kDVol - 1], 0.0f), "G10: AHD starts at 0");
        run(c, v, blocks(msOf(13)) - 1);
        check(v.sum[kDVol - 1] > 0.8f && v.sum[kDVol - 1] <= 1.0f, "G10: AHD at the end of the attack is near 1");
        run(c, v, blocks(msOf(40)) + 2);
        check(near(v.sum[kDVol - 1], 0.0f), "G10: AHD after the decay is 0");
        // ADSR on cutoff: sustain holds while the key is held, the release starts from the level at note off
        memset(c, 0, sizeof(c));
        c[1] = Slot{kTAdsr, kDCut, -50, {0, 20, 128, 40, 0}};
        noteOn(c, v, 60, 127);
        run(c, v, 200);
        check(near(v.sum[kDCut - 1], -0.5f * 128.0f / 255.0f, 1e-4f), "G10: ADSR holds the sustain level (amount -50 %)");
        noteOff(c, v);
        step(c, v);
        check(near(v.sum[kDCut - 1], -0.5f * 128.0f / 255.0f, 1e-4f), "G10: the release starts from the sustain");
        run(c, v, blocks(msOf(40)) + 2);
        check(near(v.sum[kDCut - 1], 0.0f), "G10: ADSR after the release is 0");
        // Drum: 1 at the hit, the body level after the peak, 0 after the decay
        memset(c, 0, sizeof(c));
        c[0] = Slot{kTDrum, kDPan, 100, {16, 102, 60, 0, 0}};
        noteOn(c, v, 60, 127);
        step(c, v);
        const float d0 = v.sum[kDPan - 1];
        run(c, v, blocks(msOf(16)));
        const float d1 = v.sum[kDPan - 1];
        run(c, v, blocks(msOf(60)) + 2);
        check(near(d0, 1.0f) && near(d1, 102.0f / 255.0f, 0.02f) && near(v.sum[kDPan - 1], 0.0f), "G10: Drum hit, body, decay");
        // LFO: bipolar, the rate, the four trigger modes
        memset(c, 0, sizeof(c));
        c[0] = Slot{kTLfo, kDFine, 100, {2, kLRetrig, 96, 0, 0}};   // Ramp up 0.8 Hz
        noteOn(c, v, 60, 127);
        float lo = 2, hi = -2;
        for (uint32_t i = 0; i < blocks(1250.0f); i++) { step(c, v); lo = std::min(lo, v.sum[kDFine - 1]); hi = std::max(hi, v.sum[kDFine - 1]); }
        check(lo < -0.95f && hi > 0.95f, "G10: LFO covers -1..1 in one period (0.8 Hz, 1.25 s)");
        check(near(lfoHz(96), 0.8f) && near(lfoHz(0), 0.05f) && lfoHz(255) > 70.0f, "G10: LFO rate 0.05 Hz .. about 79 Hz");
        noteOn(c, v, 60, 127);
        step(c, v);
        check(near(v.sum[kDFine - 1], -1.0f), "G10: Retrig restarts the ramp");
        c[0].p[1] = kLFree;
        run(c, v, 50);
        const float fr = v.sum[kDFine - 1];
        noteOn(c, v, 60, 127);
        step(c, v);
        check(v.sum[kDFine - 1] > fr, "G10: Free runs on over a new note");
        c[0].p[1] = kLHold;
        noteOn(c, v, 60, 127);
        step(c, v);
        const float h0 = v.sum[kDFine - 1];
        run(c, v, 100);
        check(near(v.sum[kDFine - 1], h0), "G10: Hold keeps the value of the trigger");
        c[0] = Slot{kTLfo, kDFine, 100, {0, kLOnce, 200, 0, 0}};   // Triangle about 17 Hz, Once
        noteOn(c, v, 60, 127);
        run(c, v, 200);
        const float o1 = v.sum[kDFine - 1];
        run(c, v, 37);
        check(near(v.sum[kDFine - 1], o1), "G10: Once stops after one period");
        // every shape stays inside -1..1
        bool inside = true;
        for (uint8_t sh = 0; sh < kLfoShapes; sh++)
            for (int i = 0; i <= 100; i++) { const float y = lfoShape(sh, i * 0.0099f, 0.3f); inside = inside && y >= -1.0f && y <= 1.0f; }
        check(inside, "G10: the 9 LFO shapes stay inside -1..1");
        // Drunk: a step from the last value per period, at most a quarter of the range (0.25 of the -1..1 span is 0.5 of the sampled unit), inside -1..1
        {
            uint32_t rnd = 12345;
            float last = 0.0f, maxStep = 0.0f, lo = 9.0f, hi = -9.0f;
            bool ok = true;
            for (int i = 0; i < 2000; i++)
            {
                const float nx = nextSampled(kShapeDrunk, last, rnd);
                ok = ok && nx >= -1.0f && nx <= 1.0f;
                maxStep = std::max(maxStep, std::fabs(nx - last));
                lo = std::min(lo, nx); hi = std::max(hi, nx);
                last = nx;
            }
            check(ok && maxStep <= 0.5f + 1e-4f && maxStep > 0.1f && hi - lo > 1.0f, "volshapes: Drunk walks in steps of at most 0.5, covers the range, stays inside -1..1");
            memset(c, 0, sizeof(c));
            c[0] = Slot{kTLfo, kDFine, 100, {kShapeDrunk, kLRetrig, 200, 0, 0}};
            noteOn(c, v, 60, 127);
            step(c, v);
            float prev = v.sum[kDFine - 1]; int changes = 0; bool stepsOk = true;   // the value of the last note is where the walk continues
            for (int i = 0; i < 400; i++)
            {
                step(c, v);
                const float cur = v.sum[kDFine - 1];
                if (!near(cur, prev, 1e-6f)) { changes++; stepsOk = stepsOk && std::fabs(cur - prev) <= 0.5f + 1e-3f; }
                prev = cur;
            }
            check(changes > 2 && changes < 400 && stepsOk, "volshapes: a Drunk slot holds a value for a period and steps");
        }
        // Tracking: note source low -100 % high +100 %, velocity source
        memset(c, 0, sizeof(c));
        c[0] = Slot{kTTrack, kDPos, 100, {0, 1, 255, 0, 0}};
        noteOn(c, v, 0, 127);
        step(c, v);
        const float t0 = v.sum[kDPos - 1];
        noteOn(c, v, 127, 127);
        step(c, v);
        check(near(t0, -1.0f, 0.01f) && near(v.sum[kDPos - 1], 1.0f, 0.01f), "G10: Tracking note 0 = low, 127 = high");
        c[0] = Slot{kTTrack, kDDelay, 50, {1, 128, 255, 0, 0}};
        noteOn(c, v, 60, 0);
        step(c, v);
        check(near(v.sum[kDDelay - 1], 0.0f, 0.01f), "G10: Tracking velocity 0 = low (0 %)");
        noteOn(c, v, 60, -1);
        step(c, v);
        check(near(v.sum[kDDelay - 1], 0.5f, 0.01f), "G10: no velocity counts as full (amount 50 %)");
        // every destination has its own sum, two slots on one destination add
        for (uint8_t d = kDVol; d <= kDReverb; d++)
        {
            memset(c, 0, sizeof(c));
            c[0] = Slot{kTTrack, d, 40, {0, 255, 255, 0, 0}};
            c[2] = Slot{kTTrack, d, 20, {0, 255, 255, 0, 0}};
            noteOn(c, v, 60, 127);
            step(c, v);
            bool only = near(v.sum[d - 1], 0.6f, 0.01f);
            for (int k = 0; k < kSums; k++) only = only && (k == d - 1 || v.sum[k] == 0.0f);
            char msg[80];
            snprintf(msg, sizeof(msg), "G10: destination %d gets its sum only, two slots add", d);
            check(only, msg);
        }
        // mod of mod: slot 1 moves the amount of slot 2 (later: same block), slot 3 tries slot 2 (earlier: ignored), slot 4 tries itself (ignored)
        memset(c, 0, sizeof(c));
        c[0] = Slot{kTTrack, kDMod2, 50, {0, 255, 255, 0, 0}};   // +0.5 to slot 2's amount
        c[1] = Slot{kTTrack, kDCut, 20, {0, 255, 255, 0, 0}};    // 0.2 + 0.5 = 0.7
        c[2] = Slot{kTTrack, kDMod2, 100, {0, 255, 255, 0, 0}};
        c[3] = Slot{kTTrack, kDMod4, 100, {0, 255, 255, 0, 0}};
        noteOn(c, v, 60, 127);
        step(c, v);
        check(near(v.sum[kDCut - 1], 0.7f, 0.01f), "G10: mod of mod, slot 1 adds to the amount of slot 2 in the same block");
        bool rest = true;
        for (int k = 0; k < kSums; k++) rest = rest && (k == kDCut - 1 || v.sum[k] == 0.0f);
        check(rest, "G10: an earlier slot or the slot itself as a target is ignored");
        {   // G11 Trig env: an AHD on track 3 (index 2) fired by the note ons of track 2 (index 1), the sidechain duck on Volume
            auto tstep = [](const Slot* sc, Voice& sv, const uint16_t* st) { trigCheck(sc, sv, st); step(sc, sv); };   // what freeModsBlock runs
            Slot tc[kFree];
            memset(tc, 0, sizeof(tc));
            Voice tv;
            memset(&tv, 0, sizeof(tv));
            uint16_t tr[kTrigTracks] = {0, 5, 0, 0, 0, 0, 0, 0};
            tc[0] = Slot{kTTrig, kDVol, -100, {0, 0, 40, 1, 0}};   // attack 0, hold 0, decay 100 ms, source track 2
            noteOn(tc, tv, 60, 127, tr);
            check(tv.active == 1, "G11: a Trig env slot makes the voice active");
            tstep(tc, tv, tr);
            check(tv.sum[kDVol - 1] == 0.0f, "G11: no trigger since the note on = no duck (a trigger before the note is not replayed)");
            tr[1]++;   // track 2 hit
            tstep(tc, tv, tr);
            check(near(tv.sum[kDVol - 1], -1.0f, 0.01f) && volMul(tv.sum[kDVol - 1]) < 0.01f, "G11: a hit on track 2 ducks to 0 at once (attack 0)");
            const uint32_t nd = blocks(msOf(40));
            for (uint32_t i = 0; i < nd / 2; i++) tstep(tc, tv, tr);
            check(tv.sum[kDVol - 1] < -0.3f && tv.sum[kDVol - 1] > -0.7f, "G11: half way through the decay the duck is about half");
            for (uint32_t i = 0; i < nd; i++) tstep(tc, tv, tr);
            check(tv.sum[kDVol - 1] == 0.0f, "G11: decayed back to full volume");
            tv.s[0].n = 0xFFFFFFF0u;   // the longest idle: the count is held at kTrigIdle and never wraps into a restart
            for (int i = 0; i < 100; i++) tstep(tc, tv, tr);
            check(tv.s[0].n <= kTrigIdle + 1 && tv.sum[kDVol - 1] == 0.0f, "G11: an idle Trig env stays at 0 and its count does not wrap");
            tr[1]++;
            tstep(tc, tv, tr);
            check(near(tv.sum[kDVol - 1], -1.0f, 0.01f), "G11: the next hit ducks again");
            for (int i = 0; i < 5; i++) tstep(tc, tv, tr);
            const float mid = tv.sum[kDVol - 1];
            tr[1]++;
            tstep(tc, tv, tr);
            check(mid > -1.0f && near(tv.sum[kDVol - 1], -1.0f, 0.01f), "G11: a hit during the decay restarts it");
            tr[3] += 7;   // another track: no effect
            for (uint32_t i = 0; i < 2 * nd; i++) tstep(tc, tv, tr);
            check(tv.sum[kDVol - 1] == 0.0f, "G11: hits on another track do not fire");
            tc[0].p[3] = kTrigTracks;   // source out of range: never fires
            noteOn(tc, tv, 60, 127, tr);
            tr[0]++, tr[1]++, tr[7]++;
            tstep(tc, tv, tr);
            check(tv.sum[kDVol - 1] == 0.0f, "G11: a source past track 8 never fires");
            tc[0] = Slot{kTTrig, kDCut, 100, {64, 32, 64, 0, 0}};   // attack 256 ms, hold 64 ms, decay 256 ms on track 1
            noteOn(tc, tv, 60, 127, tr);
            tr[0]++;
            tstep(tc, tv, tr);
            const float a0 = tv.sum[kDCut - 1];
            for (uint32_t i = 0; i < blocks(msOf(64)) - 1; i++) tstep(tc, tv, tr);
            check(a0 < 0.05f && near(tv.sum[kDCut - 1], 1.0f, 0.03f), "G11: the attack rises from 0 to the peak");
            const uint32_t nRun = tv.s[0].n;
            step(tc, tv);
            check(tv.s[0].n == nRun + 1, "G11: no counts passed = no new trigger, the running one goes on");
        }
        c[0].amount = 100;
        c[1].amount = 90;
        step(c, v);
        check(near(v.sum[kDCut - 1], 1.0f), "G10: a moved amount is clamped to 100 %");
        c[0] = Slot{kTLfo, kDMod2, 100, {4, kLRetrig, 96, 0, 0}};   // a square LFO on slot 2's amount: the cutoff tracking toggles
        c[1].amount = 0;
        noteOn(c, v, 60, 127);
        step(c, v);
        const float m0 = v.sum[kDCut - 1];
        run(c, v, blocks(700.0f));
        check(near(m0, 1.0f, 0.01f) && near(v.sum[kDCut - 1], -1.0f, 0.01f), "G10: an LFO on an amount turns a static slot into a moving one");
        // the volume factor and the loop point helper
        check(near(volMul(0.0f), 1.0f) && near(volMul(-2.0f), 0.0f) && near(volMul(1.5f), 2.0f), "G10: volume factor 1 + sum inside 0..2");
        check(movePoint(1000, 0.0f, 0, 65535) == 1000 && movePoint(1000, 1.0f, 0, 5000) == 5000 && movePoint(1000, -1.0f, 500, 5000) == 500,
              "G10: a loop point moves by the full range and stays inside its limits");
        // store hygiene: copy carries the slots, delete and replace clear them, a slot alone makes the instrument set
        Store f;
        clear(f);
        f.slot[5][2] = Slot{kTLfo, kDLoopSt, -30, {1, 0, 80, 0, 0}};
        check(instrAny(f, 5) && freeAny(f, 5) && !modsAny(f, 5), "G10: a free slot alone makes the instrument count as set, no .mods line");
        copySlot(f, 5, 7);
        check(memcmp(&f.slot[7], &f.slot[5], sizeof(f.slot[5])) == 0, "G10: an instrument copy carries the slots");
        clearSlot(f, 5);
        clearRange(f, 7, 7);
        check(!freeAny(f, 5) && !freeAny(f, 7), "G10: a replaced slot and a delete clear the slots");
        // codec: one line per slot that is not Off, round trip, an older build keeps the lines, malformed lines and slot 5 or 49 are skipped
        Store ls;
        clear(ls);
        Mtff fm;
        memset(&fm, 0, sizeof(fm));
        fm.mods = &ls;
        mtffClear(fm);
        check(write(fm).empty(), "G10: no slot = no project.mtff (old projects write nothing new)");
        ls.slot[0][0] = Slot{kTLfo, kDVol, -40, {1, 2, 96, 0, 0}};
        ls.slot[0][3] = Slot{kTAdsr, kDMod1, 100, {5, 6, 7, 8, 9}};
        ls.slot[47][1] = Slot{kTTrack, kDReverb, 7, {1, 0, 255, 0, 0}};
        const std::string ft = write(fm);
        check(ft.find("instr.1.mod.1 4 1 -40 1 2 96 0 0\n") != std::string::npos && ft.find("instr.1.mod.4 2 11 100 5 6 7 8 9\n") != std::string::npos &&
                ft.find("instr.48.mod.2 5 10 7 1 0 255 0 0\n") != std::string::npos && ft.find(".mods") == std::string::npos && ft.find(".drive") == std::string::npos,
              "G10: instr.N.mod.K lines, nothing else");
        Store fb;
        clear(fb);
        Mtff fr2;
        memset(&fr2, 0, sizeof(fr2));
        fr2.mods = &fb;
        check(mtffRead(ft.data(), int(ft.size()), fr2), "G10: read back");
        check(memcmp(fb.slot, ls.slot, sizeof(ls.slot)) == 0, "G10: round trip equal");
        Mtff fold;
        memset(&fold, 0, sizeof(fold));
        check(mtffRead(ft.data(), int(ft.size()), fold), "G10: older build reads the file");
        fold.depth = 7;
        const std::string fos = write(fold, ft);
        check(fos.find("instr.1.mod.1 4 1 -40 1 2 96 0 0\n") != std::string::npos && fos.find("instr.48.mod.2 5 10 7 1 0 255 0 0\n") != std::string::npos,
              "G10: an older build keeps the lines byte for byte");
        // the G9 build (instr.N.mods and .drive, no .mod.K) reads its own lines next to ours and keeps ours
        const std::string mix = "tffproj 1\ninstr.2.mods 10 0 0 0 0 0 0 0 0\ninstr.2.mod.1 1 3 50 1 2 3 0 0\ninstr.2.drive 2\n";
        Store mb;
        clear(mb);
        Mtff mr;
        memset(&mr, 0, sizeof(mr));
        mr.mods = &mb;
        check(mtffRead(mix.data(), int(mix.size()), mr), "G10: read a file with mods, drive and a slot");
        check(mb.amt[1][0] == 10 && mb.drive[1] == 2 && mb.slot[1][0].type == kTAhd && mb.slot[1][0].dest == kDCut && mb.slot[1][0].amount == 50,
              "G10: the .mods, .drive and .mod.1 lines of one instrument do not clash");
        const std::string fbad = "tffproj 1\ninstr.1.mod.1 7 1 0 0 0 0 0 0\ninstr.1.mod.2 1 15 0 0 0 0 0 0\ninstr.1.mod.3 1 1 101 0 0 0 0 0\n"
                                 "instr.1.mod.4 1 1 -50 0 0 0 0 256\ninstr.2.mod.1 1 1 5 0 0 0 0\ninstr.2.mod.5 1 1 5 0 0 0 0 0\ninstr.49.mod.1 1 1 5 0 0 0 0 0\n"
                                 "instr.3.mod.2 3 8 -100 255 255 255 255 255\ninstr.4.mod.1 1 1 5 0 0 0 0 0 x\n";
        clear(fb);
        memset(&fr2, 0, sizeof(fr2));
        fr2.mods = &fb;
        check(mtffRead(fbad.data(), int(fbad.size()), fr2), "G10: read malformed");
        bool onlyThree = fb.slot[2][1].type == kTDrum && fb.slot[2][1].dest == kDLength && fb.slot[2][1].amount == -100 && fb.slot[2][1].p[4] == 255;
        for (int i = 0; i < kInstr; i++)
            for (int k = 0; k < kFree; k++) onlyThree = onlyThree && ((i == 2 && k == 1) || fb.slot[i][k].type == kTOff);
        check(onlyThree, "G10: type 7 (G11: 6 is Trig env), dest 15, amount 101, param 256, short, slot 5, instrument 49 and trailing text are skipped");
        const std::string fre = write(fr2, fbad);
        check(fre.find("instr.49.mod.1") != std::string::npos && fre.find("instr.2.mod.5") != std::string::npos && fre.find("instr.1.mod.1") == std::string::npos,
              "G10: instrument 49 and slot 5 are not ours (kept), a bad own line drops");
        // host timing of the worst case block: 4 slots (one of each moving type) on 8 voices
        Slot w[kFree] = {Slot{kTLfo, kDCut, 80, {1, kLFree, 120, 0, 0}}, Slot{kTAdsr, kDVol, -50, {40, 40, 128, 40, 0}},
                         Slot{kTLfo, kDMod1 + 3, 60, {5, kLRetrig, 150, 0, 0}}, Slot{kTDrum, kDLoopSt, 30, {20, 100, 80, 0, 0}}};
        Voice vv[8];
        memset(vv, 0, sizeof(vv));
        for (int i = 0; i < 8; i++) noteOn(w, vv[i], 40 + i, 100);
        volatile float sk = 0.0f;
        const int NB = 200000;
        auto b0 = std::chrono::steady_clock::now();
        for (int i = 0; i < NB; i++)
            for (int j = 0; j < 8; j++) { step(w, vv[j]); sk = sk + vv[j].sum[0]; }
        auto b1 = std::chrono::steady_clock::now();
        printf("time  step() 4 slots x 8 voices per block: %.1f ns host\n", std::chrono::duration<double, std::nano>(b1 - b0).count() / NB);
    }

    // ---- host timing (E for the MK66: see REPORT): the per note work of noteOnTracking and one refresh of four destinations
    Store t = s;
    for (int i = 0; i < kInstr; i++) t.amt[i][0] = int8_t(i - 24), t.amt[i][5] = int8_t(30 - i);
    volatile float sink = 0.0f;
    const int N = 5000000;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < N; i++)
    {
        const Offsets x = track(t, i % kInstr, i & 127, (i >> 7) & 127);
        sink = sink + x.d[0] + x.d[1] + x.d[2] + x.d[3];
    }
    auto t1 = std::chrono::steady_clock::now();
    const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / N;
    printf("time  track() per note on: %.2f ns host (%d calls)\n", ns, N);
    printf("RESULT: %s (%d ok, %d failed)\n", g_bad ? "RED" : "GREEN", g_ok, g_bad);
    return g_bad ? 1 : 0;
}
