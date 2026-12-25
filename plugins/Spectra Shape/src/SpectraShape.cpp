// Spectra Shape - spectral shaping effect for MPC standalone. By ECHOSCAPE.
// SPDX-License-Identifier: MIT
//
// 1024-point STFT per channel; every frame the spectrum is reshaped:
//   Tilt      dB per octave around 1 kHz (darker <-> brighter)
//   Contrast  + sharpens peaks against the spectral envelope (more "focused"), - flattens them (airy)
//   Blur      smears each frequency over time (0 - 2 s): transients melt into pads
//   Gate      spectral gate: frequencies below the threshold are pulled down (cleans hiss, makes
//             sparse "spectral chop" textures when pushed)
//   Tame      dynamic: frequencies jumping above their own recent average are pulled back (de-harsh)
//   Warp      stretches (+) or squeezes (-) the spectrum: inharmonic, metallic, bell-like
//   Shift     frequency shift in Hz (not pitch): small = chorus/phasey, large = clangorous
//   Low Cut / High Cut  brick-wall spectral cuts
//   Mix       dry/wet (dry delayed to match the 1024-sample latency)

#include "mpc_plugin.h"
#include "dsp/math.h"
#include <cstdio>
#include "Spectral.h"
#include "SpectraVis.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
constexpr int kN = 1024, kHop = 256, kBins = kN / 2 + 1;
constexpr float kSR = 44100.0f;
enum P { pOutput = 0, pTilt, pContrast, pBlur, pGate, pTame, pWarp, pShift, pLowCut, pHighCut, pMix, kNumP };
}

