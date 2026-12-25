// Feeds a Spectra plugin test signals and prints its display parameters, to check the live display data moves sensibly.
// build: g++ -std=c++17 -O2 -DPLUGIN_CPP='"…/SpectraShape.cpp"' -I framework -I src vis_test.cpp
#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(C) using TestPluginClass = C;
#include PLUGIN_CPP

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

static VstIntPtr hostCb(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float) { return op == 1 ? 2400 : 0; }

int main()
{
    std::unique_ptr<TestPluginClass> p(new TestPluginClass());
    mpc::detail::createEffect(p.get(), &hostCb);
    p->internalSetSampleRate(44100.0);
    p->internalSetBlockSize(256);
    p->internalResume();
    int first = -1;
    for (int i = 0; i < p->numParams(); ++i) if (p->param(i).id.rfind("vis_", 0) == 0) { first = i; break; }
    if (first < 0) { std::printf("no display parameters\n"); return 1; }
    const int nVis = p->numParams() - first;
    // full dry/wet so the spectrum reflects the signal we feed
    std::vector<float> L(256), R(256);
    float* io[2] = { L.data(), R.data() };
    auto run = [&](const char* label, auto gen, double seconds)
    {
        const int blocks = (int)(seconds * 44100 / 256);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 256; ++i) { float l, r; gen(l, r); L[(size_t)i] = l; R[(size_t)i] = r; }
            p->internalProcess(io, io, 256);
        }
        std::printf("%-22s", label);
        for (int k = 0; k < nVis; ++k)
        {
            const float v = p->getNormalised(first + k);
            if (k == 24) std::printf(" |");
            std::printf(" %c", " .:-=+*#%@"[std::min(9, (int)(v * 10))]);
        }
        std::printf("   out %.2f %.2f%s\n", p->getNormalised(first + 24), p->getNormalised(first + 25),
                    nVis > 26 ? (" sweep " + std::to_string(p->getNormalised(first + 26))).c_str() : "");
    };
    unsigned seed = 1;
    if (std::getenv("DUMP"))   // a bar of a little synth chord over noise and kick, then print the display values
    {
        double t = 0, ph1 = 0, ph2 = 0, ph3 = 0, ph4 = 0;
        unsigned sd = 7;
        auto nz = [&]() { sd = sd * 1664525u + 1013904223u; return ((sd >> 8) / 8388608.0f - 1.0f); };
        const int blocks = (int)(std::atof(std::getenv("DUMP")) * 44100 / 256);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 256; ++i)
            {
                const double beat = std::fmod(t * 2.0, 1.0);
                const float kick = (float)(std::exp(-beat * 18) * std::sin(2 * M_PI * (50 + 90 * std::exp(-beat * 30)) * beat * 0.5));
                const float hat = nz() * (float)std::exp(-std::fmod(t * 4.0, 1.0) * 40) * 0.25f;
                const float chord = 0.12f * (float)(std::sin(ph1) + std::sin(ph2) + std::sin(ph3) + 0.5 * std::sin(ph4));
                ph1 += 2 * M_PI * 220 / 44100; ph2 += 2 * M_PI * 277.2 / 44100; ph3 += 2 * M_PI * 329.6 / 44100; ph4 += 2 * M_PI * 1760 / 44100;
                L[(size_t)i] = R[(size_t)i] = 0.6f * kick + hat + chord + 0.01f * nz();
                t += 1.0 / 44100;
            }
            p->internalProcess(io, io, 256);
        }
        for (int k = 0; k < nVis; ++k) std::printf("%s%s=%.3f", k ? "," : "", p->param(first + k).name.c_str(), p->getNormalised(first + k));
        std::printf("\n");
        return 0;
    }
    auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) / 8388608.0f - 1.0f); };
    double ph = 0;
    run("silence", [&](float& l, float& r) { l = r = 0; }, 1.0);
    run("sine 100 Hz -6 dB", [&](float& l, float& r) { l = r = 0.5f * (float)std::sin(ph); ph += 2 * M_PI * 100 / 44100; }, 1.0);
    run("sine 1 kHz -6 dB", [&](float& l, float& r) { l = r = 0.5f * (float)std::sin(ph); ph += 2 * M_PI * 1000 / 44100; }, 1.0);
    run("sine 8 kHz -6 dB", [&](float& l, float& r) { l = r = 0.5f * (float)std::sin(ph); ph += 2 * M_PI * 8000 / 44100; }, 1.0);
    float b0 = 0, b1 = 0, b2 = 0;
    run("pink noise", [&](float& l, float& r) {
        const float w = noise();
        b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
        l = r = 0.15f * (b0 + b1 + b2 + w * 0.1848f); }, 2.0);
    run("silence again 0.5 s", [&](float& l, float& r) { l = r = 0; }, 0.5);
    run("silence again 2 s", [&](float& l, float& r) { l = r = 0; }, 1.5);
    run("left only 1 kHz", [&](float& l, float& r) { l = 0.5f * (float)std::sin(ph); r = 0; ph += 2 * M_PI * 1000 / 44100; }, 1.0);
    return 0;
}
