#if defined(_WIN32)
#include "gui/GuiRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "dsp/LfoEngine.h"
#include "plugin/Presets.h"

namespace clone_signal::gui {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Standard studio rotary sweep: 270 deg (-225 deg bottom-left -> +45 deg bottom-right in screen coords)
// Using standard trig where 0 deg = right (3 o'clock), +90 deg = down (6 o'clock):
// Start at 135 deg (7:30 o'clock), sweep clockwise +270 deg to 405 deg (4:30 o'clock).
constexpr float kKnobStartDeg = 135.0f;
constexpr float kKnobSweepDeg = 270.0f;

inline D2D1_COLOR_F rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) noexcept {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

inline D2D1_RECT_F toD2D(const RectF& r) noexcept {
    return D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h);
}

inline D2D1_ROUNDED_RECT toRounded(const RectF& r, float radius) noexcept {
    return D2D1::RoundedRect(toD2D(r), radius, radius);
}

inline std::wstring toWide(const char* s) {
    if (!s) return L"";
    std::wstring w;
    while (*s) {
        w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*s++)));
    }
    return w;
}

} // namespace

D2D1_COLOR_F GuiRenderer::blockAccentColor(ParamBlock b) noexcept {
    switch (b) {
        case ParamBlock::BlockA: return rgba(56, 189, 248);  // Electric Cyan
        case ParamBlock::BlockB: return rgba(192, 132, 252); // Solina Violet
        case ParamBlock::BlockC: return rgba(251, 146, 60);  // Analog BBD Orange
        case ParamBlock::BlockD: return rgba(52, 211, 153);  // Emerald Mint
        default:                 return rgba(56, 189, 248);
    }
}

D2D1_COLOR_F GuiRenderer::paramAccentColor(ParamIndex idx) noexcept {
    if (idx == P_LFO2_RATE_HZ || idx == P_LFO2_DEPTH_MS) {
        return rgba(245, 158, 11); // Warm Amber for Solina LFO 2
    }
    return blockAccentColor(kParamSpecs[idx].block);
}

bool GuiRenderer::initFactories() {
    if (!d2dFactory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
            return false;
        }
    }
    if (!dwriteFactory_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                       __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
            return false;
        }
    }

    auto makeFont = [&](Microsoft::WRL::ComPtr<IDWriteTextFormat>& dst,
                        const wchar_t* family, DWRITE_FONT_WEIGHT weight, float size,
                        DWRITE_TEXT_ALIGNMENT hAlign, DWRITE_PARAGRAPH_ALIGNMENT vAlign) {
        if (dst) return;
        dwriteFactory_->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", dst.GetAddressOf());
        if (dst) {
            dst->SetTextAlignment(hAlign);
            dst->SetParagraphAlignment(vAlign);
            dst->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };

    makeFont(fmtBrand_,      L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD,      19.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtSubtitle_,   L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD,  9.5f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtBlockTitle_, L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD,      11.5f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtLabel_,      L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f, DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtValue_,      L"Consolas", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.0f, DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtSmall_,      L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD,  9.5f, DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    makeFont(fmtPreset_,     L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (!roundCapStyle_ && d2dFactory_) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        d2dFactory_->CreateStrokeStyle(props, nullptr, 0, roundCapStyle_.GetAddressOf());
    }
    return true;
}

void GuiRenderer::drawArc(ID2D1RenderTarget* rt, float cx, float cy, float radius,
                          float startDeg, float endDeg, ID2D1Brush* brush, float strokeWidth) {
    if (std::fabs(endDeg - startDeg) < 0.2f || !d2dFactory_) return;

    const float sRad = startDeg * kDegToRad;
    const float eRad = endDeg * kDegToRad;
    const D2D1_POINT_2F pStart = D2D1::Point2F(cx + radius * std::cos(sRad), cy + radius * std::sin(sRad));
    const D2D1_POINT_2F pEnd   = D2D1::Point2F(cx + radius * std::cos(eRad), cy + radius * std::sin(eRad));

    const float sweep = endDeg - startDeg;
    const D2D1_SWEEP_DIRECTION dir = (sweep >= 0.0f) ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
    const D2D1_ARC_SIZE arcSize = (std::fabs(sweep) > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    if (FAILED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) return;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(sink.GetAddressOf()))) return;

    sink->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(pEnd, D2D1::SizeF(radius, radius), 0.0f, dir, arcSize));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();

    rt->DrawGeometry(geo.Get(), brush, strokeWidth, roundCapStyle_.Get());
}

void GuiRenderer::drawTextCentered(ID2D1RenderTarget* rt, const wchar_t* text, const RectF& r,
                                   IDWriteTextFormat* fmt, ID2D1Brush* brush) {
    if (!fmt || !brush || !text) return;
    rt->DrawText(text, static_cast<UINT32>(wcslen(text)), fmt, toD2D(r), brush);
}

