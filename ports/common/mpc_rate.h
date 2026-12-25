// mpc_rate.h - runs an MPC plugin at the MPC's own rate (44.1 kHz) inside a desktop host at any rate.
//
// SPDX-License-Identifier: MIT    (c) 2026 ECHOSCAPE
//
// MPC standalone always runs plugins at 44100 Hz, and many MPC plugins rely on that (delay times, tuning, tempo sync).
// Desktop hosts often run at 48, 88.2 or 96 kHz. Rather than change each plugin, the desktop wrappers use this bridge:
//
//   host audio --(resample host->44.1k)--> plugin at 44.1 kHz --(resample 44.1k->host)--> host
//
// When the host already runs at 44.1 kHz the bridge is a plain copy with no latency. Otherwise it uses a windowed-sinc
// resampler (32 taps, Blackman window, cutoff just under the lower Nyquist) and reports its fixed latency so the host
// can compensate. Per block:
//     int m = bridge.toCore(inL, inR, n);     // m plugin-rate samples in bridge.cL / bridge.cR
//     ... process bridge.cL/cR in place, m samples ...
//     bridge.fromCore(m, outL, outR, n);      // exactly n host-rate samples out
// No allocation after prepare().
#pragma once

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace mpc_rate
{
constexpr double kCoreRate = 44100.0;

// Parameters that only feed the MPC screen (meters, LEDs): hidden and read-only in a DAW.
inline bool isDisplayParam(const std::string& id)
{
    return id.rfind("vis_", 0) == 0 || id.rfind("led", 0) == 0 || id == "inlevel";
}
constexpr double kPiR = 3.14159265358979323846;

class Resampler   // stereo, streaming, arbitrary fixed ratio
{
public:
    static constexpr int kZeroCrossings = 24;   // per side, at the cutoff frequency
    static constexpr int P = 512;               // phases per input sample
    int H = kZeroCrossings;                     // half-length in input samples (longer when downsampling)

    void prepare(double inRate, double outRate, int maxIn)
    {
        step_ = inRate / outRate;
        const double fc = (outRate < inRate ? outRate / inRate : 1.0) * 0.92;   // cutoff, relative to input Nyquist
        H = (int)std::ceil(kZeroCrossings / fc);
        table_.assign((size_t)(P + 1) * (2 * H), 0.0f);
        for (int p = 0; p <= P; ++p)
        {
            const double frac = (double)p / P;
            for (int j = 0; j < 2 * H; ++j)
            {
                const double x = (double)(j - H + 1) - frac;   // distance (in input samples) from the output instant
                double v = fc;
                if (std::fabs(x) > 1e-9) v = std::sin(kPiR * fc * x) / (kPiR * x);
                const double w = std::fabs(x) >= H ? 0.0 : 0.42 + 0.5 * std::cos(kPiR * x / H) + 0.08 * std::cos(2.0 * kPiR * x / H);
                table_[(size_t)p * (2 * H) + j] = (float)(v * w);
            }
        }
        cap_ = maxIn + 4 * H + 16;
        bufL_.assign((size_t)cap_, 0.0f);
        bufR_.assign((size_t)cap_, 0.0f);
        reset();
    }

    void reset()
    {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f);
        std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        len_ = 2 * H;            // H zeros of history plus H of look-ahead padding
        t_ = (double)(H - 1);
    }

    // Appends n input samples (null = silence) and writes as many outputs as are ready (at most maxOut).
    int process(const float* inL, const float* inR, int n, float* outL, float* outR, int maxOut)
    {
        if (len_ + n > cap_) n = cap_ - len_;   // (cannot happen with the sizes prepare() was given)
        if (inL) { std::memcpy(&bufL_[(size_t)len_], inL, (size_t)n * 4); std::memcpy(&bufR_[(size_t)len_], inR ? inR : inL, (size_t)n * 4); }
        else { std::memset(&bufL_[(size_t)len_], 0, (size_t)n * 4); std::memset(&bufR_[(size_t)len_], 0, (size_t)n * 4); }
        len_ += n;
        int cnt = 0;
        while (cnt < maxOut)
        {
            const int i0 = (int)t_;
            if (i0 + H >= len_) break;
            const double frac = t_ - i0;
            const double pp = frac * P;
            const int pi = (int)pp;
            const float pf = (float)(pp - pi);
            const float* k0 = &table_[(size_t)pi * (2 * H)];
            const float* k1 = k0 + 2 * H;
            const float* xl = &bufL_[(size_t)(i0 - H + 1)];
            const float* xr = &bufR_[(size_t)(i0 - H + 1)];
            float al = 0.0f, ar = 0.0f;
            for (int j = 0; j < 2 * H; ++j)
            {
                const float k = k0[j] + pf * (k1[j] - k0[j]);
                al += k * xl[j]; ar += k * xr[j];
            }
            outL[cnt] = al; outR[cnt] = ar; ++cnt;
            t_ += step_;
        }
        const int drop = (int)t_ - H + 1;   // samples no longer needed
        if (drop > 0)
        {
            std::memmove(&bufL_[0], &bufL_[(size_t)drop], (size_t)(len_ - drop) * 4);
            std::memmove(&bufR_[0], &bufR_[(size_t)drop], (size_t)(len_ - drop) * 4);
            len_ -= drop; t_ -= drop;
        }
        return cnt;
    }

private:
    std::vector<float> table_, bufL_, bufR_;
    double step_ = 1.0, t_ = 0.0;
    int len_ = 0, cap_ = 0;
};

