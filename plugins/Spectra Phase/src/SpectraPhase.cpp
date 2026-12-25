// Spectra Phase - frequency-domain phaser for MPC standalone. By ECHOSCAPE.
// SPDX-License-Identifier: MIT
//
// Instead of a few allpass stages, the spectrum itself gets a comb of notches spaced evenly in
// octaves (log frequency). The comb moves with the MPC's tempo:
//   Motion  Up / Down = barber-pole (notches glide forever in one direction, endlessly rising or
//           falling), Sweep = classic back-and-forth over one notch spacing
//   Rate    one notch spacing per 8 bars ... 1/16
//   Notches notches per octave (0.5 - 8): few = deep sweeping phaser, many = combs / flanging shimmer
//   Depth / Width / Resonance  notch depth, notch width, and peaks between the notches
//   Low / High  the frequency range the effect covers (soft edges)
//   Spread  right channel's comb offset (0-100% of a spacing): wide stereo swirl
//   Smear   phase rotation around each notch: interacts with the dry signal (Mix < 100%) for
//           real phasing / flanging colour
//   Mix     dry/wet (dry delayed to match the 1024-sample latency)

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
enum P { pOutput = 0, pRate, pMotion, pNotches, pDepth, pWidth, pReso, pLow, pHigh, pSpread, pSmear, pMix, kNumP };
constexpr double kRateBeats[] = { 32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25 };
}

class SpectraPhase : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Spectra Phase"; i.vendor = "ECHOSCAPE";
        i.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        i.version = 1200; i.isInstrument = false; i.numInputs = 2; i.numOutputs = 2;
        i.latencySamples = kN;
        return i;
    }

    SpectraPhase() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam ("output",  "Output",    -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(choiceParam("rate",    "Rate",      { "8 Bars", "4 Bars", "2 Bars", "1 Bar", "1/2", "1/4", "1/8", "1/16" }, 3));
        addParam(choiceParam("motion",  "Motion",    { "Up", "Down", "Sweep" }, 0));
        addParam(floatParam ("notches", "Notches",   0.5f, 8.0f, 1.5f, "/oct", 1));
        addParam(floatParam ("depth",   "Depth",     0.0f, 100.0f, 85.0f, "%", 0));
        addParam(floatParam ("width",   "Width",     0.0f, 100.0f, 40.0f, "%", 0));
        addParam(floatParam ("reso",    "Resonance", 0.0f, 100.0f, 25.0f, "%", 0));
        addParam(logParam   ("low",     "Low",       30.0f, 2000.0f, 80.0f, "Hz", 0));
        addParam(logParam   ("high",    "High",      1000.0f, 20000.0f, 14000.0f, "Hz", 0));
        addParam(floatParam ("spread",  "Spread",    0.0f, 100.0f, 25.0f, "%", 0));
        addParam(floatParam ("smear",   "Smear",     0.0f, 100.0f, 30.0f, "%", 0));
        addParam(floatParam ("mix",     "Mix",       0.0f, 100.0f, 100.0f, "%", 0));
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
        {
            mpc::Param p = mpc::floatParam("vis_sweep", "Sweep", 0.0f, 1.0f, 0.0f, "", 2);
            p.automatable = false;
            addParam(p);
        }

        // Output Rate Motion Notches Depth Width Reso Low High Spread Smear Mix
        addProgram("Endless Rise",  { 0, 2, 0, 1.5f, 85, 40, 25, 80, 14000, 25, 30, 100 });
        addProgram("Endless Fall",  { 0, 2, 1, 1.5f, 85, 40, 25, 80, 14000, 25, 30, 100 });
        addProgram("Slow Sweep",    { 2.4f, 0, 2, 1.0f, 90, 55, 35, 150, 10000, 50, 50, 70 });
        addProgram("Jet Comb",      { 1.5f, 3, 0, 6.0f, 100, 20, 60, 100, 16000, 15, 60, 80 });
        addProgram("Stereo Swirl",  { 0, 3, 2, 2.0f, 75, 45, 20, 100, 12000, 100, 40, 100 });
        addProgram("Riser Shimmer", { -1, 4, 0, 4.0f, 70, 30, 45, 400, 18000, 50, 20, 60 });
    }

    void prepare(double, int) override
    {
        vis_.prepare(kSR); visEvery_ = (int)(kSR / 30.0f);
        for (int c = 0; c < 2; ++c) stft_[c].prepare(kN, 4);
        logf_.resize(kBins);
        for (int k = 0; k < kBins; ++k) logf_[(size_t)k] = std::log2(std::fmax(0.5f, (float)k) * kSR / kN);
        dryL_.assign((size_t)kN, 0.0f); dryR_.assign((size_t)kN, 0.0f);
        smooth_ = mpc::dsp::onePoleCoeff(20.0f, kSR);
    }

    void reset() override
    {
        vis_.reset(); visCount_ = 0;
        for (int c = 0; c < 2; ++c) stft_[c].reset();
        std::fill(dryL_.begin(), dryL_.end(), 0.0f); std::fill(dryR_.begin(), dryR_.end(), 0.0f);
        dryPos_ = 0; freeBeats_ = 0.0;
        mix_ = get(pMix) * 0.01f; outG_ = mpc::dsp::dbToGain(get(pOutput));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const auto& tr = ctx.transport;
        const double bpm = (tr.tempoValid && tr.bpm > 1.0) ? tr.bpm : 120.0;
        const double bps = bpm / (60.0 * kSR);
        const bool synced = tr.playing && tr.ppqValid;
        double beat = synced ? tr.ppqPos : freeBeats_;

        density_ = get(pNotches);
        depth_ = get(pDepth) * 0.01f;
        sharp_ = 1.0f + (1.0f - get(pWidth) * 0.01f) * 14.0f;
        reso_ = get(pReso) * 0.01f;
        lowOct_ = std::log2(get(pLow)); highOct_ = std::log2(get(pHigh));
        spread_ = get(pSpread) * 0.01f;
        smear_ = get(pSmear) * 0.01f;
        motion_ = getInt(pMotion);
        periodBeats_ = kRateBeats[mpc::clamp(getInt(pRate), 0, 7)];
        const float mixT = get(pMix) * 0.01f, outT = mpc::dsp::dbToGain(get(pOutput));

        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* oL = ctx.outputs[0];
        float* oR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        auto fL = [this](float* re, float* im) { frame(0, re, im); };
        auto fR = [this](float* re, float* im) { frame(1, re, im); };
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            curBeat_ = beat;
            const float xl = inL[i], xr = inR[i];
            const float wl = stft_[0].tick(xl, fL), wr = stft_[1].tick(xr, fR);
            const float dl = dryL_[(size_t)dryPos_], dr = dryR_[(size_t)dryPos_];
            dryL_[(size_t)dryPos_] = xl; dryR_[(size_t)dryPos_] = xr;
            if (++dryPos_ >= kN) dryPos_ = 0;
            mix_ += smooth_ * (mixT - mix_); outG_ += smooth_ * (outT - outG_);
            oL[i] = mpc::dsp::softClip((dl + (wl - dl) * mix_) * outG_);
            oR[i] = mpc::dsp::softClip((dr + (wr - dr) * mix_) * outG_);
            vis_.push(oL[i], oR[i]);
            beat += bps;
        }
        if (!synced) freeBeats_ = beat;
        visCount_ += ctx.numFrames;
        if (visCount_ >= visEvery_)
        {
            visCount_ = 0;
            for (int b = 0; b < spectra::Vis::kNumOut; ++b) setNormalised(kNumP + b, vis_.out[b]);
            setNormalised(kNumP + spectra::Vis::kNumOut, sweepPos_);
        }
    }