void GuiRenderer::drawTextLeft(ID2D1RenderTarget* rt, const wchar_t* text, const RectF& r,
                               IDWriteTextFormat* fmt, ID2D1Brush* brush) {
    if (!fmt || !brush || !text) return;
    rt->DrawText(text, static_cast<UINT32>(wcslen(text)), fmt, toD2D(r), brush);
}

void GuiRenderer::render(ID2D1RenderTarget* rt,
                         float width,
                         float height,
                         const GuiTelemetrySnapshot& snap,
                         const GuiUiState& uiState) {
    if (!rt) return;
    if (!d2dFactory_) initFactories();

    const float sx = width / Layout::kDesignWidth;
    const float sy = height / Layout::kDesignHeight;

    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sx, sy));

    // Chassis gradient background
    {
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, rgba(16, 20, 28)},
            {1.0f, rgba(11, 14, 20)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stopColl;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> bgBrush;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, stopColl.GetAddressOf())) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, Layout::kDesignHeight)),
                stopColl.Get(), bgBrush.GetAddressOf()))) {
            rt->FillRectangle(D2D1::RectF(0, 0, Layout::kDesignWidth, Layout::kDesignHeight), bgBrush.Get());
        } else {
            rt->Clear(rgba(14, 17, 24));
        }
    }

    const auto& L = getLayout();

    // Header
    drawHeader(rt, snap, uiState);

    // 4 Logical Block Cards
    drawBlockCard(rt, L.blockARect, L"A \x00B7 TOPOLOGY & DELAY LINES", L"1-6 VOICES / INTERP", blockAccentColor(ParamBlock::BlockA));
    drawBlockCard(rt, L.blockBRect, L"B \x00B7 MODULATION BRAIN",      L"DUAL LFO + CHAOS",    blockAccentColor(ParamBlock::BlockB));
    drawBlockCard(rt, L.blockCRect, L"C \x00B7 FEEDBACK & ANALOG BBD", L"MN3005 / MN3007",     blockAccentColor(ParamBlock::BlockC));
    drawBlockCard(rt, L.blockDRect, L"D \x00B7 FILTER, SPACE & OUTPUT",L"ZDF SVF + MID/SIDE",  blockAccentColor(ParamBlock::BlockD));

    // Visualizers
    drawVoiceScope(rt, snap);
    drawLfoWaveformPreview(rt, static_cast<float>(snap.values[P_LFO1_SHAPE]));

    // Draw all 25 controls
    for (const auto& ctrl : L.controls) {
        switch (ctrl.kind) {
            case ControlKind::Knob:         drawKnob(rt, ctrl, snap, uiState); break;
            case ControlKind::Segmented:    drawSegmented(rt, ctrl, snap, uiState); break;
            case ControlKind::Toggle:       drawToggle(rt, ctrl, snap, uiState); break;
            case ControlKind::SyncSelector: drawSyncSelector(rt, ctrl, snap, uiState); break;
        }
    }

    // Quick phase-spread snap pills
    drawPhaseSnaps(rt, snap, uiState);

    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->EndDraw();
}

