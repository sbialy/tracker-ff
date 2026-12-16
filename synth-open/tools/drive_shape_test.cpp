// Host test of the Drive mode shapers (core/libs/Audio/drive_shape.h, the very code of the firmware) and of the stock Clip curve they sit
// beside: bounded, the small signal gain 3 of Clip in every mode, the sine against libm, the fold as a triangle, the wrap as a 16 bit
// overflow. NOT firmware. Usage: drive_sim.sh (builds and runs this). Prints "ok" / "FAIL", exit 1 on a failure.
#include "../../core/libs/Audio/drive_shape.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

static int g_bad = 0, g_ok = 0;
static void check(bool c, const char* what)
{
    if (c) { g_ok++; printf("ok    %s\n", what); }
    else { g_bad++; printf("FAIL  %s\n", what); }
}

int main()
{
    // the largest v the engine can build: 32768 * (overdrive 100 * 8 + 128) / 256 * 3
    const int32_t vmax = 32768 * (100 * 8 + 128) / 256 * 3;
    // ---- sine
    double maxErr = 0;
    bool inRange = true;
    for (int32_t v = -vmax; v <= vmax; v += 7)
    {
        const double ref = 32767.0 * std::sin(double(v) / 32767.0);
        const int16_t y = driveshape::sine(v);
        maxErr = std::fmax(maxErr, std::fabs(double(y) - ref));
        inRange = inRange && y >= -32768 && y <= 32767;
    }
    printf("info  sine max error %.1f of 32767 (%.3f %%)\n", maxErr, maxErr / 327.67);
    check(maxErr < 50.0, "Sin follows sin(v / 32767) within 0.15 % of full scale over the whole drive range");
    check(inRange, "Sin stays inside 16 bit");
    check(driveshape::sine(0) == 0 && driveshape::sine(-1) <= 0 && driveshape::sine(1) >= 0, "Sin is 0 at 0 and odd around it");
    bool odd = true;
    for (int32_t v = 1; v < vmax; v += 11) odd = odd && std::abs(driveshape::sine(v) + driveshape::sine(-v)) <= 8;
    check(odd, "Sin is odd (|f(v) + f(-v)| <= 8)");
    check(driveshape::sine(51471) >= 32700, "Sin peaks at full scale at v = pi / 2 x 32767");
    // ---- small signal: 3x like Clip
    bool small = true;
    for (int32_t v = -3000; v <= 3000; v++)
    {
        small = small && driveshape::fold(v) == v && driveshape::wrap(v) == v;
        small = small && std::abs(int(driveshape::sine(v)) - v) <= 4 + std::abs(v) / 60;   // the parabola's slope at 0 is 3.1 for sin's pi 3.14... 1.3 %, plus x^3 / 6
    }
    check(small, "below full scale Fold and Wrap are the identity on v (3x the input like Clip), Sin within its curvature");
    // ---- fold
    bool foldOk = true, foldStep = true;
    for (int32_t v = -vmax; v <= vmax; v++)
    {
        const int16_t y = driveshape::fold(v);
        foldOk = foldOk && y >= -32768 && y <= 32767;
        const int16_t y2 = driveshape::fold(v + 1);
        foldStep = foldStep && std::abs(int(y2) - int(y)) <= 1;
    }
    check(foldOk, "Fold stays inside 16 bit");
    check(foldStep, "Fold is continuous: one step of v moves the output by at most 1");
    check(driveshape::fold(32767) == 32767 && driveshape::fold(32768) == 32767 && driveshape::fold(65535) == 0 && driveshape::fold(65536) == -1 &&
            driveshape::fold(98304) == -32768 && driveshape::fold(98305) == -32767 && driveshape::fold(131072) == 0,
          "Fold turns round at +-full scale (32768 -> 32767, 65535 -> 0, 98304 -> -32768, 98305 -> -32767, 131072 -> 0)");
    // ---- wrap
    bool wrapOk = true;
    for (int32_t v = -vmax; v <= vmax; v++) wrapOk = wrapOk && driveshape::wrap(v) == (int16_t)(((v % 65536) + 65536) % 65536);
    check(wrapOk, "Wrap is v modulo 65536 in two's complement");
    check(driveshape::wrap(32767) == 32767 && driveshape::wrap(32768) == -32768 && driveshape::wrap(65536) == 0 && driveshape::wrap(-32769) == 32767,
          "Wrap past full scale comes back at the other end");
    // ---- the stock Clip curve (a copy of filter_variable.cpp update_overdrive, for the bound only, the output identity is the ui_shot test)
    bool clipOk = true;
    for (int32_t in_val = -vmax / 3; in_val <= vmax / 3; in_val++)
    {
        const int32_t in_abs = in_val >= 0 ? in_val : -in_val;
        const int32_t in_sign = in_val >= 0 ? INT16_MAX : INT16_MIN;
        int16_t out_val;
        if (in_abs > (int32_t)INT16_MAX / 2) out_val = in_sign;
        else if (in_abs > INT16_MAX / 4)
        {
            int32_t temp = 2 * (int32_t)INT16_MAX - 4 * (int32_t)in_abs;
            out_val = (4 * (int32_t)INT16_MAX - temp * temp / 0x8000) / 4;
            if (in_sign < 0) out_val = -out_val;
        }
        else out_val = 3 * in_val;
        clipOk = clipOk && std::abs(int(out_val)) <= 32768;
        if (in_abs <= 3000) clipOk = clipOk && out_val == driveshape::wrap(3 * in_val) && out_val == driveshape::fold(3 * in_val);
    }
    check(clipOk, "Clip is bounded and equals the 3x input of the other three below the knee");
    // ---- host timing (E for the MK66, not a figure of it)
    volatile int sink = 0;
    const int N = 20000000;
    for (int m = 1; m <= 3; m++)
    {
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < N; i++)
        {
            const int32_t v = (i * 7919) % (2 * vmax) - vmax;
            sink = sink + (m == 1 ? driveshape::sine(v) : (m == 2 ? driveshape::fold(v) : driveshape::wrap(v)));
        }
        auto t1 = std::chrono::steady_clock::now();
        printf("time  mode %d: %.2f ns per sample on the host\n", m, std::chrono::duration<double, std::nano>(t1 - t0).count() / N);
    }
    printf("RESULT: %s (%d ok, %d failed)\n", g_bad ? "RED" : "GREEN", g_ok, g_bad);
    return g_bad ? 1 : 0;
}