private:
    spectra::Vis vis_;
    int visCount_ = 0, visEvery_ = 1470;
    float sweepPos_ = 0.0f;
    void frame(int c, float* re, float* im)
    {
        // comb offset in "notch spacings" (the comb is periodic, so Up/Down glide forever)
        const double cyc = curBeat_ / periodBeats_;
        double off;
        if (motion_ == 0) off = -cyc;                  // pattern moves up in frequency
        else if (motion_ == 1) off = cyc;              // moves down
        else off = 0.5 * std::sin(spectra::kTwoPi * cyc);
        if (c == 1) off += spread_ * 0.5;   // half a spacing = most different (the comb is periodic)
        const float offF = (float)(off - std::floor(off));
        if (c == 0) sweepPos_ = offF;

        for (int k = 1; k < kBins; ++k)
        {
            const float oct = logf_[(size_t)k];
            // soft range window (half an octave fade at each edge)
            const float w = mpc::dsp::clamp(std::fmin(oct - lowOct_, highOct_ - oct) * 2.0f + 0.5f, 0.0f, 1.0f);
            if (w <= 0.0f) continue;
            const float u = (oct - lowOct_) * density_ + offF;
            float s, co; spectra::fastSinCos(spectra::kTwoPi * u, s, co);
            const float cn = std::fmin(1.0f, std::fmax(0.0f, 0.5f + 0.5f * co));   // fast cos can overshoot +-1
            const float cnotch = std::pow(cn, sharp_);                       // 1 at notch centres
            const float cpeak = std::pow(1.0f - cn, sharp_);                    // 1 midway between
            const float g = (1.0f - depth_ * cnotch) * (1.0f + reso_ * 1.5f * cpeak);
            const float gain = 1.0f + (g - 1.0f) * w;
            // phase rotation around the notches (allpass-like)
            const float rot = smear_ * w * spectra::kPi * s;
            float rs, rc; spectra::fastSinCos(rot, rs, rc);
            const float r0 = re[k], i0 = im[k];
            re[k] = (r0 * rc - i0 * rs) * gain;
            im[k] = (r0 * rs + i0 * rc) * gain;
        }
    }

    static constexpr char kUid[5] = "EZdh";
    spectra::Stft stft_[2];
    std::vector<float> logf_, dryL_, dryR_;
    int dryPos_ = 0;
    double freeBeats_ = 0.0, curBeat_ = 0.0, periodBeats_ = 4.0;
    float mix_ = 1.0f, outG_ = 1.0f, smooth_ = 0.01f;
    float density_ = 1.5f, depth_ = 0.8f, sharp_ = 5.0f, reso_ = 0.2f, lowOct_ = 6.0f, highOct_ = 14.0f, spread_ = 0.25f, smear_ = 0.3f;
    int motion_ = 0;
};

MPC_PLUGIN_ENTRY(SpectraPhase)
