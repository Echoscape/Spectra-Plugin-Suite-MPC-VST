// Spectra Resynth - spectral resynthesis effect for MPC standalone. By ECHOSCAPE.
// SPDX-License-Identifier: MIT
//
// Each channel is analysed with a 1024-point STFT (75% overlap) and rebuilt from:
//   ENVELOPE  - the smooth spectral envelope (formants), from a liftered cepstrum
//   STRUCTURE - the fine detail (partials / harmonics) = magnitude / envelope
//   PHASE     - original, randomised (whisper) or zeroed (robot)
//
//   Morph X   -100 = envelope only (breathy formant noise) .. 0 = original .. +100 = structure only
//             (whitened, buzzy partials)
//   Morph Y   -100 = whisper (random phase) .. 0 = original .. +100 = robot (zero phase)
//   Pitch     formant-preserving pitch shift (phase vocoder), +-24 semitones
//   Formant   shifts the envelope only, +-12 semitones (set Pitch = Formant for chipmunk/monster)
//   Partials  keeps only the strongest N spectral peaks (additive-style resynthesis)
//   Detail    how much detail the envelope keeps (low = smooth formants)
//   Freeze    holds the current spectrum (phases keep moving, so it sustains instead of looping)
//   Mix       dry/wet (dry is delayed to line up with the 1024-sample latency)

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
enum P { pOutput = 0, pMorphX, pMorphY, pPitch, pFormant, pPartials, pDetail, pFreeze, pMix, kNumP };
constexpr int kPartialCounts[] = { 0, 64, 32, 16, 8, 4 };   // 0 = all
}