class Bridge
{
public:
    std::vector<float> cL, cR;   // the plugin-rate block (filled by toCore, processed in place, read by fromCore)

    void prepare(double hostRate, int maxHostFrames)
    {
        hostRate_ = hostRate > 1000.0 ? hostRate : kCoreRate;
        bypass_ = std::fabs(hostRate_ - kCoreRate) < 0.5;
        maxHost_ = maxHostFrames > 0 ? maxHostFrames : 4096;
        maxCore_ = bypass_ ? maxHost_ : (int)std::ceil(maxHost_ * kCoreRate / hostRate_) + 8;
        cL.assign((size_t)maxCore_, 0.0f);
        cR.assign((size_t)maxCore_, 0.0f);
        if (bypass_) return;
        in_.prepare(hostRate_, kCoreRate, maxHost_);
        out_.prepare(kCoreRate, hostRate_, maxCore_);
        fifoCap_ = 2 * maxHost_ + 4 * out_.H + 64;
        fifoL_.assign((size_t)fifoCap_, 0.0f);
        fifoR_.assign((size_t)fifoCap_, 0.0f);
        reset();
    }

    void reset()
    {
        if (bypass_) return;
        in_.reset(); out_.reset();
        std::fill(fifoL_.begin(), fifoL_.end(), 0.0f);
        std::fill(fifoR_.begin(), fifoR_.end(), 0.0f);
        fifoLen_ = kPrime;
    }

    bool bypass() const { return bypass_; }
    int maxCoreFrames() const { return maxCore_; }
    int maxHostFrames() const { return maxHost_; }
    double coreRate() const { return kCoreRate; }

    // extra latency, in host samples
    int latency() const
    {
        if (bypass_) return 0;
        return in_.H + 1 + (int)std::lround((out_.H + 1) * hostRate_ / kCoreRate) + kPrime;
    }

    // host -> plugin rate. Returns the number of plugin-rate samples now in cL/cR. inL may be null (silence).
    int toCore(const float* inL, const float* inR, int n)
    {
        if (bypass_)
        {
            if (inL) { std::memcpy(cL.data(), inL, (size_t)n * 4); std::memcpy(cR.data(), inR ? inR : inL, (size_t)n * 4); }
            else { std::memset(cL.data(), 0, (size_t)n * 4); std::memset(cR.data(), 0, (size_t)n * 4); }
            return n;
        }
        return in_.process(inL, inR, n, cL.data(), cR.data(), maxCore_);
    }

    // plugin rate -> host. Writes exactly n host samples.
    void fromCore(int m, float* outL, float* outR, int n)
    {
        if (bypass_) { std::memcpy(outL, cL.data(), (size_t)n * 4); std::memcpy(outR, cR.data(), (size_t)n * 4); return; }
        const int room = fifoCap_ - fifoLen_;
        fifoLen_ += out_.process(cL.data(), cR.data(), m, &fifoL_[(size_t)fifoLen_], &fifoR_[(size_t)fifoLen_], room);
        const int take = n < fifoLen_ ? n : fifoLen_;
        std::memcpy(outL, fifoL_.data(), (size_t)take * 4);
        std::memcpy(outR, fifoR_.data(), (size_t)take * 4);
        if (take < n) { std::memset(outL + take, 0, (size_t)(n - take) * 4); std::memset(outR + take, 0, (size_t)(n - take) * 4); }
        std::memmove(fifoL_.data(), fifoL_.data() + take, (size_t)(fifoLen_ - take) * 4);
        std::memmove(fifoR_.data(), fifoR_.data() + take, (size_t)(fifoLen_ - take) * 4);
        fifoLen_ -= take;
    }

private:
    static constexpr int kPrime = 8;   // host samples of slack so a block never runs short
    Resampler in_, out_;
    std::vector<float> fifoL_, fifoR_;
    int fifoLen_ = 0, fifoCap_ = 0, maxHost_ = 0, maxCore_ = 0;
    double hostRate_ = kCoreRate;
    bool bypass_ = true;
};
}  // namespace mpc_rate
