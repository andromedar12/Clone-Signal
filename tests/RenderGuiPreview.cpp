#include <windows.h>
#include <d2d1.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdio>
#include <filesystem>

#include "gui/GuiRenderer.h"
#include "plugin/Presets.h"

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int exitCode = 0;
    {
        std::filesystem::create_directories("test_output");

        Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(wic.GetAddressOf())))) {
            std::printf("Failed to create WIC factory\n");
            exitCode = 1;
        }

        constexpr UINT W = 1040;
        constexpr UINT H = 680;
        Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
        if (exitCode == 0 && FAILED(wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, bitmap.GetAddressOf()))) {
            std::printf("Failed to create WIC bitmap\n");
            exitCode = 1;
        }

        clone_signal::gui::GuiRenderer renderer;
        if (exitCode == 0 && !renderer.initFactories()) {
            std::printf("Failed to init Direct2D/DirectWrite factories\n");
            exitCode = 1;
        }

        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);

        Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt;
        if (exitCode == 0 && FAILED(renderer.d2dFactory()->CreateWicBitmapRenderTarget(bitmap.Get(), rtProps, rt.GetAddressOf()))) {
            std::printf("Failed to create WIC D2D render target\n");
            exitCode = 1;
        }

        if (exitCode == 0) {
            clone_signal::GuiTelemetrySnapshot snap{};
            snap.activePreset = 4; // Solina String Ensemble
            snap.values = clone_signal::kFactoryPresets[4].values;
            snap.modOffsets[clone_signal::P_LFO1_DEPTH_MS] = +3.2;
            snap.modOffsets[clone_signal::P_BBD_CUTOFF_HZ] = +4500.0;
            snap.voiceDelayMs = {9.4f, 11.8f, 13.6f, 8.5f, 8.5f, 8.5f};
            snap.outPeakL = 0.52f;
            snap.outPeakR = 0.46f;

            clone_signal::gui::GuiUiState ui{};
            ui.meterHoldL = 0.56f;
            ui.meterHoldR = 0.49f;

            renderer.render(rt.Get(), static_cast<float>(W), static_cast<float>(H), snap, ui);

            Microsoft::WRL::ComPtr<IWICStream> stream;
            Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
            Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
            if (FAILED(wic->CreateStream(stream.GetAddressOf())) ||
                FAILED(stream->InitializeFromFilename(L"test_output\\gui_preview.png", GENERIC_WRITE)) ||
                FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf())) ||
                FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
                FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr)) ||
                FAILED(frame->Initialize(nullptr)) ||
                FAILED(frame->SetSize(W, H))) {
                std::printf("Failed to initialize PNG encoder\n");
                exitCode = 1;
            } else {
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppPBGRA;
                frame->SetPixelFormat(&fmt);
                frame->WriteSource(bitmap.Get(), nullptr);
                frame->Commit();
                encoder->Commit();
                std::printf("[PASS] Rendered GUI preview to test_output/gui_preview.png (%ux%u)\n", W, H);
            }
        }
    }
    CoUninitialize();
    return exitCode;
}
