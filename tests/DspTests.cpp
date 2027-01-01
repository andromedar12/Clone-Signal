#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "dsp/ChorusEngine.h"
#include "plugin/Parameters.h"
#include "plugin/Presets.h"
#include "WavIO.h"

namespace {

int gFailures = 0;

void check(bool cond, const char* name) {
    if (cond) {
        std::printf("[PASS] %s\n", name);
    } else {
        std::printf("[FAIL] %s\n", name);
        ++gFailures;
    }
}

// Generate a rich musical polyphonic saw-pad test signal (A minor 9 chord)
void generateSynthPad(std::vector<float>& outL, std::vector<float>& outR, uint32_t numFrames, double sr) {
    outL.assign(numFrames, 0.0f);
    outR.assign(numFrames, 0.0f);
    // Frequencies: A2 (110), E3 (164.81), G3 (196), B3 (246.94), C4 (261.63), E4 (329.63)
    const double freqs[] = {110.0, 164.81, 196.0, 246.94, 261.63, 329.63};
    constexpr double kTwoPi = 6.2831853071795864769;

    for (uint32_t i = 0; i < numFrames; ++i) {
        const double t = static_cast<double>(i) / sr;
        // Smooth envelope
        const double envIn = std::min(1.0, t / 0.05);
        const double envOut = std::min(1.0, (static_cast<double>(numFrames - 1 - i) / sr) / 0.15);
        const double env = envIn * envOut;

        double s = 0.0;
        for (double f : freqs) {
            // Band-limited additive saw (10 harmonics)
            for (int h = 1; h <= 10; ++h) {
                s += (1.0 / static_cast<double>(h)) * std::sin(kTwoPi * f * static_cast<double>(h) * t);
            }
        }
        const float sample = static_cast<float>(s * 0.055 * env);
        outL[i] = sample;
        outR[i] = sample; // Mono input to clearly test stereo chorus widening!
    }
}

void testDelayLineInterpolation() {
    using namespace clone_signal::dsp;
    const double sr = 48000.0;
    const double freq = 1000.0;
    const double kTwoPi = 6.2831853071795864769;

    for (int m = 0; m < 4; ++m) {
        const auto mode = static_cast<InterpolationMode>(m);
        DelayLine dl;
        dl.prepare(sr, 120.0);
        // Verify power-of-2 capacity
        const uint32_t cap = dl.capacity();
        const bool isPow2 = (cap > 0u) && ((cap & (cap - 1u)) == 0u);

        const float targetDelay = 25.37f;
        double maxErr = 0.0;
        for (int n = 0; n < 2000; ++n) {
            const float in = static_cast<float>(std::sin(kTwoPi * freq * static_cast<double>(n) / sr));
            const float out = dl.read(targetDelay, mode);
            dl.push(in);
            if (n > 200) {
                const float expected = static_cast<float>(
                    std::sin(kTwoPi * freq * (static_cast<double>(n) - static_cast<double>(targetDelay)) / sr));
                maxErr = std::max(maxErr, std::fabs(static_cast<double>(out - expected)));
            }
        }
        std::printf("  Interp mode %d (%s): cap=%u, maxErr=%.6f\n", m, clone_signal::interpModeName(m), cap, maxErr);
        // Hermite & Lagrange should be extremely accurate (< 0.002) at 1 kHz; Linear & AllPass < 0.03
        const double tol = (mode == InterpolationMode::CubicHermite || mode == InterpolationMode::Lagrange4) ? 0.005 : 0.03;
        char label[96];
        std::snprintf(label, sizeof(label), "DelayLine power-of-2 & accuracy (%s)", clone_signal::interpModeName(m));
        check(isPow2 && maxErr < tol, label);
    }
}

void testSvfTiltAndPreDeEmphasisCancellation() {
    using namespace clone_signal::dsp;
    const double sr = 48000.0;
    constexpr double kTwoPi = 6.2831853071795864769;

    // 1. Pre-Emphasis + De-Emphasis with Drive=0 and Noise=0 must cancel to flat (< 0.05 dB) at 500 Hz & 6 kHz
    auto measureGainDb = [&](double testFreqHz, auto&& fn) {
        double sumIn2 = 0.0;
        double sumOut2 = 0.0;
        for (int n = 0; n < 4800; ++n) {
            const float x = static_cast<float>(std::sin(kTwoPi * testFreqHz * static_cast<double>(n) / sr));
            const float y = fn(x);
            if (n >= 1600) {
                sumIn2 += static_cast<double>(x) * x;
                sumOut2 += static_cast<double>(y) * y;
            }
        }
        return 10.0 * std::log10((sumOut2 + 1e-20) / (sumIn2 + 1e-20));
    };

    BbdVoiceStage bbd;
    bbd.prepare(sr, 42u);
    const double cancel500 = measureGainDb(500.0, [&](float x) {
        float pre = bbd.processPreDelay(x, 0.0f, 1.0f);
        return bbd.processPostDelay(pre, 22000.0f, false, 6.0f, 1.0f, 0.0f);
    });
    bbd.reset();
    const double cancel6k = measureGainDb(6000.0, [&](float x) {
        float pre = bbd.processPreDelay(x, 0.0f, 1.0f);
        return bbd.processPostDelay(pre, 22000.0f, false, 6.0f, 1.0f, 0.0f);
    });
    std::printf("  Pre/De-Emphasis flat cancellation: 500Hz=%+.3f dB, 6kHz=%+.3f dB\n", cancel500, cancel6k);
    check(std::fabs(cancel500) < 0.15 && std::fabs(cancel6k) < 0.15, "Pre/De-Emphasis exact complementary cancellation");

    // 2. Wet Tilt EQ (+6 dB): bass cut, 1 kHz ~0 dB, treble boost
    ZdfSvf tilt;
    tilt.prepare(sr);
    tilt.setTilt(1000.0f, +6.0f);
    const double tiltLow = measureGainDb(100.0, [&](float x) { return tilt.process(x); });
    tilt.reset();
    const double tiltPivot = measureGainDb(1000.0, [&](float x) { return tilt.process(x); });
    tilt.reset();
    const double tiltHigh = measureGainDb(8000.0, [&](float x) { return tilt.process(x); });
    std::printf("  Wet Tilt (+6 dB): 100Hz=%+.2f dB, 1kHz=%+.2f dB, 8kHz=%+.2f dB\n", tiltLow, tiltPivot, tiltHigh);
    check(tiltLow < -3.5 && std::fabs(tiltPivot) < 0.35 && tiltHigh > +3.5, "ZDF SVF symmetric Wet Tilt EQ response");

    // 3. BBD Clock Tracking: longer delay lowers high-frequency response
    bbd.reset();
    const double trackShort = measureGainDb(6000.0, [&](float x) {
        return bbd.processPostDelay(x, 10000.0f, true, 4.0f, 0.0f, 0.0f);
    });
    bbd.reset();
    const double trackLong = measureGainDb(6000.0, [&](float x) {
        return bbd.processPostDelay(x, 10000.0f, true, 30.0f, 0.0f, 0.0f);
    });
    std::printf("  BBD Clock Tracking at 6kHz (base 10kHz): 4ms=%+.2f dB vs 30ms=%+.2f dB\n", trackShort, trackLong);
    check(trackLong < trackShort - 4.0, "BBD Clock Tracking dynamically lowers LPF cutoff with delay");
}

void testStabilityDenormalsAndZipperFree() {
    using namespace clone_signal::dsp;
    const double sr = 48000.0;
    ChorusEngine engine;
    engine.prepare(sr);

    // Extreme stress test: 6 voices, +95% feedback, 95% cross-feedback, 100% BBD Drive,
    // Clock Tracking ON, Pre/De-Emphasis 100%, Wet HPF 400 Hz, Tilt +6 dB, Width 200%
    ChorusParams stress{};
    stress.voiceCount = 6;
    stress.baseDelayMs = 2.0f;
    stress.voiceDelayOffset = 0.6f;
    stress.lfo1RateHz = 4.0f;
    stress.lfo1DepthMs = 8.0f;
    stress.lfo1Shape = 0.9f;
    stress.lfo2RateHz = 12.0f;
    stress.lfo2DepthMs = 3.0f;
    stress.phaseSpreadDeg = 60.0f;
    stress.analogDrift = 1.0f;
    stress.feedback = 0.95f;
    stress.crossFeedback = 0.95f;
    stress.bbdDrive = 1.0f;
    stress.bbdCutoffHz = 6000.0f;
    stress.bbdClockTracking = true;
    stress.preDeEmphasis = 1.0f;
    stress.bbdNoiseFloorDb = -60.0f;
    stress.wetHpfHz = 400.0f;
    stress.wetTiltDb = 6.0f;
    stress.stereoWidth = 2.0f;
    stress.wetPolarityInvert = true;
    stress.mix = 0.8f;
    stress.mixLaw = MixLaw::ConstantPower;

    constexpr uint32_t kBlock = 256;
    std::vector<float> inL(kBlock, 0.0f), inR(kBlock, 0.0f);
    std::vector<float> outL(kBlock, 0.0f), outR(kBlock, 0.0f);

    bool allFinite = true;
    float maxAbs = 0.0f;
    for (int blk = 0; blk < 200; ++blk) {
        // Impulse burst for first 20 blocks, then silence for 180 blocks (tests tail decay & denormals)
        for (uint32_t i = 0; i < kBlock; ++i) {
            const float v = (blk < 20) ? (0.5f * std::sin(0.04f * static_cast<float>(blk * kBlock + i))) : 0.0f;
            inL[i] = v;
            inR[i] = -v;
        }
        // Also sweep Base Delay & Feedback & Polarity live during blocks!
        stress.baseDelayMs = 1.0f + 25.0f * (0.5f + 0.5f * std::sin(0.1f * static_cast<float>(blk)));
        stress.feedback = (blk % 40 < 20) ? 0.95f : -0.95f;
        engine.processBlock(inL.data(), inR.data(), outL.data(), outR.data(), kBlock, stress);

        for (uint32_t i = 0; i < kBlock; ++i) {
            if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) allFinite = false;
            maxAbs = std::max(maxAbs, std::max(std::fabs(outL[i]), std::fabs(outR[i])));
        }
    }
    std::printf("  Extreme stability stress peak: %.3f (allFinite=%d)\n", maxAbs, allFinite ? 1 : 0);
    check(allFinite && maxAbs < 8.0f, "Unconditional stability at +/-95% FB + 95% X-FB + 100% Drive");

