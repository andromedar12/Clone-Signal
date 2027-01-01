#include "gui/PluginGui.h"

#if defined(_WIN32)
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "gui/GuiLayout.h"
#include "gui/GuiRenderer.h"
#include "plugin/PluginInstance.h"
#include "plugin/Presets.h"

namespace clone_signal {

namespace {

constexpr wchar_t kWndClassName[] = L"CloneSignalPluginWindowClass";
constexpr UINT_PTR kTimerId = 1u;
constexpr UINT kTimerIntervalMs = 20u; // ~50 FPS smooth visualizer & meters

inline HMODULE currentDllModule() noexcept {
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&currentDllModule), &mod);
    return mod;
}

} // namespace

struct PluginGui::Impl {
    PluginInstance& plugin;
    gui::GuiRenderer renderer{};
    gui::GuiUiState uiState{};

    HWND hwnd{nullptr};
    HWND parentHwnd{nullptr};
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget;

    uint32_t width{PluginGui::kDefaultWidth};
    uint32_t height{PluginGui::kDefaultHeight};
    double scale{1.0};
    bool created{false};

    // Drag state
    int draggingParam{-1};
    POINT dragStartPt{0, 0};
    double dragStartNorm{0.0};

    explicit Impl(PluginInstance& p) : plugin(p) {}

    ~Impl() { destroyWindow(); }

    void toDesignCoords(int px, int py, float& dx, float& dy) const noexcept {
        RECT rc{};
        if (hwnd && GetClientRect(hwnd, &rc) && rc.right > 0 && rc.bottom > 0) {
            dx = static_cast<float>(px) * (gui::Layout::kDesignWidth / static_cast<float>(rc.right));
            dy = static_cast<float>(py) * (gui::Layout::kDesignHeight / static_cast<float>(rc.bottom));
        } else {
            dx = static_cast<float>(px);
            dy = static_cast<float>(py);
        }
    }

    bool ensureRenderTarget() {
        if (renderTarget) return true;
        if (!hwnd || !renderer.d2dFactory()) return false;

        RECT rc{};
        GetClientRect(hwnd, &rc);
        const UINT32 w = std::max<UINT32>(1u, static_cast<UINT32>(rc.right - rc.left));
        const UINT32 h = std::max<UINT32>(1u, static_cast<UINT32>(rc.bottom - rc.top));

        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
        rtProps.dpiX = 96.0f;
        rtProps.dpiY = 96.0f;
        D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
            D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE);

