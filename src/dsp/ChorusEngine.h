#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "dsp/BbdStage.h"
#include "dsp/DelayLine.h"
#include "dsp/DenormalGuard.h"
#include "dsp/LfoEngine.h"
#include "dsp/Smoother.h"
#include "dsp/SvFilter.h"

namespace clone_signal::dsp {

enum class MixLaw : int {
    Linear = 0,        // True 50/50 analog pedal summing behavior
    ConstantPower = 1, // Equal-power sin/cos crossfade
};

// Complete, plain-value parameter snapshot consumed by ChorusEngine.
// Already includes CLAP non-destructive modulation offsets (value + mod_offset) clamped to valid ranges.
struct ChorusParams {
    // Block A — Topology & Delay Lines
    int voiceCount{2};                                           // 1 .. 6
    float baseDelayMs{6.0f};                                     // 0.5 .. 40.0 ms
    float voiceDelayOffset{0.15f};                               // 0.0 .. 1.0 (0% .. 100%)
    InterpolationMode interpMode{InterpolationMode::CubicHermite};

    // Block B — Modulation Brain (Dual LFO + Chaos)
    float lfo1RateHz{0.65f};                                     // 0.01 .. 15.0 Hz
    TempoSyncMode lfo1TempoSync{TempoSyncMode::Off};             // Off, 1/32 .. 8 Bars
    float lfo1DepthMs{3.5f};                                     // 0.0 .. 15.0 ms
    float lfo1Shape{0.333f};                                     // 0.0 (Sine) -> 0.333 (Juno) -> 0.667 (Tri) -> 1.0 (Log/Exp)
    float lfo2RateHz{6.0f};                                      // 0.5 .. 20.0 Hz
    float lfo2DepthMs{0.0f};                                     // 0.0 .. 5.0 ms
    float phaseSpreadDeg{180.0f};                                // 0.0 .. 360.0 deg
    float analogDrift{0.15f};                                    // 0.0 .. 1.0 (0% .. 100%)

    // Block C — Feedback & Analog BBD Color
    float feedback{0.0f};                                        // -0.95 .. +0.95 (-95% .. +95%)
    float crossFeedback{0.0f};                                   // 0.0 .. 0.95 (0% .. 95%)
    float bbdDrive{0.15f};                                       // 0.0 .. 1.0 (0% .. 100%)
    float bbdCutoffHz{12000.0f};                                 // 2000 .. 22000 Hz
    bool bbdClockTracking{false};                                // Off / On
    float preDeEmphasis{0.35f};                                  // 0.0 .. 1.0 (0% .. 100%)
    float bbdNoiseFloorDb{-120.0f};                              // -120 (-inf/Off) .. -50 dB

    // Block D — Filtering, Space & Output
    float wetHpfHz{60.0f};                                       // 20 .. 1000 Hz
    float wetTiltDb{0.0f};                                       // -6.0 .. +6.0 dB
    float stereoWidth{1.0f};                                     // 0.0 .. 2.0 (0% .. 200%)
    bool wetPolarityInvert{false};                               // Off / On
    float mix{0.5f};                                             // 0.0 .. 1.0 (0% .. 100%)
    MixLaw mixLaw{MixLaw::Linear};                               // Linear / Constant Power