void GuiRenderer::drawHeader(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const auto& L = getLayout();
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Header plate
    rt->CreateSolidColorBrush(rgba(22, 27, 38), brush.ReleaseAndGetAddressOf());
    rt->FillRectangle(toD2D(L.headerRect), brush.Get());

    // Bottom hairline accent
    rt->CreateSolidColorBrush(rgba(48, 58, 78), brush.ReleaseAndGetAddressOf());
    rt->DrawLine(D2D1::Point2F(0.0f, 58.0f), D2D1::Point2F(Layout::kDesignWidth, 58.0f), brush.Get(), 1.0f);

    // Brand accent bar
    rt->CreateSolidColorBrush(rgba(56, 189, 248), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded({14.0f, 13.0f, 4.0f, 32.0f}, 2.0f), brush.Get());

    // Logo & subtitle
    rt->CreateSolidColorBrush(rgba(241, 245, 249), brush.ReleaseAndGetAddressOf());
    drawTextLeft(rt, L"CLONE-SIGNAL", {26.0f, 9.0f, 180.0f, 24.0f}, fmtBrand_.Get(), brush.Get());

    rt->CreateSolidColorBrush(rgba(148, 163, 184), brush.ReleaseAndGetAddressOf());
    drawTextLeft(rt, L"ANALOG BBD CHORUS / ENSEMBLE", {26.0f, 33.0f, 210.0f, 16.0f}, fmtSubtitle_.Get(), brush.Get());

    // Dynamic Territory Badge (FLANGER / CHORUS / ENSEMBLE / ADT DOUBLER / VIBRATO)
    const double baseDelay = snap.values[P_BASE_DELAY_MS];
    const double mixPct = snap.values[P_MIX];
    const int voices = static_cast<int>(std::round(snap.values[P_VOICE_COUNT]));

    const wchar_t* modeText = L"CHORUS";
    D2D1_COLOR_F modeCol = rgba(56, 189, 248);
    if (mixPct >= 97.5) {
        modeText = L"VIBRATO";
        modeCol = rgba(192, 132, 252);
    } else if (baseDelay < 3.0) {
        modeText = L"FLANGER";
        modeCol = rgba(251, 146, 60);
    } else if (baseDelay > 20.0) {
        modeText = L"ADT DOUBLER";
        modeCol = rgba(52, 211, 153);
    } else if (voices >= 3) {
        modeText = L"ENSEMBLE";
        modeCol = rgba(192, 132, 252);
    }

    const RectF badgeRect{236.0f, 17.0f, 96.0f, 24.0f};
    rt->CreateSolidColorBrush(D2D1::ColorF(modeCol.r, modeCol.g, modeCol.b, 0.16f), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(badgeRect, 11.0f), brush.Get());
    rt->CreateSolidColorBrush(D2D1::ColorF(modeCol.r, modeCol.g, modeCol.b, 0.70f), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(badgeRect, 11.0f), brush.Get(), 1.0f);
    rt->CreateSolidColorBrush(modeCol, brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, modeText, badgeRect, fmtSmall_.Get(), brush.Get());

    // Preset bar (< | Preset Name v | >)
    auto drawHeaderBtn = [&](const RectF& r, const wchar_t* txt, bool hovered, IDWriteTextFormat* fmt) {
        rt->CreateSolidColorBrush(hovered ? rgba(44, 54, 74) : rgba(29, 36, 50), brush.ReleaseAndGetAddressOf());
        rt->FillRoundedRectangle(toRounded(r, 5.0f), brush.Get());
        rt->CreateSolidColorBrush(hovered ? rgba(96, 165, 250) : rgba(58, 70, 94), brush.ReleaseAndGetAddressOf());
        rt->DrawRoundedRectangle(toRounded(r, 5.0f), brush.Get(), 1.0f);
        rt->CreateSolidColorBrush(rgba(226, 232, 240), brush.ReleaseAndGetAddressOf());
        drawTextCentered(rt, txt, r, fmt, brush.Get());
    };

    drawHeaderBtn(L.presetPrevRect, L"\x25C0", ui.hoveredPresetPrev, fmtSmall_.Get());
    drawHeaderBtn(L.presetNextRect, L"\x25B6", ui.hoveredPresetNext, fmtSmall_.Get());

    std::wstring presetLabel = L"* Custom";
    if (snap.activePreset >= 0 && snap.activePreset < static_cast<int32_t>(kFactoryPresetCount)) {
        presetLabel = toWide(kFactoryPresets[snap.activePreset].name);
    }
    presetLabel += L"  \x25BE";
    drawHeaderBtn(L.presetMenuRect, presetLabel.c_str(), ui.hoveredPresetMenu, fmtPreset_.Get());
    drawHeaderBtn(L.initBtnRect, L"INIT", ui.hoveredInit, fmtSmall_.Get());

    // Stereo Output Peak Meters (L / R)
    const RectF mBox = L.meterRect;
    rt->CreateSolidColorBrush(rgba(13, 16, 24), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(mBox, 5.0f), brush.Get());
    rt->CreateSolidColorBrush(rgba(45, 55, 75), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(mBox, 5.0f), brush.Get(), 1.0f);

    auto drawMeterBar = [&](float y, const wchar_t* ch, float peak) {
        rt->CreateSolidColorBrush(rgba(148, 163, 184), brush.ReleaseAndGetAddressOf());
        drawTextCentered(rt, ch, {mBox.x + 4.0f, y - 2.0f, 16.0f, 12.0f}, fmtSmall_.Get(), brush.Get());

        const float barX = mBox.x + 22.0f;
        const float barW = mBox.w - 30.0f;
        const float barH = 6.0f;
        rt->CreateSolidColorBrush(rgba(28, 35, 48), brush.ReleaseAndGetAddressOf());
        rt->FillRoundedRectangle(toRounded({barX, y + 1.0f, barW, barH}, 3.0f), brush.Get());

        // Map peak (dB -60..0) to [0..1]
        const float db = (peak > 1.0e-5f) ? (20.0f * std::log10(peak)) : -60.0f;
        const float norm = std::clamp((db + 54.0f) / 54.0f, 0.0f, 1.0f);
        if (norm > 0.01f) {
            D2D1_COLOR_F col = (db > -1.0f) ? rgba(248, 113, 113)
                             : (db > -6.0f) ? rgba(251, 191, 36)
                                            : rgba(52, 211, 153);
            rt->CreateSolidColorBrush(col, brush.ReleaseAndGetAddressOf());
            rt->FillRoundedRectangle(toRounded({barX, y + 1.0f, barW * norm, barH}, 3.0f), brush.Get());
        }
    };

    drawMeterBar(mBox.y + 5.0f,  L"L", std::max(snap.outPeakL, ui.meterHoldL));
    drawMeterBar(mBox.y + 16.0f, L"R", std::max(snap.outPeakR, ui.meterHoldR));
}

