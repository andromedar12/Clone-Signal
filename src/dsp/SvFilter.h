#pragma once

#include <algorithm>
#include <cmath>
#include "dsp/DenormalGuard.h"

namespace clone_signal::dsp {

// Trapezoidal Zero-Delay Feedback (ZDF) State Variable Filter (Andrew Simper / Cytomic).
// Unconditionally stable under audio-rate cutoff modulation (ideal for BBD Clock Tracking,
// modulated Wet HPF, Pre/De-Emphasis, and symmetric Wet Tilt EQ).
class ZdfSvf {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_ = std::max(8000.0, sampleRate);
        invSampleRate_ = 1.0 / sampleRate_;
        reset();
    }

    void reset() noexcept {
        ic1eq_ = 0.0f;
        ic2eq_ = 0.0f;
    }

    // Standard 2-pole LP / HP / BP coefficients (Q = 0.70710678 for Butterworth)
    inline void setLowPass(float cutoffHz, float q = 0.70710678f) noexcept {
        const float fc = std::clamp(cutoffHz, 10.0f, static_cast<float>(sampleRate_ * 0.46));
        const float g = std::tan(3.14159265358979323846f * fc * static_cast<float>(invSampleRate_));
        k_ = 1.0f / std::max(0.1f, q);
        a1_ = 1.0f / (1.0f + g * (g + k_));
        a2_ = g * a1_;
        a3_ = g * a2_;
        m0_ = 0.0f;
        m1_ = 0.0f;
        m2_ = 1.0f;
    }

    inline void setHighPass(float cutoffHz, float q = 0.70710678f) noexcept {
        const float fc = std::clamp(cutoffHz, 10.0f, static_cast<float>(sampleRate_ * 0.46));
        const float g = std::tan(3.14159265358979323846f * fc * static_cast<float>(invSampleRate_));
        k_ = 1.0f / std::max(0.1f, q);
        a1_ = 1.0f / (1.0f + g * (g + k_));
        a2_ = g * a1_;
        a3_ = g * a2_;
        m0_ = 1.0f;
        m1_ = -k_;
        m2_ = -1.0f;
    }

    // Exact Cytomic High-Shelf: 0 dB at DC, gainDb/2 at cutoffHz, gainDb at Nyquist.
    inline void setHighShelf(float cutoffHz, float q, float gainDb) noexcept {
        if (std::fabs(gainDb) < 1.0e-4f) {
            setBypassCoeffs();
            return;
        }
        const float fc = std::clamp(cutoffHz, 20.0f, static_cast<float>(sampleRate_ * 0.45));
        const float A = std::pow(10.0f, gainDb * (1.0f / 40.0f));
        const float g = std::tan(3.14159265358979323846f * fc * static_cast<float>(invSampleRate_)) * std::sqrt(A);
        k_ = 1.0f / std::max(0.2f, q);
        a1_ = 1.0f / (1.0f + g * (g + k_));
        a2_ = g * a1_;
        a3_ = g * a2_;
        m0_ = A * A;
        m1_ = k_ * A * (1.0f - A);
        m2_ = 1.0f - A * A;
        outScale_ = 1.0f;
    }

    // Symmetric analog Tilt EQ pivoting around pivotHz:
    //   DC: -tiltDb, pivotHz: 0 dB, Nyquist: +tiltDb.
    // Built from a single normalized High-Shelf of +2*tiltDb scaled by 10^(-tiltDb/20).
    inline void setTilt(float pivotHz, float tiltDb) noexcept {
        if (std::fabs(tiltDb) < 1.0e-4f) {
            setBypassCoeffs();
            return;
        }
        const float fc = std::clamp(pivotHz, 100.0f, static_cast<float>(sampleRate_ * 0.4));
        const float A = std::pow(10.0f, tiltDb * (1.0f / 20.0f)); // sqrt(10^(2*tiltDb/20))
        const float g = std::tan(3.14159265358979323846f * fc * static_cast<float>(invSampleRate_)) * std::sqrt(A);
        // Gentle Q = 0.50 (k = 2.0) gives a smooth 6 dB/oct mastering tilt curve
        k_ = 2.0f;
        a1_ = 1.0f / (1.0f + g * (g + k_));
        a2_ = g * a1_;
        a3_ = g * a2_;
        m0_ = A * A;
        m1_ = k_ * A * (1.0f - A);
        m2_ = 1.0f - A * A;
        outScale_ = 1.0f / A;
    }

    inline float process(float v0) noexcept {
        const float v3 = v0 - ic2eq_;
        const float v1 = a1_ * ic1eq_ + a2_ * v3;
        const float v2 = ic2eq_ + a2_ * ic1eq_ + a3_ * v3;
        ic1eq_ = flushDenormal(2.0f * v1 - ic1eq_);
        ic2eq_ = flushDenormal(2.0f * v2 - ic2eq_);
        return outScale_ * (m0_ * v0 + m1_ * v1 + m2_ * v2);
    }

private:
    inline void setBypassCoeffs() noexcept {
        k_ = 1.41421356f;
        a1_ = 1.0f;
        a2_ = 0.0f;
        a3_ = 0.0f;
        m0_ = 1.0f;
        m1_ = 0.0f;
        m2_ = 0.0f;
        outScale_ = 1.0f;
    }

    double sampleRate_{48000.0};
    double invSampleRate_{1.0 / 48000.0};

    float k_{1.41421356f};
    float a1_{1.0f};
    float a2_{0.0f};
    float a3_{0.0f};
    float m0_{1.0f};
    float m1_{0.0f};
    float m2_{0.0f};
    float outScale_{1.0f};

    float ic1eq_{0.0f};
    float ic2eq_{0.0f};
};

// Lightweight 1-pole DC blocker (~10 Hz) to eliminate any DC offset produced by
// asymmetric BBD saturation inside feedback loops.
class DcBlocker {
public:
    void prepare(double sampleRate, float cutoffHz = 10.0f) noexcept {
        const double sr = std::max(8000.0, sampleRate);
        r_ = static_cast<float>(std::exp(-2.0 * 3.14159265358979323846 * static_cast<double>(cutoffHz) / sr));
        reset();
    }

    void reset() noexcept {
        x1_ = 0.0f;
        y1_ = 0.0f;
    }

    inline float process(float x) noexcept {
        const float y = flushDenormal(x - x1_ + r_ * y1_);
        x1_ = x;
        y1_ = y;
        return y;
    }

private:
    float r_{0.9985f};
    float x1_{0.0f};
    float y1_{0.0f};
};

} // namespace clone_signal::dsp