    // Transport BPM (from host, defaults to 120 BPM)
    double hostTempoBpm{120.0};
};

// Telemetry snapshot pushed atomically / read for GUI visualization
struct EngineTelemetry {
    std::array<float, kMaxVoices> voiceMod{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    std::array<float, kMaxVoices> voiceDelayMs{6.0f, 6.0f, 6.0f, 6.0f, 6.0f, 6.0f};
    float wetPeakL{0.0f};
    float wetPeakR{0.0f};
    float outPeakL{0.0f};
    float outPeakR{0.0f};
};

// Standalone C++20 real-time Chorus / Stereo Chorus / Ensemble DSP Engine.
//
// Guarantees:
//   - Zero heap allocation and zero mutex/locks inside processBlock() / processSample()
//   - All delay buffers allocated once in prepare(sampleRate) with power-of-2 bitmasking
//   - Per-sample 1-pole parameter smoothing on every continuous & crossfaded control
//   - RAII x86 SSE FTZ/DAZ denormal guard + software denormal flush on all IIR states
//   - Unconditionally bounded feedback stability even at +/-95% Feedback + 95% Cross-Feedback
class ChorusEngine {
public:
    void prepare(double sampleRate) {
        sampleRate_ = std::max(8000.0, sampleRate);
        msToSamples_ = static_cast<float>(sampleRate_ * 0.001);

        // Allocate worst-case power-of-2 delay buffers once (120 ms covers 40 ms Base +
        // 16 ms Offset + 15 ms LFO1 + 5 ms LFO2 + Drift + generous headroom even at 192 kHz).
        for (int v = 0; v < kMaxVoices; ++v) {
            delayLines_[v].prepare(sampleRate_, 120.0);
            bbdStages_[v].prepare(sampleRate_, 0x51A7B3C1u ^ (static_cast<uint32_t>(v + 1) * 0x27D4EB2Du));
            fbDcBlockers_[v].prepare(sampleRate_, 12.0f);
            voiceGainSmooth_[v].prepare(sampleRate_, 15.0, (v < 2) ? 1.0f : 0.0f);
        }
        // Dedicated Right channel delay/BBD for Voice 0 when running in 1-voice stereo-preserving mode
        delayLineVoice0R_.prepare(sampleRate_, 120.0);
        bbdStageVoice0R_.prepare(sampleRate_, 0x9F1C4E73u);
        fbDcBlockerVoice0R_.prepare(sampleRate_, 12.0f);

        lfo_.prepare(sampleRate_);

        wetHpfL_.prepare(sampleRate_);
        wetHpfR_.prepare(sampleRate_);
        wetTiltL_.prepare(sampleRate_);
        wetTiltR_.prepare(sampleRate_);

        // Parameter smoothers (eliminates all zipper noise and toggle clicks)
        baseDelaySmooth_.prepare(sampleRate_, 18.0, 6.0f);
        voiceOffsetSmooth_.prepare(sampleRate_, 18.0, 0.15f);
        lfo1RateSmooth_.prepare(sampleRate_, 12.0, 0.65f);
        lfo1DepthSmooth_.prepare(sampleRate_, 14.0, 3.5f);
        lfo1ShapeSmooth_.prepare(sampleRate_, 12.0, 0.333f);
        lfo2RateSmooth_.prepare(sampleRate_, 12.0, 6.0f);
        lfo2DepthSmooth_.prepare(sampleRate_, 14.0, 0.0f);
        phaseSpreadSmooth_.prepare(sampleRate_, 15.0, 180.0f);
        driftSmooth_.prepare(sampleRate_, 15.0, 0.15f);

        feedbackSmooth_.prepare(sampleRate_, 10.0, 0.0f);
        crossFeedbackSmooth_.prepare(sampleRate_, 10.0, 0.0f);
        bbdDriveSmooth_.prepare(sampleRate_, 10.0, 0.15f);
        bbdCutoffSmooth_.prepare(sampleRate_, 12.0, 12000.0f);
        preEmphSmooth_.prepare(sampleRate_, 12.0, 0.35f);
        noiseGainSmooth_.prepare(sampleRate_, 12.0, 0.0f);

        wetHpfSmooth_.prepare(sampleRate_, 12.0, 60.0f);
        wetTiltSmooth_.prepare(sampleRate_, 12.0, 0.0f);
        widthSmooth_.prepare(sampleRate_, 10.0, 1.0f);
        polaritySmooth_.prepare(sampleRate_, 8.0, 1.0f);
        mixSmooth_.prepare(sampleRate_, 10.0, 0.5f);
        mixLawSmooth_.prepare(sampleRate_, 10.0, 0.0f);
        singleVoiceModeSmooth_.prepare(sampleRate_, 15.0, 0.0f);

        lastHpfHz_ = -1.0f;
        lastTiltDb_ = -999.0f;
        reset();
    }