void GuiRenderer::drawBlockCard(ID2D1RenderTarget* rt, const RectF& r, const wchar_t* title,
                                const wchar_t* subtitle, D2D1_COLOR_F accent) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Card fill
    rt->CreateSolidColorBrush(rgba(24, 29, 40), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(r, 10.0f), brush.Get());

    // Header tint strip
    const RectF hdr{r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, 30.0f};
    rt->CreateSolidColorBrush(rgba(30, 37, 51), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(hdr, 9.0f), brush.Get());

    // Card border
    rt->CreateSolidColorBrush(rgba(48, 59, 80), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(r, 10.0f), brush.Get(), 1.0f);

    // Accent dot
    rt->CreateSolidColorBrush(accent, brush.ReleaseAndGetAddressOf());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.x + 16.0f, r.y + 16.0f), 4.0f, 4.0f), brush.Get());

    // Block Title
    rt->CreateSolidColorBrush(rgba(235, 241, 248), brush.ReleaseAndGetAddressOf());
    drawTextLeft(rt, title, {r.x + 28.0f, r.y + 4.0f, r.w - 170.0f, 24.0f}, fmtBlockTitle_.Get(), brush.Get());

    // Subtle right subtitle (skip on Block B where LFO waveform sits)
    if (subtitle && wcslen(subtitle) > 0 && r.w < 550.0f) {
        rt->CreateSolidColorBrush(rgba(122, 138, 164), brush.ReleaseAndGetAddressOf());
        if (fmtSubtitle_) {
            fmtSubtitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            drawTextLeft(rt, subtitle, {r.right() - 165.0f, r.y + 5.0f, 152.0f, 22.0f}, fmtSubtitle_.Get(), brush.Get());
            fmtSubtitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }
}