        return SUCCEEDED(renderer.d2dFactory()->CreateHwndRenderTarget(rtProps, hwndProps, renderTarget.GetAddressOf()));
    }

    void paint() {
        if (!hwnd) return;
        if (!ensureRenderTarget()) return;

        RECT rc{};
        GetClientRect(hwnd, &rc);
        const float w = std::max(1.0f, static_cast<float>(rc.right - rc.left));
        const float h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top));

        GuiTelemetrySnapshot snap{};
        plugin.readGuiTelemetry(snap);

        // Smooth meter decay
        uiState.meterHoldL = std::max(snap.outPeakL, uiState.meterHoldL * 0.88f);
        uiState.meterHoldR = std::max(snap.outPeakR, uiState.meterHoldR * 0.88f);

        renderer.render(renderTarget.Get(), w, h, snap, uiState);

        // If device lost, discard so next paint recreates cleanly
        if (renderTarget && renderTarget->CheckWindowState() == D2D1_WINDOW_STATE_OCCLUDED) {
            return;
        }
    }

    void showPresetPopupMenu() {
        if (!hwnd) return;
        HMENU menu = CreatePopupMenu();
        if (!menu) return;

        const int32_t current = plugin.getActivePresetIndex();
        for (uint32_t i = 0; i < kFactoryPresetCount; ++i) {
            const auto& p = kFactoryPresets[i];
            std::wstring itemText;
            for (const char* c = p.name; *c; ++c) itemText.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*c)));
            itemText += L"   [";
            for (const char* c = p.category; *c; ++c) itemText.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*c)));
            itemText += L"]";

            UINT flags = MF_STRING;
            if (static_cast<int32_t>(i) == current) flags |= MF_CHECKED;
            AppendMenuW(menu, flags, static_cast<UINT_PTR>(1000u + i), itemText.c_str());
        }

        const auto& r = gui::getLayout().presetMenuRect;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        POINT pt{
            static_cast<LONG>(r.x * static_cast<float>(rc.right) / gui::Layout::kDesignWidth),
            static_cast<LONG>(r.bottom() * static_cast<float>(rc.bottom) / gui::Layout::kDesignHeight)
        };
        ClientToScreen(hwnd, &pt);

        const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(menu);

        if (cmd >= 1000u && cmd < 1000u + kFactoryPresetCount) {
            plugin.loadFactoryPreset(cmd - 1000u);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    void showTempoSyncPopupMenu() {
        if (!hwnd) return;
        HMENU menu = CreatePopupMenu();
        if (!menu) return;

        const int current = static_cast<int>(std::round(plugin.getParamValue(P_LFO1_TEMPO_SYNC)));
        const int total = static_cast<int>(dsp::TempoSyncMode::Count);
        for (int i = 0; i < total; ++i) {
            std::wstring label;
            for (const char* c = dsp::tempoSyncName(i); *c; ++c) {
                label.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*c)));
            }
            UINT flags = MF_STRING | ((i == current) ? MF_CHECKED : 0u);
            AppendMenuW(menu, flags, static_cast<UINT_PTR>(2000 + i), label.c_str());
        }

        const auto& ctrl = gui::getLayout().controls[P_LFO1_TEMPO_SYNC];
        RECT rc{};
        GetClientRect(hwnd, &rc);
        POINT pt{
            static_cast<LONG>(ctrl.bounds.x * static_cast<float>(rc.right) / gui::Layout::kDesignWidth),
            static_cast<LONG>(ctrl.bounds.bottom() * static_cast<float>(rc.bottom) / gui::Layout::kDesignHeight)
        };
        ClientToScreen(hwnd, &pt);

        const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(menu);

        if (cmd >= 2000u && cmd < static_cast<UINT>(2000 + total)) {
            plugin.uiBeginGesture(P_LFO1_TEMPO_SYNC);
            plugin.uiSetParamValue(P_LFO1_TEMPO_SYNC, static_cast<double>(cmd - 2000u));
            plugin.uiEndGesture(P_LFO1_TEMPO_SYNC);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    int hitTestControl(float dx, float dy) const noexcept {
        const auto& L = gui::getLayout();
        for (uint32_t i = 0; i < kParamCount; ++i) {
            if (L.controls[i].bounds.contains(dx, dy)) return static_cast<int>(i);
        }
        return -1;
    }

    int hitTestPhaseSnap(float dx, float dy) const noexcept {
        const auto& L = gui::getLayout();
        for (size_t i = 0; i < L.phaseSnaps.size(); ++i) {
            if (L.phaseSnaps[i].bounds.contains(dx, dy)) return static_cast<int>(i);
        }
        return -1;
    }

    void updateHover(float dx, float dy) {
        const auto& L = gui::getLayout();
        uiState.hoveredParam = hitTestControl(dx, dy);
        uiState.hoveredPhaseSnap = hitTestPhaseSnap(dx, dy);
        uiState.hoveredPresetPrev = L.presetPrevRect.contains(dx, dy);
        uiState.hoveredPresetMenu = L.presetMenuRect.contains(dx, dy);
        uiState.hoveredPresetNext = L.presetNextRect.contains(dx, dy);
        uiState.hoveredInit       = L.initBtnRect.contains(dx, dy);
    }

    void onLButtonDown(int px, int py) {
        float dx = 0.0f, dy = 0.0f;
        toDesignCoords(px, py, dx, dy);
        const auto& L = gui::getLayout();

        // Header preset navigation
        if (L.presetPrevRect.contains(dx, dy)) {
            int32_t cur = plugin.getActivePresetIndex();
            uint32_t next = (cur <= 0) ? (kFactoryPresetCount - 1u) : static_cast<uint32_t>(cur - 1);
            plugin.loadFactoryPreset(next);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (L.presetNextRect.contains(dx, dy)) {
            int32_t cur = plugin.getActivePresetIndex();
            uint32_t next = (cur < 0) ? 0u : ((static_cast<uint32_t>(cur) + 1u) % kFactoryPresetCount);
            plugin.loadFactoryPreset(next);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (L.presetMenuRect.contains(dx, dy)) {
            showPresetPopupMenu();
            return;
        }
        if (L.initBtnRect.contains(dx, dy)) {
            plugin.loadFactoryPreset(kFactoryPresetCount - 1u); // Init (Clean Stereo)
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        // Phase Spread quick-snap pills (0 / 90 / 120 / 180)
        const int snapHit = hitTestPhaseSnap(dx, dy);
        if (snapHit >= 0) {
            plugin.uiBeginGesture(P_PHASE_SPREAD_DEG);
            plugin.uiSetParamValue(P_PHASE_SPREAD_DEG, L.phaseSnaps[snapHit].degrees);
            plugin.uiEndGesture(P_PHASE_SPREAD_DEG);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        const int hit = hitTestControl(dx, dy);
        if (hit < 0) return;
        const auto& ctrl = L.controls[hit];

        if (ctrl.kind == gui::ControlKind::Toggle) {
            const double cur = plugin.getParamValue(ctrl.param);
            plugin.uiBeginGesture(ctrl.param);
            plugin.uiSetParamValue(ctrl.param, (cur >= 0.5) ? 0.0 : 1.0);
            plugin.uiEndGesture(ctrl.param);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        if (ctrl.kind == gui::ControlKind::Segmented) {
            const float rel = std::clamp((dx - ctrl.bounds.x) / std::max(1.0f, ctrl.bounds.w), 0.0f, 0.9999f);
            const int segIdx = static_cast<int>(rel * static_cast<float>(ctrl.numOptions));
            const double newVal = kParamSpecs[ctrl.param].minVal + static_cast<double>(segIdx);
            plugin.uiBeginGesture(ctrl.param);
            plugin.uiSetParamValue(ctrl.param, newVal);
            plugin.uiEndGesture(ctrl.param);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        if (ctrl.kind == gui::ControlKind::SyncSelector) {
            showTempoSyncPopupMenu();
            return;
        }

        // Rotary knob drag start
        draggingParam = hit;
        uiState.activeParam = hit;
        dragStartPt = {px, py};
        dragStartNorm = plainToNorm(ctrl.param, plugin.getParamValue(ctrl.param));
        plugin.uiBeginGesture(ctrl.param);
        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void onLButtonDblClk(int px, int py) {
        float dx = 0.0f, dy = 0.0f;
        toDesignCoords(px, py, dx, dy);
        const int hit = hitTestControl(dx, dy);
        if (hit < 0) return;
        const auto idx = static_cast<uint32_t>(hit);
        plugin.uiBeginGesture(idx);
        plugin.uiSetParamValue(idx, kParamSpecs[idx].defaultVal);
        plugin.uiEndGesture(idx);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void onRButtonDown(int px, int py) {
        // Right-click any control resets it to default
        onLButtonDblClk(px, py);
    }

    void onMouseMove(int px, int py) {
        if (draggingParam >= 0) {
            const bool fine = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const double sensitivity = fine ? (1.0 / 900.0) : (1.0 / 210.0);
            const double delta = static_cast<double>(dragStartPt.y - py) * sensitivity;
            const double newNorm = std::clamp(dragStartNorm + delta, 0.0, 1.0);
            const auto idx = static_cast<uint32_t>(draggingParam);
            plugin.uiSetParamValue(idx, normToPlain(idx, newNorm));
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        float dx = 0.0f, dy = 0.0f;
        toDesignCoords(px, py, dx, dy);
        updateHover(dx, dy);
    }

    void onLButtonUp() {
        if (draggingParam >= 0) {
            plugin.uiEndGesture(static_cast<uint32_t>(draggingParam));
            draggingParam = -1;
            uiState.activeParam = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    void onMouseWheel(int px, int py, int wheelDelta) {
        POINT pt{px, py};
        ScreenToClient(hwnd, &pt);
        float dx = 0.0f, dy = 0.0f;
        toDesignCoords(pt.x, pt.y, dx, dy);
        const int hit = hitTestControl(dx, dy);
        if (hit < 0) return;

        const auto idx = static_cast<uint32_t>(hit);
        const auto& spec = kParamSpecs[idx];
        const int dir = (wheelDelta > 0) ? 1 : -1;

        plugin.uiBeginGesture(idx);
        if (spec.isStepped) {
            plugin.uiSetParamValue(idx, plugin.getParamValue(idx) + static_cast<double>(dir));
        } else {
            const bool fine = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const double step = fine ? 0.005 : 0.025;
            const double n = std::clamp(plainToNorm(idx, plugin.getParamValue(idx)) + dir * step, 0.0, 1.0);
            plugin.uiSetParamValue(idx, normToPlain(idx, n));
        }
        plugin.uiEndGesture(idx);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    static LRESULT CALLBACK wndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = reinterpret_cast<Impl*>(cs->lpCreateParams);
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return TRUE;
        }
        if (!self) return DefWindowProcW(hWnd, msg, wParam, lParam);

        switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                BeginPaint(hWnd, &ps);
                self->paint();
                EndPaint(hWnd, &ps);
                return 0;
            }
            case WM_SIZE: {
                const UINT w = LOWORD(lParam);
                const UINT h = HIWORD(lParam);
                if (self->renderTarget && w > 0 && h > 0) {
                    self->renderTarget->Resize(D2D1::SizeU(w, h));
                }
                InvalidateRect(hWnd, nullptr, FALSE);
                return 0;
            }
            case WM_TIMER:
                if (wParam == kTimerId) {
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
                return 0;
            case WM_LBUTTONDOWN:
                SetFocus(hWnd);
                self->onLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_LBUTTONDBLCLK:
                self->onLButtonDblClk(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_RBUTTONDOWN:
                self->onRButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_MOUSEMOVE:
                self->onMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_LBUTTONUP:
                self->onLButtonUp();
                return 0;
            case WM_CAPTURECHANGED:
                if (self->draggingParam >= 0) {
                    self->plugin.uiEndGesture(static_cast<uint32_t>(self->draggingParam));
                    self->draggingParam = -1;
                    self->uiState.activeParam = -1;
                }
                return 0;
            case WM_MOUSEWHEEL:
                self->onMouseWheel(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), GET_WHEEL_DELTA_WPARAM(wParam));
                return 0;
            default:
                return DefWindowProcW(hWnd, msg, wParam, lParam);
        }
    }

    void destroyWindow() {
        if (hwnd) {
            KillTimer(hwnd, kTimerId);
            renderTarget.Reset();
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        parentHwnd = nullptr;
        created = false;
    }

    bool ensureClassRegistered() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        const HMODULE mod = currentDllModule();
        if (GetClassInfoExW(mod, kWndClassName, &wc)) return true;

        wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = wndProc;
        wc.hInstance = mod;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClassName;
        return RegisterClassExW(&wc) != 0;
    }
};

// ===========================================================================
// PluginGui public API
// ===========================================================================
PluginGui::PluginGui(PluginInstance& plugin) : impl_(new Impl(plugin)) {}

PluginGui::~PluginGui() {
    destroy();
    delete impl_;
    impl_ = nullptr;
}

bool PluginGui::create(const char*, bool isFloating) {
    if (isFloating || !impl_) return false;
    if (!impl_->renderer.initFactories()) return false;
    if (!impl_->ensureClassRegistered()) return false;
    impl_->created = true;
    return true;
}

void PluginGui::destroy() {
    if (impl_) impl_->destroyWindow();
}

bool PluginGui::setScale(double scale) {
    if (!impl_ || scale <= 0.25 || scale > 4.0) return false;
    impl_->scale = scale;
    impl_->width  = static_cast<uint32_t>(std::round(kDefaultWidth * scale));
    impl_->height = static_cast<uint32_t>(std::round(kDefaultHeight * scale));
    if (impl_->hwnd) {
        SetWindowPos(impl_->hwnd, nullptr, 0, 0,
                     static_cast<int>(impl_->width), static_cast<int>(impl_->height),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return true;
}

bool PluginGui::getSize(uint32_t* width, uint32_t* height) const {
    if (!impl_) return false;
    if (width) *width = impl_->width;
    if (height) *height = impl_->height;
    return true;
}

bool PluginGui::canResize() const { return true; }

bool PluginGui::getResizeHints(clap_gui_resize_hints_t* hints) const {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = true;
    hints->aspect_ratio_width = kDefaultWidth;
    hints->aspect_ratio_height = kDefaultHeight;
    return true;
}

bool PluginGui::adjustSize(uint32_t* width, uint32_t* height) const {
    if (!width || !height) return false;
    const double aspect = static_cast<double>(kDefaultWidth) / static_cast<double>(kDefaultHeight);
    uint32_t w = std::clamp(*width, 780u, 1820u);
    uint32_t h = static_cast<uint32_t>(std::round(static_cast<double>(w) / aspect));
    *width = w;
    *height = h;
    return true;
}

bool PluginGui::setSize(uint32_t width, uint32_t height) {
    if (!impl_ || width < 320u || height < 200u) return false;
    impl_->width = width;
    impl_->height = height;
    if (impl_->hwnd) {
        SetWindowPos(impl_->hwnd, nullptr, 0, 0,
                     static_cast<int>(width), static_cast<int>(height),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return true;
}

bool PluginGui::setParent(const clap_window_t* window) {
    if (!impl_ || !window || !window->win32) return false;
    impl_->parentHwnd = static_cast<HWND>(window->win32);

    if (!impl_->hwnd) {
        impl_->hwnd = CreateWindowExW(
            0,
            kWndClassName,
            L"Clone-Signal",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0,
            static_cast<int>(impl_->width),
            static_cast<int>(impl_->height),
            impl_->parentHwnd,
            nullptr,
            currentDllModule(),
            impl_);
        if (!impl_->hwnd) return false;
        SetTimer(impl_->hwnd, kTimerId, kTimerIntervalMs, nullptr);
    } else {
        SetParent(impl_->hwnd, impl_->parentHwnd);
        SetWindowPos(impl_->hwnd, nullptr, 0, 0,
                     static_cast<int>(impl_->width), static_cast<int>(impl_->height),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return true;
}

bool PluginGui::setTransient(const clap_window_t*) { return false; }
void PluginGui::suggestTitle(const char*) {}

bool PluginGui::show() {
    if (!impl_ || !impl_->hwnd) return false;
    ShowWindow(impl_->hwnd, SW_SHOW);
    SetTimer(impl_->hwnd, kTimerId, kTimerIntervalMs, nullptr);
    InvalidateRect(impl_->hwnd, nullptr, FALSE);
    return true;
}

bool PluginGui::hide() {
    if (!impl_ || !impl_->hwnd) return false;
    KillTimer(impl_->hwnd, kTimerId);
    ShowWindow(impl_->hwnd, SW_HIDE);
    return true;
}

} // namespace clone_signal

#else
// Non-Windows stub (keeps codebase cross-platform compilable)
namespace clone_signal {
struct PluginGui::Impl {};
PluginGui::PluginGui(PluginInstance&) : impl_(new Impl()) {}
PluginGui::~PluginGui() { delete impl_; }
bool PluginGui::create(const char*, bool) { return false; }
void PluginGui::destroy() {}
bool PluginGui::setScale(double) { return false; }
bool PluginGui::getSize(uint32_t* w, uint32_t* h) const {
    if (w) *w = kDefaultWidth;
    if (h) *h = kDefaultHeight;
    return true;
}
bool PluginGui::canResize() const { return false; }
bool PluginGui::getResizeHints(clap_gui_resize_hints_t*) const { return false; }
bool PluginGui::adjustSize(uint32_t*, uint32_t*) const { return false; }
bool PluginGui::setSize(uint32_t, uint32_t) { return false; }
bool PluginGui::setParent(const clap_window_t*) { return false; }
bool PluginGui::setTransient(const clap_window_t*) { return false; }
void PluginGui::suggestTitle(const char*) {}
bool PluginGui::show() { return false; }
bool PluginGui::hide() { return false; }
} // namespace clone_signal
#endif