    void reset() noexcept {
        for (int v = 0; v < kMaxVoices; ++v) {
            delayLines_[v].reset();
            bbdStages_[v].reset();
            fbDcBlockers_[v].reset();
            voicePrevOut_[v] = 0.0f;
        }
        delayLineVoice0R_.reset();
        bbdStageVoice0R_.reset();
        fbDcBlockerVoice0R_.reset();
        voice0RPrevOut_ = 0.0f;

        fbBusL_ = 0.0f;
        fbBusR_ = 0.0f;

        lfo_.reset();
        wetHpfL_.reset();
        wetHpfR_.reset();
        wetTiltL_.reset();
        wetTiltR_.reset();

        telemetry_ = EngineTelemetry{};
    }

    // Snap all smoothers instantaneously (used after preset load when stopped / reset)
    void snapParameters(const ChorusParams& p) noexcept {
        setTargets(p);
        baseDelaySmooth_.snap(baseDelaySmooth_.target());
        voiceOffsetSmooth_.snap(voiceOffsetSmooth_.target());
        lfo1RateSmooth_.snap(lfo1RateSmooth_.target());
        lfo1DepthSmooth_.snap(lfo1DepthSmooth_.target());
        lfo1ShapeSmooth_.snap(lfo1ShapeSmooth_.target());
        lfo2RateSmooth_.snap(lfo2RateSmooth_.target());
        lfo2DepthSmooth_.snap(lfo2DepthSmooth_.target());
        phaseSpreadSmooth_.snap(phaseSpreadSmooth_.target());
        driftSmooth_.snap(driftSmooth_.target());

        feedbackSmooth_.snap(feedbackSmooth_.target());
        crossFeedbackSmooth_.snap(crossFeedbackSmooth_.target());
        bbdDriveSmooth_.snap(bbdDriveSmooth_.target());
        bbdCutoffSmooth_.snap(bbdCutoffSmooth_.target());
        preEmphSmooth_.snap(preEmphSmooth_.target());
        noiseGainSmooth_.snap(noiseGainSmooth_.target());

        wetHpfSmooth_.snap(wetHpfSmooth_.target());
        wetTiltSmooth_.snap(wetTiltSmooth_.target());
        widthSmooth_.snap(widthSmooth_.target());
        polaritySmooth_.snap(polaritySmooth_.target());
        mixSmooth_.snap(mixSmooth_.target());
        mixLawSmooth_.snap(mixLawSmooth_.target());
        singleVoiceModeSmooth_.snap(singleVoiceModeSmooth_.target());

        for (int v = 0; v < kMaxVoices; ++v) {
            voiceGainSmooth_[v].snap(voiceGainSmooth_[v].target());
        }
    }