void GuiRenderer::drawVoiceScope(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap) {
    const auto& r = getLayout().voiceScopeRect;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Dark recessed oscilloscope well
    rt->CreateSolidColorBrush(rgba(12, 16, 23), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(r, 7.0f), brush.Get());
    rt->CreateSolidColorBrush(rgba(40, 50, 68), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(r, 7.0f), brush.Get(), 1.0f);

    // Subtle territory grid lines: Flanger (<3 ms), Chorus (3..20 ms), ADT (>20 ms)
    const float padX = 14.0f;
    const float innerW = r.w - 2.0f * padX;
    auto msToX = [&](float ms) -> float {
        const float norm = std::clamp(std::log(std::max(0.5f, ms) / 0.5f) / std::log(55.0f / 0.5f), 0.0f, 1.0f);
        return r.x + padX + norm * innerW;
    };

    const float x3ms = msToX(3.0f);
    const float x20ms = msToX(20.0f);
    rt->CreateSolidColorBrush(rgba(36, 46, 64), brush.ReleaseAndGetAddressOf());
    rt->DrawLine(D2D1::Point2F(x3ms, r.y + 6.0f), D2D1::Point2F(x3ms, r.bottom() - 6.0f), brush.Get(), 1.0f);
    rt->DrawLine(D2D1::Point2F(x20ms, r.y + 6.0f), D2D1::Point2F(x20ms, r.bottom() - 6.0f), brush.Get(), 1.0f);

    // Territory micro-labels
    rt->CreateSolidColorBrush(rgba(82, 98, 124), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, L"FLG", {r.x + 6.0f, r.bottom() - 16.0f, x3ms - r.x - 6.0f, 13.0f}, fmtSmall_.Get(), brush.Get());
    drawTextCentered(rt, L"CHORUS / ENSEMBLE", {x3ms, r.bottom() - 16.0f, x20ms - x3ms, 13.0f}, fmtSmall_.Get(), brush.Get());
    drawTextCentered(rt, L"ADT", {x20ms, r.bottom() - 16.0f, r.right() - x20ms - 6.0f, 13.0f}, fmtSmall_.Get(), brush.Get());

    // Stereo panorama axis (L top, C mid, R bottom)
    rt->CreateSolidColorBrush(rgba(74, 88, 114), brush.ReleaseAndGetAddressOf());
    drawTextLeft(rt, L"L", {r.x + 5.0f, r.y + 5.0f, 12.0f, 12.0f}, fmtSmall_.Get(), brush.Get());
    drawTextLeft(rt, L"C", {r.x + 5.0f, r.y + 23.0f, 12.0f, 12.0f}, fmtSmall_.Get(), brush.Get());
    drawTextLeft(rt, L"R", {r.x + 5.0f, r.y + 41.0f, 12.0f, 12.0f}, fmtSmall_.Get(), brush.Get());

    // Draw each active voice tap with its animated delay position & stereo pan!
    const int voices = std::clamp(static_cast<int>(std::round(snap.values[P_VOICE_COUNT])), 1, dsp::kMaxVoices);
    const float baseDelay = static_cast<float>(snap.values[P_BASE_DELAY_MS]);
    const float depth1 = static_cast<float>(snap.values[P_LFO1_DEPTH_MS]);
    const float depth2 = static_cast<float>(snap.values[P_LFO2_DEPTH_MS]);
    const float offsetPct = static_cast<float>(snap.values[P_VOICE_DELAY_OFFSET]) * 0.01f;
    static constexpr std::array<float, 6> kOffRatios = {0.0f, 0.273f, 0.587f, 0.141f, 0.829f, 1.0f};

    static const D2D1_COLOR_F kVoiceColors[6] = {
        rgba(56, 189, 248),  // Cyan
        rgba(192, 132, 252), // Violet
        rgba(52, 211, 153),  // Emerald
        rgba(251, 146, 60),  // Orange
        rgba(244, 114, 182), // Pink
        rgba(250, 204, 21),  // Yellow
    };

    for (int v = 0; v < voices; ++v) {
        const float pan = (voices == 1) ? 0.0f : (-1.0f + 2.0f * (static_cast<float>(v) / static_cast<float>(voices - 1)));
        const float vy = r.y + 13.0f + (pan + 1.0f) * 0.5f * 34.0f;

        const float stagger = (voices == 1) ? 0.0f : (kOffRatios[v] * offsetPct * (2.5f + 0.35f * baseDelay));
        const float minMs = baseDelay + stagger;
        const float maxMs = minMs + depth1 + depth2;
        const float curMs = (snap.voiceDelayMs[v] > 0.1f) ? snap.voiceDelayMs[v] : (minMs + 0.5f * (depth1 + depth2));

        const float xMin = msToX(minMs);
        const float xMax = msToX(maxMs);
        const float xCur = msToX(curMs);

        const D2D1_COLOR_F vc = kVoiceColors[v % 6];

        // Sweep range trail
        rt->CreateSolidColorBrush(D2D1::ColorF(vc.r, vc.g, vc.b, 0.30f), brush.ReleaseAndGetAddressOf());
        rt->DrawLine(D2D1::Point2F(xMin, vy), D2D1::Point2F(std::max(xMin + 2.0f, xMax), vy), brush.Get(), 3.0f, roundCapStyle_.Get());

        // Soft glow halo
        rt->CreateSolidColorBrush(D2D1::ColorF(vc.r, vc.g, vc.b, 0.25f), brush.ReleaseAndGetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(xCur, vy), 7.5f, 7.5f), brush.Get());

        // Voice tap head
        rt->CreateSolidColorBrush(vc, brush.ReleaseAndGetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(xCur, vy), 4.0f, 4.0f), brush.Get());
    }
}

void GuiRenderer::drawLfoWaveformPreview(ID2D1RenderTarget* rt, float shapePct) {
    const auto& r = getLayout().lfoWaveRect;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    rt->CreateSolidColorBrush(rgba(13, 17, 25), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(r, 5.0f), brush.Get());
    rt->CreateSolidColorBrush(rgba(52, 62, 84), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(r, 5.0f), brush.Get(), 1.0f);

    if (!d2dFactory_) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    if (FAILED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) return;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(sink.GetAddressOf()))) return;

    const float shape = std::clamp(shapePct * 0.01f, 0.0f, 1.0f);
    const int steps = 48;
    const float padX = 8.0f;
    const float midY = r.cy();
    const float ampY = r.h * 0.34f;

    for (int i = 0; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        const float x = r.x + padX + u * (r.w - 2.0f * padX);
        const float y = midY - dsp::evalLfo1Shape(u * 2.0f, shape) * ampY; // 2 cycles
        if (i == 0) sink->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_HOLLOW);
        else        sink->AddLine(D2D1::Point2F(x, y));
    }
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();

    rt->CreateSolidColorBrush(rgba(192, 132, 252), brush.ReleaseAndGetAddressOf());
    rt->DrawGeometry(geo.Get(), brush.Get(), 1.8f, roundCapStyle_.Get());
}