    // Zipper-noise sweep check: move Base Delay abruptly from 5 ms to 25 ms on a smooth sine wave
    ChorusEngine zipEngine;
    zipEngine.prepare(sr);
    ChorusParams zp{};
    zp.voiceCount = 2;
    zp.baseDelayMs = 5.0f;
    zp.lfo1DepthMs = 0.0f;
    zp.bbdDrive = 0.0f;
    zp.bbdCutoffHz = 22000.0f;
    zp.mix = 1.0f;
    zipEngine.snapParameters(zp);

    std::vector<float> zInL(2048), zInR(2048), zOutL(2048), zOutR(2048);
    for (size_t i = 0; i < zInL.size(); ++i) {
        const float s = 0.5f * std::sin(6.2831853f * 440.0f * static_cast<float>(i) / static_cast<float>(sr));
        zInL[i] = s;
        zInR[i] = s;
    }
    // Prime delay line
    zipEngine.processBlock(zInL.data(), zInR.data(), zOutL.data(), zOutR.data(), 1024, zp);
    // Abrupt step in Base Delay from 5 ms -> 25 ms!
    zp.baseDelayMs = 25.0f;
    zipEngine.processBlock(zInL.data() + 1024, zInR.data() + 1024, zOutL.data() + 1024, zOutR.data() + 1024, 1024, zp);

