// Spectra Verb - spectral reverb / freeze for MPC standalone. By ECHOSCAPE.
// SPDX-License-Identifier: MIT
//
// The reverb lives in the frequency domain: every frequency bin keeps a decaying energy store that
// the input feeds; the stores are resynthesised with drifting, diffuse phases. That gives smooth,
// metallic-free tails that can be frozen, shimmered and shaped per frequency.
//   Decay    tail length (0.3 - 30 s, -60 dB)
//   Damp     high frequencies decay faster (darker tails)
//   Bloom    the tail swells in instead of starting at full level (0 - 2 s)
//   Shimmer  part of the tail is fed back shifted by Interval: climbing, glassy tails
//   Interval +12, +7, +5, +19, -12 semitones
//   Freeze   holds the current tail forever (input ignored); great for pads and transitions
//   Tone     tilts the tail darker / brighter
//   Width    0 = mono tail, 100 = fully decorrelated left/right
//   Duck     pushes the tail down while the input is loud (clear vocals, breathing pads)
//   Low Cut  removes low end from the tail
//   Mix      dry/wet (dry delayed to match the 1024-sample latency)

#include "mpc_plugin.h"
#include "dsp/math.h"
#include <cstdio>
#include "Spectral.h"
#include "SpectraVis.h"

#include <cmath>
#include <vector>

namespace {
constexpr int kN = 1024, kHop = 256, kBins = kN / 2 + 1;
constexpr float kSR = 44100.0f;
enum P { pOutput = 0, pDecay, pDamp, pBloom, pShimmer, pInterval, pFreeze, pTone, pWidth, pDuck, pLowCut, pMix, kNumP };
constexpr float kIntervals[] = { 12.0f, 7.0f, 5.0f, 19.0f, -12.0f };
}

