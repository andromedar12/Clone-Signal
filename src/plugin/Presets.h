#pragma once

#include <array>
#include <cstdint>
#include "plugin/Parameters.h"

namespace clone_signal {

struct FactoryPreset {
    const char* name;
    const char* category;
    std::array<double, kParamCount> values;
};

inline constexpr std::array<FactoryPreset, 10> kFactoryPresets = {{
    // 0: Juno-106 Mode I (2 voices, 180 deg, rounded tri ~0.52 Hz, Delay ~4 ms, Pre/De-Emphasis, gentle noise)
    {
        "Juno-106 Mode I",
        "Classic Synth",
        {
            2.0,    4.0,    6.0,    1.0,    // A: 2v, 4ms, 6% offset, Hermite
            0.52,   0.0,    3.2,    33.3,   // B: LFO1 0.52Hz, Sync Off, 3.2ms, Juno Tri
            6.0,    0.0,    180.0,  10.0,   // B: LFO2 off, 180 deg, 10% drift
            0.0,    0.0,    18.0,   9500.0, // C: 0% fb, 0% xfb, 18% drive, 9.5kHz LPF
            0.0,    75.0,   -86.0,          // C: Tracking Off, 75% Pre/De-Emph, subtle BBD hiss
            40.0,   0.0,    115.0,  0.0,    // D: 40Hz HPF, 0dB Tilt, 115% Width, Normal Pol
            50.0,   0.0                     // D: 50% Mix, Linear
        }
    },
    // 1: Juno-106 Mode II (2 voices, 180 deg, rounded tri ~0.82 Hz, richer depth)
    {
        "Juno-106 Mode II",
        "Classic Synth",
        {
            2.0,    4.2,    8.0,    1.0,
            0.82,   0.0,    4.5,    33.3,
            6.0,    0.0,    180.0,  14.0,
            0.0,    0.0,    22.0,   9000.0,
            0.0,    80.0,   -84.0,
            45.0,   -0.5,   125.0,  0.0,
            50.0,   0.0
        }
    },
    // 2: Classic Stompbox (Small Clone / CE-2)
    {
        "Classic Stompbox (Small Clone)",
        "Analog Pedal",
        {
            1.0,    6.0,    0.0,    1.0,    // A: 1v, 6ms, 0% offset, Hermite
            0.70,   0.0,    3.6,    0.0,    // B: LFO1 0.70Hz Sine, 3.6ms
            6.0,    0.0,    0.0,    8.0,    // B: LFO2 off, 0 deg, 8% drift
            0.0,    0.0,    24.0,   8000.0, // C: 24% BBD Drive, 8kHz LPF
            1.0,    45.0,   -120.0,         // C: Clock Tracking On, 45% Emph, Silent noise floor
            50.0,   -0.5,   100.0,  1.0,    // D: 50Hz HPF, -0.5dB Tilt, 100% Width, Small Clone Inverted Pol!
            50.0,   0.0                     // D: 50% Mix, Linear
        }
    },
    // 3: Dimension D (Mode 1-4: 2 voices, 180 deg, soft tri ~0.35Hz, low depth, cross-bleed, Mix 35%, near-zero wobble)
    {
        "Dimension D (Mode 1-4)",
        "Studio Rack",
        {
            2.0,    7.5,    12.0,   1.0,    // A: 2v, 7.5ms, 12% offset, Hermite
            0.35,   0.0,    1.6,    40.0,   // B: Soft Triangle 0.35Hz, low depth 1.6ms
            5.0,    0.0,    180.0,  12.0,   // B: LFO2 off, 180 deg, 12% drift
            0.0,    18.0,   10.0,   11000.0,// C: Subtle 18% Cross-Bleed, 10% drive, 11kHz LPF
            0.0,    65.0,   -120.0,         // C: Tracking Off, 65% Compander Pre/De-Emph
            90.0,   0.5,    135.0,  1.0,    // D: 90Hz HPF, +0.5dB Tilt, 135% Width, Dimension Polarity Invert
            35.0,   0.0                     // D: 35% Mix, Linear
        }
    },
    // 4: Solina String Ensemble (3 voices, 120 deg tri-phase, 0.6Hz + 6Hz dual LFO, 8.5ms, 6.5kHz BBD LPF, L/C/R)
    {
        "Solina String Ensemble",
        "Ensemble",
        {
            3.0,    8.5,    18.0,   1.0,    // A: 3v (L/C/R), 8.5ms, 18% offset, Hermite
            0.60,   0.0,    3.8,    0.0,    // B: LFO1 0.6Hz Sine, 3.8ms
            6.0,    0.85,   120.0,  12.0,   // B: LFO2 6.0Hz Sine 0.85ms, 120 deg tri-phase!
            0.0,    0.0,    28.0,   6500.0, // C: Warm BBD Drive 28%, 6.5kHz LPF
            1.0,    50.0,   -120.0,         // C: Clock Tracking On, 50% Emph
            80.0,   -1.0,   110.0,  0.0,    // D: 80Hz HPF, warm -1dB Tilt, 110% Width
            55.0,   0.0                     // D: 55% Mix, Linear
        }
    },
    // 5: Hyper-Lush Modern (6 voices, 60 deg, slow sine + 40% drift, Clean Digital, Wet HPF 150 Hz, Width 140%)
    {
        "Hyper-Lush Modern",
        "Modern Stereo",
        {
            6.0,    11.0,   48.0,   2.0,    // A: 6v, 11ms, 48% offset, Lagrange 4pt
            0.28,   0.0,    5.2,    0.0,    // B: Slow Sine 0.28Hz, 5.2ms
            4.5,    0.0,    60.0,   40.0,   // B: LFO2 off, 60 deg hex-phase, 40% Analog Drift!
            8.0,    14.0,   0.0,    22000.0,// C: Clean Digital 22kHz, 0% drive, light spatial feedback
            0.0,    0.0,    -120.0,         // C: Pure Clean Digital
            150.0,  1.2,    140.0,  0.0,    // D: Wet HPF 150Hz, +1.2dB Air Tilt, 140% Width
            48.0,   1.0                     // D: 48% Mix, Constant Power
        }
    },
    // 6: Boss VB-2 Stereo Vibrato (100% Wet Pitch-Drift)
    {
        "Boss VB-2 Stereo Vibrato",
        "Vibrato",
        {
            2.0,    4.0,    0.0,    1.0,    // A: 2v, 4ms, Hermite
            4.80,   0.0,    1.35,   0.0,    // B: 4.8Hz Sine, 1.35ms
            6.0,    0.0,    90.0,   18.0,   // B: 90 deg quadrature, 18% organic drift
            0.0,    0.0,    20.0,   10000.0,// C: Warm BBD 10kHz
            1.0,    40.0,   -120.0,
            20.0,   -0.5,   100.0,  0.0,
            100.0,  0.0                     // D: 100% Wet!
        }
    },
    // 7: Abbey Road ADT Doubler (> 20 ms studio double-tracking)
    {
        "Abbey Road ADT Doubler",
        "Studio Rack",
        {
            2.0,    24.0,   35.0,   2.0,    // A: 2v, 24ms ADT delay, 35% offset, Lagrange
            0.18,   0.0,    1.2,    15.0,   // B: Very slow drift-like LFO
            4.0,    0.0,    180.0,  45.0,   // B: 180 deg, 45% tape flutter drift
            0.0,    0.0,    14.0,   14500.0,// C: Gentle tape warmth
            0.0,    25.0,   -120.0,
            120.0,  0.5,    130.0,  0.0,    // D: Clean lows <120Hz, wide 130%
            45.0,   1.0                     // D: 45% Constant Power
        }
    },
    // 8: Analog Jet Flanger (< 3 ms + negative feedback + Clock Tracking)
    {
        "Analog Jet Flanger",
        "Flanger",
        {
            2.0,    0.9,    10.0,   3.0,    // A: 2v, 0.9ms Flanger, All-Pass ultra-transparent!
            0.30,   0.0,    2.6,    85.0,   // B: Slow Log/Exp sweep 0.30Hz
            6.0,    0.0,    180.0,  8.0,
            -72.0,  22.0,   35.0,   14000.0,// C: -72% inverted feedback + 22% X-Fdbk + BBD Drive
            1.0,    40.0,   -120.0,         // C: Clock Tracking On
            60.0,   1.0,    130.0,  0.0,
            50.0,   0.0                     // D: 50% Linear for deepest comb notches
        }
    },
    // 9: Init / Clean Stereo
    {
        "Init (Clean Stereo)",
        "Utility",
        {
            2.0,    6.0,    15.0,   1.0,
            0.65,   0.0,    3.5,    33.3,
            6.0,    0.0,    180.0,  15.0,
            0.0,    0.0,    0.0,    22000.0,
            0.0,    0.0,    -120.0,
            20.0,   0.0,    100.0,  0.0,
            50.0,   1.0
        }
    },
}};

inline constexpr uint32_t kFactoryPresetCount = static_cast<uint32_t>(kFactoryPresets.size());

} // namespace clone_signal