    // Update target values (zero-allocation, real-time safe)
    void setTargets(const ChorusParams& p) noexcept {
        activeVoices_ = std::clamp(p.voiceCount, 1, kMaxVoices);
        interpMode_ = p.interpMode;
        clockTracking_ = p.bbdClockTracking;

        baseDelaySmooth_.setTarget(std::clamp(p.baseDelayMs, 0.5f, 40.0f));
        voiceOffsetSmooth_.setTarget(std::clamp(p.voiceDelayOffset, 0.0f, 1.0f));

        // Resolve LFO 1 Rate with Tempo Sync
        float effectiveLfo1Rate = std::clamp(p.lfo1RateHz, 0.01f, 15.0f);
        if (p.lfo1TempoSync != TempoSyncMode::Off) {
            const double beats = tempoSyncBeatsPerCycle(p.lfo1TempoSync);
            const double bpm = std::clamp(p.hostTempoBpm, 20.0, 400.0);
            if (beats > 0.0) {
                effectiveLfo1Rate = static_cast<float>(std::clamp((bpm / 60.0) / beats, 0.005, 30.0));
            }
        }
        lfo1RateSmooth_.setTarget(effectiveLfo1Rate);
        lfo1DepthSmooth_.setTarget(std::clamp(p.lfo1DepthMs, 0.0f, 15.0f));
        lfo1ShapeSmooth_.setTarget(std::clamp(p.lfo1Shape, 0.0f, 1.0f));
        lfo2RateSmooth_.setTarget(std::clamp(p.lfo2RateHz, 0.5f, 20.0f));
        lfo2DepthSmooth_.setTarget(std::clamp(p.lfo2DepthMs, 0.0f, 5.0f));
        phaseSpreadSmooth_.setTarget(std::clamp(p.phaseSpreadDeg, 0.0f, 360.0f));
        driftSmooth_.setTarget(std::clamp(p.analogDrift, 0.0f, 1.0f));

        feedbackSmooth_.setTarget(std::clamp(p.feedback, -0.95f, 0.95f));
        crossFeedbackSmooth_.setTarget(std::clamp(p.crossFeedback, 0.0f, 0.95f));
        bbdDriveSmooth_.setTarget(std::clamp(p.bbdDrive, 0.0f, 1.0f));
        bbdCutoffSmooth_.setTarget(std::clamp(p.bbdCutoffHz, 2000.0f, 22000.0f));
        preEmphSmooth_.setTarget(std::clamp(p.preDeEmphasis, 0.0f, 1.0f));

        // BBD Noise Floor: <= -119.5 dB means pure silence (0.0f)
        const float noiseGain = (p.bbdNoiseFloorDb <= -119.5f)
            ? 0.0f
            : std::pow(10.0f, std::clamp(p.bbdNoiseFloorDb, -120.0f, -50.0f) * 0.05f);
        noiseGainSmooth_.setTarget(noiseGain);

        wetHpfSmooth_.setTarget(std::clamp(p.wetHpfHz, 20.0f, 1000.0f));
        wetTiltSmooth_.setTarget(std::clamp(p.wetTiltDb, -6.0f, 6.0f));
        widthSmooth_.setTarget(std::clamp(p.stereoWidth, 0.0f, 2.0f));
        polaritySmooth_.setTarget(p.wetPolarityInvert ? -1.0f : 1.0f);
        mixSmooth_.setTarget(std::clamp(p.mix, 0.0f, 1.0f));
        mixLawSmooth_.setTarget(p.mixLaw == MixLaw::ConstantPower ? 1.0f : 0.0f);
        singleVoiceModeSmooth_.setTarget(activeVoices_ == 1 ? 1.0f : 0.0f);

        for (int v = 0; v < kMaxVoices; ++v) {
            voiceGainSmooth_[v].setTarget(v < activeVoices_ ? 1.0f : 0.0f);
        }
    }

    // Process a stereo block (supports in-place processing: outL == inL, outR == inR).
    // Strictly zero allocations, zero locks, hardware FTZ/DAZ enabled.
    void processBlock(const float* inL, const float* inR,
                      float* outL, float* outR,
                      uint32_t numFrames,
                      const ChorusParams& params) noexcept {
        ScopedDenormalGuard denormalGuard;
        setTargets(params);

        float peakWetL = 0.0f;
        float peakWetR = 0.0f;
        float peakOutL = 0.0f;
        float peakOutR = 0.0f;

        for (uint32_t i = 0; i < numFrames; ++i) {
            const float xL = flushDenormal(inL[i]);
            const float xR = flushDenormal(inR[i]);
            float yL = 0.0f;
            float yR = 0.0f;
            float wL = 0.0f;
            float wR = 0.0f;
            processSampleInternal(xL, xR, yL, yR, wL, wR);
            outL[i] = yL;
            outR[i] = yR;

            peakWetL = std::max(peakWetL, std::fabs(wL));
            peakWetR = std::max(peakWetR, std::fabs(wR));
            peakOutL = std::max(peakOutL, std::fabs(yL));
            peakOutR = std::max(peakOutR, std::fabs(yR));
        }

        // Update telemetry once per block for the GUI
        telemetry_.voiceMod = lfo_.lastVoiceMod();
        telemetry_.wetPeakL = peakWetL;
        telemetry_.wetPeakR = peakWetR;
        telemetry_.outPeakL = peakOutL;
        telemetry_.outPeakR = peakOutR;
    }

