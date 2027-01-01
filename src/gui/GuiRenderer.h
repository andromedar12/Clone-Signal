#pragma once

#if defined(_WIN32)
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include "gui/GuiLayout.h"
#include "plugin/PluginInstance.h"

namespace clone_signal::gui {

struct GuiUiState {
    int hoveredParam{-1};
    int activeParam{-1};
    int hoveredPhaseSnap{-1};
    bool hoveredPresetPrev{false};
    bool hoveredPresetMenu{false};
    bool hoveredPresetNext{false};
    bool hoveredInit{false};
    float meterHoldL{0.0f};
    float meterHoldR{0.0f};
    float animPhase{0.0f};
};

// Pure Direct2D / DirectWrite renderer that draws the entire Clone-Signal interface
// onto any ID2D1RenderTarget (live HWND render target OR headless WIC bitmap target).
class GuiRenderer {
public:
    GuiRenderer() = default;
    ~GuiRenderer() = default;

    bool initFactories();
    void render(ID2D1RenderTarget* rt,
                float width,
                float height,
                const GuiTelemetrySnapshot& snap,
                const GuiUiState& uiState);

    ID2D1Factory* d2dFactory() const noexcept { return d2dFactory_.Get(); }

private:
    void drawHeader(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap, const GuiUiState& ui);
    void drawBlockCard(ID2D1RenderTarget* rt, const RectF& r, const wchar_t* title,
                       const wchar_t* subtitle, D2D1_COLOR_F accent);
    void drawVoiceScope(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap);
    void drawLfoWaveformPreview(ID2D1RenderTarget* rt, float shapePct);
    void drawKnob(ID2D1RenderTarget* rt, const ControlItem& item,
                  const GuiTelemetrySnapshot& snap, const GuiUiState& ui);
    void drawSegmented(ID2D1RenderTarget* rt, const ControlItem& item,
                       const GuiTelemetrySnapshot& snap, const GuiUiState& ui);
    void drawToggle(ID2D1RenderTarget* rt, const ControlItem& item,
                    const GuiTelemetrySnapshot& snap, const GuiUiState& ui);
    void drawSyncSelector(ID2D1RenderTarget* rt, const ControlItem& item,
                          const GuiTelemetrySnapshot& snap, const GuiUiState& ui);
    void drawPhaseSnaps(ID2D1RenderTarget* rt, const GuiTelemetrySnapshot& snap, const GuiUiState& ui);

    void drawArc(ID2D1RenderTarget* rt, float cx, float cy, float radius,
                 float startDeg, float endDeg, ID2D1Brush* brush, float strokeWidth);
    void drawTextCentered(ID2D1RenderTarget* rt, const wchar_t* text, const RectF& r,
                          IDWriteTextFormat* fmt, ID2D1Brush* brush);
    void drawTextLeft(ID2D1RenderTarget* rt, const wchar_t* text, const RectF& r,
                      IDWriteTextFormat* fmt, ID2D1Brush* brush);

    static D2D1_COLOR_F blockAccentColor(ParamBlock b) noexcept;
    static D2D1_COLOR_F paramAccentColor(ParamIndex idx) noexcept;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBrand_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSubtitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBlockTitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtLabel_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtValue_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSmall_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtPreset_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundCapStyle_;
};

} // namespace clone_signal::gui
#endif

