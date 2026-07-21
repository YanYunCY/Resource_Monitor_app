#include "win32/D2DRenderer.h"

#include <d2d1helper.h>

#include <array>
#include <limits>
#include <utility>

namespace resource_monitor::win32 {
namespace {

const D2D1_COLOR_F kBackgroundColor = D2D1::ColorF(0x111827);
const D2D1_COLOR_F kPrimaryColor = D2D1::ColorF(0xF9FAFB);
const D2D1_COLOR_F kSecondaryColor = D2D1::ColorF(0x9CA3AF);
const D2D1_COLOR_F kSeparatorColor = D2D1::ColorF(0x374151);

HRESULT configureFormat(IDWriteTextFormat* format) noexcept
{
    if (format == nullptr) {
        return E_INVALIDARG;
    }
    HRESULT result = format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (SUCCEEDED(result)) {
        result = format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (SUCCEEDED(result)) {
        result = format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    return result;
}

HRESULT win32Failure() noexcept
{
    const DWORD error = GetLastError();
    return error == ERROR_SUCCESS ? E_FAIL : HRESULT_FROM_WIN32(error);
}

} // namespace

PopupLayout popupLayout() noexcept
{
    return PopupLayout{
        D2D1::RectF(0.0F, 0.0F, 360.0F, 366.0F),
        D2D1::RectF(12.0F, 4.0F, 348.0F, 28.0F),
        std::array<PopupMetricLayout, 11>{
            PopupMetricLayout{
                D2D1::RectF(12.0F, 32.0F, 120.0F, 50.0F),
                D2D1::RectF(12.0F, 50.0F, 120.0F, 90.0F),
                D2D1::RectF(12.0F, 90.0F, 120.0F, 108.0F)},
            PopupMetricLayout{
                D2D1::RectF(126.0F, 32.0F, 234.0F, 50.0F),
                D2D1::RectF(126.0F, 50.0F, 234.0F, 90.0F),
                D2D1::RectF(126.0F, 90.0F, 234.0F, 108.0F)},
            PopupMetricLayout{
                D2D1::RectF(240.0F, 32.0F, 348.0F, 50.0F),
                D2D1::RectF(240.0F, 50.0F, 348.0F, 90.0F),
                D2D1::RectF(240.0F, 90.0F, 348.0F, 108.0F)},
            PopupMetricLayout{
                D2D1::RectF(12.0F, 116.0F, 116.0F, 134.0F),
                D2D1::RectF(12.0F, 134.0F, 116.0F, 160.0F),
                D2D1::RectF(12.0F, 160.0F, 116.0F, 178.0F)},
            PopupMetricLayout{
                D2D1::RectF(122.0F, 116.0F, 238.0F, 134.0F),
                D2D1::RectF(122.0F, 134.0F, 238.0F, 160.0F),
                D2D1::RectF(122.0F, 160.0F, 238.0F, 178.0F)},
            PopupMetricLayout{
                D2D1::RectF(244.0F, 116.0F, 348.0F, 134.0F),
                D2D1::RectF(244.0F, 134.0F, 348.0F, 160.0F),
                D2D1::RectF(244.0F, 160.0F, 348.0F, 178.0F)},
            PopupMetricLayout{
                D2D1::RectF(12.0F, 186.0F, 132.0F, 230.0F),
                D2D1::RectF(132.0F, 186.0F, 348.0F, 212.0F),
                D2D1::RectF(132.0F, 212.0F, 348.0F, 230.0F)},
            PopupMetricLayout{
                D2D1::RectF(12.0F, 232.0F, 174.0F, 250.0F),
                D2D1::RectF(12.0F, 250.0F, 174.0F, 276.0F),
                D2D1::RectF(12.0F, 276.0F, 174.0F, 294.0F)},
            PopupMetricLayout{
                D2D1::RectF(186.0F, 232.0F, 348.0F, 250.0F),
                D2D1::RectF(186.0F, 250.0F, 348.0F, 276.0F),
                D2D1::RectF(186.0F, 276.0F, 348.0F, 294.0F)},
            PopupMetricLayout{
                D2D1::RectF(12.0F, 302.0F, 174.0F, 320.0F),
                D2D1::RectF(12.0F, 320.0F, 174.0F, 346.0F),
                D2D1::RectF(12.0F, 346.0F, 174.0F, 364.0F)},
            PopupMetricLayout{
                D2D1::RectF(186.0F, 302.0F, 348.0F, 320.0F),
                D2D1::RectF(186.0F, 320.0F, 348.0F, 346.0F),
                D2D1::RectF(186.0F, 346.0F, 348.0F, 364.0F)},
        },
        std::array<D2D1_RECT_F, 3>{
            D2D1::RectF(12.0F, 112.0F, 348.0F, 113.0F),
            D2D1::RectF(12.0F, 182.0F, 348.0F, 183.0F),
            D2D1::RectF(12.0F, 298.0F, 348.0F, 299.0F),
        },
    };
}

std::wstring_view popupMetricLabel(PopupMetricSlot slot) noexcept
{
    switch (slot) {
    case PopupMetricSlot::CpuUsage:
        return L"CPU 使用率";
    case PopupMetricSlot::MemoryUsage:
        return L"内存使用率";
    case PopupMetricSlot::CpuTemperature:
        return L"CPU 温度";
    case PopupMetricSlot::GpuUsage:
        return L"独显使用率";
    case PopupMetricSlot::GpuDedicatedMemory:
        return L"独显显存";
    case PopupMetricSlot::GpuTemperature:
        return L"独显温度";
    case PopupMetricSlot::SystemDiskCapacity:
        return L"系统盘 已用/总量";
    case PopupMetricSlot::DiskRead:
        return L"系统盘读取";
    case PopupMetricSlot::DiskWrite:
        return L"系统盘写入";
    case PopupMetricSlot::NetworkReceive:
        return L"物理网卡接收";
    case PopupMetricSlot::NetworkSend:
        return L"物理网卡发送";
    }
    return {};
}

D2DRenderer::~D2DRenderer() noexcept
{
    shutdown();
}

HRESULT D2DRenderer::initialize() noexcept
{
    if (d2dFactory_ && dwriteFactory_ && titleFormat_ && labelFormat_
        && topValueFormat_ && lowerValueFormat_ && compactValueFormat_
        && statusFormat_) {
        return S_OK;
    }

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory;
    HRESULT result = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        d2dFactory.GetAddressOf()
    );
    if (FAILED(result)) {
        return result;
    }

    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
    result = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf())
    );
    if (FAILED(result)) {
        return result;
    }

