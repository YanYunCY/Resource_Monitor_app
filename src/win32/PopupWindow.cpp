#include "win32/PopupWindow.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace resource_monitor::win32 {
namespace {

constexpr wchar_t kPopupClassName[] = L"ResourceMonitor.PopupWindow";
constexpr wchar_t kPopupWindowName[] = L"Resource Monitor";
constexpr int kPanelWidthDip = 360;
constexpr int kPanelHeightDip = 366;
constexpr int kPanelMarginDip = 12;
constexpr UINT_PTR kDeactivateHideTimerId = 1U;
constexpr UINT kDeactivateHideDelayMilliseconds = 75U;

int scaleDip(int value, UINT dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

} // namespace

PopupPlacement popupPlacement(const RECT& workArea, UINT dpi) noexcept
{
    PopupPlacement placement;
    const std::int64_t workWidth = static_cast<std::int64_t>(workArea.right)
        - static_cast<std::int64_t>(workArea.left);
    const std::int64_t workHeight = static_cast<std::int64_t>(workArea.bottom)
        - static_cast<std::int64_t>(workArea.top);
    if (dpi == 0U || dpi > static_cast<UINT>((std::numeric_limits<int>::max)())
        || workWidth <= 0 || workHeight <= 0) {
        return placement;
    }

    const int preferredWidth = scaleDip(kPanelWidthDip, dpi);
    const int preferredHeight = scaleDip(kPanelHeightDip, dpi);
    const int scaledMargin = scaleDip(kPanelMarginDip, dpi);
    if (preferredWidth <= 0 || preferredHeight <= 0 || scaledMargin < 0) {
        return placement;
    }

    const std::int64_t actualWidth = (std::min)(
        static_cast<std::int64_t>(preferredWidth),
        workWidth
    );
    const std::int64_t actualHeight = (std::min)(
        static_cast<std::int64_t>(preferredHeight),
        workHeight
    );
    const std::int64_t maximumX = static_cast<std::int64_t>(workArea.right)
        - actualWidth;
    const std::int64_t maximumY = static_cast<std::int64_t>(workArea.bottom)
        - actualHeight;
    const std::int64_t rawX = maximumX - scaledMargin;
    const std::int64_t rawY = maximumY - scaledMargin;

    placement.x = static_cast<LONG>((std::clamp)(
        rawX,
        static_cast<std::int64_t>(workArea.left),
        maximumX
    ));
    placement.y = static_cast<LONG>((std::clamp)(
        rawY,
        static_cast<std::int64_t>(workArea.top),
        maximumY
    ));
    placement.pixelWidth = static_cast<UINT>(actualWidth);
    placement.pixelHeight = static_cast<UINT>(actualHeight);
    placement.clipsPreferredContent = actualWidth != preferredWidth
        || actualHeight != preferredHeight;
    return placement;
}

bool PopupWindow::ensureWindowClass(HINSTANCE instance) noexcept
{
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &PopupWindow::windowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kPopupClassName;

    if (RegisterClassExW(&windowClass) != 0U) {
        return true;
    }
    if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    WNDCLASSEXW existing{};
    existing.cbSize = sizeof(existing);
    return GetClassInfoExW(instance, kPopupClassName, &existing) != FALSE
        && existing.lpfnWndProc == &PopupWindow::windowProcedure;
}

PopupWindow::PopupWindow(
    D2DRenderer& renderer,
    VisibilityChanged visibilityChanged,
    PaintCompleted paintCompleted
)
    : renderer_(renderer),
      visibilityChanged_(std::move(visibilityChanged)),
      paintCompleted_(std::move(paintCompleted))
{
}

PopupWindow::~PopupWindow() noexcept
{
    destroy();
}

bool PopupWindow::create(HINSTANCE instance, HWND owner) noexcept
{
    if (window_ != nullptr) {
        return true;
    }
    if (instance == nullptr || !IsWindow(owner) || !ensureWindowClass(instance)) {
        return false;
    }

    const HWND window = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kPopupClassName,
        kPopupWindowName,
        WS_POPUP,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        kPanelWidthDip,
        kPanelHeightDip,
        owner,
        nullptr,
        instance,
        this
    );
    return window != nullptr && window_ == window;
}

void PopupWindow::setDisplayState(MonitorDisplayState state)
{
    displayState_ = std::move(state);
    if (visible()) {
        static_cast<void>(InvalidateRect(window_, nullptr, FALSE));
    }
}

