#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <clap/clap.h>
#include "dsp/ChorusEngine.h"

namespace clone_signal {

enum ParamIndex : uint32_t {
    // Block A — Topology & Delay Lines
    P_VOICE_COUNT = 0,
    P_BASE_DELAY_MS,
    P_VOICE_DELAY_OFFSET,
    P_INTERP_MODE,

    // Block B — Modulation Brain (Dual LFO + Chaos)
    P_LFO1_RATE_HZ,
    P_LFO1_TEMPO_SYNC,
    P_LFO1_DEPTH_MS,
    P_LFO1_SHAPE,
    P_LFO2_RATE_HZ,
    P_LFO2_DEPTH_MS,
    P_PHASE_SPREAD_DEG,
    P_ANALOG_DRIFT,

    // Block C — Feedback & Analog BBD Color
    P_FEEDBACK,
    P_CROSS_FEEDBACK,
    P_BBD_DRIVE,
    P_BBD_CUTOFF_HZ,
    P_BBD_CLOCK_TRACKING,
    P_PRE_DE_EMPHASIS,
    P_BBD_NOISE_FLOOR_DB,

    // Block D — Filtering, Space & Output
    P_WET_HPF_HZ,
    P_WET_TILT_DB,
    P_STEREO_WIDTH,
    P_WET_POLARITY_INVERT,
    P_MIX,
    P_MIX_LAW,

