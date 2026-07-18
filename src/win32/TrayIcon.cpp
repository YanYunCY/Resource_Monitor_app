#include "win32/TrayIcon.h"

#include "win32/Win32Messages.h"

#include <cwchar>

namespace resource_monitor::win32 {

BOOL ShellNotifyIconGateway::notify(
    DWORD operation,
    PNOTIFYICONDATAW data
) noexcept
{
    return Shell_NotifyIconW(operation, data);
}

TrayIcon::TrayIcon(INotifyIconGateway& gateway) noexcept
    : gateway_(gateway)
{
    data_.cbSize = sizeof(data_);
}

TrayIcon::~TrayIcon()
{
    remove();
}

bool TrayIcon::add(
    HWND owner,
    UINT iconId,
    UINT callbackMessage,
    HICON icon,
    const wchar_t* tooltip
) noexcept
{
    if (state_ == RegistrationState::Registered) {
        return true;
    }

    if (state_ == RegistrationState::CleanupPending) {
        if (gateway_.notify(NIM_DELETE, &data_) == FALSE) {
            return false;
        }
        state_ = RegistrationState::NotRegistered;
    }

    data_ = {};
    data_.cbSize = sizeof(data_);
    data_.hWnd = owner;
    data_.uID = iconId;
    data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data_.uCallbackMessage = callbackMessage;
    data_.hIcon = icon;

    if (tooltip != nullptr) {
        static_cast<void>(wcsncpy_s(data_.szTip, tooltip, _TRUNCATE));
    }

    return registerWithShell();
}

bool TrayIcon::restoreAfterTaskbarCreated() noexcept
{
    if (data_.hWnd == nullptr) {
        return false;
    }

    state_ = RegistrationState::NotRegistered;
    return registerWithShell();
}

void TrayIcon::remove() noexcept
{
    if (state_ == RegistrationState::NotRegistered) {
        return;
    }

    if (gateway_.notify(NIM_DELETE, &data_) != FALSE) {
        state_ = RegistrationState::NotRegistered;
    }
}

bool TrayIcon::added() const noexcept
{
    return state_ == RegistrationState::Registered;
}

HMENU TrayIcon::createContextMenu(bool panelVisible, bool samplingStopped) noexcept
{
    const HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return nullptr;
    }

    const wchar_t* toggleText = panelVisible ? L"隐藏" : L"显示";
    bool valid = AppendMenuW(menu, MF_STRING, kCommandTogglePanel, toggleText) != FALSE;
    if (valid && samplingStopped) {
        valid = AppendMenuW(
            menu,
            MF_STRING,
            kCommandRestartSampling,
            L"重新采样"
        ) != FALSE;
    }
    if (!valid || AppendMenuW(menu, MF_STRING, kCommandExit, L"退出") == FALSE) {
        static_cast<void>(DestroyMenu(menu));
        return nullptr;
    }

    return menu;
}

bool TrayIcon::registerWithShell() noexcept
{
    if (gateway_.notify(NIM_ADD, &data_) == FALSE) {
        state_ = RegistrationState::NotRegistered;
        return false;
    }

    state_ = RegistrationState::CleanupPending;
    data_.uVersion = NOTIFYICON_VERSION_4;
    if (gateway_.notify(NIM_SETVERSION, &data_) == FALSE) {
        if (gateway_.notify(NIM_DELETE, &data_) != FALSE) {
            state_ = RegistrationState::NotRegistered;
        }
        return false;
    }

    state_ = RegistrationState::Registered;
    return true;
}

} // namespace resource_monitor::win32
