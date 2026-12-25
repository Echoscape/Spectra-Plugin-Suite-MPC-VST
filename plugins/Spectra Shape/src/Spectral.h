// Spectra - shared spectral core (ECHOSCAPE). SPDX-License-Identifier: MIT
//
//   RealFft    real-input FFT of size N (packed N/2 complex FFT), forward + inverse
//   Stft       one channel of Hann-windowed analysis/resynthesis, 75% overlap, overlap-add.
//              Latency = N samples. Calls frame(re, im) once every hop with N/2+1 bins.
//   PvAnalysis phase-vocoder helper: true frequency per bin from successive phases
//   cepstralEnvelope  smooth spectral envelope via a liftered real cepstrum
//
// Everything allocates in prepare() only; per-sample work is a FIFO copy.
#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

namespace spectra {

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float princarg(float p) { return p - kTwoPi * std::floor((p + kPi) / kTwoPi); }

// fast atan2 (max error ~0.005 rad) - plenty for phase vocoder work
inline float fastAtan2(float y, float x)
{
    const float ax = std::fabs(x), ay = std::fabs(y);
    if (ax < 1.0e-20f && ay < 1.0e-20f) return 0.0f;
    const float a = std::fmin(ax, ay) / std::fmax(ax, ay);
    const float s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0.0f) r = kPi - r;
    if (y < 0.0f) r = -r;
    return r;
}

// ---- complex radix-2 FFT with precomputed tables ------------------------------------------
class ComplexFft
{
public:
    void prepare(int n)
    {
        n_ = n;
        rev_.resize((size_t)n);
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev_[(size_t)i] = r;
        }
        cos_.resize((size_t)(n / 2)); sin_.resize((size_t)(n / 2));
        for (int i = 0; i < n / 2; ++i) { cos_[(size_t)i] = std::cos(kTwoPi * i / n); sin_[(size_t)i] = -std::sin(kTwoPi * i / n); }
    }
    // in place, forward (sign -1). inverse handled by conjugation outside.
    void forward(float* re, float* im) const
    {
        const int n = n_;
        for (int i = 0; i < n; ++i)
        {
            const int j = rev_[(size_t)i];
            if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
        }
        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len >> 1, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int j = 0; j < half; ++j)
                {
                    const float wr = cos_[(size_t)(j * step)], wi = sin_[(size_t)(j * step)];
                    const int a = i + j, b = a + half;
                    const float tr = re[b] * wr - im[b] * wi;
                    const float ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr;        im[a] += ti;
                }
        }
    }
    int size() const { return n_; }
private:
    int n_ = 0;
    std::vector<int> rev_;
    std::vector<float> cos_, sin_;
};