    kParamCount
};

enum class ParamScale : uint8_t {
    Linear,
    Logarithmic,
    Power2, // Smooth quadratic taper for low-end resolution (e.g., Delay / Depth)
    Stepped
};

enum class ParamBlock : uint8_t {
    BlockA = 0,
    BlockB = 1,
    BlockC = 2,
    BlockD = 3
};

struct ParamSpec {
    clap_id id;
    ParamIndex index;
    ParamBlock block;
    const char* name;
    const char* shortName;
    const char* module;
    const char* unit;
    double minVal;
    double maxVal;
    double defaultVal;
    ParamScale scale;
    bool isStepped;
    bool isEnum;
    bool isModulatable;
    bool isPeriodic;
    bool isBipolar;
};

inline constexpr std::array<ParamSpec, kParamCount> kParamSpecs = {{
    // Block A — Topology & Delay Lines
    {100, P_VOICE_COUNT,        ParamBlock::BlockA, "Voice Count",         "VOICES",     "A - Topology",   "",   1.0,    6.0,     2.0,     ParamScale::Stepped,     true,  false, false, false, false},
    {101, P_BASE_DELAY_MS,      ParamBlock::BlockA, "Base Delay",          "DELAY",      "A - Topology",   "ms", 0.5,    40.0,    6.0,     ParamScale::Logarithmic, false, false, true,  false, false},
    {102, P_VOICE_DELAY_OFFSET, ParamBlock::BlockA, "Voice Delay Offset",  "OFFSET",     "A - Topology",   "%",  0.0,    100.0,   15.0,    ParamScale::Linear,      false, false, true,  false, false},
    {103, P_INTERP_MODE,        ParamBlock::BlockA, "Interpolation Mode",  "INTERP",     "A - Topology",   "",   0.0,    3.0,     1.0,     ParamScale::Stepped,     true,  true,  false, false, false},

    // Block B — Modulation Brain (Dual LFO + Chaos)
    {200, P_LFO1_RATE_HZ,       ParamBlock::BlockB, "LFO 1 Rate",          "LFO 1 RATE", "B - Modulation", "Hz", 0.01,   15.0,    0.65,    ParamScale::Logarithmic, false, false, true,  false, false},
    {201, P_LFO1_TEMPO_SYNC,    ParamBlock::BlockB, "LFO 1 Tempo Sync",    "SYNC",       "B - Modulation", "",   0.0,    17.0,    0.0,     ParamScale::Stepped,     true,  true,  false, false, false},
    {202, P_LFO1_DEPTH_MS,      ParamBlock::BlockB, "LFO 1 Depth",         "LFO 1 DEPTH","B - Modulation", "ms", 0.0,    15.0,    3.5,     ParamScale::Power2,      false, false, true,  false, false},
    {203, P_LFO1_SHAPE,         ParamBlock::BlockB, "LFO 1 Shape",         "SHAPE",      "B - Modulation", "%",  0.0,    100.0,   33.3,    ParamScale::Linear,      false, false, true,  false, false},
    {204, P_LFO2_RATE_HZ,       ParamBlock::BlockB, "LFO 2 Rate",          "LFO 2 RATE", "B - Modulation", "Hz", 0.5,    20.0,    6.0,     ParamScale::Logarithmic, false, false, true,  false, false},
    {205, P_LFO2_DEPTH_MS,      ParamBlock::BlockB, "LFO 2 Depth",         "LFO 2 DEPTH","B - Modulation", "ms", 0.0,    5.0,     0.0,     ParamScale::Power2,      false, false, true,  false, false},
    {206, P_PHASE_SPREAD_DEG,   ParamBlock::BlockB, "Phase Spread",        "PHASE",      "B - Modulation", "deg",0.0,    360.0,   180.0,   ParamScale::Linear,      false, false, true,  true,  false},
    {207, P_ANALOG_DRIFT,       ParamBlock::BlockB, "Analog Drift",        "DRIFT",      "B - Modulation", "%",  0.0,    100.0,   15.0,    ParamScale::Linear,      false, false, true,  false, false},

    // Block C — Feedback & Analog BBD Color
    {300, P_FEEDBACK,           ParamBlock::BlockC, "Feedback",            "FEEDBACK",   "C - Analog BBD", "%",  -95.0,  95.0,    0.0,     ParamScale::Linear,      false, false, true,  false, true},
    {301, P_CROSS_FEEDBACK,     ParamBlock::BlockC, "Cross-Feedback",      "X-FDBK",     "C - Analog BBD", "%",  0.0,    95.0,    0.0,     ParamScale::Linear,      false, false, true,  false, false},
    {302, P_BBD_DRIVE,          ParamBlock::BlockC, "BBD Drive",           "BBD DRIVE",  "C - Analog BBD", "%",  0.0,    100.0,   15.0,    ParamScale::Linear,      false, false, true,  false, false},
    {303, P_BBD_CUTOFF_HZ,      ParamBlock::BlockC, "BBD Clock / LPF",     "BBD LPF",    "C - Analog BBD", "Hz", 2000.0, 22000.0, 12000.0, ParamScale::Logarithmic, false, false, true,  false, false},
    {304, P_BBD_CLOCK_TRACKING, ParamBlock::BlockC, "BBD Clock Tracking",  "CLK TRACK",  "C - Analog BBD", "",   0.0,    1.0,     0.0,     ParamScale::Stepped,     true,  true,  false, false, false},
    {305, P_PRE_DE_EMPHASIS,    ParamBlock::BlockC, "Pre/De-Emphasis",     "EMPHASIS",   "C - Analog BBD", "%",  0.0,    100.0,   35.0,    ParamScale::Linear,      false, false, true,  false, false},
    {306, P_BBD_NOISE_FLOOR_DB, ParamBlock::BlockC, "BBD Noise Floor",     "NOISE",      "C - Analog BBD", "dB", -120.0, -50.0,   -120.0,  ParamScale::Linear,      false, false, true,  false, false},

    // Block D — Filtering, Space & Output
    {400, P_WET_HPF_HZ,         ParamBlock::BlockD, "Wet High-Pass",       "WET HPF",    "D - Output",     "Hz", 20.0,   1000.0,  60.0,    ParamScale::Logarithmic, false, false, true,  false, false},
    {401, P_WET_TILT_DB,        ParamBlock::BlockD, "Wet Tilt EQ",         "TILT EQ",    "D - Output",     "dB", -6.0,   6.0,     0.0,     ParamScale::Linear,      false, false, true,  false, true},
    {402, P_STEREO_WIDTH,       ParamBlock::BlockD, "Stereo Width",        "WIDTH",      "D - Output",     "%",  0.0,    200.0,   100.0,   ParamScale::Linear,      false, false, true,  false, false},
    {403, P_WET_POLARITY_INVERT,ParamBlock::BlockD, "Wet Polarity Invert", "POLARITY",   "D - Output",     "",   0.0,    1.0,     0.0,     ParamScale::Stepped,     true,  true,  false, false, false},
    {404, P_MIX,                ParamBlock::BlockD, "Mix Dry/Wet",         "MIX",        "D - Output",     "%",  0.0,    100.0,   50.0,    ParamScale::Linear,      false, false, true,  false, false},
    {405, P_MIX_LAW,            ParamBlock::BlockD, "Mix Law",             "MIX LAW",    "D - Output",     "",   0.0,    1.0,     0.0,     ParamScale::Stepped,     true,  true,  false, false, false},
}};

inline int findParamIndexById(clap_id id) noexcept {
    for (uint32_t i = 0; i < kParamCount; ++i) {
        if (kParamSpecs[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

inline double clampParamValue(uint32_t idx, double v) noexcept {
    const auto& s = kParamSpecs[idx];
    double c = std::clamp(v, s.minVal, s.maxVal);
    if (s.isStepped) c = std::round(c);
    return c;
}

// Convert plain parameter value -> normalized [0, 1] knob travel
inline double plainToNorm(uint32_t idx, double plain) noexcept {
    const auto& s = kParamSpecs[idx];
    const double v = std::clamp(plain, s.minVal, s.maxVal);
    switch (s.scale) {
        case ParamScale::Logarithmic: {
            const double ratio = s.maxVal / s.minVal;
            return std::log(v / s.minVal) / std::log(ratio);
        }
        case ParamScale::Power2: {
            const double lin = (v - s.minVal) / (s.maxVal - s.minVal);
            return std::sqrt(std::clamp(lin, 0.0, 1.0));
        }
        case ParamScale::Linear:
        case ParamScale::Stepped:
        default:
            return (v - s.minVal) / (s.maxVal - s.minVal);
    }
}

// Convert normalized [0, 1] knob travel -> plain parameter value
inline double normToPlain(uint32_t idx, double norm) noexcept {
    const auto& s = kParamSpecs[idx];
    const double n = std::clamp(norm, 0.0, 1.0);
    double out = s.minVal;
    switch (s.scale) {
        case ParamScale::Logarithmic:
            out = s.minVal * std::pow(s.maxVal / s.minVal, n);
            break;
        case ParamScale::Power2:
            out = s.minVal + (s.maxVal - s.minVal) * (n * n);
            break;
        case ParamScale::Linear:
        case ParamScale::Stepped:
        default:
            out = s.minVal + (s.maxVal - s.minVal) * n;
            break;
    }
    return clampParamValue(idx, out);
}

inline const char* interpModeName(int m) noexcept {
    switch (std::clamp(m, 0, 3)) {
        case 0: return "Linear";
        case 1: return "Hermite";
        case 2: return "Lagrange 4pt";
        case 3: return "All-Pass";
        default: return "Hermite";
    }
}

inline const char* lfoShapeLabel(double pct) noexcept {
    if (pct < 16.5) return "Sine";
    if (pct < 50.0) return "Juno Tri";
    if (pct < 83.5) return "Triangle";
    return "Log/Exp";
}

inline bool formatParamValue(uint32_t idx, double value, char* outBuf, uint32_t outCap) noexcept {
    if (!outBuf || outCap == 0 || idx >= kParamCount) return false;
    const double v = clampParamValue(idx, value);

    switch (static_cast<ParamIndex>(idx)) {
        case P_VOICE_COUNT:
            std::snprintf(outBuf, outCap, "%d %s", static_cast<int>(v), (static_cast<int>(v) == 1) ? "Voice" : "Voices");
            return true;
        case P_BASE_DELAY_MS:
            std::snprintf(outBuf, outCap, "%.2f ms", v);
            return true;
        case P_VOICE_DELAY_OFFSET:
            std::snprintf(outBuf, outCap, "%.0f%%", v);
            return true;
        case P_INTERP_MODE:
            std::snprintf(outBuf, outCap, "%s", interpModeName(static_cast<int>(v)));
            return true;
        case P_LFO1_RATE_HZ:
            if (v < 1.0) std::snprintf(outBuf, outCap, "%.3f Hz", v);
            else         std::snprintf(outBuf, outCap, "%.2f Hz", v);
            return true;
        case P_LFO1_TEMPO_SYNC:
            std::snprintf(outBuf, outCap, "%s", dsp::tempoSyncName(static_cast<int>(v)));
            return true;
        case P_LFO1_DEPTH_MS:
        case P_LFO2_DEPTH_MS:
            std::snprintf(outBuf, outCap, "%.2f ms", v);
            return true;
        case P_LFO1_SHAPE:
            std::snprintf(outBuf, outCap, "%.0f%% (%s)", v, lfoShapeLabel(v));
            return true;
        case P_LFO2_RATE_HZ:
            std::snprintf(outBuf, outCap, "%.2f Hz", v);
            return true;
        case P_PHASE_SPREAD_DEG:
            std::snprintf(outBuf, outCap, "%.0f deg", v);
            return true;
        case P_ANALOG_DRIFT:
        case P_CROSS_FEEDBACK:
        case P_BBD_DRIVE:
        case P_PRE_DE_EMPHASIS:
        case P_STEREO_WIDTH:
        case P_MIX:
            std::snprintf(outBuf, outCap, "%.0f%%", v);
            return true;
        case P_FEEDBACK:
            std::snprintf(outBuf, outCap, "%+.0f%%", v);
            return true;
        case P_BBD_CUTOFF_HZ:
            if (v >= 1000.0) std::snprintf(outBuf, outCap, "%.2f kHz", v * 0.001);
            else             std::snprintf(outBuf, outCap, "%.0f Hz", v);
            return true;
        case P_BBD_CLOCK_TRACKING:
            std::snprintf(outBuf, outCap, "%s", (static_cast<int>(v) != 0) ? "On" : "Off");
            return true;
        case P_BBD_NOISE_FLOOR_DB:
            if (v <= -119.5) std::snprintf(outBuf, outCap, "-inf dB");
            else             std::snprintf(outBuf, outCap, "%.1f dB", v);
            return true;
        case P_WET_HPF_HZ:
            std::snprintf(outBuf, outCap, "%.0f Hz", v);
            return true;
        case P_WET_TILT_DB:
            std::snprintf(outBuf, outCap, "%+.1f dB", v);
            return true;
        case P_WET_POLARITY_INVERT:
            std::snprintf(outBuf, outCap, "%s", (static_cast<int>(v) != 0) ? "Inverted" : "Normal");
            return true;
        case P_MIX_LAW:
            std::snprintf(outBuf, outCap, "%s", (static_cast<int>(v) != 0) ? "Const Power" : "Linear");
            return true;
        default:
            std::snprintf(outBuf, outCap, "%.2f", v);
            return true;
    }
}

inline bool parseParamText(uint32_t idx, const char* text, double* outVal) noexcept {
    if (!text || !outVal || idx >= kParamCount) return false;

    if (idx == P_BBD_NOISE_FLOOR_DB && (std::strstr(text, "inf") || std::strstr(text, "Off") || std::strstr(text, "off"))) {
        *outVal = -120.0;
        return true;
    }
    if (idx == P_BBD_CLOCK_TRACKING) {
        if (std::strstr(text, "On") || std::strstr(text, "on") || text[0] == '1') { *outVal = 1.0; return true; }
        if (std::strstr(text, "Off") || std::strstr(text, "off") || text[0] == '0') { *outVal = 0.0; return true; }
    }
    if (idx == P_WET_POLARITY_INVERT) {
        if (std::strstr(text, "Inv") || std::strstr(text, "inv") || text[0] == '1') { *outVal = 1.0; return true; }
        if (std::strstr(text, "Norm") || std::strstr(text, "norm") || text[0] == '0') { *outVal = 0.0; return true; }
    }
    if (idx == P_MIX_LAW) {
        if (std::strstr(text, "Const") || std::strstr(text, "Power") || text[0] == '1') { *outVal = 1.0; return true; }
        if (std::strstr(text, "Lin") || text[0] == '0') { *outVal = 0.0; return true; }
    }
    if (idx == P_INTERP_MODE) {
        for (int i = 0; i < 4; ++i) {
            if (std::strcmp(text, interpModeName(i)) == 0) { *outVal = static_cast<double>(i); return true; }
        }
    }
    if (idx == P_LFO1_TEMPO_SYNC) {
        for (int i = 0; i < static_cast<int>(dsp::TempoSyncMode::Count); ++i) {
            if (std::strcmp(text, dsp::tempoSyncName(i)) == 0) { *outVal = static_cast<double>(i); return true; }
        }
    }

    char* endPtr = nullptr;
    double parsed = std::strtod(text, &endPtr);
    if (endPtr == text) return false;

    if (idx == P_BBD_CUTOFF_HZ && (std::strstr(endPtr, "k") || std::strstr(endPtr, "K"))) {
        parsed *= 1000.0;
    }

    *outVal = clampParamValue(idx, parsed);
    return true;
}

// Convert base values + CLAP non-destructive modulation offsets -> ChorusParams for DSP
inline dsp::ChorusParams buildChorusParams(const std::array<double, kParamCount>& baseVals,
                                           const std::array<double, kParamCount>& modOffsets,
                                           double hostTempoBpm) noexcept {
    auto eff = [&](ParamIndex idx) -> float {
        const auto& s = kParamSpecs[idx];
        const double raw = baseVals[idx] + (s.isModulatable ? modOffsets[idx] : 0.0);
        return static_cast<float>(clampParamValue(idx, raw));
    };

    dsp::ChorusParams p{};
    p.voiceCount       = static_cast<int>(std::round(eff(P_VOICE_COUNT)));
    p.baseDelayMs      = eff(P_BASE_DELAY_MS);
    p.voiceDelayOffset = eff(P_VOICE_DELAY_OFFSET) * 0.01f;
    p.interpMode       = static_cast<dsp::InterpolationMode>(static_cast<int>(std::round(eff(P_INTERP_MODE))));

    p.lfo1RateHz       = eff(P_LFO1_RATE_HZ);
    p.lfo1TempoSync    = static_cast<dsp::TempoSyncMode>(static_cast<int>(std::round(eff(P_LFO1_TEMPO_SYNC))));
    p.lfo1DepthMs      = eff(P_LFO1_DEPTH_MS);
    p.lfo1Shape        = eff(P_LFO1_SHAPE) * 0.01f;
    p.lfo2RateHz       = eff(P_LFO2_RATE_HZ);
    p.lfo2DepthMs      = eff(P_LFO2_DEPTH_MS);
    p.phaseSpreadDeg   = eff(P_PHASE_SPREAD_DEG);
    p.analogDrift      = eff(P_ANALOG_DRIFT) * 0.01f;

    p.feedback         = eff(P_FEEDBACK) * 0.01f;
    p.crossFeedback    = eff(P_CROSS_FEEDBACK) * 0.01f;
    p.bbdDrive         = eff(P_BBD_DRIVE) * 0.01f;
    p.bbdCutoffHz      = eff(P_BBD_CUTOFF_HZ);
    p.bbdClockTracking = (eff(P_BBD_CLOCK_TRACKING) >= 0.5f);
    p.preDeEmphasis    = eff(P_PRE_DE_EMPHASIS) * 0.01f;
    p.bbdNoiseFloorDb  = eff(P_BBD_NOISE_FLOOR_DB);

    p.wetHpfHz         = eff(P_WET_HPF_HZ);
    p.wetTiltDb        = eff(P_WET_TILT_DB);
    p.stereoWidth      = eff(P_STEREO_WIDTH) * 0.01f;
    p.wetPolarityInvert= (eff(P_WET_POLARITY_INVERT) >= 0.5f);
    p.mix              = eff(P_MIX) * 0.01f;
    p.mixLaw           = (eff(P_MIX_LAW) >= 0.5f) ? dsp::MixLaw::ConstantPower : dsp::MixLaw::Linear;

    p.hostTempoBpm     = hostTempoBpm;
    return p;
}

} // namespace clone_signal

