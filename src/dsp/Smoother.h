#pragma once

#include <cmath>
#include <algorithm>
#include "dsp/DenormalGuard.h"

namespace clone_signal::dsp {

// First-order exponential (one-pole) parameter smoother computed per sample.
// Eliminates zipper noise when modulating delay, depth, feedback, filter cutoff, or mix.
class OnePoleSmoother {
public:
    void prepare(double sampleRate, double timeConstantMs, float initialValue = 0.0f) noexcept {
        sampleRate_ = std::max(1.0, sampleRate);
        setTimeConstantMs(timeConstantMs);
        current_ = initialValue;
        target_ = initialValue;
    }

    void setTimeConstantMs(double timeConstantMs) noexcept {
        const double tauSec = std::max(0.0001, timeConstantMs * 0.001);
        coeff_ = static_cast<float>(1.0 - std::exp(-1.0 / (tauSec * sampleRate_)));
    }

    void setTarget(float value) noexcept {
        target_ = value;
    }

    void snap(float value) noexcept {
        current_ = value;
        target_ = value;
    }

    inline float next() noexcept {
        const float diff = target_ - current_;
        if (std::fabs(diff) < 1.0e-7f) {
            current_ = target_;
            return current_;
        }
        current_ += coeff_ * diff;
        current_ = flushDenormal(current_);
        return current_;
    }

    inline float current() const noexcept { return current_; }
    inline float target() const noexcept { return target_; }

private:
    double sampleRate_{48000.0};
    float coeff_{0.002f};
    float current_{0.0f};
    float target_{0.0f};
};

} // namespace clone_signal::dsp

