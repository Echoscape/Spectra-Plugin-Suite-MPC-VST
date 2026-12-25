// SpectraVis.h - live display data for the ECHOSCAPE Spectra pack's MPC screens.
//
// SPDX-License-Identifier: MIT    (c) 2026 ECHOSCAPE
//
// The MPC has no audio feed from a plugin, so the screen's moving parts are driven by read-only parameters the
// plugin writes itself (about 30 times a second). This analyses the plugin's output:
//   out[0 .. kBands-1]  spectrum, 24 log-spaced bands 40 Hz - 16 kHz, 0..1 = -66..-6 dB (+3 dB/oct display tilt)
//   out[kBands]         output peak, left   0..1 = -60..0 dBFS
//   out[kBands + 1]     output peak, right
// Bars rise instantly and fall at about 30 dB a second, like an analyser.
#pragma once

#include <cmath>
#include <vector>

#include "Spectral.h"

namespace spectra
{
class Vis
{
public:
    static constexpr int kBands = 24;
    static constexpr int kNumOut = kBands + 2;
    static constexpr int kN = 1024;
    static constexpr int kHop = 512;
    float out[kNumOut] = {};

    void prepare(double sampleRate)
    {
        sr_ = (float)sampleRate;
        fft_.prepare(kN);
        ring_.assign((size_t)kN, 0.0f);
        frame_.assign((size_t)kN, 0.0f);
        re_.assign((size_t)kN / 2 + 1, 0.0f);
        im_.assign((size_t)kN / 2 + 1, 0.0f);
        win_.resize((size_t)kN);
        for (int i = 0; i < kN; ++i) win_[(size_t)i] = 0.5f - 0.5f * std::cos(kTwoPi * i / kN);
        // band edges (bins), log spaced, at least one bin wide
        const float f0 = 40.0f, f1 = 16000.0f;
        for (int b = 0; b <= kBands; ++b)
        {
            const float f = f0 * std::pow(f1 / f0, (float)b / kBands);
            edge_[b] = (int)std::lround(f * kN / sr_);
        }
        for (int b = 0; b < kBands; ++b)
        {
            if (edge_[b + 1] <= edge_[b]) edge_[b + 1] = edge_[b] + 1;
            const float fc = f0 * std::pow(f1 / f0, (b + 0.5f) / kBands);
            tilt_[b] = 3.0f * std::log2(fc / 1000.0f);   // +3 dB/oct so pink noise reads flat
        }
        // fall per analysis frame (kHop samples): 30 dB/s on a 60 dB scale
        fall_ = 0.5f * kHop / sr_;
        reset();
    }

    void reset()
    {
        std::fill(ring_.begin(), ring_.end(), 0.0f);
        pos_ = 0; count_ = 0;
        pkL_ = pkR_ = 0.0f;
        for (float& v : out) v = 0.0f;
    }

    inline void push(float l, float r)
    {
        ring_[(size_t)pos_] = 0.5f * (l + r);
        if (++pos_ >= kN) pos_ = 0;
        const float al = std::fabs(l), ar = std::fabs(r);
        if (al > pkL_) pkL_ = al;
        if (ar > pkR_) pkR_ = ar;
        if (++count_ >= kHop) { count_ = 0; analyse(); }
    }

private:
    static float toUnit(float db, float lo, float hi)
    {
        const float u = (db - lo) / (hi - lo);
        return u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    }

    void fallTo(float& v, float target)
    {
        if (target >= v) v = target;
        else v = std::fmax(target, v - fall_);
    }

    void analyse()
    {
        for (int i = 0; i < kN; ++i) frame_[(size_t)i] = ring_[(size_t)((pos_ + i) % kN)] * win_[(size_t)i];
        fft_.forward(frame_.data(), re_.data(), im_.data());
        const float norm = 4.0f / kN;   // a full-scale sine reads 0 dB through the Hann window
        for (int b = 0; b < kBands; ++b)
        {
            float pk = 0.0f;
            for (int k = edge_[b]; k < edge_[b + 1] && k <= kN / 2; ++k)
            {
                const float m = (re_[(size_t)k] * re_[(size_t)k] + im_[(size_t)k] * im_[(size_t)k]);
                if (m > pk) pk = m;
            }
            const float db = 10.0f * std::log10(pk * norm * norm + 1.0e-12f) + tilt_[b];
            fallTo(out[b], toUnit(db, -66.0f, -6.0f));
        }
        fallTo(out[kBands], toUnit(20.0f * std::log10(pkL_ + 1.0e-9f), -60.0f, 0.0f));
        fallTo(out[kBands + 1], toUnit(20.0f * std::log10(pkR_ + 1.0e-9f), -60.0f, 0.0f));
        pkL_ = pkR_ = 0.0f;
    }

    RealFft fft_;
    std::vector<float> ring_, frame_, re_, im_, win_;
    int edge_[kBands + 1] = {};
    float tilt_[kBands] = {};
    float sr_ = 44100.0f, fall_ = 0.01f, pkL_ = 0.0f, pkR_ = 0.0f;
    int pos_ = 0, count_ = 0;
};
}  // namespace spectra