// ---- real FFT of size N via an N/2 complex FFT ---------------------------------------------
class RealFft
{
public:
    void prepare(int n)
    {
        n_ = n; h_ = n / 2;
        cfft_.prepare(h_);
        zr_.assign((size_t)h_, 0.0f); zi_.assign((size_t)h_, 0.0f);
        wr_.resize((size_t)h_ + 1); wi_.resize((size_t)h_ + 1);
        for (int k = 0; k <= h_; ++k) { wr_[(size_t)k] = std::cos(kTwoPi * k / n); wi_[(size_t)k] = -std::sin(kTwoPi * k / n); }
    }
    // x[N] -> re/im[N/2+1]  (unscaled)
    void forward(const float* x, float* re, float* im)
    {
        for (int i = 0; i < h_; ++i) { zr_[(size_t)i] = x[2 * i]; zi_[(size_t)i] = x[2 * i + 1]; }
        cfft_.forward(zr_.data(), zi_.data());
        for (int k = 0; k <= h_; ++k)
        {
            const int a = k % h_, b = (h_ - k) % h_;
            const float zkr = zr_[(size_t)a], zki = zi_[(size_t)a];
            const float zcr = zr_[(size_t)b], zci = -zi_[(size_t)b];
            const float er = 0.5f * (zkr + zcr), ei = 0.5f * (zki + zci);
            // O = (Zk - Zc) / (2i)
            const float orr = 0.5f * (zki - zci), oi = -0.5f * (zkr - zcr);
            const float tr = orr * wr_[(size_t)k] - oi * wi_[(size_t)k];
            const float ti = orr * wi_[(size_t)k] + oi * wr_[(size_t)k];
            re[k] = er + tr; im[k] = ei + ti;
        }
    }
    // re/im[N/2+1] -> x[N]  (scaled by 1/N, i.e. exact inverse of forward)
    void inverse(const float* re, const float* im, float* x)
    {
        for (int k = 0; k < h_; ++k)
        {
            const int b = h_ - k;
            const float xr = re[k], xi = im[k], cr = re[b], ci = -im[b];
            const float er = 0.5f * (xr + cr), ei = 0.5f * (xi + ci);
            const float dr = 0.5f * (xr - cr), di = 0.5f * (xi - ci);
            // O = D * conj(W^k)
            const float orr = dr * wr_[(size_t)k] + di * wi_[(size_t)k];
            const float oi = di * wr_[(size_t)k] - dr * wi_[(size_t)k];
            // Z = E + i O ; inverse via conjugate-forward-conjugate
            zr_[(size_t)k] = er - oi;
            zi_[(size_t)k] = -(ei + orr);
        }
        cfft_.forward(zr_.data(), zi_.data());
        const float s = 1.0f / (float)h_;
        for (int i = 0; i < h_; ++i) { x[2 * i] = zr_[(size_t)i] * s; x[2 * i + 1] = -zi_[(size_t)i] * s; }
    }
    int size() const { return n_; }
    int bins() const { return h_ + 1; }
private:
    int n_ = 0, h_ = 0;
    ComplexFft cfft_;
    std::vector<float> zr_, zi_, wr_, wi_;
};

// ---- STFT (one channel) ----------------------------------------------------------------------
class Stft
{
public:
    void prepare(int n, int overlap = 4)
    {
        n_ = n; hop_ = n / overlap;
        fft_.prepare(n);
        win_.resize((size_t)n);
        for (int i = 0; i < n; ++i) win_[(size_t)i] = 0.5f - 0.5f * std::cos(kTwoPi * i / n);   // periodic Hann
        float sum = 0.0f;
        for (int i = 0; i < n; ++i) sum += win_[(size_t)i] * win_[(size_t)i];
        olaGain_ = (float)hop_ / sum;                     // Hann^2 overlap-add normalisation
        inFifo_.assign((size_t)n, 0.0f);
        outAcc_.assign((size_t)n * 2, 0.0f);
        frame_.assign((size_t)n, 0.0f);
        re_.assign((size_t)fft_.bins(), 0.0f); im_.assign((size_t)fft_.bins(), 0.0f);
        reset();
    }
    void reset()
    {
        std::fill(inFifo_.begin(), inFifo_.end(), 0.0f);
        std::fill(outAcc_.begin(), outAcc_.end(), 0.0f);
        pos_ = 0; outRead_ = 0;
    }
    int latency() const { return n_; }
    int size() const { return n_; }
    int hop() const { return hop_; }
    int bins() const { return fft_.bins(); }

    // Process one sample: returns the resynthesised sample (delayed by latency()).
    // F: callable(float* re, float* im) applied to each frame.
    template <class F>
    inline float tick(float x, F& onFrame)
    {
        inFifo_[(size_t)pos_] = x;
        const float y = outAcc_[(size_t)outRead_];
        outAcc_[(size_t)outRead_] = 0.0f;
        if (++outRead_ >= (int)outAcc_.size()) outRead_ = 0;
        if (++pos_ >= n_) pos_ = 0;
        if (++hopCount_ >= hop_)
        {
            hopCount_ = 0;
            // gather the last N input samples (oldest first), window, FFT
            for (int i = 0; i < n_; ++i) frame_[(size_t)i] = inFifo_[(size_t)((pos_ + i) % n_)] * win_[(size_t)i];
            fft_.forward(frame_.data(), re_.data(), im_.data());
            onFrame(re_.data(), im_.data());
            fft_.inverse(re_.data(), im_.data(), frame_.data());
            // overlap-add: frame sample i (input time t-N+1+i) is due N samples later
            const int total = (int)outAcc_.size();
            const int w = outRead_;   // frame sample i is read i samples from now -> latency N
            for (int i = 0; i < n_; ++i)
            {
                int idx = w + i; if (idx >= total) idx -= total;
                outAcc_[(size_t)idx] += frame_[(size_t)i] * win_[(size_t)i] * olaGain_;
            }
        }
        return y;
    }

