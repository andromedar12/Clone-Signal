#pragma once

#include <array>
#include <cstdint>
#include "plugin/Parameters.h"

namespace clone_signal::gui {

struct RectF {
    float x{0.0f};
    float y{0.0f};
    float w{0.0f};
    float h{0.0f};

    bool contains(float px, float py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
    float right() const noexcept { return x + w; }
    float bottom() const noexcept { return y + h; }
    float cx() const noexcept { return x + w * 0.5f; }
    float cy() const noexcept { return y + h * 0.5f; }
};

enum class ControlKind : uint8_t {
    Knob,
    Segmented,   // Multi-option horizontal pill buttons (Voices 1-6, Interp 4, MixLaw 2)
    Toggle,      // Illuminated On/Off hardware push button (Clock Tracking, Polarity)
    SyncSelector // Clickable dropdown/stepper pill for Tempo Sync
};

struct ControlItem {
    ParamIndex param;
    ControlKind kind;
    RectF bounds;      // Hit & draw bounding box in logical 1040x680 coordinates
    float knobRadius;  // Used for Knob kind
    uint8_t numOptions;// Used for Segmented kind
};

struct PhaseSnapPill {
    float degrees;
    const char* label;
    RectF bounds;
};

struct Layout {
    static constexpr float kDesignWidth = 1040.0f;
    static constexpr float kDesignHeight = 680.0f;

    // Header bar
    RectF headerRect{0.0f, 0.0f, 1040.0f, 58.0f};
    RectF presetPrevRect{355.0f, 13.0f, 30.0f, 32.0f};
    RectF presetMenuRect{389.0f, 13.0f, 276.0f, 32.0f};
    RectF presetNextRect{669.0f, 13.0f, 30.0f, 32.0f};
    RectF initBtnRect{716.0f, 15.0f, 56.0f, 28.0f};
    RectF meterRect{802.0f, 15.0f, 222.0f, 28.0f};

    // Four logical block cards
    RectF blockARect{14.0f,  68.0f, 434.0f, 290.0f};
    RectF blockBRect{460.0f, 68.0f, 566.0f, 290.0f};
    RectF blockCRect{14.0f,  370.0f, 542.0f, 296.0f};
    RectF blockDRect{568.0f, 370.0f, 458.0f, 296.0f};

    // Visualizers
    RectF voiceScopeRect{28.0f, 104.0f, 406.0f, 70.0f};
    RectF lfoWaveRect{856.0f, 75.0f, 156.0f, 24.0f};

    // Quick phase-spread snap buttons under Phase Spread knob
    std::array<PhaseSnapPill, 4> phaseSnaps{{
        {0.0f,   "0",   {749.0f, 336.0f, 30.0f, 16.0f}},
        {90.0f,  "90",  {782.0f, 336.0f, 30.0f, 16.0f}},
        {120.0f, "120", {815.0f, 336.0f, 34.0f, 16.0f}},
        {180.0f, "180", {852.0f, 336.0f, 34.0f, 16.0f}},
    }};