void GuiRenderer::drawKnob(ID2D1RenderTarget* rt, const ControlItem& item,
                           const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const auto& spec = kParamSpecs[item.param];
    const double baseVal = snap.values[item.param];
    const double modOff = snap.modOffsets[item.param];
    const double effVal = clampParamValue(item.param, baseVal + (spec.isModulatable ? modOff : 0.0));

    const float baseNorm = static_cast<float>(plainToNorm(item.param, baseVal));
    const float effNorm  = static_cast<float>(plainToNorm(item.param, effVal));

    const bool isHovered = (ui.hoveredParam == static_cast<int>(item.param));
    const bool isActive  = (ui.activeParam == static_cast<int>(item.param));
    const bool isLfo1Synced = (item.param == P_LFO1_RATE_HZ && static_cast<int>(std::round(snap.values[P_LFO1_TEMPO_SYNC])) > 0);

    const float cx = item.bounds.cx();
    const float cy = item.bounds.y + item.knobRadius + 29.0f;
    const float rad = item.knobRadius;
    const float arcRad = rad + 6.0f;

    D2D1_COLOR_F accent = paramAccentColor(item.param);
    if (isLfo1Synced) {
        accent = rgba(96, 110, 134); // Dimmed when Tempo Sync overrides Free Rate
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Top parameter label (generous breathing room above outer CLAP modulation arc)
    rt->CreateSolidColorBrush(isHovered || isActive ? rgba(248, 250, 252) : rgba(164, 178, 200), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, toWide(spec.shortName).c_str(),
                     {item.bounds.x, item.bounds.y - 1.0f, item.bounds.w, 15.0f}, fmtLabel_.Get(), brush.Get());

    // Background track arc
    rt->CreateSolidColorBrush(rgba(40, 49, 66), brush.ReleaseAndGetAddressOf());
    drawArc(rt, cx, cy, arcRad, kKnobStartDeg, kKnobStartDeg + kKnobSweepDeg, brush.Get(), 3.6f);

    // Value arc (bipolar emanates from 12 o'clock center; unipolar from bottom-left)
    const float valDeg = kKnobStartDeg + baseNorm * kKnobSweepDeg;
    const float startArcDeg = spec.isBipolar ? (kKnobStartDeg + kKnobSweepDeg * 0.5f) : kKnobStartDeg;
    rt->CreateSolidColorBrush(accent, brush.ReleaseAndGetAddressOf());
    drawArc(rt, cx, cy, arcRad, startArcDeg, valDeg, brush.Get(), 3.8f);

    // Native CLAP non-destructive modulation arc (glowing outer ring!)
    if (spec.isModulatable && std::fabs(effNorm - baseNorm) > 0.004f) {
        const float effDeg = kKnobStartDeg + effNorm * kKnobSweepDeg;
        rt->CreateSolidColorBrush(rgba(34, 211, 238, 0.95f), brush.ReleaseAndGetAddressOf());
        drawArc(rt, cx, cy, arcRad + 4.2f, valDeg, effDeg, brush.Get(), 2.4f);
    }

    // Outer subtle drop shadow
    rt->CreateSolidColorBrush(rgba(6, 8, 12, 0.65f), brush.ReleaseAndGetAddressOf());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 2.5f), rad + 1.0f, rad + 1.0f), brush.Get());

    // Knob metallic body
    rt->CreateSolidColorBrush(isActive ? rgba(48, 58, 76) : (isHovered ? rgba(42, 51, 68) : rgba(34, 41, 56)),
                              brush.ReleaseAndGetAddressOf());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), brush.Get());

    // Inner recessed bevel ring
    rt->CreateSolidColorBrush(isActive ? accent : (isHovered ? rgba(112, 130, 160) : rgba(64, 76, 98)),
                              brush.ReleaseAndGetAddressOf());
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), brush.Get(), isActive ? 1.8f : 1.2f);

    // Top inner cap
    rt->CreateSolidColorBrush(rgba(23, 28, 39), brush.ReleaseAndGetAddressOf());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad * 0.72f, rad * 0.72f), brush.Get());

    // Pointer tick line
    const float angleRad = valDeg * kDegToRad;
    const float r0 = rad * 0.30f;
    const float r1 = rad * 0.88f;
    rt->CreateSolidColorBrush(isActive ? rgba(255, 255, 255) : accent, brush.ReleaseAndGetAddressOf());
    rt->DrawLine(D2D1::Point2F(cx + r0 * std::cos(angleRad), cy + r0 * std::sin(angleRad)),
                 D2D1::Point2F(cx + r1 * std::cos(angleRad), cy + r1 * std::sin(angleRad)),
                 brush.Get(), 2.6f, roundCapStyle_.Get());

    // Formatted live value readout below knob
    char valBuf[64] = {};
    if (isLfo1Synced) {
        std::snprintf(valBuf, sizeof(valBuf), "SYNC %s", dsp::tempoSyncName(static_cast<int>(std::round(snap.values[P_LFO1_TEMPO_SYNC]))));
    } else {
        formatParamValue(item.param, baseVal, valBuf, sizeof(valBuf));
    }
    const RectF valRect{item.bounds.x - 4.0f, cy + rad + 10.0f, item.bounds.w + 8.0f, 18.0f};
    rt->CreateSolidColorBrush(isHovered || isActive ? rgba(248, 250, 252) : rgba(203, 213, 225), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, toWide(valBuf).c_str(), valRect, fmtValue_.Get(), brush.Get());
}

