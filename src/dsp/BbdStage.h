#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "dsp/DenormalGuard.h"
#include "dsp/LfoEngine.h"
#include "dsp/SvFilter.h"

namespace clone_signal::dsp {

// Models the analog Bucket Brigade Device (MN3005 / MN3007 / MN3207) coloration stage
// for a single delay voice:
//   1. Pre-Emphasis high-shelf before BBD non-linearity
//   2. Asymmetric BBD soft-clipping saturation + DC blocker
//   3. Dynamic BBD Clock reconstruction LPF (with optional Clock Tracking vs delay time)
//   4. Organic BBD noise floor (filtered by reconstruction LPF & De-Emphasis)
//   5. Exact complementary De-Emphasis high-shelf after the BBD stage
class BbdVoiceStage {
public:
    void prepare(double sampleRate, uint32_t noiseSeed) noexcept {
        sampleRate_ = std::max(8000.0, sampleRate);
        preEmph_.prepare(sampleRate_);
        deEmph_.prepare(sampleRate_);
        clockLpf_.prepare(sampleRate_);
        dcBlocker_.prepare(sampleRate_, 10.0f);
        rng_.seed(noiseSeed);
        lastPreEmph_ = -1.0f;
        lastCutoffHz_ = -1.0f;
        reset();
    }

    void reset() noexcept {
        preEmph_.reset();
        deEmph_.reset();
        clockLpf_.reset();
        dcBlocker_.reset();
    }

    // Pre-delay processing: Pre-Emphasis + Asymmetric BBD Input Saturation
    inline float processPreDelay(float x, float drive, float preEmphasis) noexcept {
        updateEmphasisIfNeeded(preEmphasis);

        float sig = (preEmphasis > 1.0e-4f) ? preEmph_.process(x) : x;

        if (drive > 1.0e-4f) {
            sig = saturateBbdAsymmetricCached(sig, drive);
            sig = dcBlocker_.process(sig);
        }

        return flushDenormal(sig);
    }

    // Post-delay processing: BBD Noise injection + Clock LPF (+ optional Clock Tracking) + De-Emphasis
    inline float processPostDelay(float delayedSample,
                                  float baseCutoffHz,
                                  bool clockTracking,
                                  float currentDelayMs,
                                  float preEmphasis,
                                  float noiseLinearGain) noexcept {
        updateEmphasisIfNeeded(preEmphasis);

        float sig = delayedSample;

        // Subtle organic BBD clock/thermal hiss (injected before reconstruction LPF & De-Emphasis)
        if (noiseLinearGain > 0.0f) {
            // Convert uniform [-1, 1] (RMS = 1/sqrt(3)) so RMS matches requested dB level accurately
            sig += rng_.nextBipolar() * (noiseLinearGain * 1.7320508f);
        }

        // Compute effective BBD reconstruction LPF cutoff (sub-rate coefficient update every 4 samples
        // when Clock Tracking is active: 12 kHz control rate at 48 kHz = zero artifacts, 3x lower CPU).
        float effCutoff = baseCutoffHz;
        const bool lpfActive = clockTracking || (baseCutoffHz < 21900.0f);
        if (lpfActive) {
            if (++trackDecimCounter_ >= 4u || lastCutoffHz_ < 0.0f || !clockTracking) {
                trackDecimCounter_ = 0u;
                if (clockTracking) {
                    constexpr float kRefDelayMs = 6.0f;
                    const float ratio = kRefDelayMs / std::max(1.5f, currentDelayMs);
                    const float trackedScale = std::clamp(std::pow(ratio, 0.70f), 0.16f, 1.35f);
                    effCutoff = std::clamp(baseCutoffHz * trackedScale, 800.0f, 22000.0f);
                }
                if (std::fabs(effCutoff - lastCutoffHz_) > 1.5f) {
                    clockLpf_.setLowPass(effCutoff, 0.70710678f);
                    lastCutoffHz_ = effCutoff;
                }
            }
            sig = clockLpf_.process(sig);
        }

        // Complementary De-Emphasis restores treble balance while smoothing saturation grain & hiss
        if (preEmphasis > 1.0e-4f) {
            sig = deEmph_.process(sig);
        }

        return flushDenormal(sig);
    }

    // Asymmetric soft-clipping transfer function mimicking MN3005/MN3007/MN3207 BBD stages.
    // Smooth odd + warm 2nd-order even harmonics with zero DC offset at x = 0.
    static inline float saturateBbdAsymmetric(float x, float drive) noexcept {
        const float d = std::clamp(drive, 0.0f, 1.0f);
        const float gain = 1.0f + 5.0f * d * d;
        const float bias = 0.20f * d;
        const float tanhBias = std::tanh(bias);
        const float sech2Bias = 1.0f - tanhBias * tanhBias;

        // Asymmetric soft clip anchored at origin (f(0) == 0)
        const float raw = std::tanh(gain * x + bias) - tanhBias;

        // Gentle second-stage soft asymmetric warmth for upper harmonics
        const float asym = raw + 0.08f * d * (raw * raw);

        // Compensate small-signal slope partially so Drive feels lush without harsh level jump
        const float smallSignalSlope = std::max(0.2f, gain * sech2Bias);
        const float makeup = 1.0f / std::pow(smallSignalSlope, 0.75f);
        return asym * makeup;
    }

private:
    inline float saturateBbdAsymmetricCached(float x, float drive) noexcept {
        if (std::fabs(drive - cachedDrive_) > 1.0e-4f) {
            cachedDrive_ = std::clamp(drive, 0.0f, 1.0f);
            cachedGain_ = 1.0f + 5.0f * cachedDrive_ * cachedDrive_;
            cachedBias_ = 0.20f * cachedDrive_;
            cachedTanhBias_ = std::tanh(cachedBias_);
            const float sech2Bias = 1.0f - cachedTanhBias_ * cachedTanhBias_;
            const float smallSignalSlope = std::max(0.2f, cachedGain_ * sech2Bias);
            cachedMakeup_ = 1.0f / std::pow(smallSignalSlope, 0.75f);
        }
        const float raw = std::tanh(cachedGain_ * x + cachedBias_) - cachedTanhBias_;
        const float asym = raw + 0.08f * cachedDrive_ * (raw * raw);
        return asym * cachedMakeup_;
    }

    inline void updateEmphasisIfNeeded(float preEmphasis) noexcept {
        if (std::fabs(preEmphasis - lastPreEmph_) > 1.0e-4f) {
            lastPreEmph_ = preEmphasis;
            const float gainDb = 9.0f * std::clamp(preEmphasis, 0.0f, 1.0f);
            preEmph_.setHighShelf(2200.0f, 0.65f, +gainDb);
            deEmph_.setHighShelf(2200.0f, 0.65f, -gainDb);
        }
    }

    double sampleRate_{48000.0};
    ZdfSvf preEmph_{};
    ZdfSvf deEmph_{};
    ZdfSvf clockLpf_{};
    DcBlocker dcBlocker_{};
    FastRng rng_{};

    float lastPreEmph_{-1.0f};
    float lastCutoffHz_{-1.0f};
    uint32_t trackDecimCounter_{0u};

    float cachedDrive_{-1.0f};
    float cachedGain_{1.0f};
    float cachedBias_{0.0f};
    float cachedTanhBias_{0.0f};
    float cachedMakeup_{1.0f};
};

} // namespace clone_signal::dsp
