#pragma once

#include "core/SamplingCoordinator.h"
#include "core/SnapshotMailbox.h"
#include "win32/D2DRenderer.h"
#include "win32/PopupWindow.h"
#include "win32/TrayIcon.h"

#include <windows.h>

#include <memory>

namespace resource_monitor::win32 {

class AppController final {
public:
    [[nodiscard]] int run(HINSTANCE instance, int showCommand, const wchar_t* commandLine);
    static LRESULT CALLBACK hostWindowProcedure(HWND, UINT, WPARAM, LPARAM) noexcept;

private:
    enum class Lifecycle {
        Constructing,
        Running,
        ShuttingDown,
        Destroyed
    };

    [[nodiscard]] bool initialize(HINSTANCE instance);
    [[nodiscard]] int runMessageLoop();
    [[nodiscard]] bool createHostWindow(HINSTANCE instance);
    void publishSnapshot(HWND notificationWindow, Snapshot snapshot) noexcept;
    void consumeLatestSnapshot() noexcept;
    void requestExit() noexcept;
    void shutdown() noexcept;

    LRESULT handleHostMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept;
    void handleTrayEvent(WPARAM wParam, LPARAM lParam) noexcept;
    void showContextMenu(WPARAM wParam) noexcept;

    HINSTANCE instance_ = nullptr;
    HWND hostWindow_ = nullptr;
    UINT taskbarCreatedMessage_ = 0U;
    Lifecycle lifecycle_ = Lifecycle::Constructing;
    SnapshotMailbox mailbox_;
    D2DRenderer renderer_;
    std::unique_ptr<PopupWindow> popup_;
    std::unique_ptr<TrayIcon> tray_;
    std::unique_ptr<SamplingCoordinator> sampling_;
    ShellNotifyIconGateway shellGateway_;
};

} // namespace resource_monitor::win32