    RealFft& fft() { return fft_; }

private:
    int n_ = 1024, hop_ = 256, pos_ = 0, outRead_ = 0, hopCount_ = 0;
    float olaGain_ = 1.0f;
    RealFft fft_;
    std::vector<float> win_, inFifo_, outAcc_, frame_, re_, im_;
};

// ---- phase vocoder analysis: true frequency (radians per sample) per bin -------------------
class PvAnalysis
{
public:
    void prepare(int n, int hop)
    {
        n_ = n; hop_ = hop; bins_ = n / 2 + 1;
        lastPhase_.assign((size_t)bins_, 0.0f);
    }
    void reset() { std::fill(lastPhase_.begin(), lastPhase_.end(), 0.0f); }
    // mag/phase from re/im, and true frequency per bin
    void analyse(const float* re, const float* im, float* mag, float* phase, float* freq)
    {
        const float binW = kTwoPi / (float)n_;
        for (int k = 0; k < bins_; ++k)
        {
            mag[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]);
            const float p = fastAtan2(im[k], re[k]);
            phase[k] = p;
            const float expected = binW * (float)k * (float)hop_;
            const float dev = princarg(p - lastPhase_[(size_t)k] - expected);
            freq[k] = binW * (float)k + dev / (float)hop_;
            lastPhase_[(size_t)k] = p;
        }
    }
private:
    int n_ = 1024, hop_ = 256, bins_ = 513;
    std::vector<float> lastPhase_;
};

// ---- phase-vocoder resynthesis with identity phase locking (Laroche & Dolson) ---------------
// Phases are accumulated only at spectral peaks; every other bin keeps its original phase offset
// to the peak that owns it, so each partial's main lobe stays coherent (no "phasey" smearing).
// The caller supplies, for every output bin j, the (fractional) source bin it reads from, and a
// function giving the output frequency (rad/sample) for a source peak.
class PvSynth
{
public:
    void prepare(int n, int hop)
    {
        n_ = n; hop_ = hop; bins_ = n / 2 + 1;
        acc_.assign((size_t)bins_, 0.0f); accPrev_.assign((size_t)bins_, 0.0f);
        isPeak_.assign((size_t)bins_, 0); wasPeak_.assign((size_t)bins_, 0);
        owner_.assign((size_t)bins_, 0);
    }
    void reset()
    {
        std::fill(acc_.begin(), acc_.end(), 0.0f); std::fill(accPrev_.begin(), accPrev_.end(), 0.0f);
        std::fill(wasPeak_.begin(), wasPeak_.end(), 0);
    }
    // mag/phase/freq: source analysis. srcPos[j]: source bin for output bin j (<0 = silent).
    // outFreq(p): output frequency for source peak p. Writes outPhase[j].
    template <class FreqFn>
    void synth(const float* mag, const float* phase, const float* freq, const float* srcPos, FreqFn outFreq, float* outPhase)
    {
        (void)freq;
        // 1. peaks and owners (each bin belongs to the nearest peak)
        int last = -1;
        for (int k = 0; k < bins_; ++k)
        {
            const bool pk = k > 0 && k < bins_ - 1 && mag[k] > mag[k - 1] && mag[k] >= mag[k + 1] && mag[k] > 1.0e-7f;
            isPeak_[(size_t)k] = pk ? 1 : 0;
        }
        int prevPk = -1;
        for (int k = 0; k < bins_; ++k)
        {
            if (isPeak_[(size_t)k])
            {
                // bins between the previous peak and this one: split at the magnitude minimum
                if (prevPk >= 0)
                {
                    int mn = prevPk;
                    for (int i = prevPk; i <= k; ++i) if (mag[i] < mag[mn]) mn = i;
                    for (int i = prevPk; i <= k; ++i) owner_[(size_t)i] = i < mn ? prevPk : k;
                }
                else for (int i = 0; i <= k; ++i) owner_[(size_t)i] = k;
                prevPk = k;
            }
        }
        for (int i = (prevPk < 0 ? 0 : prevPk); i < bins_; ++i) owner_[(size_t)i] = prevPk < 0 ? i : prevPk;
        (void)last;

        // 2. accumulate phase at peaks, continuing from the nearest previous-frame peak
        for (int k = 0; k < bins_; ++k)
        {
            if (!isPeak_[(size_t)k]) continue;
            int q = -1;
            for (int d = 0; d <= 3 && q < 0; ++d)
            {
                if (k - d >= 0 && wasPeak_[(size_t)(k - d)]) q = k - d;
                else if (k + d < bins_ && wasPeak_[(size_t)(k + d)]) q = k + d;
            }
            const float base = q >= 0 ? accPrev_[(size_t)q] : phase[k];
            acc_[(size_t)k] = princarg(base + outFreq(k) * (float)hop_);
        }
        // 3. output phases
        for (int j = 0; j < bins_; ++j)
        {
            const float s = srcPos[j];
            if (s < 0.0f || s > (float)(bins_ - 1)) { outPhase[j] = 0.0f; continue; }
            const int ks = (int)(s + 0.5f);
            const int p = owner_[(size_t)ks];
            outPhase[j] = isPeak_[(size_t)p] ? acc_[(size_t)p] + (phase[ks] - phase[p]) : phase[ks];
        }
        // 4. keep this frame's peaks for the next one
        for (int k = 0; k < bins_; ++k)
        {
            wasPeak_[(size_t)k] = isPeak_[(size_t)k];
            if (isPeak_[(size_t)k]) accPrev_[(size_t)k] = acc_[(size_t)k];
        }
    }
private:
    int n_ = 1024, hop_ = 256, bins_ = 513;
    std::vector<float> acc_, accPrev_;
    std::vector<uint8_t> isPeak_, wasPeak_;
    std::vector<int> owner_;
};