void PopupWindow::showNearWorkArea() noexcept
{
    if (window_ == nullptr) {
        return;
    }

    POINT cursor{};
    HMONITOR monitor = nullptr;
    if (GetCursorPos(&cursor)) {
        monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    }
    if (monitor == nullptr) {
        monitor = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (monitor == nullptr || !GetMonitorInfoW(monitor, &monitorInfo)) {
        return;
    }

    static_cast<void>(SetWindowPos(
        window_,
        nullptr,
        monitorInfo.rcWork.left,
        monitorInfo.rcWork.top,
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
    ));

    UINT dpi = GetDpiForWindow(window_);
    if (dpi == 0U) {
        dpi = USER_DEFAULT_SCREEN_DPI;
    }
    placeInWorkArea(monitorInfo.rcWork, dpi);

    ShowWindow(window_, SW_SHOW);
    if (IsWindowVisible(window_)) {
        setVisibilityState(PanelVisibility::Visible);
        static_cast<void>(InvalidateRect(window_, nullptr, FALSE));
        static_cast<void>(SetForegroundWindow(window_));
    }
}

void PopupWindow::hide() noexcept
{
    cancelPendingDeactivateHide();
    if (window_ == nullptr) {
        return;
    }
    if (IsWindowVisible(window_)) {
        ShowWindow(window_, SW_HIDE);
    }
    setVisibilityState(PanelVisibility::Hidden);
}

void PopupWindow::toggle() noexcept
{
    cancelPendingDeactivateHide();
    if (visible()) {
        hide();
    } else {
        showNearWorkArea();
    }
}

void PopupWindow::cancelPendingDeactivateHide() noexcept
{
    if (window_ != nullptr) {
        static_cast<void>(KillTimer(window_, kDeactivateHideTimerId));
    }
}

bool PopupWindow::visible() const noexcept
{
    return window_ != nullptr
        && visibility_ == PanelVisibility::Visible
        && IsWindowVisible(window_) != FALSE;
}

HWND PopupWindow::handle() const noexcept
{
    return window_;
}

std::uint64_t PopupWindow::paintCount() const noexcept
{
    return paintCount_;
}

void PopupWindow::destroy() noexcept
{
    HWND window = window_;
    if (window == nullptr) {
        return;
    }

    hide();
    window = window_;
    if (window != nullptr) {
        static_cast<void>(DestroyWindow(window));
    }
}

LRESULT CALLBACK PopupWindow::windowProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam
) noexcept
{
    PopupWindow* self = reinterpret_cast<PopupWindow*>(
        GetWindowLongPtrW(window, GWLP_USERDATA)
    );

    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<PopupWindow*>(create->lpCreateParams);
        if (self == nullptr) {
            return FALSE;
        }
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }

    if (self == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    try {
        return self->handleMessage(message, wParam, lParam);
    } catch (...) {
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            BeginPaint(window, &paint);
            EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT PopupWindow::handleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam
) noexcept
{
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window_, &paint);
        if (visible()) {
            const HRESULT paintResult = renderer_.paint(window_, displayState_);
            if (SUCCEEDED(paintResult)) {
                ++paintCount_;
                try {
                    if (paintCompleted_) {
                        paintCompleted_();
                    }
                } catch (...) {
                }
            }
        }
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_SIZE: {
        const UINT width = LOWORD(lParam);
        const UINT height = HIWORD(lParam);
        renderer_.resize(width, height);
        if (visible()) {
            static_cast<void>(InvalidateRect(window_, nullptr, FALSE));
        }
        return 0;
    }
    case WM_DPICHANGED: {
        const UINT dpi = HIWORD(wParam);
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested != nullptr) {
            POINT center{
                suggested->left + ((suggested->right - suggested->left) / 2),
                suggested->top + ((suggested->bottom - suggested->top) / 2)
            };
            const HMONITOR monitor = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
            MONITORINFO monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            if (monitor != nullptr && GetMonitorInfoW(monitor, &monitorInfo)) {
                placeInWorkArea(
                    monitorInfo.rcWork,
                    dpi == 0U ? USER_DEFAULT_SCREEN_DPI : dpi
                );
            }
        }
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            static_cast<void>(SetTimer(
                window_,
                kDeactivateHideTimerId,
                kDeactivateHideDelayMilliseconds,
                nullptr
            ));
        } else {
            cancelPendingDeactivateHide();
        }
        return 0;
    case WM_TIMER:
        if (wParam == kDeactivateHideTimerId) {
            cancelPendingDeactivateHide();
            hide();
            return 0;
        }
        return DefWindowProcW(window_, message, wParam, lParam);
    case WM_CLOSE:
        hide();
        return 0;
    case WM_SHOWWINDOW:
        setVisibilityState(wParam != 0U ? PanelVisibility::Visible : PanelVisibility::Hidden);
        return 0;
    case WM_NCDESTROY: {
        const HWND oldWindow = window_;
        setVisibilityState(PanelVisibility::Hidden);
        renderer_.discardDeviceResources();
        SetWindowLongPtrW(oldWindow, GWLP_USERDATA, 0);
        if (window_ == oldWindow) {
            window_ = nullptr;
        }
        return DefWindowProcW(oldWindow, message, wParam, lParam);
    }
    default:
        return DefWindowProcW(window_, message, wParam, lParam);
    }
}

void PopupWindow::setVisibilityState(PanelVisibility visibility) noexcept
{
    if (visibility_ == visibility) {
        return;
    }
    visibility_ = visibility;
    try {
        if (visibilityChanged_) {
            visibilityChanged_(visibility);
        }
    } catch (...) {
    }
}

void PopupWindow::placeInWorkArea(const RECT& workArea, UINT dpi) noexcept
{
    if (window_ == nullptr) {
        return;
    }

    const PopupPlacement placement = popupPlacement(workArea, dpi);
    if (placement.pixelWidth == 0U || placement.pixelHeight == 0U) {
        return;
    }

    static_cast<void>(SetWindowPos(
        window_,
        nullptr,
        static_cast<int>(placement.x),
        static_cast<int>(placement.y),
        static_cast<int>(placement.pixelWidth),
        static_cast<int>(placement.pixelHeight),
        SWP_NOZORDER | SWP_NOACTIVATE
    ));
}

} // namespace resource_monitor::win32