    const auto createFormat = [&dwriteFactory](
        FLOAT size,
        DWRITE_FONT_WEIGHT weight,
        Microsoft::WRL::ComPtr<IDWriteTextFormat>& output
    ) noexcept {
        return dwriteFactory->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"zh-CN",
            output.GetAddressOf()
        );
    };

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> topValueFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> lowerValueFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> compactValueFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> statusFormat;

    result = createFormat(18.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat);
    if (SUCCEEDED(result)) {
        result = createFormat(13.0F, DWRITE_FONT_WEIGHT_NORMAL, labelFormat);
    }
    if (SUCCEEDED(result)) {
        result = createFormat(30.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD, topValueFormat);
    }
    if (SUCCEEDED(result)) {
        result = createFormat(18.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD, lowerValueFormat);
    }
    if (SUCCEEDED(result)) {
        result = createFormat(11.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD, compactValueFormat);
    }
    if (SUCCEEDED(result)) {
        result = createFormat(13.0F, DWRITE_FONT_WEIGHT_NORMAL, statusFormat);
    }

    const std::array<IDWriteTextFormat*, 6> formats{
        titleFormat.Get(),
        labelFormat.Get(),
        topValueFormat.Get(),
        lowerValueFormat.Get(),
        compactValueFormat.Get(),
        statusFormat.Get(),
    };
    for (IDWriteTextFormat* format : formats) {
        if (SUCCEEDED(result)) {
            result = configureFormat(format);
        }
    }
    if (FAILED(result)) {
        return result;
    }

    d2dFactory_ = std::move(d2dFactory);
    dwriteFactory_ = std::move(dwriteFactory);
    titleFormat_ = std::move(titleFormat);
    labelFormat_ = std::move(labelFormat);
    topValueFormat_ = std::move(topValueFormat);
    lowerValueFormat_ = std::move(lowerValueFormat);
    compactValueFormat_ = std::move(compactValueFormat);
    statusFormat_ = std::move(statusFormat);
    return S_OK;
}

