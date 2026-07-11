#pragma once

#include "presentation/MonitorDisplayState.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string_view>

namespace resource_monitor::win32 {

class D2DRenderer final {
public:
    D2DRenderer() = default;
    ~D2DRenderer() noexcept;

    D2DRenderer(const D2DRenderer&) = delete;
    D2DRenderer& operator=(const D2DRenderer&) = delete;
    D2DRenderer(D2DRenderer&&) = delete;
    D2DRenderer& operator=(D2DRenderer&&) = delete;

    [[nodiscard]] HRESULT initialize() noexcept;
    [[nodiscard]] HRESULT paint(HWND window, const MonitorDisplayState& state) noexcept;

    void resize(UINT pixelWidth, UINT pixelHeight) noexcept;
    void discardDeviceResources() noexcept;
    void shutdown() noexcept;

private:
    [[nodiscard]] HRESULT ensureDeviceResources(HWND window) noexcept;
    [[nodiscard]] HRESULT drawText(
        std::wstring_view text,
        IDWriteTextFormat* format,
        const D2D1_RECT_F& layout,
        ID2D1Brush* brush
    ) noexcept;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> valueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> statusFormat_;

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
};

} // namespace resource_monitor::win32
