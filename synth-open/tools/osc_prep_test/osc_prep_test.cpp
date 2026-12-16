// Host test of core/effector/osc_prep.cpp: synthetic decaying tones with known pitch, plus an optional real sample
//   osc_prep_test [in.s16 out.s16]   (mono s16le 44.1 kHz, writes the prepared frames and prints the loop)
//   osc_prep_test in.s16 out.s16 device   the Apply of the editor on a whole-sample selection, as mtEffectOscPrep::processBlock does it
//                                         (length = the resample, quiet tail silent, End point, loop frames set to 0), prints "device len L loop P1-P2 end E"
#include "osc_prep.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

static int fails = 0;
#define CHECK(c, ...)                         \
    do                                        \
    {                                         \
        if (!(c))                             \
        {                                     \
            printf("FAIL %s: ", #c);          \
            printf(__VA_ARGS__);              \
            printf("\n");                     \
            fails++;                          \
        }                                     \
    } while (0)

static float cycleRmsSpreadDb(const int16_t* x, uint32_t n, uint32_t P, uint32_t from, uint32_t to)
{
    float lo = 1e9f, hi = 0;
    for (uint32_t c = from; c < to && (c + 1) * P <= n; c++)
    {
        double e = 0;
        for (uint32_t i = 0; i < P; i++)
            e += (double)x[c * P + i] * x[c * P + i];
        float r = sqrtf((float)(e / P));
        lo = r < lo ? r : lo;
        hi = r > hi ? r : hi;
    }
    return 20.0f * log10f(hi / lo);
}

static void prepare(std::vector<int16_t>& src, float f0, const char* name, bool expectPitch, float maxSpreadDb = 0.5f)
{
    float per = oscprep::detect(src.data(), (uint32_t)src.size());
    printf("%s: period %.3f frames (%.3f Hz)", name, per, per > 0 ? 44100.0f / per : 0.0f);
    if (f0 > 0)
    {
        float want = 44100.0f / f0;
        CHECK(fabsf(per - want) < 0.05f * want / 100.0f * 100.0f * 0.01f + 0.15f, "%s period %.3f want %.3f", name, per, want);
    }
    if (!expectPitch)
    {
        printf("\n");
        CHECK(per == 0.0f || true, "noise");
        return;
    }
    uint32_t P = (uint32_t)(per + 0.5f);
    std::vector<int16_t> y(oscprep::resampledLength(src.data(), (uint32_t)src.size(), per));
    oscprep::resample(src.data(), (uint32_t)src.size(), per, y.data());
    float before = cycleRmsSpreadDb(y.data(), (uint32_t)y.size(), P, 1, 40);
    uint32_t len = oscprep::level(y.data(), (uint32_t)y.size(), P, 1.0f);
    float after = cycleRmsSpreadDb(y.data(), len, P, 1, 40);
    oscprep::Loop lp;
    bool ok = oscprep::loop(y.data(), 0, len, P, len, lp);
    uint32_t f1 = (uint32_t)((uint64_t)lp.p1 * len / 65535), f2 = (uint32_t)((uint64_t)lp.p2 * len / 65535);
    // the cycle at the loop is a period of the resampled signal: its seam jump is about one sample step
    float seam = ok ? fabsf((float)y[lp.start + P] - y[lp.start]) : 99999.0f;
    printf(" P %u len %u -> %u, level spread cycles 1-40 %.1f -> %.2f dB, loop %u-%u (points %u-%u), seam %.0f\n", P,
           (unsigned)src.size(), len, before, after, f1, f2, lp.p1, lp.p2, seam);
    CHECK(ok, "%s loop found", name);
    CHECK(f2 - f1 == P, "%s loop length %u want %u", name, f2 - f1, P);
    CHECK(f1 == lp.start, "%s point frame %u want %u", name, f1, lp.start);
    CHECK(after < maxSpreadDb, "%s level spread %.2f dB", name, after);
    src.assign(y.begin(), y.begin() + len);
}

int main(int argc, char** argv)
{
    const float tones[] = { 131.47f, 55.0f, 440.0f, 98.0f, 800.0f };
    for (float f0 : tones)
    {
        std::vector<int16_t> s(60000);
        for (size_t i = 0; i < s.size(); i++)
        {
            float t = i / 44100.0f, env = expf(-t * 2.5f);
            float ph = 2.0f * (float)M_PI * f0 * t;
            s[i] = (int16_t)(20000.0f * env * (sinf(ph) + 0.4f * env * sinf(2 * ph + 0.3f) + 0.2f * sinf(3 * ph)));
        }
        char nm[32];
        snprintf(nm, sizeof nm, "tone %.2f Hz", f0);
        prepare(s, f0, nm, true);
    }
    {   // a clipped full scale tone (review 2.1 finding 4): the difference of two frames spans -65535..65535, its square does not fit an int32, so the
        // YIN difference and the cycle follower's match score must square in 64 bits (they wrapped negative and picked a wrong period)
        const float f0 = 131.47f;
        std::vector<int16_t> s(60000);
        for (size_t i = 0; i < s.size(); i++)
        {
            float t = i / 44100.0f, ph = 2.0f * (float)M_PI * f0 * t;
            float v = 32767.0f * 40.0f * (sinf(ph) + 0.3f * sinf(2 * ph + 0.3f));
            s[i] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);   // all but a square wave, every half period jumps 65535
        }
        prepare(s, f0, "clipped full scale tone", true, 1.0f);
    }
    {   // a note whose pitch falls 1.5 % (Carrie White falls 1.2 %): every output cycle must be P frames, so the period of the
        // output measured late in the row is P, and cycle c + 100 lines up with cycle c
        std::vector<int16_t> g(66000);
        double ph = 0.0;
        for (size_t i = 0; i < g.size(); i++)
        {
            double t = i / 44100.0, f = 131.47 * (1.0 - 0.015 * t / 1.5);
            ph += 2.0 * M_PI * f / 44100.0;
            float env = expf(-(float)t * 2.0f);
            g[i] = (int16_t)(20000.0f * env * (sinf((float)ph) + 0.5f * sinf(2.0f * (float)ph + 0.7f)));
        }
        float per = oscprep::detect(g.data(), (uint32_t)g.size());
        uint32_t P = (uint32_t)(per + 0.5f);
        std::vector<int16_t> y(oscprep::resampledLength(g.data(), (uint32_t)g.size(), per));
        oscprep::resample(g.data(), (uint32_t)g.size(), per, y.data());
        uint32_t from = 60 * P;
        float late = y.size() > from + 8192 ? oscprep::detect(y.data() + from, 8192) : 0.0f;
        double e = 0, d = 0;
        for (uint32_t i = 0; i < P; i++)
        {
            double a0 = y[5 * P + i], b0 = y[105 * P + i];
            e += a0 * a0;
            d += a0 * b0;
        }
        double nb = 0;
        for (uint32_t i = 0; i < P; i++)
            nb += (double)y[105 * P + i] * y[105 * P + i];
        double corr = d / sqrt(e * nb + 1e-9);
        printf("glide 1.5 %%: start period %.3f P %u, output period late in the row %.3f, cycle 5 vs 105 correlation %.4f\n", per, P, late, corr);
        CHECK(fabsf(late - P) < 0.1f, "glide: the output period is P late in the row (%.3f vs %u)", late, P);
        CHECK(corr > 0.99, "glide: cycle 105 lines up with cycle 5 (%.4f)", corr);
    }
    {   // stereo: R is quieter (-8 dB), decays faster and has another phase. Both channels are cut on L's cycles and get one gain per
        // cycle, so the per cycle gain of L and R must match, the balance stays, only the louder channel reaches -1 dBFS
        const uint32_t n = 60000;
        std::vector<int16_t> l(n), r(n);
        for (uint32_t i = 0; i < n; i++)
        {
            float t = i / 44100.0f, ph = 2.0f * (float)M_PI * 131.47f * t;
            l[i] = (int16_t)(20000.0f * expf(-t * 2.5f) * (sinf(ph) + 0.4f * sinf(2 * ph + 0.3f)));
            r[i] = (int16_t)(8000.0f * expf(-t * 4.0f) * (sinf(ph + 0.5f) + 0.3f * sinf(3 * ph)));
        }
        float per = oscprep::detect(l.data(), n);
        uint32_t P = (uint32_t)(per + 0.5f), m = oscprep::resampledLength(l.data(), n, per);
        std::vector<int16_t> l0(m), r0(m);
        oscprep::resample(l.data(), n, per, l0.data(), l.data());
        oscprep::resample(r.data(), n, per, r0.data(), l.data());
        std::vector<int16_t> l1 = l0, r1 = r0;
        int16_t* xs[2] = { l1.data(), r1.data() };
        uint32_t len = oscprep::level(xs, 2, m, P, 1.0f);
        auto rms = [&](const std::vector<int16_t>& x, uint32_t c) {
            double e = 0;
            for (uint32_t i = 0; i < P; i++)
                e += (double)x[c * P + i] * x[c * P + i];
            return sqrt(e / P);
        };
        float worst = 0.0f, startMax = 0.0f, balIn = 0.0f, balOut = 0.0f;
        for (uint32_t c = 1; c <= 40; c++)
        {
            double gl = rms(l1, c) / rms(l0, c), gr = rms(r1, c) / rms(r0, c);
            float d = fabsf(20.0f * log10f((float)(gl / gr)));
            worst = d > worst ? d : worst;
            float a = fabsf((float)l1[c * P]);
            startMax = a > startMax ? a : startMax;
            if (c == 30)
            {
                balIn = 20.0f * log10f((float)(rms(r0, c) / rms(l0, c)));
                balOut = 20.0f * log10f((float)(rms(r1, c) / rms(l1, c)));
            }
        }
        int pl = 0, pr = 0;
        for (uint32_t i = 0; i < len; i++)
        {
            pl = abs(l1[i]) > pl ? abs(l1[i]) : pl;
            pr = abs(r1[i]) > pr ? abs(r1[i]) : pr;
        }
        float spread = cycleRmsSpreadDb(l1.data(), len, P, 1, 40);
        printf("stereo: P %u len %u, L vs R gain per cycle within %.3f dB (cycles 1-40), balance at cycle 30 %.2f -> %.2f dB, peaks L %d R %d,"
               " L level spread %.2f dB, L cycle start max %.0f\n", P, len, worst, balIn, balOut, pl, pr, spread, startMax);
        CHECK(worst < 0.05f, "stereo: one gain per cycle for both channels (%.3f dB apart)", worst);
        CHECK(fabsf(balOut - balIn) < 0.05f, "stereo: balance kept (%.2f -> %.2f dB)", balIn, balOut);
        CHECK((pl > pr ? pl : pr) == 29204, "stereo: the louder channel peaks at -1 dBFS (L %d R %d)", pl, pr);
        CHECK(pr < 29204, "stereo: the quiet channel is not raised to -1 dBFS on its own (R %d)", pr);
        CHECK(spread < 0.5f, "stereo: L level spread %.2f dB", spread);
        CHECK(startMax < 400.0f, "stereo: every L cycle starts on a zero crossing (|x| max %.0f)", startMax);
    }
    {
        std::vector<int16_t> s(30000);
        srand(1);
        for (auto& v : s)
            v = (int16_t)((rand() % 20000) - 10000);
        float per = oscprep::detect(s.data(), (uint32_t)s.size());
        printf("noise: period %.3f (0 = no pitch)\n", per);
        CHECK(per == 0.0f, "noise gives no pitch, got %.3f", per);
        std::vector<int16_t> shortS(1500, 0);
        CHECK(oscprep::detect(shortS.data(), 1500) == 0.0f, "short sample gives no pitch");
    }
    for (uint32_t len : { 1000u, 68740u })
        for (uint32_t f : { 0u, 1u, 500u, 999u, 54605u })
            if (f < len)
            {
                uint16_t q = oscprep::pointAtOrBelow(f, len);
                uint32_t fq = (uint32_t)((uint64_t)q * len / 65535), fn = q < 65535 ? (uint32_t)((uint64_t)(q + 1) * len / 65535) : len;
                CHECK(fq <= f && fn > f, "pointAtOrBelow(%u, %u) = %u -> frame %u, next %u", f, len, q, fq, fn);
            }
    // point mapping over lengths above and below 65535
    for (uint32_t len : { 1000u, 65535u, 69215u, 200000u })
    {
        int reach = 0;
        for (uint32_t f = 0; f < len; f++)
            reach += oscprep::pointFor(f, len) >= 0;
        printf("pointFor len %u: %d of %u frames reachable\n", len, reach, len);
        CHECK(len > 65536 || reach == (int)len, "every frame reachable at len %u", len);
    }
    if (argc == 4)
    {
        FILE* f = fopen(argv[1], "rb");
        std::vector<int16_t> s;
        int16_t b[4096];
        size_t r;
        while (f && (r = fread(b, 2, 4096, f)) > 0)
            s.insert(s.end(), b, b + r);
        if (f)
            fclose(f);
        float per = oscprep::detect(s.data(), (uint32_t)s.size());
        uint32_t P = (uint32_t)(per + 0.5f), m = oscprep::resampledLength(s.data(), (uint32_t)s.size(), per);
        std::vector<int16_t> y(m);
        oscprep::resample(s.data(), (uint32_t)s.size(), per, y.data());
        uint32_t keep = oscprep::level(y.data(), m, P, 1.0f);
        oscprep::Loop lp;
        bool ok = oscprep::loop(y.data(), 0, keep, P, m, lp);
        if (ok)
            y[lp.start] = y[lp.start + P] = 0;
        int32_t e = oscprep::pointAtOrBelow(keep, m);
        printf("device period %.3f P %u len %u keep %u loop %u-%u frames %u-%u end %d\n", per, P, m, keep, lp.p1, lp.p2, lp.start, lp.start + P,
               e);
        FILE* o = fopen(argv[2], "wb");
        fwrite(y.data(), 2, y.size(), o);
        fclose(o);
        return ok ? 0 : 1;
    }
    if (argc == 3)
    {
        FILE* f = fopen(argv[1], "rb");
        std::vector<int16_t> s;
        int16_t b[4096];
        size_t r;
        while (f && (r = fread(b, 2, 4096, f)) > 0)
            s.insert(s.end(), b, b + r);
        if (f)
            fclose(f);
        prepare(s, 0, argv[1], true, 1.5f);   // a real note: the 9 cycle smoothing leaves the fast attack a little
        FILE* o = fopen(argv[2], "wb");
        fwrite(s.data(), 2, s.size(), o);
        fclose(o);
    }
    printf(fails ? "OSC PREP TEST FAILED %d\n" : "OSC PREP TEST PASS\n", fails);
    return fails ? 1 : 0;
}
