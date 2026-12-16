// Host proof of the DJ filter DSP (core/AudioEngine/djf_dsp.h, the very code of the firmware): response, resonance, stability, the knob maths.
// Built and run by djf_sim.sh. Prints "ok" / "FAIL" lines and "cycles" figures, exit 1 on a failure.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "djf_dsp.h"

static int fails = 0, checks = 0;
static void check(const char* name, bool ok, const char* extra = "")
{
    checks++;
    if (ok) printf("ok    %s\n", name);
    else { fails++; printf("FAIL  %s %s\n", name, extra); }
}

// gain in dB of a sine of f Hz through the filter at a fixed knob (smoothing settled) and resonance, measured after the settle time
static double gainDb(uint8_t knob, uint8_t res, double f, uint8_t type = 0)
{
    djf::Coef c;
    djf::makeCoef(c, float(knob), res, type);
    djf::State st; st.reset();
    const int blocks = 400;
    double inE = 0, outE = 0;
    int16_t l[djf::kBlock], r[djf::kBlock];
    long n = 0;
    for (int b = 0; b < blocks; b++)
    {
        for (int i = 0; i < djf::kBlock; i++, n++)
        {
            const double v = 8000.0 * std::sin(2.0 * M_PI * f * double(n) / djf::kFs);
            l[i] = r[i] = int16_t(std::lrint(v));
        }
        int16_t ref[djf::kBlock]; memcpy(ref, l, sizeof ref);
        djf::process(c, st, l, r);
        if (b >= 200)
            for (int i = 0; i < djf::kBlock; i++) { inE += double(ref[i]) * ref[i]; outE += double(l[i]) * l[i]; }
    }
    return 10.0 * std::log10((outE + 1e-9) / (inE + 1e-9));
}

