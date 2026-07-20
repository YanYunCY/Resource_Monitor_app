#pragma once

#include <windows.h>
#include <shellapi.h>

namespace resource_monitor::win32 {

class INotifyIconGateway {
public:
    virtual ~INotifyIconGateway() = default;

    [[nodiscard]] virtual BOOL notify(
        DWORD operation,
        PNOTIFYICONDATAW data
    ) noexcept = 0;
};

class ShellNotifyIconGateway final : public INotifyIconGateway {
public:
    [[nodiscard]] BOOL notify(
        DWORD operation,
        PNOTIFYICONDATAW data
    ) noexcept override;
};

class TrayIcon final {
public:
    explicit TrayIcon(INotifyIconGateway& gateway) noexcept;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    [[nodiscard]] bool add(
        HWND owner,
        UINT iconId,
        UINT callbackMessage,
        HICON icon,
        const wchar_t* tooltip
    ) noexcept;

    [[nodiscard]] bool restoreAfterTaskbarCreated() noexcept;
    void remove() noexcept;

    [[nodiscard]] bool added() const noexcept;
    [[nodiscard]] static HMENU createContextMenu(
        bool panelVisible,
        bool samplingStopped = false
    ) noexcept;

private:
    enum class RegistrationState {
        NotRegistered,
        CleanupPending,
        Registered
    };

    [[nodiscard]] bool registerWithShell() noexcept;

    INotifyIconGateway& gateway_;
    NOTIFYICONDATAW data_{};
    RegistrationState state_ = RegistrationState::NotRegistered;
};

} // namespace resource_monitor::win32