    // All 25 parameter controls cleanly placed with generous spacing
    std::array<ControlItem, kParamCount> controls{{
        // --- Block A (x: 14..448, y: 68..358) ---
        // Row 1 (y: 184..234): Voices (6 segs) + Interpolation (4 segs)
        {P_VOICE_COUNT,        ControlKind::Segmented,    {28.0f,  196.0f, 188.0f, 28.0f}, 0.0f, 6},
        {P_BASE_DELAY_MS,      ControlKind::Knob,         {54.0f,  238.0f, 150.0f, 112.0f}, 26.0f, 0},
        {P_VOICE_DELAY_OFFSET, ControlKind::Knob,         {248.0f, 238.0f, 150.0f, 112.0f}, 26.0f, 0},
        {P_INTERP_MODE,        ControlKind::Segmented,    {228.0f, 196.0f, 206.0f, 28.0f}, 0.0f, 4},

        // --- Block B (x: 460..1026, y: 68..358) ---
        // Row 1 (y: 106..214): LFO 1 Rate | Sync | LFO 1 Depth | LFO 1 Shape
        {P_LFO1_RATE_HZ,       ControlKind::Knob,         {476.0f, 106.0f, 126.0f, 108.0f}, 24.0f, 0},
        {P_LFO1_TEMPO_SYNC,    ControlKind::SyncSelector, {614.0f, 144.0f, 110.0f, 34.0f},  0.0f, 18},
        {P_LFO1_DEPTH_MS,      ControlKind::Knob,         {742.0f, 106.0f, 126.0f, 108.0f}, 24.0f, 0},
        {P_LFO1_SHAPE,         ControlKind::Knob,         {882.0f, 106.0f, 126.0f, 108.0f}, 24.0f, 0},
        // Row 2 (y: 222..330): LFO 2 Rate | LFO 2 Depth | Phase Spread | Analog Drift
        {P_LFO2_RATE_HZ,       ControlKind::Knob,         {476.0f, 222.0f, 126.0f, 108.0f}, 24.0f, 0},
        {P_LFO2_DEPTH_MS,      ControlKind::Knob,         {614.0f, 222.0f, 126.0f, 108.0f}, 24.0f, 0},
        {P_PHASE_SPREAD_DEG,   ControlKind::Knob,         {752.0f, 222.0f, 128.0f, 108.0f}, 24.0f, 0},
        {P_ANALOG_DRIFT,       ControlKind::Knob,         {886.0f, 222.0f, 126.0f, 108.0f}, 24.0f, 0},

        // --- Block C (x: 14..556, y: 370..666) ---
        // Row 1 (y: 412..524): Feedback | X-Feedback | BBD Drive | BBD LPF
        {P_FEEDBACK,           ControlKind::Knob,         {28.0f,  412.0f, 126.0f, 112.0f}, 25.0f, 0},
        {P_CROSS_FEEDBACK,     ControlKind::Knob,         {158.0f, 412.0f, 126.0f, 112.0f}, 25.0f, 0},
        {P_BBD_DRIVE,          ControlKind::Knob,         {288.0f, 412.0f, 126.0f, 112.0f}, 25.0f, 0},
        {P_BBD_CUTOFF_HZ,      ControlKind::Knob,         {418.0f, 412.0f, 126.0f, 112.0f}, 25.0f, 0},
        // Row 2 (y: 538..654): Pre/De-Emph | BBD Noise | Clock Track Toggle
        {P_BBD_CLOCK_TRACKING, ControlKind::Toggle,       {324.0f, 576.0f, 206.0f, 38.0f},  0.0f, 2},
        {P_PRE_DE_EMPHASIS,    ControlKind::Knob,         {28.0f,  538.0f, 126.0f, 112.0f}, 25.0f, 0},
        {P_BBD_NOISE_FLOOR_DB, ControlKind::Knob,         {158.0f, 538.0f, 126.0f, 112.0f}, 25.0f, 0},

        // --- Block D (x: 568..1026, y: 370..666) ---
        // Row 1 (y: 412..524): Wet HPF | Wet Tilt EQ | Stereo Width
        {P_WET_HPF_HZ,         ControlKind::Knob,         {586.0f, 412.0f, 138.0f, 112.0f}, 25.0f, 0},
        {P_WET_TILT_DB,        ControlKind::Knob,         {728.0f, 412.0f, 138.0f, 112.0f}, 25.0f, 0},
        {P_STEREO_WIDTH,       ControlKind::Knob,         {870.0f, 412.0f, 138.0f, 112.0f}, 25.0f, 0},
        // Row 2 (y: 532..656): Polarity Invert | Mix Dry/Wet (Hero!) | Mix Law
        {P_WET_POLARITY_INVERT,ControlKind::Toggle,       {590.0f, 576.0f, 126.0f, 38.0f},  0.0f, 2},
        {P_MIX,                ControlKind::Knob,         {726.0f, 532.0f, 142.0f, 122.0f}, 29.0f, 0},
        {P_MIX_LAW,            ControlKind::Segmented,    {876.0f, 576.0f, 134.0f, 38.0f},  0.0f, 2},
    }};
};

inline const Layout& getLayout() noexcept {
    static const Layout kLayout{};
    return kLayout;
}

} // namespace clone_signal::gui
