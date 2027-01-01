#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "dsp/DenormalGuard.h"

namespace clone_signal::dsp {

enum class InterpolationMode : int {
    Linear = 0,
    CubicHermite = 1,
    Lagrange4 = 2,
    AllPass = 3,
};

// Real-time safe power-of-2 circular delay line.
// Buffer is allocated ONLY in prepare(); zero allocations or locks in process().
// Uses fast bitmasking (& mask_) instead of integer modulo (%).
class DelayLine {
public:
    void prepare(double sampleRate, double maxDelayMs = 120.0) {
        const double sr = std::max(8000.0, sampleRate);
        const uint32_t minSamples = static_cast<uint32_t>(std::ceil(sr * maxDelayMs * 0.001)) + 16u;

        uint32_t size = 64u;
        while (size < minSamples) {
            size <<= 1u;
        }

        buffer_.assign(size, 0.0f);
        mask_ = size - 1u;
        maxDelaySamples_ = static_cast<float>(size - 4u);
        reset();
    }

    void reset() noexcept {
        std::fill(buffer_.begin(), buffer_.end(), 0.0f);
        writeIndex_ = 0u;
        apPrevOut_ = 0.0f;
        apPrevIn_ = 0.0f;
        apLastIntDelay_ = 1;
    }

    inline void push(float sample) noexcept {
        buffer_[writeIndex_] = flushDenormal(sample);
        writeIndex_ = (writeIndex_ + 1u) & mask_;
    }

    // Read delayed sample at `delaySamples` (must be >= 1.0 and <= maxDelaySamples_).
    // Calling read() right after push() reads with delay = 1 corresponding to the sample just pushed.
    // Calling read() before push() means delay = 1 corresponds to the previous sample.
    // We standardize on: call read() BEFORE push(), so delaySamples = 0 would be current input,
    // and delaySamples = 1.0 reads the last pushed sample at (writeIndex_ - 1).
    inline float read(float delaySamples, InterpolationMode mode) noexcept {
        if (buffer_.empty()) return 0.0f;

        const float clamped = std::clamp(delaySamples, 1.5f, maxDelaySamples_);

        if (mode == InterpolationMode::AllPass) {
            return readAllPass(clamped);
        }

        // Exact fractional read position in the circular ring:
        // Most recently written sample is at writeIndex_ - 1 (which represents delay = 1.0).
        // So delay = D reads at position (writeIndex_ - D).
        const float delayFloor = std::floor(clamped);
        const int32_t intDelay = static_cast<int32_t>(delayFloor);
        // Fractional part toward the older sample:
        // readPos = writeIndex_ - intDelay - f, where f in [0, 1).
        // Let x0 = sample at intDelay (newer), x1 = sample at intDelay + 1 (older).
        // Wait: to keep standard ascending index notation (xm1, x0, x1, x2) with t in [0, 1):
        //   xm1 = sample at (intDelay - 1)   [at t = -1]
        //   x0  = sample at (intDelay)       [at t =  0]
        //   x1  = sample at (intDelay + 1)   [at t = +1]
        //   x2  = sample at (intDelay + 2)   [at t = +2]
        // Evaluated at t = clamped - delayFloor in [0, 1)!
        const float t = clamped - delayFloor;

        const uint32_t idx0 = (writeIndex_ - static_cast<uint32_t>(intDelay)) & mask_;
        const float x0 = buffer_[idx0];
        const float x1 = buffer_[(idx0 - 1u) & mask_];

        if (mode == InterpolationMode::Linear) {
            return x0 + t * (x1 - x0);
        }

        const float xm1 = buffer_[(idx0 + 1u) & mask_];
        const float x2  = buffer_[(idx0 - 2u) & mask_];

        if (mode == InterpolationMode::CubicHermite) {
            // 4-point, 3rd-order Hermite (Catmull-Rom) interpolation
            const float c0 = x0;
            const float c1 = 0.5f * (x1 - xm1);
            const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
            const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            return ((c3 * t + c2) * t + c1) * t + c0;
        }

        // 4-point, 3rd-order Lagrange interpolation (maximally flat around DC)
        const float tm1 = t - 1.0f;
        const float tm2 = t - 2.0f;
        const float tp1 = t + 1.0f;

        const float w_m1 = -t * tm1 * tm2 * (1.0f / 6.0f);
        const float w_0  =  tp1 * tm1 * tm2 * 0.5f;
        const float w_1  = -tp1 * t * tm2 * 0.5f;
        const float w_2  =  tp1 * t * tm1 * (1.0f / 6.0f);

        return w_m1 * xm1 + w_0 * x0 + w_1 * x1 + w_2 * x2;
    }

    uint32_t capacity() const noexcept { return static_cast<uint32_t>(buffer_.size()); }
    float maxDelaySamples() const noexcept { return maxDelaySamples_; }

private:
    inline float readAllPass(float delaySamples) noexcept {
        // 1st-order Thiran all-pass fractional delay.
        // Keep fractional delay d in [0.5, 1.5) so all-pass coefficient
        // eta = (1 - d) / (1 + d) stays safely inside [-0.2, +0.333],
        // guaranteeing unity magnitude response and unconditional stability.
        // When integer tap changes under modulation, use the buffer's adjacent
        // sample (x_{D+1}) as the numerator delay term to avoid transient pops.
        int32_t intDelay = static_cast<int32_t>(std::floor(delaySamples - 0.5f));
        if (intDelay < 1) intDelay = 1;
        const float frac = std::clamp(delaySamples - static_cast<float>(intDelay), 0.1f, 1.9f);
        const float eta = (1.0f - frac) / (1.0f + frac);

        const uint32_t idx0 = (writeIndex_ - static_cast<uint32_t>(intDelay)) & mask_;
        const float x0 = buffer_[idx0];
        const float x1 = buffer_[(idx0 - 1u) & mask_];

        // If integer delay stepped, blend apPrevOut slightly toward x0 to prevent clicks
        // on fast delay modulation while keeping true all-pass phase response.
        if (intDelay != apLastIntDelay_) {
            apPrevOut_ = 0.5f * (apPrevOut_ + x1);
            apLastIntDelay_ = intDelay;
        }

        const float y = flushDenormal(eta * (x0 - apPrevOut_) + x1);
        apPrevIn_ = x0;
        apPrevOut_ = y;
        return y;
    }

    std::vector<float> buffer_;
    uint32_t mask_{0u};
    uint32_t writeIndex_{0u};
    float maxDelaySamples_{0.0f};

    // State for 1st-order Thiran all-pass interpolation
    float apPrevOut_{0.0f};
    float apPrevIn_{0.0f};
    int32_t apLastIntDelay_{1};
};

} // namespace clone_signal::dsp

