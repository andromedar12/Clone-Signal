#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "dsp/DenormalGuard.h"

namespace clone_signal::dsp {

constexpr int kMaxVoices = 6;

// Tempo Sync musical subdivisions: Off (0) + 1/32 up to 8 Bars (17 subdivisions)
enum class TempoSyncMode : int {
    Off = 0,
    Div1_32 = 1,
    Div1_16T = 2,
    Div1_16 = 3,
    Div1_16D = 4,
    Div1_8T = 5,
    Div1_8 = 6,
    Div1_8D = 7,
    Div1_4T = 8,
    Div1_4 = 9,
    Div1_4D = 10,
    Div1_2T = 11,
    Div1_2 = 12,
    Div1_2D = 13,
    Bars1 = 14,
    Bars2 = 15,
    Bars4 = 16,
    Bars8 = 17,
    Count = 18
};

inline double tempoSyncBeatsPerCycle(TempoSyncMode mode) noexcept {
    switch (mode) {
        case TempoSyncMode::Div1_32:  return 0.125;
        case TempoSyncMode::Div1_16T: return 1.0 / 6.0;
        case TempoSyncMode::Div1_16:  return 0.25;
        case TempoSyncMode::Div1_16D: return 0.375;
        case TempoSyncMode::Div1_8T:  return 1.0 / 3.0;
        case TempoSyncMode::Div1_8:   return 0.5;
        case TempoSyncMode::Div1_8D:  return 0.75;
        case TempoSyncMode::Div1_4T:  return 2.0 / 3.0;
        case TempoSyncMode::Div1_4:   return 1.0;
        case TempoSyncMode::Div1_4D:  return 1.5;
        case TempoSyncMode::Div1_2T:  return 4.0 / 3.0;
        case TempoSyncMode::Div1_2:   return 2.0;
        case TempoSyncMode::Div1_2D:  return 3.0;
        case TempoSyncMode::Bars1:    return 4.0;
        case TempoSyncMode::Bars2:    return 8.0;
        case TempoSyncMode::Bars4:    return 16.0;
        case TempoSyncMode::Bars8:    return 32.0;
        case TempoSyncMode::Off:
        default:                      return 0.0;
    }
}

inline const char* tempoSyncName(int modeIndex) noexcept {
    static constexpr const char* kNames[] = {
        "Off",   "1/32",  "1/16T", "1/16",  "1/16D", "1/8T",
        "1/8",   "1/8D",  "1/4T",  "1/4",   "1/4D",  "1/2T",
        "1/2",   "1/2D",  "1 Bar", "2 Bars","4 Bars","8 Bars"
    };
    const int idx = std::clamp(modeIndex, 0, static_cast<int>(TempoSyncMode::Count) - 1);
    return kNames[idx];
}

// Fast, zero-allocation XorShift32 PRNG for per-voice Analog Drift & BBD Noise.
class FastRng {
public:
    explicit FastRng(uint32_t seed = 0x12345678u) noexcept : state_(seed ? seed : 0x9E3779B9u) {}

    void seed(uint32_t s) noexcept { state_ = s ? s : 0x9E3779B9u; }

    inline uint32_t nextU32() noexcept {
        uint32_t x = state_;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        state_ = x;
        return x;
    }

    // Uniform white noise in [-1.0f, +1.0f]
    inline float nextBipolar() noexcept {
        // Convert top 24 bits to [0, 1) then map to [-1, 1)
        const float u = static_cast<float>(nextU32() >> 8u) * (1.0f / 8388608.0f);
        return u - 1.0f;
    }

private:
    uint32_t state_{0x12345678u};
};

// Bounded Ornstein-Uhlenbeck / smoothed random walk generator.
// Produces organic, non-repeating very-low-frequency analog drift in [-1, +1].
class BoundedRandomWalk {
public:
    void prepare(double sampleRate, uint32_t seed, float cutoffHz = 0.25f) noexcept {
        rng_.seed(seed);
        sampleRate_ = std::max(1.0, sampleRate);
        // 2-pole cascaded very-low-frequency leaky integrator
        const double sr = sampleRate_;
        // Drive noise scaling compensated for sample rate so RMS stays constant across 44.1..192 kHz
        const double omega = 2.0 * 3.14159265358979323846 * static_cast<double>(cutoffHz);
        alpha_ = static_cast<float>(1.0 - std::exp(-omega / sr));
        // Analytical steady-state std dev of 1-pole filtered uniform[-1,1] noise is sqrt(alpha / 6).
        // Scale input noise so 2-pole output smoothly wanders within ~[-0.8, +0.8] before tanh bound.
        noiseGain_ = static_cast<float>(std::sqrt(6.0 / std::max(1.0e-7, static_cast<double>(alpha_))) * 0.75);
        reset();
    }

    void reset() noexcept {
        s1_ = 0.0f;
        s2_ = 0.0f;
    }