class SpectraVerb : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Spectra Verb"; i.vendor = "ECHOSCAPE";
        i.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        i.version = 1200; i.isInstrument = false; i.numInputs = 2; i.numOutputs = 2;
        i.latencySamples = kN;
        i.tailSamples = (int)(kSR * 30);
        return i;
    }

    SpectraVerb() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam ("output",   "Output",   -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(logParam   ("decay",    "Decay",    0.3f, 30.0f, 3.5f, "s", 1));
        addParam(floatParam ("damp",     "Damp",     0.0f, 100.0f, 35.0f, "%", 0));
        addParam(floatParam ("bloom",    "Bloom",    0.0f, 100.0f, 15.0f, "%", 0));
        addParam(floatParam ("shimmer",  "Shimmer",  0.0f, 100.0f, 0.0f, "%", 0));
        addParam(choiceParam("interval", "Interval", { "+12", "+7", "+5", "+19", "-12" }, 0));
        addParam(boolParam  ("freeze",   "Freeze",   false));
        addParam(floatParam ("tone",     "Tone",     -100.0f, 100.0f, 0.0f, "", 0));
        addParam(floatParam ("width",    "Width",    0.0f, 100.0f, 80.0f, "%", 0));
        addParam(floatParam ("duck",     "Duck",     0.0f, 100.0f, 0.0f, "%", 0));
        addParam(logParam   ("lowcut",   "Low Cut",  20.0f, 2000.0f, 150.0f, "Hz", 0));
        addParam(floatParam ("mix",      "Mix",      0.0f, 100.0f, 35.0f, "%", 0));
        // read-only display data (live spectrum + output peaks): written by the plugin, shown on the MPC screen
        for (int b = 0; b < spectra::Vis::kNumOut; ++b)
        {
            char id[16], nm[16];
            if (b < spectra::Vis::kBands) { std::snprintf(id, sizeof(id), "vis_b%02d", b); std::snprintf(nm, sizeof(nm), "Vis %02d", b + 1); }
            else { std::snprintf(id, sizeof(id), b == spectra::Vis::kBands ? "vis_outl" : "vis_outr"); std::snprintf(nm, sizeof(nm), b == spectra::Vis::kBands ? "Out L" : "Out R"); }
            mpc::Param p = mpc::floatParam(id, nm, 0.0f, 1.0f, 0.0f, "", 2);
            p.automatable = false;
            addParam(p);
        }

        // Output Decay Damp Bloom Shimmer Interval Freeze Tone Width Duck LowCut Mix
        addProgram("Spectral Hall",   { 0, 3.5f, 35, 15, 0, 0, 0, 0, 80, 0, 150, 35 });
        addProgram("Slushwave Cloud", { 0, 12.0f, 45, 60, 10, 0, 0, -20, 100, 0, 200, 50 });
        addProgram("Shimmer Heaven",  { 0, 9.0f, 25, 40, 55, 0, 0, 25, 100, 0, 300, 45 });
        addProgram("Plugg Air",       { 0, 2.5f, 20, 10, 0, 0, 0, 40, 90, 50, 350, 30 });
        addProgram("Vocal Duck Wash", { 0, 5.0f, 40, 25, 0, 0, 0, 10, 90, 75, 250, 40 });
        addProgram("Dark Wash",       { -2.8f, 8.0f, 80, 50, 0, 0, 0, -60, 70, 0, 120, 45 });
        addProgram("Fifth Shimmer",   { 0, 7.0f, 30, 35, 40, 1, 0, 15, 100, 0, 250, 40 });
        addProgram("Freeze Pad",      { 3.5f, 30.0f, 30, 30, 0, 0, 1, 0, 100, 0, 150, 70 });
    }

    void prepare(double, int) override
    {
        vis_.prepare(kSR); visEvery_ = (int)(kSR / 30.0f);
        for (int c = 0; c < 2; ++c)
        {
            stft_[c].prepare(kN, 4);
            for (auto* v : { &store_[c], &bloom_[c], &ph_[c], &tmp_[c], &mag_[c] }) v->assign(kBins, 0.0f);
            rng_[c].s = 0x1234567u + 77u * (uint32_t)c;
        }
        binFreq_.resize(kBins);
        for (int k = 0; k < kBins; ++k) binFreq_[(size_t)k] = (float)k * kSR / kN;
        dryL_.assign((size_t)kN, 0.0f); dryR_.assign((size_t)kN, 0.0f);
        smooth_ = mpc::dsp::onePoleCoeff(20.0f, kSR);
        envCoef_ = mpc::dsp::onePoleCoeff(80.0f, kSR);
        decayG_.assign(kBins, 0.0f); injG_.assign(kBins, 0.0f); toneG_.assign(kBins, 1.0f);
        lastDecay_ = lastDamp_ = lastTone_ = lastLow_ = -1.0f;
    }

    void reset() override
    {
        vis_.reset(); visCount_ = 0;
        for (int c = 0; c < 2; ++c)
        {
            stft_[c].reset();
            std::fill(store_[c].begin(), store_[c].end(), 0.0f);
            std::fill(bloom_[c].begin(), bloom_[c].end(), 0.0f);
        }
        std::fill(dryL_.begin(), dryL_.end(), 0.0f); std::fill(dryR_.begin(), dryR_.end(), 0.0f);
        dryPos_ = 0; env_ = 0.0f;
        mix_ = get(pMix) * 0.01f; outG_ = mpc::dsp::dbToGain(get(pOutput));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        updateTables();
        freeze_ = getBool(pFreeze);
        shimmer_ = get(pShimmer) * 0.01f;
        shimRatio_ = std::exp2(kIntervals[mpc::clamp(getInt(pInterval), 0, 4)] / 12.0f);
        width_ = get(pWidth) * 0.01f;
        const float bloomSec = 2.0f * std::pow(get(pBloom) * 0.01f, 1.5f);
        bloomCoef_ = bloomSec < 0.01f ? 1.0f : 1.0f - std::exp(-(float)kHop / (bloomSec * kSR));
        const float duck = get(pDuck) * 0.01f;
        const float mixT = get(pMix) * 0.01f, outT = mpc::dsp::dbToGain(get(pOutput));

        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* oL = ctx.outputs[0];
        float* oR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        auto fL = [this](float* re, float* im) { frame(0, re, im); };
        auto fR = [this](float* re, float* im) { frame(1, re, im); };
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float xl = inL[i], xr = inR[i];
            float wl = stft_[0].tick(xl, fL), wr = stft_[1].tick(xr, fR);
            const float dl = dryL_[(size_t)dryPos_], dr = dryR_[(size_t)dryPos_];
            dryL_[(size_t)dryPos_] = xl; dryR_[(size_t)dryPos_] = xr;
            if (++dryPos_ >= kN) dryPos_ = 0;
            // duck the tail with the (latency-aligned) dry level
            const float lvl = std::fmax(std::fabs(dl), std::fabs(dr));
            env_ += (lvl > env_ ? 0.02f : envCoef_ * 0.05f) * (lvl - env_);
            const float dg = 1.0f - duck * std::fmin(1.0f, env_ * 3.0f) * 0.9f;
            wl *= dg; wr *= dg;
            mix_ += smooth_ * (mixT - mix_); outG_ += smooth_ * (outT - outG_);
            // wet is added on top of the dry (reverb-style mix: dry fades only above 50%)
            const float dryG = std::fmin(1.0f, 2.0f * (1.0f - mix_)), wetG = std::fmin(1.0f, 2.0f * mix_);
            oL[i] = mpc::dsp::softClip((dl * dryG + wl * wetG) * outG_);
            oR[i] = mpc::dsp::softClip((dr * dryG + wr * wetG) * outG_);
            vis_.push(oL[i], oR[i]);
        }
        visCount_ += ctx.numFrames;
        if (visCount_ >= visEvery_)
        {
            visCount_ = 0;
            for (int b = 0; b < spectra::Vis::kNumOut; ++b) setNormalised(kNumP + b, vis_.out[b]);
        }
    }

