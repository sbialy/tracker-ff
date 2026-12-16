// m8g-modfx host test of the ModFX DSP (core/libs/Audio/modfx_core.h), run by modfx_sim.sh. Checks per type: no send = the dry blocks
// untouched and process() idle, a 440 Hz send gives a non zero bounded return, the return rings out and the core goes idle again (the
// line is zeroed for the next send), a type change starts clean. Prints the host ns per block as a rough figure (not the device cost).
#include "modfx_core.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

static int16_t lineBuf[ModFxCore::kLine];

int main()
{
    int bad = 0;
    const char* names[] = { "chorus", "phaser", "flanger", "comb" };
    for (int t = 0; t < ModFxCore::kTypes; t++)
    {
        for (int i = 0; i < ModFxCore::kLine; i++) lineBuf[i] = int16_t(12345 + i); // garbage as an SDRAM after power on
        ModFxCore c;
        c.init(lineBuf);
        c.setType(uint8_t(t));
        int16_t in[128], l[128], r[128], l0[128];
        for (int i = 0; i < 128; i++) l0[i] = int16_t(1000 * std::sin(i * 0.1));
        // 1. no send, idle: untouched
        std::memcpy(l, l0, sizeof l); std::memcpy(r, l0, sizeof r);
        if (c.process(nullptr, l, r, 128) || std::memcmp(l, l0, sizeof l) != 0 || std::memcmp(r, l0, sizeof r) != 0) { std::printf("%s: idle block changed\n", names[t]); bad++; }
        // 2. 1 s of 440 Hz send on silent dry blocks
        double energy = 0; int peak = 0; long n = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 344; b++)
        {
            for (int i = 0; i < 128; i++) { in[i] = int16_t(8000 * std::sin(2 * M_PI * 440 * double(n + i) / 44100.0)); l[i] = r[i] = 0; }
            n += 128;
            if (!c.process(in, l, r, 128)) { std::printf("%s: send block idle\n", names[t]); bad++; break; }
            for (int i = 0; i < 128; i++) { energy += double(l[i]) * l[i]; peak = std::max(peak, std::abs(int(l[i]))); }
        }
        auto t1 = std::chrono::steady_clock::now();
        const double rms = std::sqrt(energy / (344.0 * 128));
        if (rms < 500 || peak >= 32767) { std::printf("%s: return rms %.0f peak %d out of range\n", names[t], rms, peak); bad++; }
        // 3. the tail rings out and the core goes idle within kTailBlocks
        int blocks = 0;
        while (blocks < ModFxCore::kTailBlocks + 2) { for (int i = 0; i < 128; i++) l[i] = r[i] = 0; if (!c.process(nullptr, l, r, 128)) break; blocks++; }
        if (c.active() || blocks >= ModFxCore::kTailBlocks + 2) { std::printf("%s: tail never ends\n", names[t]); bad++; }
        // the last tail block is near silence
        int last = 0; for (int i = 0; i < 128; i++) last = std::max(last, std::abs(int(l[i])));
        if (last > 64) { std::printf("%s: tail end peak %d\n", names[t], last); bad++; }
        // 4. the next send starts from a zeroed line: the first sample of a zero send is 0
        for (int i = 0; i < 128; i++) { in[i] = 0; l[i] = r[i] = 0; }
        c.process(in, l, r, 128);
        for (int i = 0; i < 128; i++) if (l[i] != 0 || r[i] != 0) { std::printf("%s: line not clean after the tail\n", names[t]); bad++; break; }
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / 344.0;
        std::printf("%s: rms %.0f peak %d, tail %d blocks, host %.0f ns a block\n", names[t], rms, peak, blocks, ns);
    }
    std::printf("modfx_test: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