class SpectraResynth : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Spectra Resynth"; i.vendor = "ECHOSCAPE";
        i.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);
        i.version = 1200; i.isInstrument = false; i.numInputs = 2; i.numOutputs = 2;
        i.latencySamples = kN;
        return i;
    }

    SpectraResynth() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam ("output",   "Output",   -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam(floatParam ("morphx",   "Morph X",  -100.0f, 100.0f, 0.0f, "", 0));
        addParam(floatParam ("morphy",   "Morph Y",  -100.0f, 100.0f, 0.0f, "", 0));
        addParam(intParam   ("pitch",    "Pitch",    -24, 24, 0, "st"));
        addParam(intParam   ("formant",  "Formant",  -12, 12, 0, "st"));
        addParam(choiceParam("partials", "Partials", { "All", "64", "32", "16", "8", "4" }, 0));
        addParam(floatParam ("detail",   "Detail",   0.0f, 100.0f, 40.0f, "%", 0));
        addParam(boolParam  ("freeze",   "Freeze",   false));
        addParam(floatParam ("mix",      "Mix",      0.0f, 100.0f, 100.0f, "%", 0));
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

        // presets: Output, MorphX, MorphY, Pitch, Formant, Partials, Detail, Freeze, Mix
        addProgram("Init",            { 0, 0, 0, 0, 0, 0, 40, 0, 100 });
        addProgram("Robot Pop",       { 3, 10, 85, 0, 0, 2, 40, 0, 100 });
        addProgram("Whisper Ghost",   { 3.5f, -20, -95, 0, 0, 0, 40, 0, 100 });
        addProgram("Chipmunk Vox",    { -2.5f, 0, 0, 12, 5, 0, 45, 0, 100 });
        addProgram("Deep Voice",      { 7, 0, 0, -5, -4, 0, 45, 0, 100 });
        addProgram("Formant Flip",    { 0, 0, 0, 0, 6, 0, 50, 0, 100 });
        addProgram("Crystal Partials",{ 0, 40, 20, 12, 0, 4, 40, 0, 70 });
        addProgram("Freeze Pad",      { 2, -30, -40, 0, 0, 0, 30, 1, 60 });
    }

    void prepare(double, int) override
    {
        vis_.prepare(44100.0); visEvery_ = 1470;
        for (int c = 0; c < 2; ++c)
        {
            stft_[c].prepare(kN, 4);
            pv_[c].prepare(kN, kHop);
            cep_[c].prepare(kN);
            ch_[c].alloc();
        }
        dryL_.assign((size_t)kN, 0.0f); dryR_.assign((size_t)kN, 0.0f);
        smooth_ = mpc::dsp::onePoleCoeff(20.0f, 44100.0);
    }

    void reset() override
    {
        vis_.reset(); visCount_ = 0;
        for (int c = 0; c < 2; ++c) { stft_[c].reset(); pv_[c].reset(); ch_[c].clear(); }
        std::fill(dryL_.begin(), dryL_.end(), 0.0f); std::fill(dryR_.begin(), dryR_.end(), 0.0f);
        dryPos_ = 0;
        mix_ = get(pMix) * 0.01f; out_ = mpc::dsp::dbToGain(get(pOutput));
    }

    void process(mpc::ProcessContext& ctx) override
    {
        // per-block parameter snapshot (read by the frame callbacks)
        mx_ = get(pMorphX) * 0.01f; my_ = get(pMorphY) * 0.01f;
        pitchRatio_ = std::exp2((float)getInt(pPitch) / 12.0f);
        formRatio_ = std::exp2((float)getInt(pFormant) / 12.0f);
        partials_ = kPartialCounts[mpc::clamp(getInt(pPartials), 0, 5)];
        order_ = 6 + (int)(get(pDetail) * 0.01f * 60.0f);
        freeze_ = getBool(pFreeze);
        // random / zero phases don't overlap-add coherently: make up the level
        phaseComp_ = my_ < 0.0f ? 1.0f + 0.85f * -my_ : 1.0f + 2.6f * my_ * my_;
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
            const float wl = stft_[0].tick(xl, fL);
            const float wr = stft_[1].tick(xr, fR);
            const float dl = dryL_[(size_t)dryPos_], dr = dryR_[(size_t)dryPos_];
            dryL_[(size_t)dryPos_] = xl; dryR_[(size_t)dryPos_] = xr;
            if (++dryPos_ >= kN) dryPos_ = 0;
            mix_ += smooth_ * (mixT - mix_);
            out_ += smooth_ * (outT - out_);
            oL[i] = mpc::dsp::softClip((dl + (wl - dl) * mix_) * out_);
            oR[i] = mpc::dsp::softClip((dr + (wr - dr) * mix_) * out_);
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
    struct Chan
    {
        std::vector<float> mag, ph, freq, env, envS, fine, fineS, freqS, out, synPh, frzMag, frzFreq, frzPh, srcPos, outPh;
        spectra::PvSynth pvs;
        std::vector<int> peaks;
        bool frozen = false;
        spectra::Rng rng;
        void alloc()
        {
            for (auto* v : { &mag, &ph, &freq, &env, &envS, &fine, &fineS, &freqS, &out, &synPh, &frzMag, &frzFreq, &frzPh, &srcPos, &outPh }) v->assign(kBins, 0.0f);
            pvs.prepare(kN, kHop);
            peaks.reserve(kBins);
        }
        void clear() { std::fill(synPh.begin(), synPh.end(), 0.0f); frozen = false; pvs.reset(); }
    };

    void frame(int c, float* re, float* im)
    {
        Chan& h = ch_[c];
        pv_[c].analyse(re, im, h.mag.data(), h.ph.data(), h.freq.data());

        // freeze: capture once, then keep resynthesising the captured spectrum
        if (freeze_ && !h.frozen) { h.frzMag = h.mag; h.frzFreq = h.freq; h.frzPh = h.ph; h.frozen = true; }
        if (!freeze_) h.frozen = false;
        const float* mag = h.frozen ? h.frzMag.data() : h.mag.data();
        const float* freq = h.frozen ? h.frzFreq.data() : h.freq.data();
        const float* phs = h.frozen ? h.frzPh.data() : h.ph.data();

        // envelope / structure split (only when Morph X, Pitch or Formant need it: 2 FFTs saved)
        const bool needEnv = std::fabs(mx_) > 1.0e-3f || std::fabs(pitchRatio_ - 1.0f) > 1.0e-4f || std::fabs(formRatio_ - 1.0f) > 1.0e-4f;
        if (needEnv)
        {
            cep_[c].compute(mag, h.env.data(), order_);
            for (int k = 0; k < kBins; ++k) h.fine[k] = mag[k] / (h.env[k] + 1.0e-9f);
        }
        else
            for (int k = 0; k < kBins; ++k) { h.env[k] = 1.0f; h.fine[k] = mag[k]; }

        // pitch: move the structure (and its true frequencies); the envelope stays put
        const bool shift = std::fabs(pitchRatio_ - 1.0f) > 1.0e-4f;
        if (shift)
        {
            // inverse mapping: every output bin j reads the source at j / ratio (no gaps going up)
            for (int j = 0; j < kBins; ++j)
            {
                const float src = (float)j / pitchRatio_;
                const int k0 = (int)src;
                if (k0 >= kBins - 1 || j == 0) { h.fineS[j] = 0.0f; h.freqS[j] = 0.0f; continue; }
                const float f = src - (float)k0;
                h.fineS[j] = h.fine[k0] + (h.fine[k0 + 1] - h.fine[k0]) * f;
                h.freqS[j] = freq[f < 0.5f ? k0 : k0 + 1] * pitchRatio_;
            }
        }
        const float* fineUse = shift ? h.fineS.data() : h.fine.data();
        const float* freqUse = shift ? h.freqS.data() : freq;

        // formant: read the envelope at k / ratio
        const bool fshift = std::fabs(formRatio_ - 1.0f) > 1.0e-4f;
        for (int k = 0; k < kBins; ++k)
        {
            if (!fshift) { h.envS[k] = h.env[k]; continue; }
            const float src = (float)k / formRatio_;
            const int i0 = (int)src;
            if (i0 >= kBins - 1) { h.envS[k] = h.env[kBins - 1] * 0.1f; continue; }
            const float f = src - (float)i0;
            h.envS[k] = h.env[i0] + (h.env[i0 + 1] - h.env[i0]) * f;
        }

        // Morph X in the log domain. Reference level for "structure" = energy-weighted envelope level,
        // and the boost is capped so near-silent highs don't turn into hiss.
        float num = 0.0f, den = 1.0e-12f;
        for (int k = 1; k < kBins - 1; ++k) { const float e2 = h.envS[k] * h.envS[k]; num += e2 * h.envS[k]; den += e2; }
        const float meanEnv = num / den;
        const float xp = std::fmax(mx_, 0.0f), xn = std::fmin(mx_, 0.0f);
        const bool plain = std::fabs(mx_) < 1.0e-3f;
        for (int k = 0; k < kBins; ++k)
        {
            const float e = h.envS[k], f = fineUse[k];
            if (plain) { h.out[k] = e * f; continue; }
            // x < 0: fade the structure out (envelope only); x > 0: fade the envelope towards flat
            const float le = std::log(e + 1.0e-9f), lf = std::log(f + 1.0e-9f);
            const float lm = std::fmin(std::log(meanEnv + 1.0e-9f), le + 2.3f);   // flatten up to +20 dB per bin
            h.out[k] = std::exp((1.0f - xp) * le + xp * lm + (1.0f + xn) * lf);
            if (xn < 0.0f) h.out[k] *= 1.0f + 0.65f * -xn;  // envelope-only is quieter: keep level up
        }
        h.out[0] = 0.0f;
        // level compensation for pitch shifting (wider-spaced partials carry less energy)
        if (shift)
        {
            const float comp = pitchRatio_ > 1.0f ? std::pow(pitchRatio_, 1.05f) : std::pow(pitchRatio_, -0.45f);
            for (int k = 0; k < kBins; ++k) h.out[k] *= comp;
        }

        // partials: keep the N strongest peaks (with their neighbours)
        if (partials_ > 0)
        {
            h.peaks.clear();
            for (int k = 2; k < kBins - 2; ++k)
                if (h.out[k] > h.out[k - 1] && h.out[k] >= h.out[k + 1]) h.peaks.push_back(k);
            if ((int)h.peaks.size() > partials_)
            {
                std::nth_element(h.peaks.begin(), h.peaks.begin() + partials_, h.peaks.end(),
                                 [&](int a, int b) { return h.out[a] > h.out[b]; });
                h.peaks.resize((size_t)partials_);
            }
            std::fill(h.fineS.begin(), h.fineS.end(), 0.0f);   // reuse as a keep-mask
            for (int k : h.peaks) { h.fineS[k - 1] = 1.0f; h.fineS[k] = 1.0f; h.fineS[k + 1] = 1.0f; }
            for (int k = 0; k < kBins; ++k) h.out[k] *= h.fineS[k];
        }

        // phase: original, or phase-locked vocoder synthesis when shifted / frozen
        const bool pvPhase = shift || h.frozen;
        (void)freqUse;
        if (pvPhase)
        {
            const float r = shift ? pitchRatio_ : 1.0f;
            for (int j = 0; j < kBins; ++j) h.srcPos[j] = (float)j / r;
            h.pvs.synth(mag, phs, freq, h.srcPos.data(), [&](int pk) { return freq[pk] * r; }, h.outPh.data());
        }
        for (int k = 0; k < kBins; ++k)
        {
            const float base = pvPhase ? h.outPh[k] : h.ph[k];
            float cb, sb; spectra::fastSinCos(base, sb, cb);
            if (my_ < -1.0e-3f)        // towards random phase (whisper)
            {
                float cr, sr; spectra::fastSinCos(h.rng.uni() * spectra::kTwoPi, sr, cr);
                const float t = -my_;
                cb = cb * (1.0f - t) + cr * t; sb = sb * (1.0f - t) + sr * t;
            }
            else if (my_ > 1.0e-3f)    // towards zero phase (robot)
            {
                const float t = my_;
                cb = cb * (1.0f - t) + t; sb = sb * (1.0f - t);
            }
            const float len = std::sqrt(cb * cb + sb * sb);
            const float g = len > 1.0e-6f ? h.out[k] / len * phaseComp_ : 0.0f;
            re[k] = cb * g; im[k] = sb * g;
        }
    }

    static constexpr char kUid[5] = "EnoA";
    spectra::Stft stft_[2];
    spectra::PvAnalysis pv_[2];
    spectra::CepstralEnvelope cep_[2];
    Chan ch_[2];
    std::vector<float> dryL_, dryR_;
    int dryPos_ = 0;
    float mix_ = 1.0f, out_ = 1.0f, smooth_ = 0.01f;
    float mx_ = 0, my_ = 0, pitchRatio_ = 1, formRatio_ = 1;
    int partials_ = 0, order_ = 30;
    bool freeze_ = false;
    float phaseComp_ = 1.0f;
};

MPC_PLUGIN_ENTRY(SpectraResynth)