int main()
{
    // the knob maths
    check("CC 64 is the centre (off)", djf::knobFromCc(64) == djf::kOff);
    check("CC 0 is the lowest low-pass", djf::knobFromCc(0) == 0);
    check("CC 127 is the highest high-pass", djf::knobFromCc(127) == 255);
    check("CC 63 is a low-pass, CC 65 a high-pass", djf::knobFromCc(63) < 128 && djf::knobFromCc(65) > 128);
    bool mono = true;
    for (int c = 1; c < 128; c++) if (djf::knobFromCc(uint8_t(c)) < djf::knobFromCc(uint8_t(c - 1))) mono = false;
    check("the CC map never goes down", mono);
    {
        djf::Coef c;
        djf::makeCoef(c, 128.0f, 0);
        check("the centre is inactive", !c.active);
        djf::makeCoef(c, 127.0f, 0);
        check("knob 127 is an active low-pass", c.active && c.mode == djf::kLp);
        djf::makeCoef(c, 129.0f, 0);
        check("knob 129 is an active high-pass", c.active && c.mode == djf::kHp);
    }
    // the filter type (DJT, G13): LP:HP is the base, LP:BANDSTOP and BANDSTOP:HP swap one side for a band stop
    {
        char m[128];
        djf::Coef a, b;
        bool same = true, centre = true;
        for (int t = 0; t < djf::kTypes; t++) { djf::makeCoef(a, 128.0f, 0, uint8_t(t)); if (a.active) centre = false; }
        check("the centre is inactive for every type (the node hands the blocks on untouched)", centre);
        for (int k = 0; k < 256; k++)
        {
            djf::makeCoef(a, float(k), 77); djf::makeCoef(b, float(k), 77, 0);
            if (a.mode != b.mode || a.a1 != b.a1 || a.a2 != b.a2 || a.a3 != b.a3 || a.k != b.k) same = false;
        }
        check("type 0 is the default and the LP:HP of before", same);
        djf::makeCoef(a, 20.0f, 0, 1); djf::makeCoef(b, 20.0f, 0, 0);
        check("LP:BANDSTOP below the centre is the low-pass of LP:HP", a.mode == djf::kLp && a.a1 == b.a1 && a.a3 == b.a3);
        djf::makeCoef(a, 235.0f, 0, 2); djf::makeCoef(b, 235.0f, 0, 0);
        check("BANDSTOP:HP above the centre is the high-pass of LP:HP", a.mode == djf::kHp && a.a1 == b.a1 && a.a3 == b.a3);
        djf::makeCoef(a, 235.0f, 0, 1); djf::makeCoef(b, 20.0f, 0, 2);
        check("LP:BANDSTOP above the centre and BANDSTOP:HP below it are band stops", a.mode == djf::kBs && b.mode == djf::kBs);
        // the notch: the frequency of the deepest point of the sweep against the knob's cutoff, the depth, the bands next to it
        const double fcHigh = djf::kHpOpenHz * std::exp(((235 - 128) / 127.0) * std::log(djf::kHpClosedHz / djf::kHpOpenHz));
        const double fcLow = djf::kLpOpenHz * std::exp(-((127 - 20) / 127.0) * std::log(djf::kLpOpenHz / djf::kLpClosedHz));
        for (int side = 0; side < 2; side++)
        {
            const uint8_t knob = side ? 235 : 20, type = side ? 1 : 2;
            const double fc = side ? fcHigh : fcLow;
            double deep = 99, deepF = 0;
            for (double f = fc / 4; f < fc * 4; f *= 1.01) { const double g = gainDb(knob, 0, f, type); if (g < deep) { deep = g; deepF = f; } }
            snprintf(m, sizeof m, "(%s: deepest %.1f dB at %.0f Hz, cutoff %.0f Hz)", side ? "knob 235" : "knob 20", deep, deepF, fc);
            check(side ? "LP:BANDSTOP knob 235: the notch sits at the cutoff within 6 %, 20 dB or deeper" : "BANDSTOP:HP knob 20: the notch sits at the cutoff within 6 %, 20 dB or deeper",
                  std::fabs(deepF / fc - 1.0) < 0.06 && deep < -20.0, m);
            const double far1 = gainDb(knob, 0, fc / 8, type), far2 = gainDb(knob, 0, fc * 6, type);
            snprintf(m, sizeof m, "(%.1f dB at fc/8, %.1f dB at 6 fc)", far1, far2);
            check("the band stop passes the bands far from the notch within 1.5 dB", far1 > -1.5 && far2 > -1.5, m);
            const double wide = gainDb(knob, 0, fc * 1.5, type), narrow = gainDb(knob, 255, fc * 1.5, type);
            snprintf(m, sizeof m, "(res 0 %.1f dB, res 255 %.1f dB at 1.5 fc)", wide, narrow);
            check("a higher resonance narrows the notch", narrow > wide + 3.0, m);
        }
        const double nearC1 = gainDb(129, 0, 1000, 1), nearC2 = gainDb(127, 0, 1000, 2);
        snprintf(m, sizeof m, "(129 type 1 %.2f dB, 127 type 2 %.2f dB)", nearC1, nearC2);
        check("the band stop next to the centre is transparent at 1 kHz (0.2 dB)", std::fabs(nearC1) < 0.2 && std::fabs(nearC2) < 0.2, m);
        djf::resetAll(); djf::setType(2);
        check("setType takes 0..2", djf::g_ctl.type == 2);
        djf::setType(9);
        check("setType clamps a value out of range to LP:HP", djf::g_ctl.type == 0);
        djf::setType(1); djf::resetAll();
        check("a project load puts the type back to LP:HP", djf::g_ctl.type == 0);
    }
    // the smoothing reaches the target and snaps
    {
        float pos = 128.0f; int blocks = 0;
        while (pos != 0.0f && blocks < 100) { pos = djf::smooth(pos, 0); blocks++; }
        char m[64]; snprintf(m, sizeof m, "(%d blocks)", blocks);
        check("a jump from the centre to 0 settles in at most 20 blocks (55 ms)", pos == 0.0f && blocks <= 20, m);
    }
    // frequency response
    {
        char m[96];
        double lo = gainDb(20, 0, 100), hi = gainDb(20, 0, 8000);
        snprintf(m, sizeof m, "(100 Hz %.1f dB, 8 kHz %.1f dB)", lo, hi);
        check("low-pass knob 20: 100 Hz passes within 3 dB", lo > -3.0, m);
        check("low-pass knob 20: 8 kHz is down 30 dB or more", hi < -30.0, m);
        lo = gainDb(235, 0, 100); hi = gainDb(235, 0, 15000);
        snprintf(m, sizeof m, "(100 Hz %.1f dB, 15 kHz %.1f dB)", lo, hi);
        check("high-pass knob 235: 100 Hz is down 20 dB or more", lo < -20.0, m);
        check("high-pass knob 235: 15 kHz passes within 1 dB", hi > -1.0, m);
        double a = gainDb(127, 0, 1000), b = gainDb(129, 0, 1000);
        snprintf(m, sizeof m, "(127: %.2f dB, 129: %.2f dB)", a, b);
        check("the two ends next to the centre are transparent at 1 kHz (within 0.2 dB)", std::fabs(a) < 0.2 && std::fabs(b) < 0.2, m);
        double flat = gainDb(60, 0, 1500), res = gainDb(60, 255, 1500);
        // knob 60 low-pass cutoff
        snprintf(m, sizeof m, "(flat %.1f dB, res %.1f dB at 1.5 kHz)", flat, res);
        // find the peak of the resonant one on a sweep
        double peak = -99, peakF = 0, flatPeak = -99;
        for (double f = 50; f < 8000; f *= 1.04)
        {
            const double g = gainDb(60, 255, f), g0 = gainDb(60, 0, f);
            if (g > peak) { peak = g; peakF = f; }
            if (g0 > flatPeak) flatPeak = g0;
        }
        snprintf(m, sizeof m, "(peak %.1f dB at %.0f Hz, flat peak %.1f dB)", peak, peakF, flatPeak);
        check("resonance 255 lifts a peak of 10 dB or more at the cutoff", peak > 10.0, m);
        check("resonance 0 has no peak (Butterworth, 0.5 dB at most)", flatPeak < 0.5, m);
        double hpPeak = -99;
        for (double f = 100; f < 15000; f *= 1.04) { const double g = gainDb(200, 255, f); if (g > hpPeak) hpPeak = g; }
        snprintf(m, sizeof m, "(peak %.1f dB)", hpPeak);
        check("the high-pass peaks with resonance too (10 dB or more)", hpPeak > 10.0, m);
    }
    // stability: full scale noise, resonance at the top, the knob swept through everything
    {
        djf::State st; st.reset();
        djf::Coef c;
        int16_t l[djf::kBlock], r[djf::kBlock];
        unsigned seed = 1234567;
        bool finite = true; int maxv = 0; float pos = 128.0f;
        for (int b = 0; b < 2000; b++)
        {
            const int knob = int(127.5 + 127.5 * std::sin(b * 0.05));
            pos = djf::smooth(pos, uint8_t(knob));
            djf::makeCoef(c, pos, 255);
            for (int i = 0; i < djf::kBlock; i++)
            {
                seed = seed * 1664525u + 1013904223u;
                l[i] = int16_t(seed >> 16); seed = seed * 1664525u + 1013904223u; r[i] = int16_t(seed >> 16);
            }
            if (c.active) djf::process(c, st, l, r);
            for (int i = 0; i < djf::kBlock; i++) maxv = std::max(maxv, std::abs(int(l[i])));
            if (!std::isfinite(st.ic1[0]) || !std::isfinite(st.ic2[1])) finite = false;
        }
        check("full scale noise with a swept knob and resonance 255: the state stays finite", finite);
        check("the output stays inside int16", maxv <= 32768);
        // silence in: the tail dies
        int16_t z[djf::kBlock] = {}, z2[djf::kBlock] = {};
        djf::makeCoef(c, 30.0f, 255);
        int n = 0;
        while (!st.quiet() && n < 5000) { memset(z, 0, sizeof z); memset(z2, 0, sizeof z2); djf::process(c, st, z, z2); n++; }
        char m[64]; snprintf(m, sizeof m, "(%d blocks)", n);
        check("the tail of the resonance dies out on silence (state quiet within 5000 blocks)", st.quiet(), m);
    }
    // an input of zeros gives zeros at once (no DC)
    {
        djf::State st; st.reset(); djf::Coef c; djf::makeCoef(c, 50.0f, 100);
        int16_t l[djf::kBlock] = {}, r[djf::kBlock] = {};
        djf::process(c, st, l, r);
        bool z = true; for (int i = 0; i < djf::kBlock; i++) if (l[i] || r[i]) z = false;
        check("silence in, silence out", z);
    }
    // the control state: the sequencer value wins while it is on, clearSeq gives the knob back
    {
        djf::resetAll();
        check("reset: the target is the centre", djf::target(djf::g_ctl) == djf::kOff);
        djf::setKnob(30);
        check("the knob is the target", djf::target(djf::g_ctl) == 30);
        djf::setSeq(200);
        check("the sequencer value wins while on", djf::target(djf::g_ctl) == 200);
        djf::clearSeq();
        check("Stop gives the knob back", djf::target(djf::g_ctl) == 30);
        djf::resetAll();
        check("a project load clears both", djf::target(djf::g_ctl) == djf::kOff && djf::g_ctl.res == djf::kResDefault);
    }
    // host speed figure of the block loop, for a rough per block cost only (the device figure comes from the emulated bench)
    {
        djf::State st; st.reset(); djf::Coef c; djf::makeCoef(c, 40.0f, 100);
        int16_t l[djf::kBlock], r[djf::kBlock];
        for (int i = 0; i < djf::kBlock; i++) l[i] = r[i] = int16_t(3000 * std::sin(i * 0.3));
        auto t0 = std::chrono::steady_clock::now();
        const int N = 200000;
        for (int b = 0; b < N; b++) djf::process(c, st, l, r);
        auto t1 = std::chrono::steady_clock::now();
        printf("info  host block loop %.0f ns per block (not the device)\n", std::chrono::duration<double, std::nano>(t1 - t0).count() / N);
    }
    printf("%d checks\n", checks);
    return fails ? 1 : 0;
}