    // Single-sample processing helper (useful when processing sample-accurate CLAP events)
    inline void processSample(float inL, float inR, float& outL, float& outR) noexcept {
        float wL = 0.0f;
        float wR = 0.0f;
        processSampleInternal(flushDenormal(inL), flushDenormal(inR), outL, outR, wL, wR);
    }

    const EngineTelemetry& telemetry() const noexcept { return telemetry_; }
    double sampleRate() const noexcept { return sampleRate_; }

private:
    static inline float softLimitFeedback(float x) noexcept {
        // Transparent for |x| < 0.7, smoothly bounds feedback energy below 1.6
        return 1.6f * std::tanh(x * (1.0f / 1.6f));
    }

    inline void processSampleInternal(float dryL, float dryR,
                                      float& outL, float& outR,
                                      float& wetOutL, float& wetOutR) noexcept {
        constexpr float kPiOver2 = 1.5707963267948966192f;
        constexpr float kPiOver4 = 0.7853981633974483096f;

        // Irrational-spaced delay offsets to break periodic comb resonances
        static constexpr std::array<float, kMaxVoices> kVoiceOffsetRatios = {
            0.000f, 0.273f, 0.587f, 0.141f, 0.829f, 1.000f
        };

        // 1. Advance all per-sample parameter smoothers
        const float baseDelayMs = baseDelaySmooth_.next();
        const float voiceOffset = voiceOffsetSmooth_.next();
        const float lfo1RateHz  = lfo1RateSmooth_.next();
        const float lfo1DepthMs = lfo1DepthSmooth_.next();
        const float lfo1Shape   = lfo1ShapeSmooth_.next();
        const float lfo2RateHz  = lfo2RateSmooth_.next();
        const float lfo2DepthMs = lfo2DepthSmooth_.next();
        const float phaseSpread = phaseSpreadSmooth_.next();
        const float drift       = driftSmooth_.next();

        float fb  = feedbackSmooth_.next();
        float xfb = crossFeedbackSmooth_.next();
        const float bbdDrive  = bbdDriveSmooth_.next();
        const float bbdCutoff = bbdCutoffSmooth_.next();
        const float preEmph   = preEmphSmooth_.next();
        const float noiseGain = noiseGainSmooth_.next();

        const float wetHpfHz  = wetHpfSmooth_.next();
        const float wetTiltDb = wetTiltSmooth_.next();
        const float width     = widthSmooth_.next();
        const float polarity  = polaritySmooth_.next();
        const float mix       = mixSmooth_.next();
        const float mixLawF   = mixLawSmooth_.next();
        const float singleMix = singleVoiceModeSmooth_.next();

        // Bound combined self + cross feedback loop gain strictly < 0.96 for rock-solid stability
        const float totalFbMag = std::fabs(fb) + xfb;
        if (totalFbMag > 0.96f) {
            const float scale = 0.96f / totalFbMag;
            fb *= scale;
            xfb *= scale;
        }

        // 2. Determine active voices (including voices currently fading out cleanly)
        int maxRunningVoices = activeVoices_;
        std::array<float, kMaxVoices> vGains{};
        for (int v = 0; v < kMaxVoices; ++v) {
            vGains[v] = voiceGainSmooth_[v].next();
            if (vGains[v] > 1.0e-5f && (v + 1) > maxRunningVoices) {
                maxRunningVoices = v + 1;
            }
        }

        // 3. Step Dual-LFO + Analog Drift modulation brain
        LfoEngine::StepInput lfoIn{};
        lfoIn.lfo1RateHz = lfo1RateHz;
        lfoIn.lfo1DepthMs = lfo1DepthMs;
        lfoIn.lfo1Shape = lfo1Shape;
        lfoIn.lfo2RateHz = lfo2RateHz;
        lfoIn.lfo2DepthMs = lfo2DepthMs;
        lfoIn.phaseSpreadDeg = phaseSpread;
        lfoIn.analogDrift = drift;
        lfoIn.detuneSpread = voiceOffset;
        lfoIn.activeVoices = maxRunningVoices;

        LfoEngine::StepOutput lfoOut{};
        lfo_.step(lfoIn, lfoOut);

        const float maxStaggerMs = voiceOffset * (2.5f + 0.35f * baseDelayMs);

        // 4. Process voices
        float multiWetL = 0.0f;
        float multiWetR = 0.0f;
        float energySumL = 0.0f;
        float energySumR = 0.0f;

        // 1-Voice Stereo-Preserving path (Classic Stompbox: L & R modulated in phase at 0 deg)
        float singleWetL = 0.0f;
        float singleWetR = 0.0f;

        const float delay0Ms = baseDelayMs + lfoOut.delayModMs[0];
        const float delay0Samples = delay0Ms * msToSamples_;
        telemetry_.voiceDelayMs[0] = delay0Ms;

        // Voice 0 primary delay line (shared with multi-voice voice 0 for click-free 1<->N transition!)
        const float v0Read = delayLines_[0].read(delay0Samples, interpMode_);
        const float v0Post = bbdStages_[0].processPostDelay(
            v0Read, bbdCutoff, clockTracking_, delay0Ms, preEmph, noiseGain);

        if (singleMix > 1.0e-4f) {
            // Stereo-preserving Right companion line for 1-voice mode
            const float v0RRead = delayLineVoice0R_.read(delay0Samples, interpMode_);
            const float v0RPost = bbdStageVoice0R_.processPostDelay(
                v0RRead, bbdCutoff, clockTracking_, delay0Ms, preEmph, noiseGain);

            singleWetL = v0Post;
            singleWetR = v0RPost;

            const float fb0R = fbDcBlockerVoice0R_.process(softLimitFeedback(fb * voice0RPrevOut_ + xfb * voicePrevOut_[0]));
            const float in0R = bbdStageVoice0R_.processPreDelay(dryR + fb0R, bbdDrive, preEmph);
            delayLineVoice0R_.push(in0R);
            voice0RPrevOut_ = v0RPost;
        } else {
            // Keep companion line primed quietly so transitioning N -> 1 never pops
            delayLineVoice0R_.push(dryR);
            voice0RPrevOut_ = 0.0f;
        }

        // Multi-voice panorama & processing (N = 2..6; voice 0 feeds both 1-voice L and multi-voice 0)
        const int panCount = std::max(2, activeVoices_);

        // Push voice 0 input (blending 1-voice feedback & multi-voice cross-feedback smoothly)
        {
            const float multiFb0 = fb * voicePrevOut_[0] + xfb * fbBusR_;
            const float singleFb0 = fb * voicePrevOut_[0] + xfb * voice0RPrevOut_;
            const float blendedFb0 = singleMix * singleFb0 + (1.0f - singleMix) * multiFb0;
            const float fb0Clean = fbDcBlockers_[0].process(softLimitFeedback(blendedFb0));
            const float in0 = bbdStages_[0].processPreDelay(dryL + fb0Clean, bbdDrive, preEmph);
            delayLines_[0].push(in0);
            voicePrevOut_[0] = v0Post;

            // Voice 0 pan is always hard Left (-1.0) in multi-voice mode
            const float g0 = vGains[0];
            multiWetL += v0Post * g0;
            energySumL += g0 * g0;
        }

        for (int v = 1; v < maxRunningVoices; ++v) {
            const float g = vGains[v];

            // Distribute voices evenly across [-1.0 .. +1.0]:
            //   2 voices: -1, +1 (Juno / Dimension D)
            //   3 voices: -1,  0, +1 (Solina L / C / R)
            //   6 voices: -1, -0.6, -0.2, +0.2, +0.6, +1 (Hyper-Lush)
            const float pan = (v < panCount)
                ? (-1.0f + 2.0f * (static_cast<float>(v) / static_cast<float>(panCount - 1)))
                : ((v % 2 == 0) ? -1.0f : 1.0f);

            const float inWeightR = 0.5f * (pan + 1.0f);
            const float inWeightL = 1.0f - inWeightR;

            const float voiceDry = inWeightL * dryL + inWeightR * dryR;

            const float staggerMs = kVoiceOffsetRatios[v] * maxStaggerMs;
            const float delayMs = baseDelayMs + staggerMs + lfoOut.delayModMs[v];
            const float delaySamples = delayMs * msToSamples_;
            telemetry_.voiceDelayMs[v] = delayMs;

            const float readSample = delayLines_[v].read(delaySamples, interpMode_);
            const float postSample = bbdStages_[v].processPostDelay(
                readSample, bbdCutoff, clockTracking_, delayMs, preEmph, noiseGain);

            // Self-feedback + opposite-channel cross-feedback
            const float crossSrc = inWeightL * fbBusR_ + inWeightR * fbBusL_;
            const float fbCombined = fb * voicePrevOut_[v] + xfb * crossSrc;
            const float fbClean = fbDcBlockers_[v].process(softLimitFeedback(fbCombined));

            const float preIn = bbdStages_[v].processPreDelay(voiceDry + fbClean, bbdDrive, preEmph);
            delayLines_[v].push(preIn);
            voicePrevOut_[v] = postSample;

            // Constant-power stereo pan placement
            const float panAngle = (pan + 1.0f) * kPiOver4;
            const float panL = std::cos(panAngle) * g;
            const float panR = std::sin(panAngle) * g;

            multiWetL += postSample * panL;
            multiWetR += postSample * panR;
            energySumL += panL * panL;
            energySumR += panR * panR;
        }

        // Normalize multi-voice sum for constant RMS loudness across 2..6 voices
        const float normL = (energySumL > 1.0e-5f) ? (1.0f / std::sqrt(energySumL)) : 1.0f;
        const float normR = (energySumR > 1.0e-5f) ? (1.0f / std::sqrt(energySumR)) : 1.0f;
        multiWetL *= normL;
        multiWetR *= normR;

        // Blend seamlessly between 1-voice stereo-preserving mode and multi-voice mode
        float wetL = singleMix * singleWetL + (1.0f - singleMix) * multiWetL;
        float wetR = singleMix * singleWetR + (1.0f - singleMix) * multiWetR;

        // Save pre-output stereo wet bus for cross-feedback on the next sample
        fbBusL_ = flushDenormal(wetL);
        fbBusR_ = flushDenormal(wetR);

        // 5. Block D — Wet High-Pass Filter (20 Hz .. 1000 Hz)
        if (wetHpfHz > 20.5f) {
            if (std::fabs(wetHpfHz - lastHpfHz_) > 0.25f) {
                wetHpfL_.setHighPass(wetHpfHz, 0.70710678f);
                wetHpfR_.setHighPass(wetHpfHz, 0.70710678f);
                lastHpfHz_ = wetHpfHz;
            }
            wetL = wetHpfL_.process(wetL);
            wetR = wetHpfR_.process(wetR);
        }

        // 6. Block D — Wet Tilt EQ (-6 dB .. +6 dB around 1 kHz)
        if (std::fabs(wetTiltDb) > 0.01f) {
            if (std::fabs(wetTiltDb - lastTiltDb_) > 0.01f) {
                wetTiltL_.setTilt(1000.0f, wetTiltDb);
                wetTiltR_.setTilt(1000.0f, wetTiltDb);
                lastTiltDb_ = wetTiltDb;
            }
            wetL = wetTiltL_.process(wetL);
            wetR = wetTiltR_.process(wetR);
        }

        // 7. Block D — Stereo Width (0% Mono .. 100% Natural .. 200% Super-Wide via Mid/Side)
        const float mid  = 0.5f * (wetL + wetR);
        const float side = 0.5f * (wetL - wetR);
        float midScale = 1.0f;
        float sideScale = width;
        if (width > 1.0f) {
            // Smoothly widen Side while keeping total perceived stereo loudness balanced
            const float norm = 1.0f / (0.5f + 0.5f * width);
            midScale = (1.5f - 0.5f * width) * norm;
            sideScale = width * norm;
        }
        wetL = mid * midScale + side * sideScale;
        wetR = mid * midScale - side * sideScale;

        // 8. Block D — Wet Polarity Invert (click-free smoothed polarity multiplier)
        wetL *= polarity;
        wetR *= polarity;

        wetOutL = flushDenormal(wetL);
        wetOutR = flushDenormal(wetR);

        // 9. Block D — Mix Dry/Wet (Linear 50/50 analog pedal OR Constant Power sin/cos)
        const float dryLin = 1.0f - mix;
        const float wetLin = mix;
        const float dryPow = std::cos(mix * kPiOver2);
        const float wetPow = std::sin(mix * kPiOver2);

        const float dryGain = dryLin + mixLawF * (dryPow - dryLin);
        const float wetGain = wetLin + mixLawF * (wetPow - wetLin);

        outL = flushDenormal(dryL * dryGain + wetOutL * wetGain);
        outR = flushDenormal(dryR * dryGain + wetOutR * wetGain);
    }