HRESULT D2DRenderer::paint(HWND window, const MonitorDisplayState& state) noexcept
{
    if (!IsWindow(window)) {
        return E_INVALIDARG;
    }

    HRESULT result = ensureDeviceResources(window);
    if (FAILED(result)) {
        return result;
    }
    if (!renderTarget_) {
        return S_OK;
    }

    UINT dpi = GetDpiForWindow(window);
    if (dpi == 0U) {
        return win32Failure();
    }
    const FLOAT dpiValue = static_cast<FLOAT>(dpi);
    renderTarget_->SetDpi(dpiValue, dpiValue);

    result = render(renderTarget_.Get(), state);
    if (result == D2DERR_RECREATE_TARGET) {
        discardDeviceResources();
        static_cast<void>(InvalidateRect(window, nullptr, FALSE));
    }
    return result;
}

HRESULT D2DRenderer::render(
    ID2D1RenderTarget* target,
    const MonitorDisplayState& state
) noexcept
{
    if (target == nullptr) {
        return E_INVALIDARG;
    }
    if (!titleFormat_ || !labelFormat_ || !topValueFormat_
        || !lowerValueFormat_ || !compactValueFormat_ || !statusFormat_) {
        return E_UNEXPECTED;
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> separatorBrush;
    HRESULT result = target->CreateSolidColorBrush(
        kPrimaryColor,
        primaryBrush.GetAddressOf()
    );
    if (SUCCEEDED(result)) {
        result = target->CreateSolidColorBrush(
            kSecondaryColor,
            secondaryBrush.GetAddressOf()
        );
    }
    if (SUCCEEDED(result)) {
        result = target->CreateSolidColorBrush(
            kSeparatorColor,
            separatorBrush.GetAddressOf()
        );
    }
    if (FAILED(result)) {
        return result;
    }

    const PopupLayout layout = popupLayout();
    const std::array<const FormattedMetric*, 11> metrics{
        &state.cpuUsage,
        &state.memoryUsage,
        &state.cpuTemperature,
        &state.gpuUsage,
        &state.gpuDedicatedMemory,
        &state.gpuTemperature,
        &state.systemDiskCapacity,
        &state.diskReadRate,
        &state.diskWriteRate,
        &state.networkReceiveRate,
        &state.networkSendRate,
    };

    target->BeginDraw();
    target->SetTransform(D2D1::Matrix3x2F::Identity());
    target->Clear(kBackgroundColor);

    result = drawText(
        target,
        L"资源监视器",
        titleFormat_.Get(),
        layout.title,
        primaryBrush.Get()
    );
    for (std::size_t index = 0; index < metrics.size() && SUCCEEDED(result); ++index) {
        const auto slot = static_cast<PopupMetricSlot>(index);
        const PopupMetricLayout& metricLayout = layout.metrics[index];
        result = drawText(
            target,
            popupMetricLabel(slot),
            labelFormat_.Get(),
            metricLayout.label,
            secondaryBrush.Get()
        );
        if (SUCCEEDED(result)) {
            IDWriteTextFormat* valueFormat = lowerValueFormat_.Get();
            if (index < 3U) {
                valueFormat = topValueFormat_.Get();
            } else if (slot == PopupMetricSlot::GpuDedicatedMemory) {
                valueFormat = compactValueFormat_.Get();
            }
            result = drawText(
                target,
                metrics[index]->valueText,
                valueFormat,
                metricLayout.value,
                primaryBrush.Get()
            );
        }
        if (SUCCEEDED(result) && !metrics[index]->statusText.empty()) {
            result = drawText(
                target,
                metrics[index]->statusText,
                statusFormat_.Get(),
                metricLayout.status,
                secondaryBrush.Get()
            );
        }
    }
    if (SUCCEEDED(result)) {
        for (const D2D1_RECT_F& separator : layout.separators) {
            target->FillRectangle(separator, separatorBrush.Get());
        }
    }

    const HRESULT endResult = target->EndDraw();
    return FAILED(endResult) ? endResult : result;
}

HRESULT D2DRenderer::measureText(
    std::wstring_view text,
    PopupTextRole role,
    DWRITE_TEXT_METRICS& metrics
) const noexcept
{
    metrics = {};
    IDWriteTextFormat* format = formatForRole(role);
    if (!dwriteFactory_ || format == nullptr) {
        return E_UNEXPECTED;
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<UINT32>::max())) {
        return E_INVALIDARG;
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    HRESULT result = dwriteFactory_->CreateTextLayout(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        4096.0F,
        4096.0F,
        layout.GetAddressOf()
    );
    if (SUCCEEDED(result)) {
        result = layout->GetMetrics(&metrics);
    }
    return result;
}

void D2DRenderer::resize(UINT pixelWidth, UINT pixelHeight) noexcept
{
    if (!renderTarget_) {
        return;
    }
    if (pixelWidth == 0U || pixelHeight == 0U) {
        discardDeviceResources();
        return;
    }
    if (FAILED(renderTarget_->Resize(D2D1::SizeU(pixelWidth, pixelHeight)))) {
        discardDeviceResources();
    }
}

void D2DRenderer::discardDeviceResources() noexcept
{
    renderTarget_.Reset();
}

void D2DRenderer::shutdown() noexcept
{
    discardDeviceResources();
    statusFormat_.Reset();
    compactValueFormat_.Reset();
    lowerValueFormat_.Reset();
    topValueFormat_.Reset();
    labelFormat_.Reset();
    titleFormat_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

HRESULT D2DRenderer::ensureDeviceResources(HWND window) noexcept
{
    if (!d2dFactory_ || !dwriteFactory_ || !titleFormat_ || !labelFormat_
        || !topValueFormat_ || !lowerValueFormat_ || !compactValueFormat_
        || !statusFormat_) {
        return E_UNEXPECTED;
    }
    if (renderTarget_ && renderTarget_->GetHwnd() == window) {
        return S_OK;
    }
    if (renderTarget_) {
        discardDeviceResources();
    }

    RECT clientRect{};
    if (!GetClientRect(window, &clientRect)) {
        return win32Failure();
    }
    const LONG width = clientRect.right - clientRect.left;
    const LONG height = clientRect.bottom - clientRect.top;
    if (width <= 0 || height <= 0) {
        return S_OK;
    }

    UINT dpi = GetDpiForWindow(window);
    if (dpi == 0U) {
        return win32Failure();
    }

    const FLOAT dpiValue = static_cast<FLOAT>(dpi);
    const auto renderProperties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(),
        dpiValue,
        dpiValue
    );
    const auto windowProperties = D2D1::HwndRenderTargetProperties(
        window,
        D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)),
        D2D1_PRESENT_OPTIONS_NONE
    );

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget;
    const HRESULT result = d2dFactory_->CreateHwndRenderTarget(
        renderProperties,
        windowProperties,
        renderTarget.GetAddressOf()
    );
    if (FAILED(result)) {
        return result;
    }
    renderTarget_ = std::move(renderTarget);
    return S_OK;
}

HRESULT D2DRenderer::drawText(
    ID2D1RenderTarget* target,
    std::wstring_view text,
    IDWriteTextFormat* format,
    const D2D1_RECT_F& layout,
    ID2D1Brush* brush
) const noexcept
{
    if (target == nullptr || format == nullptr || brush == nullptr) {
        return E_INVALIDARG;
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<UINT32>::max())) {
        return E_INVALIDARG;
    }
    target->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        layout,
        brush,
        D2D1_DRAW_TEXT_OPTIONS_CLIP
    );
    return S_OK;
}

IDWriteTextFormat* D2DRenderer::formatForRole(PopupTextRole role) const noexcept
{
    switch (role) {
    case PopupTextRole::Title:
        return titleFormat_.Get();
    case PopupTextRole::Label:
        return labelFormat_.Get();
    case PopupTextRole::TopValue:
        return topValueFormat_.Get();
    case PopupTextRole::LowerValue:
        return lowerValueFormat_.Get();
    case PopupTextRole::CompactValue:
        return compactValueFormat_.Get();
    case PopupTextRole::Status:
        return statusFormat_.Get();
    }
    return nullptr;
}

} // namespace resource_monitor::win32