class SpectraShape : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Spectra Shape"; i.vendor = "ECHOSCAPE";
        i.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        i.version = 1200; i.isInstrument = false; i.numInputs = 2; i.numOutputs = 2;
        i.latencySamples = kN;
        return i;
    }

    SpectraShape() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam("output",   "Output",   -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(floatParam("tilt",     "Tilt",     -6.0f, 6.0f, 0.0f, "dB/o", 1));
        addParam(floatParam("contrast", "Contrast", -100.0f, 100.0f, 0.0f, "", 0));
        addParam(floatParam("blur",     "Blur",     0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam("gate",     "Gate",     -90.0f, -10.0f, -90.0f, "dB", 0));
        addParam(floatParam("tame",     "Tame",     0.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam("warp",     "Warp",     -100.0f, 100.0f, 0.0f, "", 0));
        addParam(floatParam("shift",    "Shift",    -1000.0f, 1000.0f, 0.0f, "Hz", 0));
        addParam(logParam  ("lowcut",   "Low Cut",  20.0f, 2000.0f, 20.0f, "Hz", 0));
        addParam(logParam  ("highcut",  "High Cut", 1000.0f, 20000.0f, 20000.0f, "Hz", 0));
        addParam(floatParam("mix",      "Mix",      0.0f, 100.0f, 100.0f, "%", 0));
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

        // Output Tilt Contrast Blur Gate Tame Warp Shift LowCut HighCut Mix
        addProgram("Init",          { 0, 0, 0, 0, -90, 0, 0, 0, 20, 20000, 100 });
        addProgram("Air Lift",      { 3.5f, 2.0f, 30, 0, -90, 20, 0, 0, 120, 20000, 100 });
        addProgram("Lo-Fi Smear",   { 2, -2.0f, -20, 55, -90, 0, 0, 0, 80, 6500, 100 });
        addProgram("Spectral Chop", { 2, 0, 40, 0, -38, 0, 0, 0, 40, 20000, 100 });
        addProgram("Metal Warp",    { 4.5f, 0, 20, 0, -90, 0, 45, 0, 60, 20000, 70 });
        addProgram("Tame Harsh",    { 0, -0.5f, 0, 0, -90, 65, 0, 0, 20, 20000, 100 });
        addProgram("Shift Chorus",  { 4, 0, 0, 10, -90, 0, 0, 4, 20, 20000, 50 });
        addProgram("Melt Pad",      { 4, -1.0f, -40, 85, -90, 0, 0, 0, 100, 12000, 100 });
    }

    void prepare(double, int) override
    {
        vis_.prepare(kSR); visEvery_ = (int)(kSR / 30.0f);
        for (int c = 0; c < 2; ++c)
        {
            stft_[c].prepare(kN, 4); pv_[c].prepare(kN, kHop); cep_[c].prepare(kN); pvs_[c].prepare(kN, kHop);
            for (auto* v : { &mag_[c], &ph_[c], &fr_[c], &env_[c], &blur_[c], &avg_[c], &out_[c], &outF_[c], &syn_[c], &freePh_[c] }) v->assign(kBins, 0.0f);
        }
        logf_.resize(kBins); tiltG_.assign(kBins, 1.0f); tblTilt_ = -999.0f;
        for (int k = 0; k < kBins; ++k) logf_[(size_t)k] = std::log2(std::fmax(1.0f, (float)k) * kSR / kN / 1000.0f);
        dryL_.assign((size_t)kN, 0.0f); dryR_.assign((size_t)kN, 0.0f);
        smooth_ = mpc::dsp::onePoleCoeff(20.0f, kSR);
    }

    void reset() override
    {
        vis_.reset(); visCount_ = 0;
        for (int c = 0; c < 2; ++c)
        {
            stft_[c].reset(); pv_[c].reset(); pvs_[c].reset();
            std::fill(blur_[c].begin(), blur_[c].end(), 0.0f);
            std::fill(avg_[c].begin(), avg_[c].end(), 0.0f);
            std::fill(syn_[c].begin(), syn_[c].end(), 0.0f);
        }
        std::fill(dryL_.begin(), dryL_.end(), 0.0f); std::fill(dryR_.begin(), dryR_.end(), 0.0f);
        dryPos_ = 0; mix_ = get(pMix) * 0.01f; outG_ = mpc::dsp::dbToGain(get(pOutput));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        tilt_ = get(pTilt);
        contrast_ = get(pContrast) * 0.01f;
        const float blurSec = 2.0f * std::pow(get(pBlur) * 0.01f, 2.0f);
        blurCoef_ = blurSec < 0.005f ? 1.0f : 1.0f - std::exp(-(float)kHop / (blurSec * kSR));
        gateLin_ = get(pGate) <= -89.5f ? 0.0f : std::pow(10.0f, get(pGate) / 20.0f) * (kN / 4.0f);
        tame_ = get(pTame) * 0.01f;
        warp_ = get(pWarp) * 0.01f;
        shiftBins_ = get(pShift) * kN / kSR;
        lowBin_ = get(pLowCut) * kN / kSR; highBin_ = get(pHighCut) * kN / kSR;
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
            const float wl = stft_[0].tick(xl, fL), wr = stft_[1].tick(xr, fR);
            const float dl = dryL_[(size_t)dryPos_], dr = dryR_[(size_t)dryPos_];
            dryL_[(size_t)dryPos_] = xl; dryR_[(size_t)dryPos_] = xr;
            if (++dryPos_ >= kN) dryPos_ = 0;
            mix_ += smooth_ * (mixT - mix_); outG_ += smooth_ * (outT - outG_);
            oL[i] = mpc::dsp::softClip((dl + (wl - dl) * mix_) * outG_);
            oR[i] = mpc::dsp::softClip((dr + (wr - dr) * mix_) * outG_);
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
    void frame(int c, float* re, float* im)
    {
        float* mag = mag_[c].data(); float* ph = ph_[c].data(); float* fr = fr_[c].data();
        pv_[c].analyse(re, im, mag, ph, fr);
        float* out = out_[c].data(); float* outF = outF_[c].data();

        // contrast against the cepstral envelope
        if (std::fabs(contrast_) > 1.0e-3f)
        {
            cep_[c].compute(mag, env_[c].data(), 24);
            const float p = 1.0f + contrast_ * (contrast_ > 0.0f ? 1.5f : 0.9f);
            float eIn = 1.0e-12f, eOut = 1.0e-12f;
            for (int k = 0; k < kBins; ++k)
            {
                const float e = env_[c][(size_t)k] + 1.0e-9f;
                out[k] = e * std::pow(mag[k] / e, p);
                eIn += mag[k] * mag[k]; eOut += out[k] * out[k];
            }
            // contrast redistributes energy, it shouldn't change loudness
            const float g = std::sqrt(eIn / eOut);
            for (int k = 0; k < kBins; ++k) out[k] *= g;
        }
        else for (int k = 0; k < kBins; ++k) out[k] = mag[k];

        // tame: pull back bins that jump above their own recent average (~300 ms)
        if (tame_ > 0.0f)
        {
            float* avg = avg_[c].data();
            for (int k = 0; k < kBins; ++k)
            {
                avg[k] += 0.05f * (out[k] - avg[k]);
                const float thr = avg[k] * 1.5f + 1.0e-6f;
                if (out[k] > thr) out[k] = thr * std::pow(out[k] / thr, 1.0f - tame_ * 0.85f);
            }
        }

        // gate (soft knee, -40 dB floor)
        if (gateLin_ > 0.0f)
            for (int k = 0; k < kBins; ++k)
            {
                const float r = out[k] / gateLin_;
                if (r < 1.0f) out[k] *= std::fmax(0.01f, r * r * r);
            }

        // tilt + cuts (gain table rebuilt only when those controls move)
        if (tilt_ != tblTilt_ || lowBin_ != tblLow_ || highBin_ != tblHigh_)
        {
            for (int k = 0; k < kBins; ++k)
            {
                float g = (tilt_ != 0.0f) ? std::pow(10.0f, mpc::dsp::clamp(tilt_ * logf_[(size_t)k], -18.0f, 18.0f) / 20.0f) : 1.0f;
                if ((float)k < lowBin_) g *= std::fmax(0.0f, 1.0f - (lowBin_ - (float)k) * 0.5f);
                if ((float)k > highBin_) g *= std::fmax(0.0f, 1.0f - ((float)k - highBin_) * 0.5f);
                tiltG_[(size_t)k] = g;
            }
            tblTilt_ = tilt_; tblLow_ = lowBin_; tblHigh_ = highBin_;
        }
        for (int k = 0; k < kBins; ++k) out[k] *= tiltG_[(size_t)k];

        // blur: smear magnitudes over time (keep the unblurred value to decide phases below)
        float* bl = blur_[c].data();
        for (int k = 0; k < kBins; ++k) { outF[k] = out[k]; bl[k] += blurCoef_ * (out[k] - bl[k]); out[k] = bl[k]; }
        const bool blurOn = blurCoef_ < 1.0f;

        // warp / shift: move bins; blur/warp/shift use the phase-locked vocoder for clean phases
        const bool move = std::fabs(warp_) > 1.0e-3f || std::fabs(shiftBins_) > 0.01f;
        const bool pvPhase = move || blurCoef_ < 1.0f;
        float* srcPos = env_[c].data();            // reuse buffers: source position per output bin
        float* phOut = syn_[c].data();             //               output phase
        const float expo = std::exp2(warp_ * 0.8f);
        const float top = (float)(kBins - 1);
        if (move)
        {
            for (int j = 0; j < kBins; ++j)
            {
                const float t = ((float)j - shiftBins_) / top;
                srcPos[j] = t <= 0.0f ? -1.0f : top * std::pow(t, expo);    // inverse of k -> top*(k/top)^(1/expo) + shift
            }
            for (int j = 0; j < kBins; ++j)
            {
                const float sp = srcPos[j];
                if (sp < 0.0f || sp > top - 1.0f) { outF[j] = 0.0f; continue; }
                const int k0 = (int)sp; const float f = sp - (float)k0;
                outF[j] = out[k0] + (out[k0 + 1] - out[k0]) * f;
            }
        }
        else for (int j = 0; j < kBins; ++j) srcPos[j] = (float)j;

        if (pvPhase)
        {
            const float shiftW = shiftBins_ * spectra::kTwoPi / (float)kN;
            pvs_[c].synth(out, ph, fr, srcPos, [&](int pk) {
                if (pk <= 0) return fr[pk];
                const float tk = top * std::pow((float)pk / top, 1.0f / expo);   // where this peak lands (before shift)
                return fr[pk] * (tk / (float)pk) + shiftW;
            }, phOut);
        }
        // Blurred energy that isn't in the current frame (the smeared tail) gets free-running,
        // slightly jittered phases; otherwise silent frames would resynthesise as a click train.
        float* fp = freePh_[c].data();
        const float binW = spectra::kTwoPi * (float)kHop / (float)kN;
        const float* mags = move ? outF : out;
        for (int k = 0; k < kBins; ++k)
        {
            float p = pvPhase ? phOut[k] : ph[k];
            float s, co; spectra::fastSinCos(p, s, co);
            if (blurOn && !move)
            {
                fp[k] = spectra::princarg(fp[k] + binW * (float)k + (rng_.uni() - 0.5f) * 2.0f);
                const float w = mpc::dsp::clamp(outF[k] / (out[k] + 1.0e-9f), 0.0f, 1.0f);   // share of fresh energy
                float fs, fc; spectra::fastSinCos(fp[k], fs, fc);
                co = co * w + fc * (1.0f - w); s = s * w + fs * (1.0f - w);
                const float len = std::sqrt(co * co + s * s) + 1.0e-9f;
                co /= len; s /= len;
            }
            re[k] = mags[k] * co; im[k] = mags[k] * s;
        }
        re[0] = 0.0f; im[0] = 0.0f;
    }

    static constexpr char kUid[5] = "ELu0";
    spectra::Stft stft_[2];
    spectra::PvAnalysis pv_[2];
    spectra::CepstralEnvelope cep_[2];
    spectra::PvSynth pvs_[2];
    std::vector<float> mag_[2], ph_[2], fr_[2], env_[2], blur_[2], avg_[2], out_[2], outF_[2], syn_[2], freePh_[2], logf_;
    spectra::Rng rng_;
    std::vector<float> tiltG_;
    float tblTilt_ = -999.0f, tblLow_ = -1.0f, tblHigh_ = -1.0f;
    std::vector<float> dryL_, dryR_;
    int dryPos_ = 0;
    float mix_ = 1.0f, outG_ = 1.0f, smooth_ = 0.01f;
    float tilt_ = 0, contrast_ = 0, blurCoef_ = 1, gateLin_ = 0, tame_ = 0, warp_ = 0, shiftBins_ = 0, lowBin_ = 0, highBin_ = 1e9f;
};

MPC_PLUGIN_ENTRY(SpectraShape)