    double sampleRate_{48000.0};
    float msToSamples_{48.0f};

    int activeVoices_{2};
    InterpolationMode interpMode_{InterpolationMode::CubicHermite};
    bool clockTracking_{false};

    std::array<DelayLine, kMaxVoices> delayLines_{};
    std::array<BbdVoiceStage, kMaxVoices> bbdStages_{};
    std::array<DcBlocker, kMaxVoices> fbDcBlockers_{};
    std::array<float, kMaxVoices> voicePrevOut_{};
    std::array<OnePoleSmoother, kMaxVoices> voiceGainSmooth_{};

    DelayLine delayLineVoice0R_{};
    BbdVoiceStage bbdStageVoice0R_{};
    DcBlocker fbDcBlockerVoice0R_{};
    float voice0RPrevOut_{0.0f};

    float fbBusL_{0.0f};
    float fbBusR_{0.0f};

    LfoEngine lfo_{};
    ZdfSvf wetHpfL_{};
    ZdfSvf wetHpfR_{};
    ZdfSvf wetTiltL_{};
    ZdfSvf wetTiltR_{};
    float lastHpfHz_{-1.0f};
    float lastTiltDb_{-999.0f};

    // Per-sample parameter smoothers
    OnePoleSmoother baseDelaySmooth_{};
    OnePoleSmoother voiceOffsetSmooth_{};
    OnePoleSmoother lfo1RateSmooth_{};
    OnePoleSmoother lfo1DepthSmooth_{};
    OnePoleSmoother lfo1ShapeSmooth_{};
    OnePoleSmoother lfo2RateSmooth_{};
    OnePoleSmoother lfo2DepthSmooth_{};
    OnePoleSmoother phaseSpreadSmooth_{};
    OnePoleSmoother driftSmooth_{};

    OnePoleSmoother feedbackSmooth_{};
    OnePoleSmoother crossFeedbackSmooth_{};
    OnePoleSmoother bbdDriveSmooth_{};
    OnePoleSmoother bbdCutoffSmooth_{};
    OnePoleSmoother preEmphSmooth_{};
    OnePoleSmoother noiseGainSmooth_{};

    OnePoleSmoother wetHpfSmooth_{};
    OnePoleSmoother wetTiltSmooth_{};
    OnePoleSmoother widthSmooth_{};
    OnePoleSmoother polaritySmooth_{};
    OnePoleSmoother mixSmooth_{};
    OnePoleSmoother mixLawSmooth_{};
    OnePoleSmoother singleVoiceModeSmooth_{};

    EngineTelemetry telemetry_{};
};

} // namespace clone_signal::dsp