    inline float next() noexcept {
        const float w = rng_.nextBipolar() * noiseGain_;
        s1_ = flushDenormal(s1_ + alpha_ * (w - s1_));
        s2_ = flushDenormal(s2_ + alpha_ * (s1_ - s2_));
        // Smoothly bound inside (-1, +1)
        return std::tanh(s2_);
    }

private:
    FastRng rng_{};
    double sampleRate_{48000.0};
    float alpha_{0.0001f};
    float noiseGain_{1.0f};
    float s1_{0.0f};
    float s2_{0.0f};
};

// Evaluates LFO 1 continuous morphing waveform for phase in [0, 1).
// shape in [0, 1]:
//   0.000 -> Pure Sine
//   0.333 -> Rounded Triangle (Juno-106 style)
//   0.667 -> Pure Triangle
//   1.000 -> Exponential / Logarithmic sweep
// Returns bipolar value in [-1, +1].
inline float evalLfo1Shape(float phase, float shape) noexcept {
    constexpr float kTwoPi = 6.2831853071795864769f;
    // Wrap phase cleanly into [0, 1)
    float p = phase - std::floor(phase);

    // Pure Sine: 0 at p=0, +1 at p=0.25, 0 at p=0.5, -1 at p=0.75
    const float sineVal = std::sin(kTwoPi * p);

    // Pure Triangle with identical zero crossings & peaks to Sine
    float triVal = 0.0f;
    if (p < 0.25f) {
        triVal = 4.0f * p;
    } else if (p < 0.75f) {
        triVal = 2.0f - 4.0f * p;
    } else {
        triVal = 4.0f * p - 4.0f;
    }

    const float s = std::clamp(shape, 0.0f, 1.0f);
    if (s <= (1.0f / 3.0f)) {
        // Sine -> Rounded Triangle (Juno)
        constexpr float kJunoNorm = 1.0f / 0.97574313f; // 1 / tanh(2.2)
        const float junoTri = std::tanh(2.2f * triVal) * kJunoNorm;
        const float t = s * 3.0f;
        return sineVal + t * (junoTri - sineVal);
    }
    if (s <= (2.0f / 3.0f)) {
        // Rounded Triangle (Juno) -> Pure Triangle
        constexpr float kJunoNorm = 1.0f / 0.97574313f;
        const float junoTri = std::tanh(2.2f * triVal) * kJunoNorm;
        const float t = (s - (1.0f / 3.0f)) * 3.0f;
        return junoTri + t * (triVal - junoTri);
    }

    // Pure Triangle -> Exponential / Logarithmic curve
    const float u = 0.5f * (triVal + 1.0f); // [0, 1]
    constexpr float kExpK = 3.2f;
    constexpr float kExpDenom = 23.532530197f; // exp(3.2) - 1
    const float uExp = (std::exp(kExpK * u) - 1.0f) / kExpDenom;
    const float logExpVal = 2.0f * uExp - 1.0f;
    const float t = (s - (2.0f / 3.0f)) * 3.0f;
    return triVal + t * (logExpVal - triVal);
}

// Dual-LFO + Analog Drift modulation brain for up to 6 voices.
class LfoEngine {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_ = std::max(8000.0, sampleRate);
        invSampleRate_ = 1.0 / sampleRate_;
        for (int v = 0; v < kMaxVoices; ++v) {
            const uint32_t seedA = 0x243F6A88u ^ (static_cast<uint32_t>(v + 1) * 0x9E3779B9u);
            const uint32_t seedB = 0x85A308D3u ^ (static_cast<uint32_t>(v + 1) * 0x7F4A7C15u);
            rateWalk_[v].prepare(sampleRate_, seedA, 0.18f + 0.03f * static_cast<float>(v));
            phaseWalk_[v].prepare(sampleRate_, seedB, 0.27f + 0.04f * static_cast<float>(v));
        }
        reset();
    }

    void reset() noexcept {
        masterPhase1_ = 0.0;
        masterPhase2_ = 0.0;
        for (int v = 0; v < kMaxVoices; ++v) {
            voiceDriftPhase1_[v] = 0.0;
            voiceDriftPhase2_[v] = 0.0;
            rateWalk_[v].reset();
            phaseWalk_[v].reset();
            lastVoiceMod_[v] = 0.5f;
        }
    }

    struct StepInput {
        float lfo1RateHz;     // Effective LFO 1 rate in Hz (already resolved with Tempo Sync)
        float lfo1DepthMs;    // 0 .. 15 ms
        float lfo1Shape;      // 0 .. 1
        float lfo2RateHz;     // 0.5 .. 20 Hz
        float lfo2DepthMs;    // 0 .. 5 ms
        float phaseSpreadDeg; // 0 .. 360 deg
        float analogDrift;    // 0 .. 1
        float detuneSpread;   // 0 .. 1 (subtle voice rate detuning to break periodicity)
        int activeVoices;     // 1 .. 6
    };

    struct StepOutput {
        // Unipolar modulation delay in milliseconds [0 .. depth1 + depth2 + driftMargin]
        std::array<float, kMaxVoices> delayModMs{};
        // Normalized LFO visual position in [0, 1] per voice (for GUI scope)
        std::array<float, kMaxVoices> normalizedMod{};
    };