// ---- cepstral envelope (liftered real cepstrum) ----------------------------------------------
class CepstralEnvelope
{
public:
    void prepare(int n)
    {
        n_ = n; bins_ = n / 2 + 1;
        fft_.prepare(n);
        buf_.assign((size_t)n, 0.0f);
        re_.assign((size_t)bins_, 0.0f); im_.assign((size_t)bins_, 0.0f);
    }
    // mag[bins] -> env[bins], keeping 'order' cepstral coefficients (smaller = smoother)
    void compute(const float* mag, float* env, int order)
    {
        for (int k = 0; k < bins_; ++k) { re_[(size_t)k] = std::log(mag[k] + 1.0e-9f); im_[(size_t)k] = 0.0f; }
        fft_.inverse(re_.data(), im_.data(), buf_.data());          // real cepstrum (symmetric)
        for (int i = order; i <= n_ - order; ++i) buf_[(size_t)i] = 0.0f;   // lifter
        fft_.forward(buf_.data(), re_.data(), im_.data());
        for (int k = 0; k < bins_; ++k) env[k] = std::exp(re_[(size_t)k]);
    }
private:
    int n_ = 1024, bins_ = 513;
    RealFft fft_;
    std::vector<float> buf_, re_, im_;
};

// tiny RNG for random phases
struct Rng
{
    uint32_t s = 0x12345678u;
    inline float uni() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s >> 8) * (1.0f / 16777216.0f); }
};

// fast sin/cos of an arbitrary angle (wraps, then parabolic approximation with refinement)
inline void fastSinCos(float a, float& s, float& c)
{
    a = princarg(a);
    auto sinp = [](float x) {   // x in [-pi, pi]
        const float B = 4.0f / kPi, C = -4.0f / (kPi * kPi);
        float y = B * x + C * x * std::fabs(x);
        return 0.225f * (y * std::fabs(y) - y) + y;
    };
    s = sinp(a);
    float b = a + 1.57079633f; if (b > kPi) b -= kTwoPi;
    c = sinp(b);
}

} // namespace spectra
