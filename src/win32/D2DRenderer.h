#pragma once

#include "presentation/MonitorDisplayState.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <array>
#include <string_view>

namespace resource_monitor::win32 {

enum class PopupMetricSlot : std::size_t {
    CpuUsage = 0,
    MemoryUsage,
    CpuTemperature,
    GpuUsage,
    GpuDedicatedMemory,
    GpuTemperature,
    SystemDiskCapacity,
    DiskRead,
    DiskWrite,
    NetworkReceive,
    NetworkSend,
};

enum class PopupTextRole {
    Title,
    Label,
    TopValue,
    LowerValue,
    CompactValue,
    Status,
};

struct PopupMetricLayout final {
    D2D1_RECT_F label;
    D2D1_RECT_F value;
    D2D1_RECT_F status;
};

struct PopupLayout final {
    D2D1_RECT_F client;
    D2D1_RECT_F title;
    std::array<PopupMetricLayout, 11> metrics;
    std::array<D2D1_RECT_F, 3> separators;
};

[[nodiscard]] PopupLayout popupLayout() noexcept;
[[nodiscard]] std::wstring_view popupMetricLabel(PopupMetricSlot slot) noexcept;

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
    [[nodiscard]] HRESULT render(
        ID2D1RenderTarget* target,
        const MonitorDisplayState& state
    ) noexcept;
    [[nodiscard]] HRESULT measureText(
        std::wstring_view text,
        PopupTextRole role,
        DWRITE_TEXT_METRICS& metrics
    ) const noexcept;

    void resize(UINT pixelWidth, UINT pixelHeight) noexcept;
    void discardDeviceResources() noexcept;
    void shutdown() noexcept;

private:
    [[nodiscard]] HRESULT ensureDeviceResources(HWND window) noexcept;
    [[nodiscard]] HRESULT drawText(
        ID2D1RenderTarget* target,
        std::wstring_view text,
        IDWriteTextFormat* format,
        const D2D1_RECT_F& layout,
        ID2D1Brush* brush
    ) const noexcept;
    [[nodiscard]] IDWriteTextFormat* formatForRole(PopupTextRole role) const noexcept;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> topValueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> lowerValueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> compactValueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> statusFormat_;

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget_;
};

} // namespace resource_monitor::win32