    inline void step(const StepInput& in, StepOutput& out) noexcept {
        constexpr float kTwoPi = 6.2831853071795864769f;
        // Subtle irrational voice rate detune ratios when detuneSpread > 0
        static constexpr std::array<float, kMaxVoices> kRateDetuneOffsets = {
            0.000f, -0.055f, +0.068f, -0.105f, +0.118f, -0.028f
        };

        const double dt = invSampleRate_;
        masterPhase1_ += static_cast<double>(in.lfo1RateHz) * dt;
        if (masterPhase1_ >= 1.0) masterPhase1_ -= std::floor(masterPhase1_);

        masterPhase2_ += static_cast<double>(in.lfo2RateHz) * dt;
        if (masterPhase2_ >= 1.0) masterPhase2_ -= std::floor(masterPhase2_);

        const float spreadCycles = in.phaseSpreadDeg * (1.0f / 360.0f);
        const int nVoices = std::clamp(in.activeVoices, 1, kMaxVoices);

        for (int v = 0; v < nVoices; ++v) {
            const float rWalk = rateWalk_[v].next();
            const float pWalk = phaseWalk_[v].next();

            // Voice-independent rate drift (bounded +/- 25% at 100% drift) + detune spread
            const float detuneRatio = 1.0f + kRateDetuneOffsets[v] * in.detuneSpread;
            const float rateDriftDelta = in.analogDrift * (0.25f * rWalk);
            const double extraRate1 = (static_cast<double>(detuneRatio - 1.0f) + static_cast<double>(rateDriftDelta))
                                      * static_cast<double>(in.lfo1RateHz);
            const double extraRate2 = (static_cast<double>(detuneRatio - 1.0f) * 0.5 + static_cast<double>(rateDriftDelta) * 0.7)
                                      * static_cast<double>(in.lfo2RateHz);

            voiceDriftPhase1_[v] += extraRate1 * dt;
            voiceDriftPhase1_[v] -= std::floor(voiceDriftPhase1_[v]);

            voiceDriftPhase2_[v] += extraRate2 * dt;
            voiceDriftPhase2_[v] -= std::floor(voiceDriftPhase2_[v]);

            // When drift & detune are 0, gently relax accumulated drift phase so voices stay phase-locked
            if (in.analogDrift < 1.0e-5f && in.detuneSpread < 1.0e-5f) {
                voiceDriftPhase1_[v] = 0.0;
                voiceDriftPhase2_[v] = 0.0;
            }

            const float basePhaseOffset = static_cast<float>(v) * spreadCycles;
            const float phaseJitter = in.analogDrift * 0.16f * pWalk;

            const float p1 = static_cast<float>(masterPhase1_ + voiceDriftPhase1_[v]) + basePhaseOffset + phaseJitter;
            const float p2 = static_cast<float>(masterPhase2_ + voiceDriftPhase2_[v]) + basePhaseOffset + phaseJitter * 0.5f;

            const float lfo1Bipolar = evalLfo1Shape(p1, in.lfo1Shape);
            const float lfo2Bipolar = std::sin(kTwoPi * (p2 - std::floor(p2)));

            const float lfo1Uni = 0.5f * (lfo1Bipolar + 1.0f);
            const float lfo2Uni = 0.5f * (lfo2Bipolar + 1.0f);

            // Micro-delay analog wander (0 .. +0.6 ms) when drift > 0
            const float delayWanderMs = in.analogDrift * 0.30f * (pWalk + 1.0f);

            out.delayModMs[v] = in.lfo1DepthMs * lfo1Uni + in.lfo2DepthMs * lfo2Uni + delayWanderMs;

            // Combined visual indicator [0, 1]
            const float totalDepth = in.lfo1DepthMs + in.lfo2DepthMs;
            if (totalDepth > 1.0e-4f) {
                out.normalizedMod[v] = std::clamp((in.lfo1DepthMs * lfo1Uni + in.lfo2DepthMs * lfo2Uni) / totalDepth, 0.0f, 1.0f);
            } else {
                out.normalizedMod[v] = lfo1Uni;
            }
            lastVoiceMod_[v] = out.normalizedMod[v];
        }
    }

    const std::array<float, kMaxVoices>& lastVoiceMod() const noexcept { return lastVoiceMod_; }

private:
    double sampleRate_{48000.0};
    double invSampleRate_{1.0 / 48000.0};
    double masterPhase1_{0.0};
    double masterPhase2_{0.0};

    std::array<double, kMaxVoices> voiceDriftPhase1_{};
    std::array<double, kMaxVoices> voiceDriftPhase2_{};
    std::array<BoundedRandomWalk, kMaxVoices> rateWalk_{};
    std::array<BoundedRandomWalk, kMaxVoices> phaseWalk_{};
    std::array<float, kMaxVoices> lastVoiceMod_{};
};

} // namespace clone_signal::dsp

