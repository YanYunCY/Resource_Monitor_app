#include "win32/D2DRenderer.h"

#include <d2d1helper.h>

#include <limits>

namespace resource_monitor::win32 {
namespace {

HRESULT configureFormat(IDWriteTextFormat* format) noexcept
{
    HRESULT result = format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (SUCCEEDED(result)) {
        result = format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    return result;
}

HRESULT win32Failure() noexcept
{
    const DWORD error = GetLastError();
    return error == ERROR_SUCCESS ? E_FAIL : HRESULT_FROM_WIN32(error);
}

} // namespace

D2DRenderer::~D2DRenderer() noexcept
{
    shutdown();
}

HRESULT D2DRenderer::initialize() noexcept
{
    if (d2dFactory_ && dwriteFactory_ && titleFormat_ && valueFormat_ && statusFormat_) {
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

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> valueFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> statusFormat;

    result = dwriteFactory->CreateTextFormat(
        L"Segoe UI",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        18.0F,
        L"zh-CN",
        titleFormat.GetAddressOf()
    );
    if (SUCCEEDED(result)) {
        result = dwriteFactory->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            30.0F,
            L"zh-CN",
            valueFormat.GetAddressOf()
        );
    }
    if (SUCCEEDED(result)) {
        result = dwriteFactory->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            13.0F,
            L"zh-CN",
            statusFormat.GetAddressOf()
        );
    }
    if (SUCCEEDED(result)) {
        result = configureFormat(titleFormat.Get());
    }
    if (SUCCEEDED(result)) {
        result = configureFormat(valueFormat.Get());
    }
    if (SUCCEEDED(result)) {
        result = configureFormat(statusFormat.Get());
    }
    if (FAILED(result)) {
        return result;
    }

    d2dFactory_ = std::move(d2dFactory);
    dwriteFactory_ = std::move(dwriteFactory);
    titleFormat_ = std::move(titleFormat);
    valueFormat_ = std::move(valueFormat);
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

    const UINT dpi = GetDpiForWindow(window);
    if (dpi == 0U) {
        return win32Failure();
    }
    const FLOAT dpiValue = static_cast<FLOAT>(dpi);
    renderTarget_->SetDpi(dpiValue, dpiValue);

    const D2D1_SIZE_F size = renderTarget_->GetSize();
    renderTarget_->BeginDraw();
    renderTarget_->SetTransform(D2D1::Matrix3x2F::Identity());
    renderTarget_->Clear(D2D1::ColorF(0x111827));

    const D2D1_RECT_F titleRect = D2D1::RectF(20.0F, 14.0F, size.width - 20.0F, 44.0F);
    result = drawText(L"资源监视器", titleFormat_.Get(), titleRect, primaryBrush_.Get());

    if (SUCCEEDED(result)) {
        const D2D1_RECT_F usageLabel = D2D1::RectF(20.0F, 58.0F, size.width / 2.0F, 82.0F);
        result = drawText(L"CPU 使用率", statusFormat_.Get(), usageLabel, secondaryBrush_.Get());
    }
    if (SUCCEEDED(result)) {
        const D2D1_RECT_F usageValue = D2D1::RectF(20.0F, 82.0F, size.width / 2.0F, 126.0F);
        result = drawText(state.cpuUsage.valueText, valueFormat_.Get(), usageValue, primaryBrush_.Get());
    }
    if (SUCCEEDED(result) && !state.cpuUsage.statusText.empty()) {
        const D2D1_RECT_F usageStatus = D2D1::RectF(20.0F, 126.0F, size.width / 2.0F, 150.0F);
        result = drawText(state.cpuUsage.statusText, statusFormat_.Get(), usageStatus, secondaryBrush_.Get());
    }
    if (SUCCEEDED(result)) {
        const D2D1_RECT_F temperatureLabel = D2D1::RectF(size.width / 2.0F, 58.0F, size.width - 20.0F, 82.0F);
        result = drawText(L"CPU 温度", statusFormat_.Get(), temperatureLabel, secondaryBrush_.Get());
    }
    if (SUCCEEDED(result)) {
        const D2D1_RECT_F temperatureValue = D2D1::RectF(size.width / 2.0F, 82.0F, size.width - 20.0F, 126.0F);
        result = drawText(state.cpuTemperature.valueText, valueFormat_.Get(), temperatureValue, primaryBrush_.Get());
    }
    if (SUCCEEDED(result) && !state.cpuTemperature.statusText.empty()) {
        const D2D1_RECT_F temperatureStatus = D2D1::RectF(size.width / 2.0F, 126.0F, size.width - 20.0F, 150.0F);
        result = drawText(state.cpuTemperature.statusText, statusFormat_.Get(), temperatureStatus, secondaryBrush_.Get());
    }

    const HRESULT endResult = renderTarget_->EndDraw();
    if (endResult == D2DERR_RECREATE_TARGET) {
        discardDeviceResources();
        return S_OK;
    }
    if (FAILED(endResult)) {
        return endResult;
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
    secondaryBrush_.Reset();
    primaryBrush_.Reset();
    renderTarget_.Reset();
}

void D2DRenderer::shutdown() noexcept
{
    discardDeviceResources();
    statusFormat_.Reset();
    valueFormat_.Reset();
    titleFormat_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

HRESULT D2DRenderer::ensureDeviceResources(HWND window) noexcept
{
    if (!d2dFactory_ || !dwriteFactory_ || !titleFormat_ || !valueFormat_ || !statusFormat_) {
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

    const UINT dpi = GetDpiForWindow(window);
    if (dpi == 0U) {
        return win32Failure();
    }

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush;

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

    HRESULT result = d2dFactory_->CreateHwndRenderTarget(
        renderProperties,
        windowProperties,
        renderTarget.GetAddressOf()
    );
    if (SUCCEEDED(result)) {
        result = renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(0xF9FAFB),
            primaryBrush.GetAddressOf()
        );
    }
    if (SUCCEEDED(result)) {
        result = renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(0x9CA3AF),
            secondaryBrush.GetAddressOf()
        );
    }
    if (FAILED(result)) {
        return result;
    }

    renderTarget_ = std::move(renderTarget);
    primaryBrush_ = std::move(primaryBrush);
    secondaryBrush_ = std::move(secondaryBrush);
    return S_OK;
}

HRESULT D2DRenderer::drawText(
    std::wstring_view text,
    IDWriteTextFormat* format,
    const D2D1_RECT_F& layout,
    ID2D1Brush* brush
) noexcept
{
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<UINT32>::max())) {
        return E_INVALIDARG;
    }
    renderTarget_->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        layout,
        brush,
        D2D1_DRAW_TEXT_OPTIONS_CLIP
    );
    return S_OK;
}

} // namespace resource_monitor::win32