void GuiRenderer::drawSegmented(ID2D1RenderTarget* rt, const ControlItem& item,
                                const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const auto& spec = kParamSpecs[item.param];
    const int curVal = static_cast<int>(std::round(snap.values[item.param]));
    const int minVal = static_cast<int>(std::round(spec.minVal));
    const int count = std::max(1, static_cast<int>(item.numOptions));
    const D2D1_COLOR_F accent = paramAccentColor(item.param);
    const bool isHovered = (ui.hoveredParam == static_cast<int>(item.param));

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Label above control
    rt->CreateSolidColorBrush(isHovered ? rgba(248, 250, 252) : rgba(164, 178, 200), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, toWide(spec.shortName).c_str(),
                     {item.bounds.x, item.bounds.y - 17.0f, item.bounds.w, 15.0f}, fmtLabel_.Get(), brush.Get());

    // Container
    rt->CreateSolidColorBrush(rgba(14, 18, 26), brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(item.bounds, 6.0f), brush.Get());
    rt->CreateSolidColorBrush(rgba(52, 64, 86), brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(item.bounds, 6.0f), brush.Get(), 1.0f);

    const float segW = item.bounds.w / static_cast<float>(count);
    static constexpr const char* kInterpShort[4] = {"LIN", "HERM", "LAG4", "ALLP"};
    static constexpr const char* kMixLawShort[2] = {"LINEAR", "CONST P"};

    for (int i = 0; i < count; ++i) {
        const int optVal = minVal + i;
        const bool selected = (curVal == optVal);
        const RectF segR{item.bounds.x + i * segW + 2.0f, item.bounds.y + 2.0f, segW - 4.0f, item.bounds.h - 4.0f};

        if (selected) {
            rt->CreateSolidColorBrush(D2D1::ColorF(accent.r, accent.g, accent.b, 0.25f), brush.ReleaseAndGetAddressOf());
            rt->FillRoundedRectangle(toRounded(segR, 4.0f), brush.Get());
            rt->CreateSolidColorBrush(accent, brush.ReleaseAndGetAddressOf());
            rt->DrawRoundedRectangle(toRounded(segR, 4.0f), brush.Get(), 1.2f);
        }

        wchar_t labelBuf[16] = {};
        if (item.param == P_VOICE_COUNT) {
            swprintf_s(labelBuf, L"%d", optVal);
        } else if (item.param == P_INTERP_MODE) {
            wcscpy_s(labelBuf, toWide(kInterpShort[i % 4]).c_str());
        } else if (item.param == P_MIX_LAW) {
            wcscpy_s(labelBuf, toWide(kMixLawShort[i % 2]).c_str());
        }

        rt->CreateSolidColorBrush(selected ? rgba(255, 255, 255) : rgba(148, 163, 184), brush.ReleaseAndGetAddressOf());
        drawTextCentered(rt, labelBuf, segR, fmtSmall_.Get(), brush.Get());
    }
}

void GuiRenderer::drawToggle(ID2D1RenderTarget* rt, const ControlItem& item,
                             const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const auto& spec = kParamSpecs[item.param];
    const bool isOn = (snap.values[item.param] >= 0.5);
    const bool isHovered = (ui.hoveredParam == static_cast<int>(item.param));
    const D2D1_COLOR_F accent = paramAccentColor(item.param);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Label above
    rt->CreateSolidColorBrush(isHovered ? rgba(248, 250, 252) : rgba(164, 178, 200), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, toWide(spec.shortName).c_str(),
                     {item.bounds.x, item.bounds.y - 17.0f, item.bounds.w, 15.0f}, fmtLabel_.Get(), brush.Get());

    // Push button body
    rt->CreateSolidColorBrush(isOn ? D2D1::ColorF(accent.r, accent.g, accent.b, 0.22f)
                                   : (isHovered ? rgba(36, 44, 60) : rgba(18, 23, 33)),
                              brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(item.bounds, 7.0f), brush.Get());

    rt->CreateSolidColorBrush(isOn ? accent : (isHovered ? rgba(96, 114, 144) : rgba(52, 64, 86)),
                              brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(item.bounds, 7.0f), brush.Get(), isOn ? 1.5f : 1.0f);

    // Status LED dot
    const float ledX = item.bounds.x + 16.0f;
    const float ledY = item.bounds.cy();
    if (isOn) {
        rt->CreateSolidColorBrush(D2D1::ColorF(accent.r, accent.g, accent.b, 0.35f), brush.ReleaseAndGetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ledX, ledY), 7.0f, 7.0f), brush.Get());
    }
    rt->CreateSolidColorBrush(isOn ? accent : rgba(64, 74, 92), brush.ReleaseAndGetAddressOf());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ledX, ledY), 4.0f, 4.0f), brush.Get());

    // State text
    const wchar_t* txt = L"OFF";
    if (item.param == P_BBD_CLOCK_TRACKING) {
        txt = isOn ? L"TRACKING ON" : L"TRACKING OFF";
    } else if (item.param == P_WET_POLARITY_INVERT) {
        txt = isOn ? L"\x00D8 INVERTED" : L"NORMAL";
    }

    rt->CreateSolidColorBrush(isOn ? rgba(255, 255, 255) : rgba(148, 163, 184), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, txt, {item.bounds.x + 18.0f, item.bounds.y, item.bounds.w - 22.0f, item.bounds.h}, fmtValue_.Get(), brush.Get());

    if (item.param == P_BBD_CLOCK_TRACKING) {
        rt->CreateSolidColorBrush(rgba(110, 126, 152), brush.ReleaseAndGetAddressOf());
        drawTextCentered(rt, L"DELAY TRACKS BBD LPF CUTOFF",
                         {item.bounds.x, item.bounds.bottom() + 6.0f, item.bounds.w, 14.0f}, fmtSmall_.Get(), brush.Get());
    }
}