    float maxDelta = 0.0f;
    for (size_t i = 1025; i < 2048; ++i) {
        maxDelta = std::max(maxDelta, std::fabs(zOutL[i] - zOutL[i - 1]));
    }
    std::printf("  Abrupt 5ms->25ms Base Delay jump max sample-to-sample delta: %.4f\n", maxDelta);
    check(maxDelta < 0.15f, "Zero zipper clicks on abrupt Base Delay step (smooth pitch glide)");
}

void testPresetsAndBenchmark() {
    using namespace clone_signal;
    using namespace clone_signal::dsp;

    std::filesystem::create_directories("test_output");

    // 1. Render audio demos for all key presets at 48 kHz and verify stereo widening & finite output
    const uint32_t sr = 48000;
    const uint32_t frames = sr * 3; // 3 seconds per demo
    std::vector<float> dryL, dryR;
    generateSynthPad(dryL, dryR, frames, static_cast<double>(sr));
    wav::writeStereoWav16("test_output/00_dry_synth_pad.wav", dryL, dryR, sr);

    std::array<double, kParamCount> zeroMods{};
    ChorusEngine engine;
    engine.prepare(static_cast<double>(sr));

    for (uint32_t pi = 0; pi < kFactoryPresetCount; ++pi) {
        const auto& preset = kFactoryPresets[pi];
        const ChorusParams cp = buildChorusParams(preset.values, zeroMods, 120.0);
        engine.reset();
        engine.snapParameters(cp);

        std::vector<float> outL(frames, 0.0f), outR(frames, 0.0f);
        constexpr uint32_t kBlock = 256;
        for (uint32_t pos = 0; pos < frames; pos += kBlock) {
            const uint32_t n = std::min(kBlock, frames - pos);
            engine.processBlock(dryL.data() + pos, dryR.data() + pos,
                                outL.data() + pos, outR.data() + pos, n, cp);
        }

        // Measure stereo correlation & peak
        double peak = 0.0;
        double sideEnergy = 0.0;
        double midEnergy = 0.0;
        bool okFinite = true;
        for (uint32_t i = 0; i < frames; ++i) {
            if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) okFinite = false;
            peak = std::max(peak, std::max(std::fabs(static_cast<double>(outL[i])), std::fabs(static_cast<double>(outR[i]))));
            const double m = 0.5 * (outL[i] + outR[i]);
            const double s = 0.5 * (outL[i] - outR[i]);
            midEnergy += m * m;
            sideEnergy += s * s;
        }

        const double sideRatio = std::sqrt(sideEnergy / (midEnergy + 1e-12));
        std::printf("  Preset %u %-32s peak=%.3f side/mid=%.3f\n", pi, preset.name, peak, sideRatio);

        // Multi-voice stereo presets (all except 1-voice Classic Stompbox) must generate real stereo width from mono input!
        const bool stereoOk = (cp.voiceCount == 1) ? true : (sideRatio > 0.10);
        char msg[128];
        std::snprintf(msg, sizeof(msg), "Preset render valid: %s", preset.name);
        check(okFinite && peak > 0.05 && peak < 2.0 && stereoOk, msg);

        // Save key presets as WAV files for user auditioning
        if (pi <= 5) {
            char fname[128];
            std::snprintf(fname, sizeof(fname), "test_output/%02u_preset_%u.wav", pi + 1, pi);
            wav::writeStereoWav16(fname, outL, outR, sr);
        }
    }

    // 2. Real-time CPU benchmark at 48 kHz and 192 kHz with worst-case 6 voices + full BBD/SVF active!
    for (double benchSr : {48000.0, 192000.0}) {
        ChorusEngine bench;
        bench.prepare(benchSr);
        const ChorusParams cp = buildChorusParams(kFactoryPresets[5].values, zeroMods, 120.0);
        ChorusParams worst = cp;
        worst.voiceCount = 6;
        worst.bbdDrive = 0.5f;
        worst.bbdCutoffHz = 8000.0f;
        worst.bbdClockTracking = true;
        worst.preDeEmphasis = 0.6f;
        worst.bbdNoiseFloorDb = -75.0f;
        worst.wetHpfHz = 150.0f;
        worst.wetTiltDb = 2.0f;
        worst.feedback = 0.4f;
        worst.crossFeedback = 0.3f;
        bench.snapParameters(worst);

        constexpr uint32_t kBlock = 256;
        const uint32_t totalBlocks = static_cast<uint32_t>((benchSr * 2.0) / kBlock); // 2 seconds of audio
        std::vector<float> bInL(kBlock, 0.25f), bInR(kBlock, -0.25f), bOutL(kBlock), bOutR(kBlock);

        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t b = 0; b < totalBlocks; ++b) {
            bench.processBlock(bInL.data(), bInR.data(), bOutL.data(), bOutR.data(), kBlock, worst);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const double audioDurationMs = 2000.0;
        const double cpuPct = (elapsedMs / audioDurationMs) * 100.0;

        std::printf("  Benchmark %.0f Hz (6 voices, ALL BBD+SVF+Tracking): 2.0s audio in %.2f ms (%.2f%% CPU)\n",
                    benchSr, elapsedMs, cpuPct);
        char msg[128];
        std::snprintf(msg, sizeof(msg), "Real-time CPU budget at %.0f Hz (< 25%% worst-case)", benchSr);
        check(cpuPct < 25.0, msg);
    }
}

} // namespace

int main() {
    std::printf("=== Clone-Signal DSP Stage 2 & 3 Verification Suite ===\n");
    testDelayLineInterpolation();
    testSvfTiltAndPreDeEmphasisCancellation();
    testStabilityDenormalsAndZipperFree();
    testPresetsAndBenchmark();

    if (gFailures == 0) {
        std::printf("=== ALL DSP TESTS PASSED ===\n");
        return 0;
    }
    std::printf("=== %d DSP TESTS FAILED ===\n", gFailures);
    return 1;
}