private:
    spectra::Vis vis_;
    int visCount_ = 0, visEvery_ = 1470;
    void updateTables()
    {
        const float decay = get(pDecay), damp = get(pDamp) * 0.01f, tone = get(pTone) * 0.01f, low = get(pLowCut);
        if (decay != lastDecay_ || damp != lastDamp_)
        {
            for (int k = 0; k < kBins; ++k)
            {
                const float rel = std::sqrt((float)k / (float)(kBins - 1));
                const float t = decay * (1.0f - 0.85f * damp * rel);
                decayG_[(size_t)k] = std::pow(10.0f, -3.0f * (float)kHop / (t * kSR));   // -60 dB in t seconds
                injG_[(size_t)k] = std::pow(1.0f - decayG_[(size_t)k], 0.8f) * 0.6f;     // input feed: sustained input ~ unity, any decay
            }
            lastDecay_ = decay; lastDamp_ = damp;
        }
        if (tone != lastTone_ || low != lastLow_)
        {
            for (int k = 0; k < kBins; ++k)
            {
                const float f = std::fmax(binFreq_[(size_t)k], 1.0f);
                float g = std::pow(10.0f, tone * 6.0f * std::log2(f / 1000.0f) / 20.0f);   // +-6 dB/oct
                if (f < low) g *= std::pow(f / low, 4.0f);
                toneG_[(size_t)k] = g;
            }
            lastTone_ = tone; lastLow_ = low;
        }
    }

    void frame(int c, float* re, float* im)
    {
        float* st = store_[c].data(); float* bl = bloom_[c].data(); float* ph = ph_[c].data();
        float* tmp = tmp_[c].data(); float* mag = mag_[c].data();
        rngShared_.s = rngSharedFrame_;   // both channels draw the same "shared" jitter this frame
        for (int k = 0; k < kBins; ++k) mag[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]);

        if (!freeze_)
        {
            // shimmer source: the store shifted by the interval
            if (shimmer_ > 0.0f)
            {
                std::fill(tmp, tmp + kBins, 0.0f);
                for (int k = 1; k < kBins; ++k)
                {
                    const int j = (int)std::lrint((float)k * shimRatio_);
                    if (j > 0 && j < kBins) tmp[j] = std::fmax(tmp[j], st[k]);
                }
            }
            const float sh = shimmer_ * 0.35f;
            for (int k = 0; k < kBins; ++k)
            {
                const float g = decayG_[(size_t)k];
                // energy-ish injection: long tails don't explode, short ones aren't too quiet
                const float inj = injG_[(size_t)k];
                float s = st[k] * g;
                if (sh > 0.0f) s = s * (1.0f - sh) + tmp[k] * g * sh;
                st[k] = s + mag[k] * inj;
            }
        }

        // bloom: the audible tail follows the store with a swell
        for (int k = 0; k < kBins; ++k) bl[k] += bloomCoef_ * (st[k] - bl[k]);

        // resynthesise with drifting, partly random phases (decorrelated per channel by Width)
        const float binW = spectra::kTwoPi * (float)kHop / (float)kN;
        for (int k = 0; k < kBins; ++k)
        {
            float jit = (rngShared_.uni() - 0.5f);
            if (c == 1) jit = jit * (1.0f - width_) + (rng_[1].uni() - 0.5f) * width_;
            else        jit = jit * (1.0f - width_) + (rng_[0].uni() - 0.5f) * width_;
            ph[k] = spectra::princarg(ph[k] + binW * (float)k + jit * spectra::kPi * 1.2f);
            float s, co; spectra::fastSinCos(ph[k], s, co);
            const float m = bl[k] * toneG_[(size_t)k];
            re[k] = m * co; im[k] = m * s;
        }
        re[0] = im[0] = 0.0f;
        if (c == 1) rngSharedFrame_ = rngSharedFrame_ * 1664525u + 1013904223u;   // next frame
    }

    static constexpr char kUid[5] = "EQ8Z";
    spectra::Stft stft_[2];
    std::vector<float> store_[2], bloom_[2], ph_[2], tmp_[2], mag_[2], binFreq_, decayG_, injG_, toneG_, dryL_, dryR_;
    spectra::Rng rng_[2], rngShared_;
    uint32_t rngSharedFrame_ = 0xACE1u;
    int dryPos_ = 0;
    float mix_ = 0.35f, outG_ = 1.0f, smooth_ = 0.01f, envCoef_ = 0.01f, env_ = 0.0f;
    float shimmer_ = 0, shimRatio_ = 2, width_ = 0.8f, bloomCoef_ = 1.0f;
    bool freeze_ = false;
    float lastDecay_ = -1, lastDamp_ = -1, lastTone_ = -1, lastLow_ = -1;
};

MPC_PLUGIN_ENTRY(SpectraVerb)