void GuiRenderer::drawSyncSelector(ID2D1RenderTarget* rt, const ControlItem& item,
                                   const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const int syncVal = static_cast<int>(std::round(snap.values[P_LFO1_TEMPO_SYNC]));
    const bool isOn = (syncVal > 0);
    const bool isHovered = (ui.hoveredParam == static_cast<int>(item.param));
    const D2D1_COLOR_F accent = paramAccentColor(item.param);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    // Label
    rt->CreateSolidColorBrush(isHovered ? rgba(248, 250, 252) : rgba(164, 178, 200), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, L"TEMPO SYNC", {item.bounds.x, item.bounds.y - 18.0f, item.bounds.w, 15.0f}, fmtLabel_.Get(), brush.Get());

    // Selector pill
    rt->CreateSolidColorBrush(isOn ? D2D1::ColorF(accent.r, accent.g, accent.b, 0.22f)
                                   : (isHovered ? rgba(36, 44, 60) : rgba(16, 21, 30)),
                              brush.ReleaseAndGetAddressOf());
    rt->FillRoundedRectangle(toRounded(item.bounds, 7.0f), brush.Get());

    rt->CreateSolidColorBrush(isOn ? accent : (isHovered ? rgba(96, 114, 144) : rgba(52, 64, 86)),
                              brush.ReleaseAndGetAddressOf());
    rt->DrawRoundedRectangle(toRounded(item.bounds, 7.0f), brush.Get(), isOn ? 1.5f : 1.0f);

    std::wstring txt = toWide(dsp::tempoSyncName(syncVal)) + L" \x25BE";
    rt->CreateSolidColorBrush(isOn ? rgba(255, 255, 255) : rgba(180, 194, 214), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, txt.c_str(), item.bounds, fmtValue_.Get(), brush.Get());

    // Subtle hint below
    rt->CreateSolidColorBrush(rgba(110, 126, 152), brush.ReleaseAndGetAddressOf());
    drawTextCentered(rt, isOn ? L"HOST BPM" : L"FREE HZ",
                     {item.bounds.x, item.bounds.bottom() + 4.0f, item.bounds.w, 14.0f}, fmtSmall_.Get(), brush.Get());
}

void GuiRenderer::drawPhaseSnaps(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap, const GuiUiState& ui) {
    const auto& L = getLayout();
    const double curDeg = snap.values[P_PHASE_SPREAD_DEG];
    const D2D1_COLOR_F accent = blockAccentColor(ParamBlock::BlockB);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    for (size_t i = 0; i < L.phaseSnaps.size(); ++i) {
        const auto& pill = L.phaseSnaps[i];
        const bool active = std::fabs(curDeg - pill.degrees) < 1.5;
        const bool hovered = (ui.hoveredPhaseSnap == static_cast<int>(i));

        rt->CreateSolidColorBrush(active ? D2D1::ColorF(accent.r, accent.g, accent.b, 0.28f)
                                         : (hovered ? rgba(44, 54, 72) : rgba(18, 22, 32)),
                                  brush.ReleaseAndGetAddressOf());
        rt->FillRoundedRectangle(toRounded(pill.bounds, 4.0f), brush.Get());

        rt->CreateSolidColorBrush(active ? accent : rgba(54, 65, 86), brush.ReleaseAndGetAddressOf());
        rt->DrawRoundedRectangle(toRounded(pill.bounds, 4.0f), brush.Get(), 1.0f);

        std::wstring lbl = toWide(pill.label) + L"\x00B0";
        rt->CreateSolidColorBrush(active ? rgba(255, 255, 255) : rgba(148, 163, 184), brush.ReleaseAndGetAddressOf());
        drawTextCentered(rt, lbl.c_str(), pill.bounds, fmtSmall_.Get(), brush.Get());
    }
}

} // namespace clone_signal::gui
#endif
