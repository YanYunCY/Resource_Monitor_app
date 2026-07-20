#pragma once

#include "presentation/MonitorDisplayState.h"
#include "presentation/VisibilityPolicy.h"
#include "win32/D2DRenderer.h"

#include <windows.h>

#include <cstdint>
#include <functional>

namespace resource_monitor::win32 {

struct PopupPlacement final {
    LONG x = 0;
    LONG y = 0;
    UINT pixelWidth = 0;
    UINT pixelHeight = 0;
    bool clipsPreferredContent = true;
};

[[nodiscard]] PopupPlacement popupPlacement(const RECT& workArea, UINT dpi) noexcept;

class PopupWindow final {
public:
    using VisibilityChanged = std::function<void(PanelVisibility)>;
    using PaintCompleted = std::function<void()>;

    PopupWindow(
        D2DRenderer& renderer,
        VisibilityChanged visibilityChanged,
        PaintCompleted paintCompleted = {}
    );
    ~PopupWindow() noexcept;

    PopupWindow(const PopupWindow&) = delete;
    PopupWindow& operator=(const PopupWindow&) = delete;
    PopupWindow(PopupWindow&&) = delete;
    PopupWindow& operator=(PopupWindow&&) = delete;

    [[nodiscard]] bool create(HINSTANCE instance, HWND owner) noexcept;
    void setDisplayState(MonitorDisplayState state);

    void showNearWorkArea() noexcept;
    void placeInWorkArea(const RECT& workArea, UINT dpi) noexcept;
    void hide() noexcept;
    void toggle() noexcept;
    void cancelPendingDeactivateHide() noexcept;

    [[nodiscard]] bool visible() const noexcept;
    [[nodiscard]] HWND handle() const noexcept;
    [[nodiscard]] std::uint64_t paintCount() const noexcept;

    void destroy() noexcept;

private:
    [[nodiscard]] static bool ensureWindowClass(HINSTANCE instance) noexcept;

    static LRESULT CALLBACK windowProcedure(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam
    ) noexcept;

    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam) noexcept;
    void setVisibilityState(PanelVisibility visibility) noexcept;

    D2DRenderer& renderer_;
    VisibilityChanged visibilityChanged_;
    PaintCompleted paintCompleted_;
    MonitorDisplayState displayState_{};
    HWND window_ = nullptr;
    PanelVisibility visibility_ = PanelVisibility::Hidden;
    std::uint64_t paintCount_ = 0U;
};

} // namespace resource_monitor::win32
