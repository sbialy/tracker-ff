// Host checks of the per track EQ kernel (core/libs/Audio/track_eq.cpp), run by eq_sim.sh
#include "track_eq.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails, checks;
static void ok(bool c, const char* what) { checks++; if (!c) { fails++; printf("FAIL %s\n", what); } }
// The Sample Editor band, mtEffectEQ::computeSample, written as there (allpass state z1 z2, gain g)
struct Rm { float g, c, d, z1 = 0, z2 = 0; };
static float rmSample(Rm& p, float in)
{
    const float a = (1.0f - p.c) / (1.0f + p.c);
    const float w = in + p.d * (1.0f + a) * p.z1 - a * p.z2;
    const float y = w * a - p.d * (1.0f + a) * p.z1 + p.z2;
    p.z2 = p.z1; p.z1 = w;
    return 0.5f * (y + in + p.g * (in - y));
}
int main()
{
    using namespace trackeq;
    // 1 flat params: no active band, no coefficients for the voice
    init();
    ok(isFlat(g_params[0]) && coefsFor(0) == nullptr, "flat track has no EQ");
    // 2 the folded TDF2 against the Sample Editor band chain, the 2 active bands the cap allows (bands 0 and 2, band 1 flat), 4 blocks of noise
    Params p = kDefault;
    p.gain[0] = 9; p.gain[2] = -7; p.freq[2] = 1500; p.q[2] = 25;
    setParams(2, p);
    const Coefs* c = coefsFor(2);
    ok(c && c->n == 2, "2 active bands");
    Rm ref[2];
    for (int k = 0, i = 0; i < 3; i++)
        if (p.gain[i] != 0) { bandRm(p.freq[i], bandwidth(p.freq[i], p.q[i] * 0.1f), p.gain[i], ref[k].g, ref[k].c, ref[k].d); k++; }
    State st{};
    int16_t blk[128];
    float maxErr = 0;
    srand(7);
    for (int b = 0; b < 4; b++)
    {
        float want[128];
        for (int j = 0; j < 128; j++)
        {
            blk[j] = (int16_t)((rand() % 16000) - 8000);
            float x = blk[j] / 32767.0f;
            for (int i = 0; i < 2; i++) x = rmSample(ref[i], x);
            want[j] = x * 32767.0f;
        }
        process(*c, st, blk, 128);
        for (int j = 0; j < 128; j++) { const float e = fabsf(blk[j] - want[j]); if (e > maxErr) maxErr = e; }
    }
    printf("max error vs Sample Editor band math: %.2f LSB\n", maxErr);
    ok(maxErr <= 3.0f, "folded biquad matches the Sample Editor band within 3 LSB (truncating store)");
    // 3 DC gain of a bell is unity (a 1 kHz bell leaves DC alone), boost at the centre frequency is gain
    Params bell = kDefault; bell.gain[1] = 12; bell.freq[1] = 1000; setParams(3, bell);
    State s3{}; int16_t dc[128]; float last = 0;
    for (int b = 0; b < 64; b++) { for (int j = 0; j < 128; j++) dc[j] = 8000; process(*coefsFor(3), s3, dc, 128); last = dc[127]; }
    ok(fabsf(last - 8000) < 40, "bell leaves DC at unity");
    State s4{}; float peak = 0;
    for (int b = 0; b < 64; b++)
    {
        for (int j = 0; j < 128; j++) dc[j] = (int16_t)(4000.0f * sinf(2.0f * 3.14159265f * 1000.0f * (b * 128 + j) / 44117.647f));
        process(*coefsFor(3), s4, dc, 128);
        if (b > 32) for (int j = 0; j < 128; j++) if (fabsf((float)dc[j]) > peak) peak = fabsf((float)dc[j]);
    }
    printf("+12 dB bell at 1 kHz: peak %.0f of 4000 in (gain %.2f)\n", peak, peak / 4000.0f);
    ok(peak > 3.6f * 4000 && peak < 4.2f * 4000, "+12 dB bell boosts its centre by the Sample Editor gain 4");
    // 4 saturation: a hot boost clips to int16, never wraps
    for (int j = 0; j < 128; j++) dc[j] = (j & 1) ? 32000 : -32000;
    Params hot = kDefault; hot.gain[2] = 12; hot.freq[2] = 12000; hot.q[2] = 5; setParams(4, hot);
    State s5{}; process(*coefsFor(4), s5, dc, 128);
    bool sat = true; for (int j = 8; j < 128; j++) sat = sat && (((j & 1) && dc[j] > 0) || (!(j & 1) && dc[j] < 0));
    ok(sat, "hot boost saturates without wrap");
    // 5 clamps
    Params wild = { { 40, -40, 0 }, { 1, 60000, 500 }, { 0, 255, 10 }, { kBell, kBell, 99 } };
    clampParams(wild);
    ok(wild.gain[0] == 12 && wild.gain[1] == -12 && wild.freq[0] == 20 && wild.freq[1] == 20000 && wild.q[0] == 1 && wild.q[1] == 100 && wild.type[2] == kBell, "clamps");
    // 5b the cap: three bands with a gain keep the first two, the third goes flat, in setParams and in clampParams
    Params three = kDefault; three.gain[0] = 3; three.gain[1] = -3; three.gain[2] = 6;
    setParams(5, three);
    ok(g_params[5].gain[0] == 3 && g_params[5].gain[1] == -3 && g_params[5].gain[2] == 0, "cap: the third band is flattened");
    ok(coefsFor(5) && coefsFor(5)->n == kMaxActive && activeBands(g_params[5]) == 2, "cap: 2 active bands run");
    Params two = kDefault; two.gain[1] = 5; two.gain[2] = -5;
    setParams(5, two);
    ok(g_params[5].gain[1] == 5 && g_params[5].gain[2] == -5, "cap: two bands in any slots are kept");
    ok(activeBands(kDefault) == 0, "default has no active band");
    // 5c a Low cut, Band pass, High cut or All pass band is on at 0 dB and counts against the cap, a shelf at 0 dB is off
    Params cut = kDefault; cut.type[0] = kLowCut; cut.gain[1] = 4; cut.gain[2] = 4;
    ok(activeBands(cut) == 3, "a Low cut at 0 dB is on");
    setParams(6, cut);
    ok(g_params[6].type[0] == kLowCut && g_params[6].gain[1] == 4 && g_params[6].gain[2] == 0 && activeBands(g_params[6]) == kMaxActive, "cap counts the cut band");
    Params shelf = kDefault; shelf.type[0] = kLowShelf; shelf.type[2] = kHighShelf;
    ok(activeBands(shelf) == 0, "shelves at 0 dB are off");

    // 5c2 DECISION 2026-12-11: Low cut, Band pass, High cut and All pass have no gain, the band GAIN value is ignored (not the M8 flat +6 dB).
    // The coefficients are bit identical at -12, 0 and +12 dB, and so is the output of a whole design() with the gain set
    {
        const uint8_t gainless[4] = { kLowCut, kBandPass, kHighCut, kAllPass };
        const char* gn[4] = { "Low cut", "Band pass", "High cut", "All pass" };
        const float gains[3] = { -12.0f, 0.0f, 12.0f };
        for (int t = 0; t < 4; t++)
        {
            Band ref;
            designBand(gainless[t], 1000, 0.7f, 0.0f, ref);
            bool same = true;
            for (int g = 0; g < 3; g++)
            {
                Band b;
                designBand(gainless[t], 1000, 0.7f, gains[g], b);
                same = same && memcmp(&b, &ref, sizeof b) == 0;
            }
            Params a = kDefault, b2 = kDefault;
            a.type[0] = b2.type[0] = gainless[t];
            a.freq[0] = b2.freq[0] = 800;
            b2.gain[0] = (t & 1) ? -12 : 12;
            Coefs ca, cb;
            design(a, ca);
            design(b2, cb);
            same = same && ca.n == 1 && cb.n == 1 && memcmp(&ca.band[0], &cb.band[0], sizeof(Band)) == 0;
            char what[96];
            snprintf(what, sizeof what, "%s ignores the band gain (bit identical coefficients)", gn[t]);
            ok(same, what);
        }
    }

    // 5d the 7 band types: the level of a sine at 5 frequencies (RMS out / RMS in) against the RBJ cookbook response in double, centre 1 kHz,
    // Q 0.7, +6 dB on the shelves. Bell is the Sample Editor band (checked above), here only its DC and centre. All pass is flat at every frequency
    {
        const double fs = 44117.64706;
        const int fr[5] = { 125, 500, 1000, 2000, 8000 };
        const char* names[kTypes] = { "LOWCUT", "LOWSHELF", "BELL", "BANDPASS", "HI.SHELF", "HI.CUT", "ALLPASS" };
        for (int ty = 0; ty < kTypes; ty++)
        {
            Params tp = kDefault;
            tp.type[0] = uint8_t(ty); tp.freq[0] = 1000; tp.q[0] = 7; tp.gain[0] = (ty == kBell || ty == kLowShelf || ty == kHighShelf) ? 6 : 0;
            setParams(7, tp);
            const Coefs* tc = coefsFor(7);
            ok(tc && tc->n == 1, names[ty]);
            if (!tc) continue;
            double worst = 0;
            for (int k = 0; k < 5; k++)
            {
                // the reference: |H| of the RBJ biquad in double
                const double w0 = 2 * M_PI * 1000 / fs, cw = cos(w0), sw = sin(w0), al = sw / (2 * 0.7), A = pow(10.0, 6 / 40.0);
                double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
                switch (ty)
                {
                    case kLowCut: b0 = (1 + cw) / 2, b1 = -(1 + cw), b2 = b0, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al; break;
                    case kHighCut: b0 = (1 - cw) / 2, b1 = 1 - cw, b2 = b0, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al; break;
                    case kBandPass: b0 = al, b1 = 0, b2 = -al, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al; break;
                    case kAllPass: b0 = 1 - al, b1 = -2 * cw, b2 = 1 + al, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al; break;
                    case kLowShelf:
                        b0 = A * ((A + 1) - (A - 1) * cw + 2 * sqrt(A) * al), b1 = 2 * A * ((A - 1) - (A + 1) * cw), b2 = A * ((A + 1) - (A - 1) * cw - 2 * sqrt(A) * al);
                        a0 = (A + 1) + (A - 1) * cw + 2 * sqrt(A) * al, a1 = -2 * ((A - 1) + (A + 1) * cw), a2 = (A + 1) + (A - 1) * cw - 2 * sqrt(A) * al; break;
                    case kHighShelf:
                        b0 = A * ((A + 1) + (A - 1) * cw + 2 * sqrt(A) * al), b1 = -2 * A * ((A - 1) + (A + 1) * cw), b2 = A * ((A + 1) + (A - 1) * cw - 2 * sqrt(A) * al);
                        a0 = (A + 1) - (A - 1) * cw + 2 * sqrt(A) * al, a1 = 2 * ((A - 1) - (A + 1) * cw), a2 = (A + 1) - (A - 1) * cw - 2 * sqrt(A) * al; break;
                    default: break;
                }
                const double w = 2 * M_PI * fr[k] / fs;
                const double nr = b0 + b1 * cos(w) + b2 * cos(2 * w), ni = -(b1 * sin(w) + b2 * sin(2 * w));
                const double dr = a0 + a1 * cos(w) + a2 * cos(2 * w), di = -(a1 * sin(w) + a2 * sin(2 * w));
                double want = 20 * log10(sqrt((nr * nr + ni * ni) / (dr * dr + di * di)));
                if (ty == kBell) want = (k == 2) ? 20 * log10(1 + 6 * 3 / 12.0) : 1e9;   // the Sample Editor gain at the centre, the skirts are its own shape
                State ts{};
                double ein = 0, eout = 0;
                int16_t tb[128];
                for (int b = 0; b < 96; b++)
                {
                    for (int j = 0; j < 128; j++) tb[j] = (int16_t)lrint(8000.0 * sin(2 * M_PI * fr[k] * (b * 128 + j) / fs));
                    int16_t in[128];
                    for (int j = 0; j < 128; j++) in[j] = tb[j];
                    process(*tc, ts, tb, 128);
                    if (b >= 64)
                        for (int j = 0; j < 128; j++) { ein += double(in[j]) * in[j]; eout += double(tb[j]) * tb[j]; }
                }
                const double got = 10 * log10(eout / ein);
                if (want < 1e8)
                {
                    const double err = fabs(got - want);
                    if (err > worst) worst = err;
                }
                if (ty == kAllPass && fabs(got) > worst) worst = fabs(got);   // flat
            }
            char what[128];
            snprintf(what, sizeof(what), "%s level within 0.25 dB of RBJ at 5 frequencies (worst %.3f dB)", names[ty], worst);
            printf("%s\n", what);
            ok(worst < 0.25, what);
        }
    }
    // 6 linked stereo pair: the follower voice uses the leader track
    refreshSources(0x2);   // tracks 3+4 linked (0 based 2+3)
    ok(g_src[3] == 2 && g_src[2] == 2 && g_src[1] == 1, "follower voice reads the leader EQ");
    ok(coefsFor(3) == coefsFor(2), "same coefficients on both voices of a pair");
    refreshSources(0);
    ok(g_src[3] == 3, "unlinked again");
    // 7 double buffer: a redesign flips the live half
    const uint8_t before = g_track[2].live; setParams(2, p);
    ok(g_track[2].live != before, "redesign flips the live half");
    printf("%s %d/%d\n", fails ? "RED" : "GREEN", checks - fails, checks);
    return fails ? 1 : 0;
}
